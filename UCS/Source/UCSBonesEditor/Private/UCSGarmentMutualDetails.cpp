// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentComponent.h"
#include "AnimGraphNode_UCSBones.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/SlateColor.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
using FGarmentNames=TMap<FName,const UUCSGarmentComponent*>;

UBlueprintGeneratedClass* GarmentBlueprintClass(const UUCSGarmentComponent& Component)
{
    if (auto* Class=Component.GetTypedOuter<UBlueprintGeneratedClass>()) return Class;
    if (const auto* Blueprint=Component.GetTypedOuter<UBlueprint>())
        return Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);
    return Component.GetOwner()?Cast<UBlueprintGeneratedClass>(Component.GetOwner()->GetClass()):nullptr;
}

void GetGarmentNames(const UUCSGarmentComponent& Component,FGarmentNames& Out,FName& OwnName)
{
    OwnName=Component.GetFName();
    if (const AActor* Owner=Component.GetOwner())
    {
        const TInlineComponentArray<UUCSGarmentComponent*> Slots(Owner);
        for (const auto* Slot : Slots) Out.Add(Slot->GetFName(),Slot);
        if (!Component.IsTemplate() && !Owner->IsTemplate()) return;
    }

    UBlueprintGeneratedClass* ConcreteClass=GarmentBlueprintClass(Component);
    if (!ConcreteClass) return;
    if (const auto* Defaults=ConcreteClass->GetDefaultObject<AActor>())
    {
        const TInlineComponentArray<UUCSGarmentComponent*> Slots(Defaults);
        for (const auto* Slot : Slots) Out.FindOrAdd(Slot->GetFName(),Slot);
    }
    for (UClass* Class=ConcreteClass; Class; Class=Class->GetSuperClass())
    {
        const auto* Blueprint=Cast<UBlueprint>(Class->ClassGeneratedBy);
        auto* Script=Blueprint?Blueprint->SimpleConstructionScript.Get():nullptr;
        if (!Script) continue;
        for (USCS_Node* Node : Script->GetAllNodes())
        {
            const auto* Slot=Cast<UUCSGarmentComponent>(Node->GetActualComponentTemplate(ConcreteClass));
            if (!Slot) continue;
            const FName Name=Node->GetVariableName();
            if (Slot==&Component || Node->ComponentTemplate==&Component) OwnName=Name;
            Out.FindOrAdd(Name,Slot);
        }
    }
}

TArray<FName> SortedGarmentNames(const FGarmentNames& Names)
{
    TArray<FName> Sorted;
    Names.GenerateKeyArray(Sorted);
    Sorted.Sort(FNameLexicalLess());
    return Sorted;
}

using FSkeletalMeshNames = TMap<FName, const USkeletalMeshComponent*>;

FSkeletalMeshNames GetSkeletalMeshNames(const UUCSGarmentComponent& Component)
{
    FSkeletalMeshNames Meshes;
    auto AddActorMeshes = [&](const AActor& Actor)
    {
        const TInlineComponentArray<USkeletalMeshComponent*> Components(&Actor);
        for (const auto* Mesh : Components) Meshes.FindOrAdd(Mesh->GetFName(), Mesh);
    };
    if (const AActor* Owner = Component.GetOwner())
    {
        AddActorMeshes(*Owner);
        if (!Component.IsTemplate() && !Owner->IsTemplate()) return Meshes;
    }
    auto* ConcreteClass = GarmentBlueprintClass(Component);
    if (!ConcreteClass) return Meshes;
    if (const auto* Defaults = ConcreteClass->GetDefaultObject<AActor>()) AddActorMeshes(*Defaults);
    for (UClass* Class = ConcreteClass; Class; Class = Class->GetSuperClass())
    {
        const auto* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy);
        const auto* Script = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
        if (!Script) continue;
        for (USCS_Node* Node : Script->GetAllNodes())
            if (const auto* Mesh = Cast<USkeletalMeshComponent>(Node->GetActualComponentTemplate(ConcreteClass)))
                Meshes.FindOrAdd(Node->GetVariableName(), Mesh);
    }
    return Meshes;
}

