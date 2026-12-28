// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimGraphNode_UCSBones.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "UCSBoneMutualSetup.h"
#include "UCSBonePhysicsPreset.h"
#include "AssetToolsModule.h"
#include "Factories/DataAssetFactory.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "PrimitiveDrawingUtils.h"
#include "UCSStaticColliders.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "SceneManagement.h"

namespace
{
void AddMutualPreview(TArray<FText>& Info, const UAnimGraphNode_UCSBones& GraphNode,
    const FAnimNode_Base* Runtime, USkeletalMeshComponent& Mesh)
{
    const UBlueprint* BP = GraphNode.GetBlueprint();
    if (BP && BP->Status == BS_Error)
        Info.Add(NSLOCTEXT("UCS","MutualCompileError","动画蓝图编译失败，请修复后重新编译。"));
    else if (BP && BP->Status == BS_Dirty)
        Info.Add(NSLOCTEXT("UCS","MutualPending","动画蓝图待编译，以下配对以当前实例为准。"));
    else if (BP && BP->Status == BS_Unknown)
        Info.Add(NSLOCTEXT("UCS","MutualUnknown","动画蓝图编译状态未知，请编译后确认配对。"));

    // Persona can cache a node from a different debug object or from before reinstancing.
    // Match its address before reading anything, and never sample the worker's solver state.
    for (UAnimInstance* Instance : { Mesh.GetAnimInstance(), Mesh.GetPostProcessInstance() })
    {
        auto* Class = Instance ? Cast<UAnimBlueprintGeneratedClass>(Instance->GetClass()) : nullptr;
        if (!Class) continue;
        const auto& Properties = Class->GetAnimNodeProperties();
        auto Resolve = [&](int32 Index) -> const FAnimNode_UCSBones*
        {
            const FStructProperty* Property = Properties.IsValidIndex(Index) ? Properties[Index] : nullptr;
            return Property && Property->Struct == FAnimNode_UCSBones::StaticStruct()
                ? Property->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Instance) : nullptr;
        };
        const int32 Index = Class->GetNodeIndexFromGuid(GraphNode.NodeGuid, EPropertySearchMode::Hierarchy);
        const auto* Selected = Resolve(Index);
        if (!Selected || Selected != Runtime) continue;

        const UUCSBoneMutualSetup* Setup = Selected->CompiledMutual;
        const int32 Self = Selected->CompiledMutualGroupIndex;
        const FText Invalid = NSLOCTEXT("UCS","MutualInvalid","互碰撞分组失效，请重新编译动画蓝图。");
        if (Selected->CompiledNodeGuid != GraphNode.NodeGuid)
        {
            Info.Add(Invalid);
            return;
        }
        if (!Setup)
        {
            Info.Add(Self == INDEX_NONE ? NSLOCTEXT("UCS","MutualNone","预览实例 · 互碰撞无直接配对") : Invalid);
            return;
        }
        if (!Setup->MemberNodeIndices.IsValidIndex(Self) || Setup->MemberNodeIndices[Self] != Index)
        {
            Info.Add(Invalid);
            return;
        }
        // Match CacheBones_AnyThread: one bad member can invalidate the whole group.
        TArray<const FAnimNode_UCSBones*, TInlineAllocator<8>> Members;
        for (int32 MemberIndex : Setup->MemberNodeIndices)
        {
            const auto* Member = Resolve(MemberIndex);
            if (!Member || Member->CompiledMutual.Get() != Setup || Member->CompiledMutualGroupIndex != Members.Num())
            {
                Info.Add(Invalid);
                return;
            }
            Members.Add(Member);
        }

        // Pairs are undirected. A-B and B-C do not imply A-C.
        TArray<int32, TInlineAllocator<8>> Partners;
        for (FIntPoint Pair : Setup->Pairs)
        {
            if (!Members.IsValidIndex(Pair.X) || !Members.IsValidIndex(Pair.Y) || Pair.X == Pair.Y)
            {
                Info.Add(Invalid);
                return;
            }
            if (Pair.X == Self) Partners.Add(Pair.Y);
            else if (Pair.Y == Self) Partners.Add(Pair.X);
        }
        if (Partners.IsEmpty())
        {
            Info.Add(Invalid);
            return;
        }
        Info.Add(FText::Format(NSLOCTEXT("UCS","MutualPairs","预览实例 · 已编译互碰撞直接配对 {0} 组"),
            FText::AsNumber(Partners.Num())));
        const UObject* Defaults = Class->GetDefaultObject(false);
        const auto* Config = Defaults ? Properties[Index]->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Defaults) : nullptr;
        for (int32 Other : Partners)
        {
            const FGuid Id = Members[Other]->CompiledNodeGuid;
            const int32 OtherIndex = Setup->MemberNodeIndices[Other];
            const UEdGraphNode* Source = Class->GetVisualNodeFromNodePropertyIndex(OtherIndex);
            FString Name = Source && Source->NodeGuid == Id ? Source->NodeComment.TrimStartAndEnd() : FString();
            if (Name.IsEmpty() && Defaults)
            {
                const auto* Target = Properties[OtherIndex]->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Defaults);
                if (!Target->Roots.IsEmpty()) Name = Target->Roots[0].BoneName.ToString();
            }
            if (Name.IsEmpty()) Name = Id.ToString().Left(8);
            const bool bIncomingOnly = Config && (!Config->bEnableMutualCollision ||
                !Config->MutualCollision.ClothNodes.ContainsByPredicate([Id](const auto& T){ return T.NodeId == Id; }));
            Info.Add(FText::Format(bIncomingOnly ? NSLOCTEXT("UCS","MutualIncoming","↔ {0}（对方指定）")
                : NSLOCTEXT("UCS","MutualPartner","↔ {0}"), FText::FromString(Name)));
        }
        return;
    }
    Info.Add(NSLOCTEXT("UCS","MutualNoPreview","互碰撞未匹配预览实例，请检查动画蓝图预览和调试对象。"));
}

