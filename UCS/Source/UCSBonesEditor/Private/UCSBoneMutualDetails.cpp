// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimGraphNode_UCSBones.h"
#include "PropertyEditorModule.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyHandle.h"
#include "DetailWidgetRow.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ScopedTransaction.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace
{
FText ClothNodeLabel(const UAnimGraphNode_UCSBones* Node)
{
    return FText::FromString(Node->NodeComment.TrimStartAndEnd());
}

class FMutualTargetDetails : public IPropertyTypeCustomization
{
    TSharedPtr<IPropertyHandle> Handle;
    TWeakObjectPtr<UAnimGraphNode_UCSBones> Owner;
    FUCSBoneMutualTarget* Value() const
    {
        void* Data=nullptr;
        return Handle && Handle->GetValueData(Data)==FPropertyAccess::Success?static_cast<FUCSBoneMutualTarget*>(Data):nullptr;
    }
    void Set(FGuid Guid)
    {
        auto* Node=Owner.Get(); auto* Target=Value();
        if (!Node || !Target) return;
        const FScopedTransaction Transaction(FText::FromString(TEXT("选择互碰撞骨骼布料节点")));
        Node->Modify(); Handle->NotifyPreChange(); Target->NodeId=Guid;
        Handle->NotifyPostChange(EPropertyChangeType::ValueSet); Handle->NotifyFinishedChangingProperties();
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Node->GetBlueprint());
    }
    FText Label() const
    {
        const auto* Node=Owner.Get(); const auto* Target=Value();
        if (!Node || !Target || !Target->NodeId.IsValid()) return FText::FromString(TEXT("选择骨骼布料节点"));
        for (UEdGraphNode* Other : Node->GetGraph()->Nodes)
            if (auto* Bone=Cast<UAnimGraphNode_UCSBones>(Other); Bone && Bone->NodeGuid==Target->NodeId)
                return Bone->NodeComment.TrimStartAndEnd().IsEmpty()
                    ? FText::FromString(TEXT("目标未填写节点注释")) : ClothNodeLabel(Bone);
        return FText::FromString(TEXT("目标已删除，请重新选择"));
    }
public:
    void CustomizeHeader(TSharedRef<IPropertyHandle> Property,FDetailWidgetRow& Row,IPropertyTypeCustomizationUtils&) override
    {
        Handle=Property;
        TArray<UObject*> Outers; Handle->GetOuterObjects(Outers);
        if (Outers.Num()==1) Owner=Cast<UAnimGraphNode_UCSBones>(Outers[0]);
        Row.NameContent()[Property->CreatePropertyNameWidget()]
        .ValueContent().MinDesiredWidth(280)
        [SNew(SComboButton).IsEnabled_Lambda([this]{return Owner.IsValid();})
            .ButtonContent()[SNew(STextBlock).Text_Lambda([this]{return Label();})]
            .OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
            {
                FMenuBuilder Menu(true,nullptr);
                Menu.AddMenuEntry(FText::FromString(TEXT("清空")),FText(),FSlateIcon(),FUIAction(FExecuteAction::CreateLambda([this]{Set(FGuid());})));
                if (auto* Node=Owner.Get())
                    for (UEdGraphNode* Other : Node->GetGraph()->Nodes)
                        if (auto* Bone=Cast<UAnimGraphNode_UCSBones>(Other); Bone && Bone!=Node &&
                            !Bone->NodeComment.TrimStartAndEnd().IsEmpty())
                        {
                            const FGuid Id=Bone->NodeGuid;
                            Menu.AddMenuEntry(ClothNodeLabel(Bone),FText(),FSlateIcon(),FUIAction(FExecuteAction::CreateLambda([this,Id]{Set(Id);})));
                        }
                return Menu.MakeWidget();
            })];
    }
    void CustomizeChildren(TSharedRef<IPropertyHandle>,IDetailChildrenBuilder&,IPropertyTypeCustomizationUtils&) override {}
};
}

void RegisterUCSBoneMutualDetails()
{
    auto& Module=FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
    Module.RegisterCustomPropertyTypeLayout(TEXT("UCSBoneMutualTarget"),FOnGetPropertyTypeCustomizationInstance::CreateLambda(
        []() -> TSharedRef<IPropertyTypeCustomization>{return MakeShared<FMutualTargetDetails>();}));
}
void UnregisterUCSBoneMutualDetails()
{
    if (auto* Module=FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
        Module->UnregisterCustomPropertyTypeLayout(TEXT("UCSBoneMutualTarget"));
}
