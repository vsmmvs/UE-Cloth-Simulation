// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "Curves/CurveFloat.h"
#include "BoneControllers/AnimNode_SkeletalControlBase.h"
#include "Templates/Atomic.h"
#include "AnimNode_UCSBones.generated.h"

UENUM(BlueprintType, meta=(ScriptName="UCSBoneMode", DisplayName="UCS 骨骼布料类型"))
enum class EUCSBoneMode : uint8
{
    BoneCloth UMETA(DisplayName="骨骼布料 (BoneCloth)"),
    BoneSpring UMETA(DisplayName="骨骼弹簧 (BoneSpring)")
};
UENUM(BlueprintType, meta=(ScriptName="UCSBonePlane", DisplayName="UCS 骨骼运动平面"))
enum class EUCSBonePlane : uint8 { Off, XY, XZ, YZ };

UENUM(BlueprintType, meta=(ScriptName="UCSColliderType", DisplayName="UCS 碰撞体类型"))
enum class EUCSColliderType : uint8
{
    Sphere UMETA(DisplayName="球体"),
    Capsule UMETA(DisplayName="胶囊体"),
    Plane UMETA(DisplayName="平面")
};

UENUM(BlueprintType, meta=(ScriptName="UCSChainConnection", DisplayName="UCS 骨链连接模式"))
enum class EUCSChainConnection : uint8
{
    Line UMETA(DisplayName="线"),
    SequentialOpen UMETA(DisplayName="顺序非循环网格"),
    SequentialLoop UMETA(DisplayName="顺序循环网格"),
    AutomaticProximity UMETA(DisplayName="自动网格")
};

USTRUCT(BlueprintType, meta=(ScriptName="UCSBoneCollider", DisplayName="UCS 骨骼碰撞体"))
struct UCSBONES_API FUCSBoneCollider
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="绑定骨骼", ToolTip="碰撞体跟随的骨骼。偏移和轴向均以该骨骼的局部空间为准。"))
    FBoneReference Bone;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="自动添加对称碰撞体", ToolTip="在对侧骨骼上生成随源参数更新的镜像碰撞体，两侧分别跟随各自的动画。"))
    bool bMirror = false;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="对侧骨骼", EditCondition="bMirror", EditConditionHides, ToolTip="留空时按左右骨名自动匹配；非标准骨名可手选。"))
    FBoneReference MirrorBone;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="碰撞体形状", ToolTip="选择球体、胶囊体或平面。"))
    EUCSColliderType Shape = EUCSColliderType::Sphere;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="中心偏移", ToolTip="球心、胶囊起点或平面原点相对绑定骨骼的偏移，单位为厘米。"))
    FVector Offset = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="参考轴向／平面法线", AdvancedDisplay, ToolTip="胶囊使用从起点到终点的局部位移（厘米），平面使用局部法线方向。"))
    FVector Axis = FVector(0,0,5);
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="骨局部旋转", EditCondition="Shape == EUCSColliderType::Capsule", EditConditionHides, ToolTip="绕绑定骨骼的局部轴旋转；零旋转沿原始轴向。"))
    FRotator LocalRotation = FRotator::ZeroRotator;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="胶囊长度", Units="cm", ClampMin="-1", EditCondition="Shape == EUCSColliderType::Capsule", EditConditionHides, ToolTip="两端球心距离（厘米）。-1 沿用原始轴向的长度。"))
    float CapsuleLength = -1.f;
    FVector LocalAxis() const
    {
        if (Shape != EUCSColliderType::Capsule) return Axis;
        const FVector Base = CapsuleLength < 0 ? Axis : Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector) * CapsuleLength;
        return LocalRotation.RotateVector(Base);
    }
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="起点半径", ToolTip="球体半径或胶囊起点半径，单位为厘米。", ClampMin="0"))
    float Radius = 3;
    UPROPERTY(EditAnywhere, Category="碰撞体", meta=(DisplayName="终点半径", ToolTip="胶囊终点半径，单位为厘米。", ClampMin="0"))
    float EndRadius = 3;
    bool MakeMirror(const FReferenceSkeleton& Skeleton, FUCSBoneCollider& Out) const;
};

