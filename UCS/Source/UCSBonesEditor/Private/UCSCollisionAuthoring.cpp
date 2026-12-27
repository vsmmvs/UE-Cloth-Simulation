// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSCollisionAuthoring.h"
#include "AnimNode_UCSBones.h"
#include "AssetToolsModule.h"
#include "BoneSelectionWidget.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "ISkeletonTree.h"
#include "PersonaTabs.h"
#include "Widgets/Docking/SDockTab.h"
#include "IPhysicsAssetEditor.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaToolkit.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "ToolMenus.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

namespace UCSCollisionAuthoring
{
UPhysicsAsset* CreateEmpty(USkeletalMesh* Mesh)
{
    if (!Mesh) return nullptr;
    auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
    FString Package, Name;
    Tools.CreateUniqueAssetName(FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName()) /
        (TEXT("PA_UCS_") + Mesh->GetName()), TEXT(""), Package, Name);
    auto* Asset = Cast<UPhysicsAsset>(Tools.CreateAsset(Name, FPackageName::GetLongPackagePath(Package),
        UPhysicsAsset::StaticClass(), nullptr));
    if (Asset) Asset->SetPreviewMesh(Mesh);
    return Asset;
}

void OpenEmpty(USkeletalMesh* Mesh)
{
    if (auto* Asset = CreateEmpty(Mesh))
    {
        GEditor->SyncBrowserToObjects(TArray<UObject*>{Asset});
        GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
    }
}

static FKShapeElem& Append(UPhysicsAsset& Asset, const FUCSBoneCollider& Shape, EUCSAuthorShape Kind, FName PairName)
{
    const int32 Index = FPhysicsAssetUtils::CreateNewBody(&Asset, Shape.Bone.BoneName, FPhysAssetCreateParams());
    USkeletalBodySetup* Body = Asset.SkeletalBodySetups[Index];
    Body->Modify();
    Body->InvalidatePhysicsData();
    const FVector Axis = Shape.LocalAxis();
    const FVector Center = Shape.Offset + Axis * .5;
    const FRotator Rotation = FRotationMatrix::MakeFromZ(Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector)).Rotator();
    if (Kind == EUCSAuthorShape::Sphere)
    {
        auto& Elem = Body->AggGeom.SphereElems.AddDefaulted_GetRef();
        Elem.SetName(PairName);
        Elem.Center = Shape.Offset;
        Elem.Radius = Shape.Radius;
        return Elem;
    }
    else if (Kind == EUCSAuthorShape::Capsule)
    {
        auto& Elem = Body->AggGeom.SphylElems.AddDefaulted_GetRef();
        Elem.SetName(PairName);
        Elem.Center = Center;
        Elem.Rotation = Rotation;
        Elem.Length = Axis.Size();
        Elem.Radius = Shape.Radius;
        return Elem;
    }
    else
    {
        auto& Elem = Body->AggGeom.TaperedCapsuleElems.AddDefaulted_GetRef();
        Elem.SetName(PairName);
        Elem.Center = Center;
        Elem.Rotation = Rotation;
        Elem.Length = Axis.Size();
        Elem.Radius0 = Shape.EndRadius;
        Elem.Radius1 = Shape.Radius;
        return Elem;
    }
}

FText Add(UPhysicsAsset* Asset, USkeletalMesh* Mesh, FName Bone, EUCSAuthorShape Kind, bool Mirror, FName Opposite)
{
    if (!Asset || !Mesh) return FText::FromString(TEXT("需要有效的物理资产和预览网格。"));
    const auto& Ref = Mesh->GetRefSkeleton();
    const int32 Index = Ref.FindBoneIndex(Bone);
    if (Index == INDEX_NONE) return FText::FromString(TEXT("请选择绑定骨骼。"));
    FUCSBoneCollider Shape, Other;
    Shape.Bone.BoneName = Bone;
    Shape.Shape = Kind == EUCSAuthorShape::Sphere ? EUCSColliderType::Sphere : EUCSColliderType::Capsule;
    // Author the default sizes in component centimetres, then store bone-local dimensions.
    const auto BindScale = Ref.GetBoneAbsoluteTransform(Index).GetScale3D().GetAbs();
    const double RadiusScale = BindScale.GetMax();
    if (RadiusScale <= UE_SMALL_NUMBER || (Kind != EUCSAuthorShape::Sphere && BindScale.Z <= UE_SMALL_NUMBER))
        return FText::FromString(TEXT("所选骨骼的绑定缩放为零。"));
    Shape.Axis = Kind == EUCSAuthorShape::Sphere ? FVector::ZeroVector : FVector(0,0,10. / BindScale.Z);
    Shape.Offset = -Shape.Axis * .5;
    Shape.Radius = float(3. / RadiusScale);
    Shape.EndRadius = float((Kind == EUCSAuthorShape::Tapered ? 2. : 3.) / RadiusScale);
    Shape.bMirror = Mirror;
    Shape.MirrorBone.BoneName = Opposite;
    if (Mirror && !Shape.MakeMirror(Ref, Other))
        return FText::FromString(TEXT("无法生成镜像。请选择有效且与源骨不同的对侧骨骼，或取消对称。"));
    const FScopedTransaction Transaction(FText::FromString(TEXT("添加 UCS 碰撞体")));
    Asset->Modify();
    const FName PairName = Mirror ? FName(*(TEXT("UCS_Pair_") + FGuid::NewGuid().ToString(EGuidFormats::Digits))) : NAME_None;
    const FKShapeElem& SourceShape = Append(*Asset, Shape, Kind, PairName);
    if (Mirror)
    {
        FKShapeElem& TargetShape = Append(*Asset, Other, Kind, PairName);
        const auto* SourceBody = Asset->SkeletalBodySetups[Asset->FindBodyIndex(Bone)].Get();
        const auto* TargetBody = Asset->SkeletalBodySetups[Asset->FindBodyIndex(Other.Bone.BoneName)].Get();
        FShapeGeometry Geometry(SourceShape);
        if (MirrorGeometry(*SourceBody, *TargetBody, Geometry)) Geometry.Apply(TargetShape);
    }
    RefreshPreview(*Asset, true);
    return FText::GetEmpty();
}

