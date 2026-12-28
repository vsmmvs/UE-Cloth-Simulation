// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "AnimNode_UCSBones.h"
#include "UCSMultiTeamContacts.h"
#include "AnimNode_UCSJointBones.generated.h"

USTRUCT(BlueprintType)
struct UCSBONES_API FUCSJointBoneGroup
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="组名"))
    FName Name;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="根骨骼"))
    TArray<FBoneReference> Roots;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="固定骨骼"))
    TArray<FBoneReference> FixedBones;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="排除的骨骼分支"))
    TArray<FBoneReference> ExcludedBranches;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="连接模式"))
    EUCSChainConnection Connection = EUCSChainConnection::Line;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="物理预设", ToolTip="每组独立的重力、阻尼、恢复、限角、半径和身体碰撞响应参数。模拟频率及步数由联合节点统一指定。"))
    TObjectPtr<class UUCSBonePhysicsPreset> PhysicsPreset;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="静态碰撞体"))
    TArray<TObjectPtr<class UPhysicsAsset>> StaticColliderAssets;
    UPROPERTY()
    TArray<FUCSBoneCollider> LegacyColliders;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="表面厚度", Units="cm", ClampMin="0.001"))
    float SurfaceThickness = .5f;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="厚度深度倍率"))
    FRuntimeFloatCurve ThicknessByDepth;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="布料质量", ClampMin="0", ClampMax="1"))
    float ClothMass = 0.f;
};

USTRUCT(BlueprintType)
struct UCSBONES_API FUCSJointBonePair
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="组 A"))
    FName GroupA;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="组 B"))
    FName GroupB;
};

USTRUCT(BlueprintInternalUseOnly)
struct UCSBONES_API FAnimNode_UCSJointBones : public FAnimNode_SkeletalControlBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="骨骼布料组", TitleProperty="Name"))
    TArray<FUCSJointBoneGroup> Groups;
    // Ordinary nodes remain the authoritative parameters and simulation state.
    TArray<FAnimNode_UCSBones*> ExternalNodes;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="启用互碰撞"))
    bool bEnableMutualCollision = true;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="互碰撞组对"))
    TArray<FUCSJointBonePair> CollisionPairs;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="共同模拟频率", ClampMin="30", ClampMax="150"))
    int32 Frequency = 90;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="单帧最大模拟次数", ClampMin="1", ClampMax="5"))
    int32 MaxSteps = 3;
    UPROPERTY(EditAnywhere, Category="调试", meta=(DisplayName="绘制模拟骨骼"))
    bool bDrawBones = false;
    virtual bool NeedsDynamicReset() const override { return true; }
    virtual void ResetDynamics(ETeleportType Type) override;
    FString ValidateConfiguration() const;
#if WITH_EDITOR
    void CollectSimulatedBoneNames(const FBoneContainer& Bones, TSet<FName>& OutBoneNames) const;
#endif
    FString LastError;
    FIntVector ContactCounts = FIntVector::ZeroValue;
    int64 CompletedSteps = 0;
protected:
    virtual void InitializeBoneReferences(const FBoneContainer& Bones) override;
    virtual bool IsValidToEvaluate(const USkeleton*, const FBoneContainer&) override { return LastError.IsEmpty() && !Runtime.IsEmpty(); }
    virtual void UpdateInternal(const FAnimationUpdateContext& Context) override;
    virtual void EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output, TArray<FBoneTransform>& Out) override;
private:
    friend struct FAnimNode_UCSBones;
    friend class UUCSMutualCollisionSubsystem;
    struct FGroupRuntime
    {
        FAnimNode_UCSBones Node;
        FAnimNode_UCSBones* ExternalNode=nullptr;
        FAnimNode_UCSBones& GetNode() { return ExternalNode?*ExternalNode:Node; }
        const FAnimNode_UCSBones& GetNode() const { return ExternalNode?*ExternalNode:Node; }
        TArray<FVector> OldPositions, LastRender, ContactWorldPredicted;
        TArray<FVector3f> ContactPositions, ContactOld, ContactPredicted;
        TArray<FIntPoint> ContactEdges;
        TArray<uint8> ContactFixed, ContactPaint;
        TArray<float> ContactDepth, ContactFriction;
        // Per primitive reference clearance in cm. Only used by paired cloth surfaces.
        TArray<TArray<float>> BindClearance;
        // Line team only. Each partner table is indexed by line vertex, then face.
        TArray<TArray<int8>> LineSides;
#if WITH_EDITOR
        TArray<FVector> AnimatedTargets;
        TArray<FUCSContactShape> RenderShapes;
#endif
    };
    TArray<FGroupRuntime> Runtime;
    TArray<FIntPoint> Pairs;
    TArray<UCSMesh::FContactTeamInput> ContactInputs;
    UCSMesh::FMultiTeamContactSolver SimulationContacts, DisplayContacts;
    TSet<int32> SharedAnchors;
    float Pending=0.f;
    void InitializeContactGeometry(FGroupRuntime& Group);
    void PublishIntersections(const TArray<FAnimNode_UCSBones::FSimulationFrame>& Frames, FVector Origin, bool bDisplay);
    void SolveMutualContacts(TArray<FAnimNode_UCSBones::FSimulationFrame>& Frames, FVector Origin, bool bDisplay);
};