void DrawCollider(FPrimitiveDrawInterface* PDI, const FUCSContactShape& S, FLinearColor Color)
{
    constexpr float Width = 1.8f;
    auto Line = [&](FVector A, FVector B) { PDI->DrawLine(A,B,Color,SDPG_Foreground,Width,0,true); };
    FVector U, V;
    S.Normal.FindBestAxisVectors(U,V);
    if (S.Type == EUCSColliderType::Plane)
    {
        constexpr double HalfSize = 8.;
        for (int32 I = -2; I <= 2; ++I)
        {
            const double Offset = I * HalfSize / 2.;
            Line(S.A+Offset*U-HalfSize*V, S.A+Offset*U+HalfSize*V);
            Line(S.A+Offset*V-HalfSize*U, S.A+Offset*V+HalfSize*U);
        }
        const FVector Tip = S.A+HalfSize*S.Normal;
        Line(S.A,Tip);
        Line(Tip, Tip-2*S.Normal+U);
        Line(Tip, Tip-2*S.Normal-U);
        return;
    }
    if (S.Type == EUCSColliderType::Sphere || FVector::DistSquared(S.A,S.B) <= UE_SMALL_NUMBER)
    {
        DrawWireSphere(PDI,S.A,Color,S.Radius,32,SDPG_Foreground,Width,0,true);
        return;
    }
    DrawCircle(PDI,S.A,U,V,Color,S.Radius,32,SDPG_Foreground,Width,0,true);
    DrawCircle(PDI,S.B,U,V,Color,S.EndRadius,32,SDPG_Foreground,Width,0,true);
    for (const FVector& Radial : { U,-U,V,-V })
    {
        FVector A = S.A + Radial*S.Radius;
        FVector B = S.B + Radial*S.EndRadius;
        Line(A,B);
        for (int32 I = 1; I <= 8; ++I)
        {
            const double Angle = UE_HALF_PI * I / 8.;
            const FVector Side = FMath::Cos(Angle)*Radial;
            const FVector Axial = FMath::Sin(Angle)*S.Normal;
            const FVector NextA = S.A + S.Radius*(Side-Axial);
            const FVector NextB = S.B + S.EndRadius*(Side+Axial);
            Line(A,NextA);
            Line(B,NextB);
            A = NextA;
            B = NextB;
        }
    }
}
}

void UAnimGraphNode_UCSBones::PostLoad()
{
    Super::PostLoad();
    if (Node.SharedColliders && !FindPin(GET_MEMBER_NAME_CHECKED(FAnimNode_UCSBones, SharedColliders)))
    {
        Node.StaticColliderAssets.AddUnique(Node.SharedColliders);
        Node.SharedColliders = nullptr;
    }
}