struct UCSBONES_API FUCSContactShape
{
    EUCSColliderType Type;
    FVector A, B, Normal;
    FQuat Rotation;
    double Radius, EndRadius;
    FUCSContactShape(const FUCSBoneCollider& Collider, const FTransform& BoneWorld);
};

#if WITH_EDITOR
struct FUCSPreviewTopology
{
    TArray<int32> MeshBones;
    TArray<bool> Fixed;
    TArray<float> Depths;
    TArray<FIntPoint> Chains, CrossLinks, Diagonals;
};
#endif

USTRUCT()
struct UCSBONES_API FUCSBoneMutualTarget
{
    GENERATED_BODY()
    UPROPERTY()
    FGuid NodeId;
};

USTRUCT()
struct UCSBONES_API FUCSBoneMutualSettings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="其他骨骼布料节点", ToolTip="选择骨骼布料或骨骼弹簧节点；名单仅显示节点自身注释。"))
    TArray<FUCSBoneMutualTarget> ClothNodes;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="表面厚度", Units="cm", ClampMin="0.001"))
    float SurfaceThickness=.5f;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="厚度深度倍率"))
    FRuntimeFloatCurve ThicknessByDepth;
    UPROPERTY(EditAnywhere, Category="互碰撞", meta=(DisplayName="布料质量", ClampMin="0", ClampMax="1"))
    float ClothMass=0.f;
};