void RefreshPreview(UPhysicsAsset& Asset, bool bRebuildPreviewBodies)
{
    if (bRebuildPreviewBodies && GEditor)
    {
        auto* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
        for (IAssetEditorInstance* Instance : Subsystem->FindEditorsForAsset(&Asset))
        {
            if (Instance->GetEditorName() != "PhysicsAssetEditor") continue;
            auto* Preview = static_cast<IPhysicsAssetEditor*>(Instance)->GetPersonaToolkit()->GetPreviewMeshComponent();
            // Native asset refresh skips a component with an empty Bodies array.
            if (Preview && Preview->Bodies.Num() != Asset.SkeletalBodySetups.Num())
                Preview->RecreatePhysicsState();
        }
    }
    Asset.RefreshPhysicsAssetChange();
}

static TSharedPtr<ISkeletonTree> FindBoneTree(const TSharedRef<SWidget>& Widget)
{
    if (Widget->GetType() == FName("SSkeletonTree")) return StaticCastSharedRef<ISkeletonTree>(Widget);
    FChildren* Children = Widget->GetChildren();
    for (int32 I=0; I<Children->Num(); ++I)
        if (auto Tree=FindBoneTree(Children->GetChildAt(I))) return Tree;
    return nullptr;
}

static void OpenShapeDialog(TSharedRef<IPhysicsAssetEditor> Editor, UPhysicsAsset* Asset)
{
    const auto Toolkit = Editor->GetPersonaToolkit();
    USkeletalMesh* Mesh = Toolkit->GetPreviewMesh();
    if (!Mesh || !Asset) return;
    struct FOptions { FName Bone, Opposite; bool Mirror = false; };
    auto Options = MakeShared<FOptions>();
    const auto Bodies = Editor->GetSelectedBodyIndices();
    const int32 Selected = Toolkit->GetPreviewScene()->GetSelectedBoneIndex();
    if (Bodies.Num()==1 && Asset->SkeletalBodySetups.IsValidIndex(Bodies[0]))
        Options->Bone = Asset->SkeletalBodySetups[Bodies[0]]->BoneName;
    else if (Selected >= 0 && Selected < Mesh->GetRefSkeleton().GetNum())
        Options->Bone = Mesh->GetRefSkeleton().GetBoneName(Selected);

    auto Window = SNew(SWindow).Title(FText::FromString(TEXT("添加 UCS 碰撞体")))
        .SizingRule(ESizingRule::Autosized).SupportsMaximize(false).SupportsMinimize(false);
    TSharedPtr<STextBlock> Status;
    auto Fields = SNew(SVerticalBox);
    auto Picker = [&](bool IsOpposite)
    {
        return SNew(SBoneSelectionWidget).bShowVirtualBones(false).bShowNone(IsOpposite)
            .OnGetReferenceSkeleton_Lambda([Mesh]() -> const FReferenceSkeleton& { return Mesh->GetRefSkeleton(); })
            .OnGetSelectedBone_Lambda([Options,IsOpposite](bool& Multiple)
            { Multiple=false; return IsOpposite ? Options->Opposite : Options->Bone; })
            .OnBoneSelectionChanged_Lambda([Options,IsOpposite](FName Name)
            { (IsOpposite ? Options->Opposite : Options->Bone) = Name; });
    };
    Fields->AddSlot().AutoHeight().Padding(5)[SNew(STextBlock).Text(FText::FromString(TEXT("绑定骨骼")))];
    Fields->AddSlot().AutoHeight().Padding(5)[Picker(false)];
    Fields->AddSlot().AutoHeight().Padding(5)[SNew(SCheckBox)
        .OnCheckStateChanged_Lambda([Options](ECheckBoxState State){Options->Mirror=State==ECheckBoxState::Checked;})
        [SNew(STextBlock).Text(FText::FromString(TEXT("同时在对称骨骼添加碰撞体")))]];
    Fields->AddSlot().AutoHeight().Padding(5)[SNew(SVerticalBox)
        .Visibility_Lambda([Options](){return Options->Mirror ? EVisibility::Visible : EVisibility::Collapsed;})
        + SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("对侧骨骼（None 按左右骨名自动匹配）")))]
        + SVerticalBox::Slot().AutoHeight()[Picker(true)]];
    Fields->AddSlot().AutoHeight().Padding(5)[SAssignNew(Status,STextBlock).AutoWrapText(true)];
    auto Buttons = SNew(SHorizontalBox);
    for (const auto Kind : {EUCSAuthorShape::Sphere, EUCSAuthorShape::Capsule, EUCSAuthorShape::Tapered})
    {
        Buttons->AddSlot().AutoWidth().Padding(3)[SNew(SButton)
            .Text(FText::FromString(Kind == EUCSAuthorShape::Sphere ? TEXT("添加球体") :
                Kind == EUCSAuthorShape::Capsule ? TEXT("添加胶囊体") : TEXT("添加锥形胶囊体")))
            .OnClicked_Lambda([Asset,Mesh,Options,Kind,Status,Toolkit,Editor,WeakWindow=TWeakPtr<SWindow>(Window)]()
            {
                FText Error = Add(Asset, Mesh, Options->Bone, Kind, Options->Mirror, Options->Opposite);
                if (!Error.IsEmpty()) Status->SetText(Error);
                else
                {
                    // Refresh the native tree model before selecting the newly created body.
                    if (auto Tab = Editor->GetTabManager()->TryInvokeTab(FPersonaTabs::SkeletonTreeViewID))
                        if (auto Tree = FindBoneTree(Tab->GetContent())) Tree->Refresh();
                    Editor->ClearSelection();
                    Editor->ModifySelection(EPhysicsAssetEditorSelection::Body,{Asset->FindBodyIndex(Options->Bone)},true);
                    Toolkit->GetPreviewScene()->InvalidateViews();
                    if (auto Dialog = WeakWindow.Pin()) Dialog->RequestDestroyWindow();
                }
                return FReply::Handled();
            })];
    }
    Fields->AddSlot().AutoHeight()[Buttons];
    Window->SetContent(SNew(SBox).WidthOverride(375).Padding(8)[Fields]);
    GEditor->EditorAddModalWindow(Window);
}

