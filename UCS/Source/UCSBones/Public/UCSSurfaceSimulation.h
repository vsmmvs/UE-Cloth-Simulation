// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "UCSMeshMapping.h"
#include "UCSMultiTeamContacts.h"

struct FAnimNode_UCSJointBones;

namespace UCSMesh
{
struct FSkirtCollider
{
    FVector3f A, B;
    float R0, R1;
};
struct FSkirtPaint
{
    FVector3f Point;
    uint8 Attribute;
};
struct FSkirtBoneWeights
{
    int32 Id[4]{};
    float Weight[4]{};
    void Merge(const FSkirtBoneWeights& Other);
    void Normalize();
    float DrivenWeight() const;
};
struct FSkirtSettings
{
    float Reduction, Gravity, Damping, Radius, WorldInertia, DepthInertia, SpeedLimit, Compression;
    float ShapeDistance = 0;
    bool UseSourceSurface = false;
    bool OrientToRenderNormals = false;
    int32 MeshWriteMode = -1;
    float Bending, LimitStrength, RestoreAttenuation, BackstopStrength, Friction, BackstopRadius, Centrifugal = 0;
    float Curves[4][16];
    FVector3f GravityDirection = FVector3f(0, 0, -1);
    float GravityFalloff = 0, StabilizationTime = .1f, BlendWeight = 1, LocalInertia = 1;
    float RotationSpeedLimit = -1, RestorationFalloff = 0;
    int32 NormalAxis = 1, CollisionMode = 1;
    int32 UseSpeedLimit = 1, UseAngleLimit = 1, UseRestoration = 1, UseMaxDistance = 0;
    bool HasDepthCurves = false;
    float DepthCurves[3][16]{};
    float Smoothing = 0, MovementLimit = -1, LocalMovementLimit = -1, LocalRotationLimit = -1;
    int32 TeleportMode = 0;
    float TeleportDistance = 50, TeleportRotation = 90, AnchorFollow = 0;
    float WindInfluence = 1, WindFrequency = 1, WindTurbulence = 1, WindBlend = .7f;
    float WindSync = .7f, WindDepth = 0, MovingWind = 0;
    int32 SelfMode = 0, SyncMode = 0;
    float Thickness[16]{}, ClothMass = 0;
    float AnimationPoseRatio = 0;
    TArray<FSkirtBoneWeights> Skin;
    TArray<FSkirtPaint> Paint;
    TArray<FSkirtCollider> Colliders;
};

// Component-local authoring in centimetres. Step advances one 90 Hz sample.
class UCSBONES_API FSurfaceSimulation
{
  public:
    bool Build(TConstArrayView<FVector3f> Surface, TConstArrayView<FVector3f> Normals,
               TConstArrayView<FIntVector> Faces, const FSkirtSettings& InSettings,
               TConstArrayView<FVector3f> AuthoringMetres = {}, const TAtomic<bool>* Cancelled = nullptr,
               TConstArrayView<uint8> BindSkin = {}, TOptional<FVector3f> StationaryOffset = {});
    void Reset();
    void SerializeBuiltData(FArchive& Ar);
    bool StartFromBuiltData(const FSkirtSettings& InSettings, int32 RenderCount);
    void ResetClothPose();
    int32 GetCompletedSteps() const { return Steps; }
    const FSkirtSettings& GetSettings() const { return Settings; }
#if WITH_EDITOR
    const TArray<FVector3f>& GetRestNormals() const { return RestNormal; }
    FVector3f GetRestCenter() const { return RestCenter; }
#endif
    void ApplyRuntimeSettings(FSkirtSettings NewSettings);
    FVector3f ExternalAcceleration = FVector3f::ZeroVector;
    // The parent advances both solvers on the same substep clock.
    FIntVector ContactCounts = FIntVector::ZeroValue;
    const TBitArray<>& GetIntersectionFlags() const { return (Partner ? MutualContacts : SelfContacts).GetIntersectionFlags(); }
    void SetStationaryPartner(FSurfaceSimulation* InPartner, FVector3f InitialOffset, bool bEnableContacts = true);
    // Nestable update boundary: build broadphase on the first physics substep,
    // reuse its candidates/masses on later substeps, publish intersections once.
    // A direct Step call still owns an implicit update for legacy callers.
    void BeginContactUpdate();
    void EndContactUpdate();
    // Native players already consume fixed samples; their calls must not run a
    // second floating-point accumulator. Reference playback retains legacy timing.
    void Step(float YawDegrees, TArray<FVector3f>* StagePositions = nullptr, TConstArrayView<FTransform3f> ColliderPose = {}, FVector3f Translation = FVector3f::ZeroVector, float WindSpeed = 0, float BoneShift = 0, TConstArrayView<FVector3f> AnimatedRest = {}, bool bExactFixedSample = false);
    struct FStepFrame
    {
        TConstArrayView<FTransform3f> ColliderPose;
        TConstArrayView<FVector3f> AnimatedRest;
        FQuat4f Turn = FQuat4f::Identity;
        float PreviousTime = 0.f, BoneShift = 0.f;
        int32 Count = 0;
        bool bExactFixedSample = false;
    };
    struct FPreparedSubstep
    {
        FQuat4f Turn;
        FVector3f Center;
    };
    FStepFrame BeginStepFrame(float YawDegrees, TConstArrayView<FTransform3f> ColliderPose,
        FVector3f Translation, float WindSpeed, float BoneShift, TConstArrayView<FVector3f> AnimatedRest,
        bool bExactFixedSample);
    FPreparedSubstep PrepareSubstep(const FStepFrame& Frame);
    void AdvanceSubstepPreMutual(const FPreparedSubstep& Prepared, TArray<FVector3f>* StagePositions,
        TConstArrayView<FVector3f> AnimatedRest, bool bExternalMutual = false);
    void FinalizeSubstepPostMutual(TArray<FVector3f>* StagePositions = nullptr);
    void FinalizeDisplayPose(const FStepFrame& Frame);
    FContactTeamInput MakeContactTeamInput(FTransform3f LocalToSolver = FTransform3f::Identity,
        bool bIncludeStaticSurface = true);
    int32 AddCollider(const FSkirtCollider& Shape) { return Settings.Colliders.Add(Shape); }
    void UpdateEquipmentColliders(int32 BaseCount, TConstArrayView<FSkirtCollider> Shapes,
        TConstArrayView<FTransform3f> Poses, bool bNewRegistration);
    TConstArrayView<FSkirtCollider> GetColliders() const { return Settings.Colliders; }
    const TArray<FTransform3f>& GetColliderFrame() const { return LastColliderFrame; }
    void SetDisabledColliders(const TSet<int32>& Indices) { DisabledColliders=Indices; }
    TConstArrayView<FProxyPose> GetProxyPoses() const
    {
        return Poses;
    }
    TConstArrayView<int32> GetParents() const
    {
        return Parent;
    }
    TConstArrayView<float> GetDepths() const
    {
        return Depth;
    }
    void Map(TArrayView<FVector3f> Surface, TArrayView<FVector3f> Normals) const;
    TArray<FVector3f> Rest, Position;
    TArray<FIntVector> Triangles;
    TArray<uint8> Fixed;
    TArray<uint8> PaintAttributes;
    TArray<FBinding> Bindings;
    int32 EdgeCount() const
    {
        return Edges.Num();
    }

