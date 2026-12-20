// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "AnimGraphNode_SkeletalControlBase.h"
#include "AnimNode_UCSJointBones.h"
#include "AnimGraphNode_UCSJointBones.generated.h"

UCLASS(meta=(DisplayName="UCS 联合骨骼布料", Keywords="UCS Joint Bone Cloth Mutual 骨骼布料互碰撞"))
class UCSBONESEDITOR_API UAnimGraphNode_UCSJointBones : public UAnimGraphNode_SkeletalControlBase
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="动力学")
    FAnimNode_UCSJointBones Node;
    virtual FText GetNodeTitle(ENodeTitleType::Type) const override { return NSLOCTEXT("UCS","JointTitle","UCS 联合骨骼布料"); }
    virtual FText GetTooltipText() const override { return NSLOCTEXT("UCS","JointTip","按共同模拟时钟求解多个骨骼布料组及组间点–面、边–边接触。"); }
    virtual void ValidateAnimNodeDuringCompilation(USkeleton* Skeleton,FCompilerResultsLog& Log) override;
protected:
    virtual FText GetControllerDescription() const override { return GetNodeTitle(ENodeTitleType::FullTitle); }
    virtual const FAnimNode_SkeletalControlBase* GetNode() const override { return &Node; }
};