void RegisterToolbar()
{
    auto* Menu = UToolMenus::Get()->ExtendMenu("AssetEditor.PhysicsAssetEditor.ToolBar");
    Menu->FindOrAddSection("BodyTools").AddDynamicEntry("UCSColliderButton",
        FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
    {
        auto* Context = Section.FindContext<UAssetEditorToolkitMenuContext>();
        if (!Context) return;
        auto Toolkit = Context->Toolkit.Pin();
        if (!Toolkit || Toolkit->GetToolkitFName() != FName("PhysicsAssetEditor")) return;
        for (UObject* Obj : Context->GetEditingObjects())
        {
            auto* Asset = Cast<UPhysicsAsset>(Obj);
            if (!Asset) continue;
            TWeakPtr<IPhysicsAssetEditor> Weak = StaticCastSharedPtr<IPhysicsAssetEditor>(Toolkit);
            Section.AddEntry(FToolMenuEntry::InitToolBarButton("UCSAddCollider",
                FUIAction(FExecuteAction::CreateLambda([Weak,A=TWeakObjectPtr<UPhysicsAsset>(Asset)]()
                { if (auto Editor=Weak.Pin()) OpenShapeDialog(Editor.ToSharedRef(), A.Get()); }),
                FCanExecuteAction::CreateLambda([Weak]()
                {
                    auto Editor=Weak.Pin();
                    auto* Preview=Editor ? Editor->GetPersonaToolkit()->GetPreviewMeshComponent() : nullptr;
                    return Preview && !Preview->IsSimulatingPhysics() && !Preview->bBlendPhysics;
                })), FText::FromString(TEXT("添加 UCS 碰撞体")),
                FText::FromString(TEXT("为指定骨骼添加球体或胶囊体，可同时添加对侧镜像。")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(),"ClassIcon.PhysicsAsset")));
            break;
        }
    }));
}
}