  private:
    friend struct ::FAnimNode_UCSJointBones;
    struct FEdge
    {
        int32 A, B;
        float Length;
        friend FArchive& operator<<(FArchive& Ar, FEdge& E) { return Ar << E.A << E.B << E.Length; }
    };
    struct FHinge
    {
        int32 A, B, C, D;
        float Angle;
        friend FArchive& operator<<(FArchive& Ar, FHinge& H) { return Ar << H.A << H.B << H.C << H.D << H.Angle; }
    };
    static FVector2f SegmentParameters(FVector3f A,FVector3f B,FVector3f C,FVector3f D,float MinSquared=.0001f);
    static float Curve(const float (&Values)[16],float T);
    // Rest is the geometric proxy. The weighted bind pose is its initial physical pose.
    TArray<FVector3f> SkinnedRest;
    TArray<FVector3f> ContactResetMetres;
    FVector3f ContactResetOffset = FVector3f::ZeroVector;
    const TArray<FVector3f>& InitialPose() const { return SkinnedRest.IsEmpty() ? Rest : SkinnedRest; }
    FSurfaceSimulation* Partner = nullptr;
    bool bPartnerContacts = true;
    FMultiTeamContactSolver SelfContacts, MutualContacts;
    // Joint bone cloth opts into deterministic recovery where the old pose has no normal.
    // Keep the standard mesh contact policy unless explicitly enabled.
    bool bRecoverInitialOverlaps = false;
    // Bone springs can rotate a contact edge substantially during reconciliation.
    // Mesh cloth retains its original frozen edge parameters.
    bool bRefreshEdgeParameters = false;
    int32 ContactRecoveryKey = 0;
    int32 ContactUpdateDepth = 0;
    bool bContactUpdateHasSteps = false;
    TArray<FIntPoint> ContactEdges;
    FVector3f PartnerOffset = FVector3f::ZeroVector;
    void SolveClothContacts(FSurfaceSimulation* Other, bool bIncludeStaticSurface = true);
    FSkirtSettings Settings;
    TArray<uint8> MotionEnabled;
    TArray<float> BoneWeights;
    float LastBoneShift = 0, StepBoneShift = 0;
    TArray<FEdge> Edges;
    TArray<FHinge> Hinges;
    TArray<TArray<int32>> Neighbors;
    TArray<TArray<int32>> DistanceLinks;
    TArray<int32> Parent, Root, Order;
    TArray<FVector2f> TangentCoefficients;
    TArray<FIntVector> TangentSigns, NormalSigns;
    TArray<FVector3f> RestTangent;
    TArray<float> Depth, Friction, StaticFriction;
    TArray<FVector3f> Velocity, RestNormal, PhysicalPosition, DisplayPosition, RealDelta;
    TArray<FProxyPose> Poses;
    FVector3f RestCenter = FVector3f::ZeroVector, StepCenter = FVector3f::ZeroVector;
    FQuat4f StepTurn = FQuat4f::Identity, PriorFrameTurn = FQuat4f::Identity, ComponentTurn = FQuat4f::Identity;
    float FrameTime = 0, SolverTime = 0, PriorUpdatedTime = 0;
    FVector3f FrameOrigin{}, PreviousOrigin{}, SubstepOrigin{}, OldSubstepOrigin{}, SmoothedVelocity{}, MovingAir{};
    float ZoneSpeed = 0, ZoneTime = -10000.f, MovingTime = 0;
    int32 Steps = 0;
    TSet<int32> DisabledColliders;
    TArray<FTransform3f> LastColliderFrame, PreviousColliderStep, CurrentColliderStep;
    struct FSurfaceCollider
    {
        FVector3f OldA, OldB, A, B;
        float R0, R1;
    };
    TArray<FSurfaceCollider> SubstepColliders;
    TArray<FVector3f> SubstepContactNormals, SubstepVelocityOrigins;
    TArray<float> SubstepRadii;
    FVector3f SubstepEndCenter = FVector3f::ZeroVector, SubstepRotationAxis = FVector3f::ZeroVector;
    float SubstepAngularSpeed = 0.f, SubstepBlend = 0.f;
    TArray<FVector3f> StaticProjectionStart, StaticLocalPositions;
    TBitArray<> StaticDirty, PrimaryColliderDirty;
    FTransform3f ContactLocalToSolver = FTransform3f::Identity;
    // Maxima for the primary pass, later constraints, mutual projection and final pose, in cm.
    FVector4f SphereVertexPenetration = FVector4f(0,0,0,0);
    FVector4f SphereFacePenetration = FVector4f(0,0,0,0);
    float ProjectColliderSweep(TArrayView<FVector3f> Points, TBitArray<>* Dirty, bool bMeasureOnly,
        TConstArrayView<FVector3f> MeasurePoints, FVector2f& Residual);
    void RecordColliderSurfaceContacts(int32 Stage, TConstArrayView<FVector3f> Points);
    void ProjectColliderSurfaceContacts(TArrayView<FVector3f> Points, TBitArray<>& OutDirtyParticles);
    void UpdateFrames();

};

class FContactUpdateScope final
{
public:
    explicit FContactUpdateScope(FSurfaceSimulation& InSimulation) : Simulation(InSimulation)
    { Simulation.BeginContactUpdate(); }
    ~FContactUpdateScope() { Simulation.EndContactUpdate(); }
    FContactUpdateScope(const FContactUpdateScope&) = delete;
    FContactUpdateScope& operator=(const FContactUpdateScope&) = delete;
private:
    FSurfaceSimulation& Simulation;
};
} // namespace UCSMesh
