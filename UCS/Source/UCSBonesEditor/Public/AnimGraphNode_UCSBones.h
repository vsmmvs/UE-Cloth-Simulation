// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "AnimGraphNode_SkeletalControlBase.h"
#include "AnimNode_UCSBones.h"
#include "AnimGraphNode_UCSBones.generated.h"

UCLASS(meta=(ScriptName="AnimGraphNode_UCSBones", DisplayName="UCS 骨骼动力学", Keywords="UCS Bone Cloth Bone Spring 骨骼布料 骨骼弹簧"))
class UCSBONESEDITOR_API UAnimGraphNode_UCSBones : public UAnimGraphNode_SkeletalControlBase
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="骨骼动力学", ToolTip="设置骨骼布料或骨骼弹簧的模拟参数。"))
    FAnimNode_UCSBones Node;
    UPROPERTY(EditAnywhere, Category="预设", meta=(DisplayName="骨骼物理预设"))
    TObjectPtr<class UUCSBonePhysicsPreset> PhysicsPreset;
    virtual void PostLoad() override;
    virtual void GetRequiredExtensions(TArray<TSubclassOf<UAnimBlueprintExtension>>& OutExtensions) const override;
    virtual void OnCopyTermDefaultsToDefaultObject(IAnimBlueprintCopyTermDefaultsContext& Context,
        IAnimBlueprintNodeCopyTermDefaultsContext& NodeContext,IAnimBlueprintGeneratedClassCompiledData& Data) override;
    virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
    virtual void Draw(FPrimitiveDrawInterface* PDI, USkeletalMeshComponent* Mesh) const override;
    virtual void GetOnScreenDebugInfo(TArray<FText>& Info, FAnimNode_Base* Runtime, USkeletalMeshComponent* Mesh) const override;
    virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override
    {
        return Node.Mode == EUCSBoneMode::BoneSpring
            ? NSLOCTEXT("UCS", "BoneSpringTitle", "UCS 骨骼弹簧")
            : NSLOCTEXT("UCS", "BoneClothTitle", "UCS 骨骼布料");
    }
    virtual FText GetTooltipText() const override { return NSLOCTEXT("UCS", "NodeTip", "从选定的根骨骼开始模拟骨链。在详情面板中通过“布料类型”选择骨骼布料或骨骼弹簧。"); }
protected:
    virtual FText GetControllerDescription() const override { return NSLOCTEXT("UCS", "Node", "UCS 骨骼动力学"); }
    virtual const FAnimNode_SkeletalControlBase* GetNode() const override { return &Node; }
private:
    mutable TWeakObjectPtr<USkeletalMesh> CachedMesh;
    mutable uint16 CachedBones = 0;
    mutable EUCSChainConnection CachedConnection = EUCSChainConnection::Line;
    mutable EUCSBoneMode CachedMode = EUCSBoneMode::BoneCloth;
    mutable TArray<FBoneReference> CachedRoots, CachedPins, CachedExclusions;
    mutable FUCSPreviewTopology Topology;
    bool UpdatePreviewTopology(USkeletalMeshComponent* Mesh) const;
};

// Source compatibility for callers compiled against the 0.3 headers.