USTRUCT(BlueprintInternalUseOnly, meta=(ScriptName="AnimNode_UCSBones", DisplayName="UCS 骨骼动力学"))
struct UCSBONES_API FAnimNode_UCSBones : public FAnimNode_SkeletalControlBase
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="布料类型", ToolTip="选择骨骼布料或骨骼弹簧。"))
    EUCSBoneMode Mode = EUCSBoneMode::BoneCloth;
    /** Component-space plane of secondary displacement, through each animated bone. */
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="二维运动平面"))
    EUCSBonePlane MotionPlane = EUCSBonePlane::Off;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="根骨骼", ToolTip="从列表中的骨骼开始，沿子骨骼建立模拟链。"))
    TArray<FBoneReference> Roots;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="连接模式", ToolTip="指定不同骨链之间的连接方式。"))
    EUCSChainConnection Connection = EUCSChainConnection::Line;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="跨链连接刚度", ToolTip="相邻骨链维持横向距离的强度。", ClampMin="0",ClampMax="1"))
    float CrossChainStiffness = 0.8f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="跨链最大距离", Units="cm", ClampMin="0", ToolTip="横向连接两端的最大间距（厘米）。零关闭；固定点保持动画位置。"))
    float MaxCrossChainDistance = 0.f;
    UPROPERTY(EditAnywhere, Category="调试", meta=(DisplayName="绘制模拟骨骼", ToolTip="在动画调试视图中绘制模拟点及骨链。"))
    bool bDrawBones = false;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="固定骨骼", ToolTip="将链内指定骨骼设为固定点，其子骨骼从此处开始新的模拟链。"))
    TArray<FBoneReference> FixedBones;
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="排除的骨骼分支", ToolTip="跳过指定骨骼及其全部子骨骼。"))
    TArray<FBoneReference> ExcludedBranches;
    UPROPERTY(EditAnywhere, Category="外力", meta=(DisplayName="重力", ToolTip="骨骼布料在世界空间受到的重力加速度，单位为厘米/秒²。"))
    FVector Gravity = FVector(0,0,-981);
    UPROPERTY(EditAnywhere, Category="外力", meta=(DisplayName="重力衰减", ToolTip="按根骨骼相对重置时初始朝向的倾斜衰减重力。0 保留全量；1 在初始朝向为零重力，倾斜90度时施加一半，翻转180度时施加全量。", ClampMin="0", ClampMax="1", EditCondition="Mode == EUCSBoneMode::BoneCloth"))
    float GravityFalloff = 0.f;
    UPROPERTY(EditAnywhere, Category="外力", meta=(DisplayName="风力加速度", ToolTip="施加在粒子上的恒定世界空间加速度，单位为厘米/秒²。"))
    FVector WindAcceleration = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="阻尼", ToolTip="衰减粒子运动速度。", ClampMin="0",ClampMax="1"))
    float Damping = 0.08f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayAfter="Damping",DisplayName="阻尼深度曲线", ToolTip="按归一化骨链深度乘以阻尼。横轴0为链根，1为组内最长链末端；空曲线倍率为1，最终阻尼限制在0到1。"))
    FRuntimeFloatCurve DampingByDepth;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="角度恢复刚度", ToolTip="骨链朝动画姿态恢复的强度。", ClampMin="0",ClampMax="1"))
    float AngleRestoration = 0.08f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayAfter="AngleRestoration",DisplayName="角度恢复深度曲线", ToolTip="按归一化骨链深度调整角度恢复刚度，空曲线的倍率为 1。"))
    FRuntimeFloatCurve RestorationByDepth;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="速度衰减", ToolTip="控制角度恢复对粒子速度的衰减。", ClampMin="0",ClampMax="1"))
    float AngleVelocityAttenuation = 0.8f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="角度限制刚度", ToolTip="骨链超过限制角度时的校正强度。", ClampMin="0",ClampMax="1"))
    float AngleLimitStiffness = 0.5f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="拉伸压缩", ToolTip="根骨骼至粒子的距离可压缩的比例。", ClampMin="0",ClampMax="1"))
    float TetherCompression = 0.1f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="距离刚度", ToolTip="维持相邻粒子间距离的强度。", ClampMin="0",ClampMax="1"))
    float DistanceStiffness = 1.f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="限制角度", ToolTip="骨链允许偏离目标方向的角度，单位为度。", ClampMin="0",ClampMax="180"))
    float AngleLimit = 75;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayAfter="AngleLimit",DisplayName="限制角度深度曲线", ToolTip="按归一化骨链深度调整限制角度，空曲线的倍率为 1。"))
    FRuntimeFloatCurve LimitByDepth;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="根旋转", ToolTip="控制根骨骼朝向子骨骼模拟位置的旋转混合。", ClampMin="0",ClampMax="1"))
    float RootRotation = 0.5f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="旋转插值", ToolTip="混合子骨骼的入向与出向旋转。", ClampMin="0",ClampMax="1"))
    float RotationInterpolation = 0.5f;
    UPROPERTY(EditAnywhere, Category="弹簧", meta=(DisplayName="弹簧强度", ToolTip="骨骼弹簧朝动画位置恢复的强度。", ClampMin="0.001",ClampMax="0.2"))
    float SpringPower = 0.04f;
    UPROPERTY(EditAnywhere, Category="弹簧", meta=(DisplayName="限制距离", ToolTip="骨骼弹簧相对动画位置的最大偏移，单位为厘米。", ClampMin="0"))
    float SpringLimit = 10;
    UPROPERTY(EditAnywhere, Category="弹簧", meta=(DisplayName="法线限制比例", ToolTip="沿法线轴缩放弹簧可移动的距离。", ClampMin="0",ClampMax="1"))
    float NormalLimitRatio = 1;
    UPROPERTY(EditAnywhere, Category="弹簧", meta=(DisplayName="法线轴", ToolTip="用于限制弹簧位移的骨骼局部方向。"))
    FVector SpringNormalAxis = FVector::UpVector;
    UPROPERTY(EditAnywhere, Category="弹簧", meta=(DisplayName="弹簧噪波", ToolTip="随时间调制弹簧强度的幅度。", ClampMin="0",ClampMax="1"))
    float SpringNoise = 0;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="边碰撞", ToolTip="沿整段骨链检测接触，覆盖相邻关节之间的区域。"))
    bool bEdgeContacts = false;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="启用互碰撞", ToolTip="选择其他 UCS 骨骼布料或骨骼弹簧节点参与双向互碰撞，沿用各节点现有物理参数。只需在一侧添加关系。"))
    bool bEnableMutualCollision=false;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="互碰撞设置", EditCondition="bEnableMutualCollision", EditConditionHides))
    FUCSBoneMutualSettings MutualCollision;
    UPROPERTY()
    FGuid CompiledNodeGuid;
    UPROPERTY()
    TObjectPtr<class UUCSBoneMutualSetup> CompiledMutual;
    UPROPERTY()
    int32 CompiledMutualGroupIndex=INDEX_NONE;
    // Serialized fallback for animation blueprints authored before physics-asset colliders.
    UPROPERTY()
    TArray<FUCSBoneCollider> Colliders;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="静态碰撞体", ToolTip="添加多份物理资产，同时使用各自绑定骨骼上的球、胶囊和变半径胶囊。空项会跳过，重复资产仅使用一次。", PinHiddenByDefault))
    TArray<TObjectPtr<class UPhysicsAsset>> StaticColliderAssets;
    // Keep the original property name and type for serialized assets and existing graph connections.
    UPROPERTY(BlueprintReadOnly, Category="碰撞", meta=(DisplayName="静态碰撞体（旧引脚）", PinHiddenByDefault))
    TObjectPtr<UPhysicsAsset> SharedColliders;

    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="粒子速度限制", ToolTip="限制粒子的移动速度，单位为厘米/秒。设为 0 可关闭限制。", ClampMin="0"))
    float ParticleSpeedLimit = 0.f;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="动骨球体半径倍率（链根到链尾）", ToolTip="按归一化骨链深度调整碰撞半径，空曲线的倍率为 1。"))
    FRuntimeFloatCurve RadiusByDepth;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="弹簧参与碰撞的骨骼", EditCondition="Mode == EUCSBoneMode::BoneSpring", EditConditionHides, ToolTip="为列表中的骨骼弹簧粒子启用点碰撞。"))
    TArray<FBoneReference> SpringCollisionBones;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="动骨球体半径（厘米）", ToolTip="粒子用于碰撞检测的基础半径，单位为厘米。", ClampMin="0"))
    float ParticleRadius = 0.5f;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="摩擦力", ToolTip="控制粒子接触碰撞体时的摩擦。", ClampMin="0",ClampMax="1"))
    float Friction = 0.1f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="世界惯性平滑", ClampMin="0", ClampMax="1"))
    float MovementSmoothing=.4f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="世界移动速度限制", ToolTip="厘米/秒。负值关闭限制。"))
    float MovementSpeedLimit=500.f;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="模拟频率", ToolTip="每秒执行的固定模拟步数，单位为赫兹。", ClampMin="30",ClampMax="150"))
    int32 Frequency = 90;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="单帧最大模拟次数", ToolTip="每个动画帧允许执行的固定模拟步数上限。", ClampMin="1",ClampMax="5"))
    int32 MaxSteps = 3;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="瞬移距离", ToolTip="组件单次平移超过该距离时重置模拟，单位为厘米。设为 0 可关闭距离检测。", ClampMin="0"))
    float TeleportDistance = 100;
    UPROPERTY(EditAnywhere, Category="时间", meta=(DisplayName="稳定化时间", ToolTip="重置后逐渐恢复模拟影响的时长，单位为秒。", ClampMin="0"))
    float StabilizationSeconds = 0.1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出", meta=(DisplayName="混合权重", ToolTip="动画姿态与模拟姿态的混合比例。默认权重为 0 时继续计算模拟；若需彻底跳过计算请勾选下方“零权重时暂停解算”。", ClampMin="0",ClampMax="1"))
    float BlendWeight = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出", meta=(DisplayName="零权重时暂停解算", ToolTip="开启后，当混合权重为 0 时彻底跳过物理求解与碰撞计算（适合切换至烘焙动画时实现零开销）；权重恢复大于 0 时自动复位并按稳定化时间平滑过渡。"))
    bool bPauseWhenZeroWeight = false;
    virtual bool NeedsDynamicReset() const override { return true; }
    virtual void ResetDynamics(ETeleportType InTeleportType) override;
    virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
