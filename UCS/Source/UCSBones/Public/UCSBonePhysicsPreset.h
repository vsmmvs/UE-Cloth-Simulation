// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "Engine/DataAsset.h"
#include "AnimNode_UCSBones.h"
#include "UCSBonePhysicsPreset.generated.h"

UCLASS(BlueprintType, meta=(DisplayName="UCS 骨骼布料物理预设"))
class UCSBONES_API UUCSBonePhysicsPreset : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="骨骼设置", meta=(DisplayName="二维运动平面"))
    EUCSBonePlane MotionPlane = EUCSBonePlane::Off;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="跨链连接刚度", ToolTip="相邻骨链维持横向距离的强度。", ClampMin="0",ClampMax="1"))
    float CrossChainStiffness = 0.8f;
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="跨链最大距离", Units="cm", ClampMin="0", ToolTip="横向连接两端的最大间距（厘米）。零关闭；固定点保持动画位置。"))
    float MaxCrossChainDistance = 0.f;
    UPROPERTY(EditAnywhere, Category="外力", meta=(DisplayName="重力", ToolTip="骨骼布料在世界空间受到的重力加速度，单位为厘米/秒²。"))
    FVector Gravity = FVector(0,0,-981);
    UPROPERTY(EditAnywhere, Category="外力", meta=(DisplayName="重力衰减", ToolTip="按根骨骼相对重置时初始朝向的倾斜衰减重力。0 保留全量；1 在初始朝向为零重力，倾斜90度时施加一半，翻转180度时施加全量。", ClampMin="0", ClampMax="1"))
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
    UPROPERTY(EditAnywhere, Category="动力学", meta=(DisplayName="粒子速度限制", ToolTip="限制粒子的移动速度，单位为厘米/秒。设为 0 可关闭限制。", ClampMin="0"))
    float ParticleSpeedLimit = 0.f;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="动骨球体半径倍率（链根到链尾）", ToolTip="按归一化骨链深度调整碰撞半径，空曲线的倍率为 1。"))
    FRuntimeFloatCurve RadiusByDepth;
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
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出", meta=(DisplayName="混合权重", ToolTip="动画姿态与模拟姿态的混合比例。权重为 0 时继续计算模拟。", ClampMin="0",ClampMax="1"))
    float BlendWeight = 1;
#if WITH_EDITOR
    void Capture(const FAnimNode_UCSBones& Node);
#endif
    void Apply(FAnimNode_UCSBones& Node) const;
};