struct FBoneOption
{
    FName ComponentName;
    FGuid NodeId;
    FString Comment;
    EUCSBoneMode Mode;

    FText Tooltip() const
    {
        return FText::Format(FText::FromString(TEXT("骨骼网格组件：{0}，类型：{1}")), FText::FromName(ComponentName),
            FText::FromString(Mode == EUCSBoneMode::BoneSpring ? TEXT("骨骼弹簧") : TEXT("骨骼布料")));
    }
};

TArray<FBoneOption> GetBoneOptions(const FSkeletalMeshNames& Meshes)
{
    TArray<FBoneOption> Options;
    for (const auto& Entry : Meshes)
    {
        const USkeletalMeshComponent& Mesh = *Entry.Value;
        const UClass* Classes[] = {Mesh.AnimClass.Get(), Mesh.GetPostProcessAnimBPClassToBeUsed().Get()};
        TSet<const UAnimBlueprint*> Visited;
        for (const UClass* Class : Classes)
            for (const UClass* Current = Class; Current; Current = Current->GetSuperClass())
            {
                const auto* Blueprint = Cast<UAnimBlueprint>(Current->ClassGeneratedBy);
                if (!Blueprint || Visited.Contains(Blueprint)) continue;
                Visited.Add(Blueprint);
                TArray<UEdGraph*> Graphs;
                Blueprint->GetAllGraphs(Graphs);
                for (const auto* Graph : Graphs)
                {
                    if (!Graph) continue;
                    for (const UEdGraphNode* GraphNode : Graph->Nodes)
                        if (const auto* Node = Cast<UAnimGraphNode_UCSBones>(GraphNode); Node && Node->NodeGuid.IsValid())
                            Options.Add({Entry.Key, Node->NodeGuid, Node->NodeComment.TrimStartAndEnd(), Node->Node.Mode});
                }
            }
    }
    Options.Sort([](const FBoneOption& A, const FBoneOption& B)
    {
        if (A.Comment != B.Comment) return A.Comment < B.Comment;
        return A.ComponentName.LexicalLess(B.ComponentName);
    });
    return Options;
}

class FGarmentMutualTargetDetails : public IPropertyTypeCustomization
{
    TSharedPtr<IPropertyHandle> Handle;
    TWeakObjectPtr<UUCSGarmentComponent> Owner;

    FUCSGarmentMutualTarget* Value() const
    {
        void* Data=nullptr;
        return Handle && Handle->GetValueData(Data)==FPropertyAccess::Success?static_cast<FUCSGarmentMutualTarget*>(Data):nullptr;
    }

    void SetTarget(FName Name, FGuid NodeId = FGuid())
    {
        auto* Slot=Owner.Get();
        auto* Target=Value();
        if (!Slot || !Target) return;
        const FScopedTransaction Transaction(FText::FromString(TEXT("选择互碰撞目标")));
        Slot->Modify();
        Handle->NotifyPreChange();
        Target->TargetType = NodeId.IsValid() ? EUCSGarmentMutualTargetType::BoneAnimNode : EUCSGarmentMutualTargetType::MeshComponent;
        Target->ComponentName = Name;
        Target->BoneNodeId = NodeId;
        Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
        Handle->NotifyFinishedChangingProperties();
        if (Slot->IsTemplate())
            if (const auto* Class=GarmentBlueprintClass(*Slot))
                if (auto* Blueprint=Cast<UBlueprint>(Class->ClassGeneratedBy))
                    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    }

    const FBoneOption* FindBoneOption(const TArray<FBoneOption>& Options, const FUCSGarmentMutualTarget& Target) const
    {
        return Options.FindByPredicate([&](const FBoneOption& Option)
        {
            return Option.NodeId == Target.BoneNodeId &&
                (Target.ComponentName.IsNone() || Option.ComponentName == Target.ComponentName);
        });
    }