bool UAnimGraphNode_UCSBones::UpdatePreviewTopology(USkeletalMeshComponent* Mesh) const
{
    const UAnimInstance* Instance = Mesh ? Mesh->GetAnimInstance() : nullptr;
    if (!Instance || !Mesh->GetSkeletalMeshAsset()) return false;
    const FBoneContainer& Bones = Instance->GetRequiredBones();
    if (!Bones.IsValid()) return false;
    if (CachedMesh != Mesh->GetSkeletalMeshAsset() || CachedBones != Bones.GetSerialNumber() ||
        CachedConnection != Node.Connection || CachedMode != Node.Mode || CachedRoots != Node.Roots ||
        CachedPins != Node.FixedBones || CachedExclusions != Node.ExcludedBranches)
    {
        Node.BuildPreviewTopology(Bones,Topology);
        CachedMesh = Mesh->GetSkeletalMeshAsset();
        CachedBones = Bones.GetSerialNumber();
        CachedConnection = Node.Connection;
        CachedMode = Node.Mode;
        CachedRoots = Node.Roots;
        CachedPins = Node.FixedBones;
        CachedExclusions = Node.ExcludedBranches;
    }
    return true;
}

void UAnimGraphNode_UCSBones::Draw(FPrimitiveDrawInterface* PDI, USkeletalMeshComponent* Mesh) const
{
    if (!PDI || !Mesh || !Mesh->GetSkeletalMeshAsset()) return;
    if (UpdatePreviewTopology(Mesh))
    {
        TArray<FVector> Positions;
        Positions.Reserve(Topology.MeshBones.Num());
        for (int32 Bone : Topology.MeshBones) Positions.Add(Mesh->GetBoneTransform(Bone).GetLocation());
        auto DrawEdges = [&](const TArray<FIntPoint>& Edges, FLinearColor Color)
        {
            for (FIntPoint Edge : Edges)
                PDI->DrawLine(Positions[Edge.X],Positions[Edge.Y],Color,SDPG_Foreground,1.4f,0,true);
        };
        DrawEdges(Topology.Chains,FLinearColor(0,1,1));
        DrawEdges(Topology.CrossLinks,FLinearColor(1,0,0.8f));
        DrawEdges(Topology.Diagonals,FLinearColor(0.8f,0.35f,1));
        const double Scale = Mesh->GetComponentTransform().GetMaximumAxisScale();
        for (int32 I = 0; I < Positions.Num(); ++I)
        {
            const double Radius = Scale * Node.ParticleRadius * FMath::Max(0.f,
                Node.RadiusByDepth.GetRichCurveConst()->Eval(Topology.Depths[I], 1.f));
            if (Node.Mode == EUCSBoneMode::BoneCloth && Radius > 0)
                DrawWireSphere(PDI, Positions[I], FLinearColor::Yellow, Radius, 16, SDPG_Foreground);
            PDI->DrawPoint(Positions[I],Topology.Fixed[I] ? FLinearColor::Red : FLinearColor::White,5.f,SDPG_Foreground);
        }
    }
    auto DrawBound = [&](const FUCSBoneCollider& C, FLinearColor Color)
    {
        const int32 I = Mesh->GetBoneIndex(C.Bone.BoneName);
        if (I != INDEX_NONE) DrawCollider(PDI,FUCSContactShape(C,Mesh->GetBoneTransform(I)),Color);
    };
    TArray<FUCSBoneCollider> Shared;
    if (UUCSStaticColliders::ReadAssets(Node.StaticColliderAssets, Shared, Node.SharedColliders))
    {
        for (const auto& C : Shared) DrawBound(C, FLinearColor::Green);
        return;
    }
    for (const FUCSBoneCollider& C : Node.Colliders)
    {
        DrawBound(C,FLinearColor::Green);
        FUCSBoneCollider Mirror;
        if (C.MakeMirror(Mesh->GetSkeletalMeshAsset()->GetRefSkeleton(),Mirror))
            DrawBound(Mirror,FLinearColor(0,1,1));
    }
}