#if WITH_EDITOR
    virtual bool NeedsOnInitializeAnimInstance() const override { return true; }
    virtual void OnInitializeAnimInstance(const FAnimInstanceProxy* Proxy, const UAnimInstance* Instance) override;
    void RebuildParameterFixture(const FBoneContainer& Bones) { InitializeBoneReferences(Bones); ResetDynamics(ETeleportType::ResetPhysics); }
    void BuildPreviewTopology(const FBoneContainer& Bones, FUCSPreviewTopology& Out) const;
    void CollectSimulatedBoneNames(const FBoneContainer& Bones, TSet<FName>& OutBoneNames) const;
#endif
protected:
    virtual void InitializeBoneReferences(const FBoneContainer& Bones) override;
    virtual bool IsValidToEvaluate(const USkeleton*, const FBoneContainer&) override { return !Particles.IsEmpty(); }
    virtual void UpdateInternal(const FAnimationUpdateContext& Context) override;
    virtual void UpdateComponentPose_AnyThread(const FAnimationUpdateContext& Context) override;
    virtual void EvaluateComponentPose_AnyThread(FComponentSpacePoseContext& Output) override;
    virtual void EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output, TArray<FBoneTransform>& Out) override;
private:
    FVector PreviousPlanarOrigin = FVector::ZeroVector;
    FVector PreviousPlanarSigns = FVector::OneVector;
    EUCSBonePlane PreviousPlane = EUCSBonePlane::Off;
    bool bPausedByZeroWeight = false;
    // Display history only. Never used to integrate a particle or project a contact.
    struct FSurfaceHistory
    {
        FQuat4f Raw = FQuat4f(0,0,0,0);
        FVector3f Direction = FVector3f::ZeroVector;
        float Twist = 0.f, Remaining = 0.f;
        bool bThin = false;
    };
    struct FParticle
    {
        FCompactPoseBoneIndex Bone{INDEX_NONE};
        int32 Parent = INDEX_NONE;
        int32 Root = INDEX_NONE;
        int32 HierarchyParent = INDEX_NONE;
        FVector SimTarget = FVector::ZeroVector, StepStart = FVector::ZeroVector, LastDisplay = FVector::ZeroVector;
        TArray<int32,TInlineAllocator<4>> Neighbors;
        float Depth = 0;
        double ContactWeight = 0, StaticFriction = 0;
        FVector ContactNormal = FVector::ZeroVector;
        bool bSpringCollision = false;
        FVector Position = FVector::ZeroVector, Previous = FVector::ZeroVector, LastTarget = FVector::ZeroVector;
        FQuat InitialRotation = FQuat::Identity, LastTargetRotation = FQuat::Identity;
        FSurfaceHistory Surface;
    };
    struct FCrossLink { int32 A, B; float RestLength; };
    friend struct FAnimNode_UCSJointBones;
    friend class UUCSMutualCollisionSubsystem;

    struct FHybridCapturedFrame
    {
        FTransform ComponentTransform = FTransform::Identity;
        float DeltaTime = 0.f;
        float Alpha = 1.f;
        TArray<FTransform> BaseComponentSpacePoses;
        TArray<int32> MeshBoneIndices;
        TArray<FUCSContactShape> AnimatedShapes;
        bool bValid = false;
    };
    // Anim node structs are copied by the Blueprint compiler. A copy has no
    // runtime bridge or frame belonging to its source AnimInstance.
    struct FHybridBridgeState
    {
        FHybridBridgeState() = default;
        FHybridBridgeState(const FHybridBridgeState&) {}
        FHybridBridgeState& operator=(const FHybridBridgeState&)
        {
            HybridCaptured.bValid = false;
            return *this;
        }

        TAtomic<uint32> HybridBridgeActive{0};
        TAtomic<uint64> HybridCaptureSerial{0};
        FHybridCapturedFrame HybridCaptured;
    } HybridBridge;

    void SetHybridBridgeActive(bool bActive);
    bool IsHybridBridgeActive() const;
    uint64 GetHybridCaptureSerial() const;
    void CaptureHybridFrame(FComponentSpacePoseContext& Output, float CapturedDelta);
    void ResolveAnimatedShapes(FComponentSpacePoseContext& Output, const FTransform& World,
        TArray<FUCSContactShape>& Shapes);
    TSharedPtr<struct FAnimNode_UCSJointBones> MutualRuntime;
    bool IsMutualOwner() const;
    void ResetStandaloneDynamics();
    struct FProjectionRegion
    {
        FBox Bounds{ForceInit};
        uint64 Mask=0;
    };
    struct FSimulationFrame
    {
        FTransform World;
        bool bPlanar=false, bSpring=false;
        FVector PlaneNormal, ContactPlaneNormal, Signs;
        double Scale=1., DisplayWeight=1.;
        float Step=0, DisplayDt=0;
        double PrevFrame=0, PreviousUpdate=0;
        int32 Count=0;
        TArray<FTransform,TInlineAllocator<64>> Poses;
        TArray<FUCSContactShape> Shapes, FrameShapes, StartShapes;
        // Invalidated at the start of each mutual solve, including display.
        TArray<FProjectionRegion> ProjectionRegions;
        TArray<FVector,TInlineAllocator<64>> Targets, RootAccelerations, Display;
    };
    bool PrepareSimulationFrame(FComponentSpacePoseContext& Output, FSimulationFrame& Frame);
    bool PrepareHybridSimulationFrame(const FHybridCapturedFrame& Captured, int32 FixedSteps, float FixedStep,
        float Remainder, float Dt, FSimulationFrame& Frame);
    bool PrepareSimulationSpace(FTransform World, FSimulationFrame& Frame, FVector& Motion, bool& bRestart);
    void PrepareSimulationParticles(FSimulationFrame& Frame, const FVector& Motion, bool bRestart, float Dt);
    void WrapSimulationClock();
    void ComputeSimulationBoneTransforms(const FSimulationFrame& Frame, TArray<FTransform>& OutComponentSpaceTransforms);
    void BuildMutualContactTopology(TArray<FIntPoint>& OutEdges, TArray<uint8>& OutFixed,
        TArray<uint8>& OutPaint, TArray<float>& OutDepth) const;
    void AdvanceSimulationStep(FSimulationFrame& Frame);
    void FinishSimulationStep(const FSimulationFrame& Frame);
    void BuildSimulationDisplay(FSimulationFrame& Frame);
    void WriteSimulationPose(FComponentSpacePoseContext& Output, const FSimulationFrame& Frame, TArray<FBoneTransform>& Out);

    double DampingVelocityScale(float Depth, double Step) const;
    FVector GravityAcceleration(const FQuat& RelativeRotation) const;
    void LimitCrossChainDistance(double Scale, TFunctionRef<FVector&(int32)> Position) const;
    bool IsMutualParticleFixed(int32 Index) const;
    void ReconcileMutualSpring(FSimulationFrame& Frame, bool bDisplay);
    void ProjectRemainingContacts(TArrayView<const FUCSContactShape> Shapes, double Scale, const FVector& PlaneNormal,
        TFunctionRef<const FVector&(int32)> Position, TFunctionRef<void(int32, const FVector&)> ApplyCorrection,
        TArray<FProjectionRegion>* Regions = nullptr) const;
    void SolveClothLinks(TArrayView<const FVector> Targets, double Step, TFunctionRef<void()> ApplyEdgeContacts);
    TArray<FCrossLink> Links;
    TArray<FIntVector> Faces;
    struct FBend {int32 A,B,C,D; double Rest; bool bVolume;};
    TArray<FBend> Bends;
    TArray<int32> SolveOrder;
    TArray<FVector2D> SurfaceUV;
    void BuildSurface(TArrayView<const FTransform> RestPose,TArrayView<const int32> RootOrder);
    void SolveBending(double Step);
    TArray<FUCSBoneCollider> SharedShapes;
    TWeakObjectPtr<UPhysicsAsset> CachedSharedAsset;
    TArray<TWeakObjectPtr<UPhysicsAsset>> CachedStaticAssets;
    bool bHasStaticAssets = false;
    bool ColliderAssetsChanged() const;
    void CacheSharedShapes(const FBoneContainer& Bones);
    TArray<FUCSBoneCollider> MirroredColliders;
    TArray<FParticle> Particles;
    TArray<FUCSContactShape> PreviousShapes;
    double Pending = 0, SimTime = 0;
    double FrameTime=0, StepTime=0, LastUpdateTime=0;
    FVector SmoothedVelocity=FVector::ZeroVector;
    bool bReset = true;
    FVector LastOrigin = FVector::ZeroVector;
};

// Source compatibility for callers compiled against the 0.3 headers.