    FText Label() const
    {
        const auto* Slot = Owner.Get();
        const auto* Target = Value();
        if (!Slot || !Target || (Target->TargetType == EUCSGarmentMutualTargetType::MeshComponent && Target->ComponentName.IsNone()))
            return FText::FromString(TEXT("选择互碰撞目标"));
        if (Target->TargetType == EUCSGarmentMutualTargetType::BoneAnimNode)
        {
            const auto Meshes = GetSkeletalMeshNames(*Slot);
            if (!Target->BoneNodeId.IsValid() || Meshes.IsEmpty() ||
                (!Target->ComponentName.IsNone() && !Meshes.Contains(Target->ComponentName)))
                return FText::FromString(TEXT("目标不存在，请重新选择"));
            const auto Options = GetBoneOptions(Meshes);
            const auto* Bone = FindBoneOption(Options, *Target);
            if (!Bone) return FText::FromString(TEXT("目标已删除，请重新选择"));
            if (Bone->Comment.IsEmpty()) return FText::FromString(TEXT("目标未填写节点注释"));
            return FText::FromString(Bone->Comment);
        }
        FGarmentNames Names;
        FName OwnName;
        GetGarmentNames(*Slot, Names, OwnName);
        if (Target->ComponentName == OwnName || !Names.Contains(Target->ComponentName))
            return FText::FromString(TEXT("目标不存在，请重新选择"));
        return FText::FromName(Target->ComponentName);
    }

    FText Tooltip() const
    {
        const auto* Slot = Owner.Get();
        const auto* Target = Value();
        if (!Slot || !Target || Target->TargetType != EUCSGarmentMutualTargetType::BoneAnimNode) return FText::GetEmpty();
        const auto Options = GetBoneOptions(GetSkeletalMeshNames(*Slot));
        const auto* Bone = FindBoneOption(Options, *Target);
        return Bone ? Bone->Tooltip() : FText::GetEmpty();
    }

public:
    void CustomizeHeader(TSharedRef<IPropertyHandle> Property,FDetailWidgetRow& Row,IPropertyTypeCustomizationUtils&) override
    {
        Handle=Property;
        TArray<UObject*> Outers;
        Handle->GetOuterObjects(Outers);
        if (Outers.Num()==1) Owner=Cast<UUCSGarmentComponent>(Outers[0]);
        Row.NameContent()[Property->CreatePropertyNameWidget()]
        .ValueContent().MinDesiredWidth(240)
        [SNew(SComboButton).IsEnabled_Lambda([this]{return Owner.IsValid();})
            .ToolTipText_Lambda([this]{return Tooltip();})
            .ButtonContent()[SNew(STextBlock).Text_Lambda([this]{return Label();})]
            .OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
            {
                FMenuBuilder Menu(true,nullptr);
                Menu.AddMenuEntry(FText::FromString(TEXT("清空")),FText(),FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([this]{SetTarget(NAME_None);})));
                if (const auto* Slot=Owner.Get())
                {
                    FGarmentNames Names;
                    FName OwnName;
                    GetGarmentNames(*Slot,Names,OwnName);
                    Menu.BeginSection(TEXT("UCSMeshMutual"), FText::FromString(TEXT("网格布料组件")));
                    for (const FName Name : SortedGarmentNames(Names))
                        if (Name != OwnName && Names.FindChecked(Name) != Slot)
                            Menu.AddMenuEntry(FText::FromName(Name), FText(), FSlateIcon(),
                                FUIAction(FExecuteAction::CreateLambda([this, Name]{ SetTarget(Name); })));
                    Menu.EndSection();
                    Menu.BeginSection(TEXT("UCSBoneMutual"), FText::FromString(TEXT("骨骼布料／弹簧节点")));
                    for (const auto& Bone : GetBoneOptions(GetSkeletalMeshNames(*Slot)))
                        if (!Bone.Comment.IsEmpty())
                            Menu.AddMenuEntry(FText::FromString(Bone.Comment), Bone.Tooltip(), FSlateIcon(),
                                FUIAction(FExecuteAction::CreateLambda([this, Name = Bone.ComponentName, Id = Bone.NodeId]
                                {
                                    SetTarget(Name, Id);
                                })));
                    Menu.EndSection();
                }
                return Menu.MakeWidget();
            })];
    }

    void CustomizeChildren(TSharedRef<IPropertyHandle>,IDetailChildrenBuilder&,IPropertyTypeCustomizationUtils&) override {}
};