void UAnimGraphNode_UCSBones::GetOnScreenDebugInfo(TArray<FText>& Info, FAnimNode_Base* Runtime, USkeletalMeshComponent* Mesh) const
{
    if (!Mesh || !Mesh->GetSkeletalMeshAsset()) return;
    AddMutualPreview(Info, *this, Runtime, *Mesh);
    if (Node.Mode == EUCSBoneMode::BoneCloth && UpdatePreviewTopology(Mesh))
        Info.Add(FText::Format(NSLOCTEXT("UCS","ConnectionPreview","{0}　骨链边 {1}　横向连接 {2}"),
            StaticEnum<EUCSChainConnection>()->GetDisplayNameTextByValue(int64(Node.Connection)),
            FText::AsNumber(Topology.Chains.Num()), FText::AsNumber(Topology.CrossLinks.Num())));
    if (Node.SharedColliders || Node.StaticColliderAssets.ContainsByPredicate([](const auto& Asset) { return Asset != nullptr; })) return;
    for (const FUCSBoneCollider& C : Node.Colliders)
    {
        FUCSBoneCollider Mirror;
        if (C.bMirror && !C.MakeMirror(Mesh->GetSkeletalMeshAsset()->GetRefSkeleton(),Mirror))
            Info.Add(FText::Format(NSLOCTEXT("UCS","MissingMirror","{0} 无法生成镜像，请检查绑定骨骼和对侧骨骼。"),FText::FromName(C.Bone.BoneName)));
    }
}

void UAnimGraphNode_UCSBones::CustomizeDetails(IDetailLayoutBuilder& Details)
{
    Super::CustomizeDetails(Details);
    const TWeakObjectPtr<UAnimGraphNode_UCSBones> Weak(this);
    Details.EditCategory(TEXT("碰撞")).AddCustomRow(NSLOCTEXT("UCS","MutualHelpFilter","互碰撞 预览 编译")).WholeRowContent()
    [SNew(STextBlock).AutoWrapText(true).Text(NSLOCTEXT("UCS","MutualHelp",
        "单侧指定即可双向互碰。取消配对时请检查双方的目标列表。修改后编译动画蓝图，选中节点查看预览中的直接配对。配对数量不代表当前帧的接触次数，黄色线框球表示粒子半径。"))];
    Details.EditCategory(TEXT("预设")).AddCustomRow(FText::FromString(TEXT("物理预设"))).WholeRowContent()
    [SNew(SHorizontalBox)
        +SHorizontalBox::Slot().AutoWidth()
        [SNew(SButton).Text(FText::FromString(TEXT("保存当前参数为新预设"))).OnClicked_Lambda([Weak]
        {
            if (auto* GraphNode = Weak.Get())
            {
                auto* Factory = NewObject<UDataAssetFactory>();
                Factory->DataAssetClass = UUCSBonePhysicsPreset::StaticClass();
                auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
                const FString Folder = FPackageName::GetLongPackagePath(GraphNode->GetOutermost()->GetName());
                auto* Asset = Cast<UUCSBonePhysicsPreset>(Tools.CreateAssetWithDialog(TEXT("DA_UCSBonePhysics"),
                    Folder, UUCSBonePhysicsPreset::StaticClass(), Factory, NAME_None, false));
                if (Asset)
                {
                    Asset->Capture(GraphNode->Node);
                    Asset->MarkPackageDirty();
                    GraphNode->Modify();
                    GraphNode->PhysicsPreset = Asset;
                    FBlueprintEditorUtils::MarkBlueprintAsModified(GraphNode->GetBlueprint());
                }
            }
            return FReply::Handled();
        })]
        +SHorizontalBox::Slot().AutoWidth()
        [SNew(SButton).Text(FText::FromString(TEXT("应用所选预设")))
            .IsEnabled_Lambda([Weak] { return Weak.IsValid() && Weak->PhysicsPreset != nullptr; })
            .OnClicked_Lambda([Weak]
            {
                if (auto* GraphNode = Weak.Get(); GraphNode && GraphNode->PhysicsPreset)
                {
                    const FScopedTransaction Transaction(FText::FromString(TEXT("应用骨骼物理预设")));
                    GraphNode->Modify();
                    GraphNode->PhysicsPreset->Apply(GraphNode->Node);
                    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(GraphNode->GetBlueprint());
                }
                return FReply::Handled();
            })]];
}
