// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSBonePhysicsPreset.h"

#if WITH_EDITOR
void UUCSBonePhysicsPreset::Capture(const FAnimNode_UCSBones& Node)
{
    MotionPlane = Node.MotionPlane;
    CrossChainStiffness = Node.CrossChainStiffness;
    MaxCrossChainDistance = Node.MaxCrossChainDistance;
    RestorationByDepth = Node.RestorationByDepth;
    LimitByDepth = Node.LimitByDepth;
    Gravity = Node.Gravity;
    GravityFalloff = Node.GravityFalloff;
    WindAcceleration = Node.WindAcceleration;
    Damping = Node.Damping;
    DampingByDepth = Node.DampingByDepth;
    AngleRestoration = Node.AngleRestoration;
    AngleVelocityAttenuation = Node.AngleVelocityAttenuation;
    AngleLimitStiffness = Node.AngleLimitStiffness;
    TetherCompression = Node.TetherCompression;
    DistanceStiffness = Node.DistanceStiffness;
    AngleLimit = Node.AngleLimit;
    RootRotation = Node.RootRotation;
    RotationInterpolation = Node.RotationInterpolation;
    SpringPower = Node.SpringPower;
    SpringLimit = Node.SpringLimit;
    NormalLimitRatio = Node.NormalLimitRatio;
    SpringNormalAxis = Node.SpringNormalAxis;
    SpringNoise = Node.SpringNoise;
    bEdgeContacts = Node.bEdgeContacts;
    ParticleSpeedLimit = Node.ParticleSpeedLimit;
    RadiusByDepth = Node.RadiusByDepth;
    ParticleRadius = Node.ParticleRadius;
    Friction = Node.Friction;
    MovementSmoothing = Node.MovementSmoothing;
    MovementSpeedLimit = Node.MovementSpeedLimit;
    Frequency = Node.Frequency;
    MaxSteps = Node.MaxSteps;
    TeleportDistance = Node.TeleportDistance;
    StabilizationSeconds = Node.StabilizationSeconds;
    BlendWeight = Node.BlendWeight;
}

#endif

void UUCSBonePhysicsPreset::Apply(FAnimNode_UCSBones& Node) const
{
    Node.MotionPlane = MotionPlane;
    Node.CrossChainStiffness = CrossChainStiffness;
    Node.MaxCrossChainDistance = MaxCrossChainDistance;
    Node.RestorationByDepth = RestorationByDepth;
    Node.LimitByDepth = LimitByDepth;
    Node.Gravity = Gravity;
    Node.GravityFalloff = GravityFalloff;
    Node.WindAcceleration = WindAcceleration;
    Node.Damping = Damping;
    Node.DampingByDepth = DampingByDepth;
    Node.AngleRestoration = AngleRestoration;
    Node.AngleVelocityAttenuation = AngleVelocityAttenuation;
    Node.AngleLimitStiffness = AngleLimitStiffness;
    Node.TetherCompression = TetherCompression;
    Node.DistanceStiffness = DistanceStiffness;
    Node.AngleLimit = AngleLimit;
    Node.RootRotation = RootRotation;
    Node.RotationInterpolation = RotationInterpolation;
    Node.SpringPower = SpringPower;
    Node.SpringLimit = SpringLimit;
    Node.NormalLimitRatio = NormalLimitRatio;
    Node.SpringNormalAxis = SpringNormalAxis;
    Node.SpringNoise = SpringNoise;
    Node.bEdgeContacts = bEdgeContacts;
    Node.ParticleSpeedLimit = ParticleSpeedLimit;
    Node.RadiusByDepth = RadiusByDepth;
    Node.ParticleRadius = ParticleRadius;
    Node.Friction = Friction;
    Node.MovementSmoothing = MovementSmoothing;
    Node.MovementSpeedLimit = MovementSpeedLimit;
    Node.Frequency = Frequency;
    Node.MaxSteps = MaxSteps;
    Node.TeleportDistance = TeleportDistance;
    Node.StabilizationSeconds = StabilizationSeconds;
    Node.BlendWeight = BlendWeight;
}