FText DescribeIncomingGarments(TWeakObjectPtr<UUCSGarmentComponent> WeakSlot)
{
    const auto* Slot=WeakSlot.Get();
    if (!Slot || Slot->bEnableMutualCollision) return FText::GetEmpty();
    FGarmentNames Names;
    FName OwnName;
    GetGarmentNames(*Slot,Names,OwnName);
    TArray<FString> Sources;
    for (const FName Name : SortedGarmentNames(Names))
    {
        const auto* Other=Names.FindChecked(Name);
        if (Other==Slot || Name==OwnName || !Other->bEnableMutualCollision) continue;
        if (Other->MutualCollision.OtherCloths.ContainsByPredicate([OwnName](const FUCSGarmentMutualTarget& Target)
        {
            return Target.TargetType==EUCSGarmentMutualTargetType::MeshComponent && Target.ComponentName==OwnName;
        }))
            Sources.Add(Name.ToString());
    }
    if (Sources.IsEmpty()) return FText::GetEmpty();
    return FText::Format(FText::FromString(TEXT("入向互碰撞来源：由 {0} 启用")),
        FText::FromString(FString::Join(Sources,TEXT("、"))));
}

class FGarmentMutualDetails : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Layout) override
    {
        TArray<TWeakObjectPtr<UObject>> Objects;
        Layout.GetObjectsBeingCustomized(Objects);
        if (Objects.Num()!=1) return;
        const TWeakObjectPtr<UUCSGarmentComponent> Slot(Cast<UUCSGarmentComponent>(Objects[0].Get()));
        if (!Slot.IsValid()) return;
        auto& Category=Layout.EditCategory(TEXT("UCS|碰撞"));
        const FText SearchText=FText::FromString(TEXT("入向互碰撞来源"));
        Category.AddCustomRow(SearchText)
        .Visibility(TAttribute<EVisibility>::CreateLambda([Slot]
        {
            return DescribeIncomingGarments(Slot).IsEmpty()?EVisibility::Collapsed:EVisibility::Visible;
        }))
        .WholeRowContent()
        [SNew(STextBlock).Text_Lambda([Slot]{return DescribeIncomingGarments(Slot);})
            .ColorAndOpacity(FSlateColor(FLinearColor(1.f,.68f,.2f))).AutoWrapText(true)];
    }
};
}

void RegisterUCSGarmentMutualDetails()
{
    auto& Module=FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    Module.RegisterCustomPropertyTypeLayout(FUCSGarmentMutualTarget::StaticStruct()->GetFName(),
        FOnGetPropertyTypeCustomizationInstance::CreateLambda([]() -> TSharedRef<IPropertyTypeCustomization>
        {
            return MakeShared<FGarmentMutualTargetDetails>();
        }));
    Module.RegisterCustomClassLayout(UUCSGarmentComponent::StaticClass()->GetFName(),
        FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization>
        {
            return MakeShared<FGarmentMutualDetails>();
        }));
}

void UnregisterUCSGarmentMutualDetails()
{
    if (auto* Module=FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
    {
        Module->UnregisterCustomPropertyTypeLayout(FUCSGarmentMutualTarget::StaticStruct()->GetFName());
        Module->UnregisterCustomClassLayout(UUCSGarmentComponent::StaticClass()->GetFName());
    }
}
