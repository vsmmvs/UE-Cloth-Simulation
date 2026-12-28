// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimNode_UCSBones.h"
#include "Animation/AnimInstanceProxy.h"
#include "ReferenceSkeleton.h"
#include "UCSStaticColliders.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "AnimNode_UCSJointBones.h"
#include "UCSBoneMutualSetup.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#if WITH_EDITOR
#include "Engine/World.h"
#endif

namespace
{
FName OppositeBone(const FReferenceSkeleton& Skeleton, FName Name)
{
    const FString Source = Name.ToString();
    // Recognize delimited side tokens and camel-case words such as LeftUpLeg.
    for (const auto& Pair : { TPair<FString,FString>(TEXT("Left"), TEXT("Right")),
        TPair<FString,FString>(TEXT("Right"), TEXT("Left")), TPair<FString,FString>(TEXT("L"), TEXT("R")),
        TPair<FString,FString>(TEXT("R"), TEXT("L")), TPair<FString,FString>(TEXT("左"), TEXT("右")),
        TPair<FString,FString>(TEXT("右"), TEXT("左")) })
    {
        for (int32 Start = 0; Start + Pair.Key.Len() <= Source.Len(); ++Start)
        {
            const int32 End = Start + Pair.Key.Len();
            if (!Source.Mid(Start, Pair.Key.Len()).Equals(Pair.Key, ESearchCase::IgnoreCase)) continue;
            const bool bChinese = Pair.Key == TEXT("左") || Pair.Key == TEXT("右");
            const bool bStart = Start == 0 || !FChar::IsAlpha(Source[Start-1]) ||
                (FChar::IsLower(Source[Start-1]) && FChar::IsUpper(Source[Start]));
            const bool bEnd = End == Source.Len() || !FChar::IsAlpha(Source[End]) || FChar::IsUpper(Source[End]);
            if (!bChinese && !(bStart && bEnd)) continue;
            const FName Candidate(Source.Left(Start) + Pair.Value + Source.Mid(End));
            if (Skeleton.FindBoneIndex(Candidate) != INDEX_NONE) return Candidate;
        }
    }
    return NAME_None;
}

FQuat ConstraintArc(const FVector& From,const FVector& To,double Fraction=1.)
{
    const double Dot=FMath::Clamp(From.Dot(To),-1.,1.);
    if (Dot>1.-1.e-6) return FQuat::Identity;
    if (Dot<-1.+1.e-6) return FQuat::Slerp(FQuat::Identity,FQuat::FindBetweenNormals(From,To),Fraction);
    return FQuat(FVector::CrossProduct(From,To).GetSafeNormal(),FMath::Acos(Dot)*Fraction);
}

FVector PushOutside(const FUCSContactShape& Shape, const FVector& Position, double ParticleRadius)
{
    if (Shape.Type == EUCSColliderType::Plane)
    {
        const double Depth = ParticleRadius - FVector::DotProduct(Position - Shape.A, Shape.Normal);
        return Position + FMath::Max(0., Depth) * Shape.Normal;
    }
    const FVector Axis = Shape.B - Shape.A;
    double T = 0;
    if (Shape.Type == EUCSColliderType::Capsule && Axis.SquaredLength() > UE_SMALL_NUMBER)
    {
        T = FMath::Clamp(FVector::DotProduct(Position - Shape.A, Axis) / Axis.SquaredLength(), 0., 1.);
    }
    const FVector Center = Shape.A + T * Axis;
    const double R = ParticleRadius + FMath::Lerp(Shape.Radius, Shape.EndRadius, T);
    const FVector Delta = Position - Center;
    if (Delta.SquaredLength() >= R*R) return Position;
    FVector Fallback=Shape.Normal;
    if (Shape.Type==EUCSColliderType::Capsule && !Axis.IsNearlyZero())
    {
        FVector SecondAxis;
        Axis.GetSafeNormal().FindBestAxisVectors(Fallback,SecondAxis);
    }
    return Center+Delta.GetSafeNormal(UE_SMALL_NUMBER,Fallback)*R;
}

double SegmentRatio(const FVector& From,const FVector& To,const FVector& Point)
{
    const FVector Axis=To-From;
    return FMath::Clamp(FVector::DotProduct(Point-From,Axis)/FMath::Max(Axis.SquaredLength(),UE_SMALL_NUMBER),0.,1.);
}

struct FEdgePush
{
    FVector First=FVector::ZeroVector, Second=FVector::ZeroVector, Normal=FVector::ZeroVector;
};

double EdgeSeparation(const FUCSContactShape& Old,const FUCSContactShape& Shape,const FVector& A,const FVector& B,
    double RadiusA,double RadiusB,FEdgePush& Push,bool bMoveFirst=true,bool bMoveSecond=true)
{
    if (Shape.Type==EUCSColliderType::Plane)
    {
        Push.First=PushOutside(Shape,A,RadiusA)-A;
        Push.Second=PushOutside(Shape,B,RadiusB)-B;
        Push.Normal=Shape.Normal;
        return FMath::Min(FVector::DotProduct(A-Shape.A,Shape.Normal)-RadiusA,
                          FVector::DotProduct(B-Shape.A,Shape.Normal)-RadiusB);
    }
    FVector OnEdge, OnCollider;
    if (Shape.Type==EUCSColliderType::Capsule && !Shape.A.Equals(Shape.B))
        FMath::SegmentDistToSegmentSafe(A,B,Shape.A,Shape.B,OnEdge,OnCollider);
    else
    {
        OnCollider=Old.A;
        OnEdge=FMath::Lerp(A,B,SegmentRatio(A,B,Old.A));
    }
    double S=SegmentRatio(A,B,OnEdge);
    double T=SegmentRatio(Shape.A,Shape.B,OnCollider);
    FVector Fallback = Shape.Normal;
    if (Shape.Type == EUCSColliderType::Capsule && OnEdge.Equals(OnCollider, UE_SMALL_NUMBER))
    {
        const FVector Axis = (Shape.B-Shape.A).GetSafeNormal();
        if (!Axis.IsZero())
        {
            FVector Side;
            Axis.FindBestAxisVectors(Fallback, Side);
            Fallback = Axis.Cross(B-A).GetSafeNormal(UE_SMALL_NUMBER, Fallback);
        }
    }
    FVector Normal=(OnEdge-OnCollider).GetSafeNormal(UE_SMALL_NUMBER,Fallback);
    if (Shape.Type==EUCSColliderType::Capsule && !FMath::IsNearlyEqual(Shape.Radius,Shape.EndRadius))
    {
        const FVector SurfaceA=Shape.A+Normal*Shape.Radius, SurfaceB=Shape.B+Normal*Shape.EndRadius;
        FMath::SegmentDistToSegmentSafe(A,B,SurfaceA,SurfaceB,OnEdge,OnCollider);
        S=SegmentRatio(A,B,OnEdge);
        T=SegmentRatio(SurfaceA,SurfaceB,OnCollider);
        OnCollider=FMath::Lerp(Shape.A,Shape.B,T);
        Normal=(OnEdge-OnCollider).GetSafeNormal(UE_SMALL_NUMBER,Normal);
    }
    const double Thickness=FMath::Lerp(RadiusA,RadiusB,S)+FMath::Lerp(Shape.Radius,Shape.EndRadius,T);
    double Depth=Thickness-(Shape.Type==EUCSColliderType::Sphere?(OnEdge-Shape.A).Dot(Normal):FVector::Dist(OnEdge,OnCollider));
    Push.Normal=Normal;
    if (Depth<=0.) return -Depth;
    if (bMoveFirst!=bMoveSecond)
    {
        // A moving capsule can sweep through a fixed cloth anchor. The
        // interpolated part of that overlap cannot be solved by the free end.
        const FVector& Pin=bMoveFirst?B:A;
        const double PinRadius=bMoveFirst?RadiusB:RadiusA;
        const double PinT=Shape.Type==EUCSColliderType::Capsule?SegmentRatio(Shape.A,Shape.B,Pin):0.;
        const double PinDepth=PinRadius+FMath::Lerp(Shape.Radius,Shape.EndRadius,PinT)
            -FVector::Dist(Pin,FMath::Lerp(Shape.A,Shape.B,PinT));
        Depth-=FMath::Max(0.,PinDepth)*(bMoveFirst?S:1.-S);
        if (Depth<=0.) return -Depth;
    }
    const double FirstWeight = bMoveFirst ? 1.-S : 0.;
    const double SecondWeight = bMoveSecond ? S : 0.;
    const double EffectiveMass = FMath::Square(FirstWeight) + FMath::Square(SecondWeight);
    // A hit very close to a pinned end must not launch the movable end.
    const FVector Correction = Normal * (Depth / FMath::Max(.25, EffectiveMass));
    Push.First = Correction * FirstWeight;
    Push.Second = Correction * SecondWeight;
    return -Depth;
}

FVector SpringOffset(const FVector& Delta, const FVector& Normal, double Radius, double Ratio)
{
    if (Radius < UE_SMALL_NUMBER) return FVector::ZeroVector;
    const FVector Clamped = Delta.GetClampedToMaxSize(Radius);
    const double H = FVector::DotProduct(Clamped, Normal);
    const FVector Side = Clamped - H*Normal;
    const double Limit = Ratio * FMath::Sqrt(FMath::Max(0., Radius*Radius - Side.SquaredLength()));
    return Side + Normal*FMath::Clamp(H, -Limit, Limit);
}
}

FUCSContactShape::FUCSContactShape(const FUCSBoneCollider& C, const FTransform& Bone)
    : Type(C.Shape), A(Bone.TransformPosition(C.Offset)), B(Bone.TransformPosition(C.Offset+C.LocalAxis())),
      Normal(Bone.TransformVector(C.LocalAxis()).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector)),
      Radius(C.Radius*Bone.GetMaximumAxisScale()), EndRadius(C.EndRadius*Bone.GetMaximumAxisScale())
{
    Rotation=Bone.GetRotation();
}

bool FUCSBoneCollider::MakeMirror(const FReferenceSkeleton& Skeleton, FUCSBoneCollider& Out) const
{
    if (!bMirror || Bone.BoneName.IsNone()) return false;
    const FName TargetName = MirrorBone.BoneName.IsNone() ? OppositeBone(Skeleton, Bone.BoneName) : MirrorBone.BoneName;
    const int32 SourceIndex = Skeleton.FindBoneIndex(Bone.BoneName);
    const int32 TargetIndex = Skeleton.FindBoneIndex(TargetName);
    if (SourceIndex == INDEX_NONE || TargetIndex == INDEX_NONE || SourceIndex == TargetIndex) return false;

    const FTransform Source = Skeleton.GetBoneAbsoluteTransform(SourceIndex);
    const FTransform Target = Skeleton.GetBoneAbsoluteTransform(TargetIndex);
    // Use the bisector of the paired bind positions, independent of the imported mesh's facing axis.
    const FVector Normal = (Source.GetLocation() - Target.GetLocation()).GetSafeNormal();
    if (Normal.IsZero() || Target.GetMinimumAxisScale() <= UE_SMALL_NUMBER) return false;
    auto MirrorVector = [&](const FVector& Local)
    {
        return Target.InverseTransformVector(Source.TransformVector(Local).MirrorByVector(Normal));
    };
    Out = *this;
    Out.bMirror = false;
    Out.Bone = FBoneReference(TargetName);
    Out.Offset = MirrorVector(Offset);
    Out.Axis = MirrorVector(LocalAxis());
    Out.LocalRotation = FRotator::ZeroRotator;
    Out.CapsuleLength = -1.f;
    const double RadiusScale = Source.GetMaximumAxisScale() / Target.GetMaximumAxisScale();
    Out.Radius *= RadiusScale;
    Out.EndRadius *= RadiusScale;
    return true;
}

bool FAnimNode_UCSBones::ColliderAssetsChanged() const
{
    if (CachedSharedAsset.Get() != SharedColliders || CachedStaticAssets.Num() != StaticColliderAssets.Num()) return true;
    for (int32 Index = 0; Index < StaticColliderAssets.Num(); ++Index)
        if (CachedStaticAssets[Index].Get() != StaticColliderAssets[Index]) return true;
    return false;
}

void FAnimNode_UCSBones::CacheSharedShapes(const FBoneContainer& Bones)
{
    bHasStaticAssets = UUCSStaticColliders::ReadAssets(StaticColliderAssets, SharedShapes, SharedColliders);
    CachedStaticAssets.Reset(StaticColliderAssets.Num());
    for (const auto& Asset : StaticColliderAssets) CachedStaticAssets.Add(Asset.Get());
    for (auto& Shape : SharedShapes) Shape.Bone.Initialize(Bones);
    CachedSharedAsset = SharedColliders;
}

void FAnimNode_UCSBones::InitializeBoneReferences(const FBoneContainer& Bones)
{
    TSet<int32> RootSet, Excluded, CollisionBones, Fixed;
    auto Resolve = [&](TArray<FBoneReference>& List, TSet<int32>& Indices)
    {
        for (FBoneReference& Bone : List)
        {
            Bone.Initialize(Bones);
            if (Bone.IsValidToEvaluate(Bones)) Indices.Add(Bone.GetCompactPoseIndex(Bones).GetInt());
        }
    };
    Resolve(Roots, RootSet);
    Resolve(FixedBones, Fixed);
    Resolve(ExcludedBranches, Excluded);
    Resolve(SpringCollisionBones, CollisionBones);
    CacheSharedShapes(Bones);
    MirroredColliders.Reset();
    for (FUCSBoneCollider& Shape : Colliders)
    {
        Shape.Bone.Initialize(Bones);
        FUCSBoneCollider Mirror;
        if (Shape.MakeMirror(Bones.GetReferenceSkeleton(), Mirror))
        {
            Mirror.Bone.Initialize(Bones);
            MirroredColliders.Add(MoveTemp(Mirror));
        }
    }
    HybridBridge.HybridCaptured.bValid = false;
    Links.Reset();
    Particles.Reset();
    TArray<FTransform> RestPose;
    float LongestChain=0.f;
    TArray<int32> RootOrder;
    for (const FBoneReference& R : Roots)
        if (R.IsValidToEvaluate(Bones)) RootOrder.AddUnique(R.GetCompactPoseIndex(Bones).GetInt());
    TArray<int32> Lookup;
    Lookup.Init(INDEX_NONE, Bones.GetCompactPoseNumBones());
    for (int32 I=0; I<Lookup.Num(); ++I)
    {
        const FCompactPoseBoneIndex Index(I);
        const int32 Parent = Bones.GetParentBoneIndex(Index).GetInt();
        const FTransform Local = Bones.GetRefPoseTransform(Index);
        RestPose.Add(RestPose.IsValidIndex(Parent) ? Local*RestPose[Parent] : Local);
        if (Excluded.Contains(I) || Excluded.Contains(Parent))
        {
            Excluded.Add(I);
            continue;
        }
        const int32 ParentParticle = Lookup.IsValidIndex(Parent) ? Lookup[Parent] : INDEX_NONE;
        const bool bStrandRoot=RootSet.Contains(I);
        if (!bStrandRoot && ParentParticle==INDEX_NONE) continue;
        const bool bRoot=bStrandRoot || (Mode==EUCSBoneMode::BoneCloth && Fixed.Contains(I));
        Lookup[I] = Particles.Num();
        FParticle& P = Particles.AddDefaulted_GetRef();
        P.Bone = Index;
        P.Parent = bRoot ? INDEX_NONE : ParentParticle;
        P.Root = bRoot ? Lookup[I] : Particles[ParentParticle].Root;
        P.HierarchyParent = bStrandRoot ? INDEX_NONE : ParentParticle;
        if (!bRoot)
        {
            P.Neighbors.Add(P.Parent);
            Particles[P.Parent].Neighbors.Add(Lookup[I]);
            P.Depth = Particles[P.Parent].Depth + FVector::Dist(RestPose[I].GetLocation(),RestPose[Parent].GetLocation());
            LongestChain = FMath::Max(LongestChain,P.Depth);
        }
        // A painted pin can sit below a movable parent. Keep their structural constraint
        // even though the pin starts a fresh chain for depth and tether evaluation.
        if (bRoot && !bStrandRoot && Particles[ParentParticle].Parent!=INDEX_NONE)
        {
            P.Neighbors.Add(ParentParticle);
            Particles[ParentParticle].Neighbors.Add(Lookup[I]);
        }
        P.bSpringCollision = CollisionBones.Contains(I);
    }
    for (FParticle& P : Particles) P.Depth /= FMath::Max(UE_SMALL_NUMBER,LongestChain);
    if (Mode==EUCSBoneMode::BoneCloth && Connection!=EUCSChainConnection::Line)
    {
        TArray<TArray<int32>> Children;
        Children.SetNum(Particles.Num());
        for (int32 I = 0; I < Particles.Num(); ++I)
            if (Particles[I].HierarchyParent != INDEX_NONE) Children[Particles[I].HierarchyParent].Add(I);
        TArray<int32> Level;
        for (int32 Bone : RootOrder)
            if (Lookup[Bone] != INDEX_NONE) Level.Add(Lookup[Bone]);
        const bool bAuto = Connection == EUCSChainConnection::AutomaticProximity;
        TArray<TArray<int32>> WidthNeighbors;
        TArray<int32> Strip;
        if (bAuto)
        {
            WidthNeighbors.SetNum(Particles.Num());
            Strip.Init(INDEX_NONE, Particles.Num());
        }
        auto Position = [&](int32 I) { return RestPose[Particles[I].Bone.GetInt()].GetLocation(); };
        while (!Level.IsEmpty())
        {
            // Breadth-first order preserves authored roots and sibling order under a shared skirt root.
            const int32 FirstLink = Links.Num();
            TArray<double> Nearest;
            if (bAuto)
            {
                Nearest.Init(TNumericLimits<double>::Max(), Level.Num());
                for (int32 A = 0; A < Level.Num(); ++A)
                    for (int32 B = A+1; B < Level.Num(); ++B)
                    {
                        const double D = FVector::Dist(Position(Level[A]), Position(Level[B]));
                        if (D <= UE_SMALL_NUMBER) continue;
                        Nearest[A] = FMath::Min(Nearest[A], D);
                        Nearest[B] = FMath::Min(Nearest[B], D);
                    }
            }
            for (int32 A = 0; A < Level.Num(); ++A)
                for (int32 B = A+1; B < Level.Num(); ++B)
                {
                    const double D = FVector::Dist(Position(Level[A]), Position(Level[B]));
                    const bool bLink = bAuto ? D <= 1.5 * FMath::Max(Nearest[A],Nearest[B]) :
                        B == A+1 || (Connection == EUCSChainConnection::SequentialLoop && A == 0 && B == Level.Num()-1);
                    const int32 From=Particles[Level[A]].Root, To=Particles[Level[B]].Root;
                    // Two roots have one ordinary adjacent pair, not a closing edge.
                    const bool Ends=RootOrder.Num()>2 && ((From==Lookup[RootOrder[0]] && To==Lookup[RootOrder.Last()]) ||
                        (To==Lookup[RootOrder[0]] && From==Lookup[RootOrder.Last()]));
                    const bool AutoCloses=bAuto && RootOrder.Num()>=3 && D<=1.5*FMath::Max(Nearest[A],Nearest[B]);
                    if (Ends && Connection!=EUCSChainConnection::SequentialLoop && !AutoCloses) continue;
                    if (bLink && D > UE_SMALL_NUMBER) Links.Add({Level[A], Level[B], float(D)});
                }
            if (bAuto)
            {
                // Confirm strips using only parent widths that still pass proximity here.
                // A short chain near much longer chains can otherwise add overlapping
                // fans of quads. Leave branches and disconnected components alone.
                TArray<int32> CandidateDegree;
                CandidateDegree.Init(0,Particles.Num());
                for (int32 I : Level) Strip[I] = I;
                auto IsSimple = [&](int32 Parent)
                {
                    return Parent != INDEX_NONE && Children[Parent].Num() == 1 &&
                        WidthNeighbors[Parent].Num() <= 2;
                };
                for (int32 K = FirstLink; K < Links.Num(); ++K)
                {
                    const FCrossLink& Link = Links[K];
                    ++CandidateDegree[Link.A]; ++CandidateDegree[Link.B];
                    const int32 A = Particles[Link.A].HierarchyParent;
                    const int32 B = Particles[Link.B].HierarchyParent;
                    if (!IsSimple(A) || !IsSimple(B) || !WidthNeighbors[A].Contains(B)) continue;
                    const int32 FromStrip = Strip[Link.B], ToStrip = Strip[Link.A];
                    if (FromStrip != ToStrip)
                        for (int32 I : Level)
                            if (Strip[I] == FromStrip) Strip[I] = ToStrip;
                }
                int32 Write = FirstLink;
                for (int32 K = FirstLink; K < Links.Num(); ++K)
                {
                    const FCrossLink Link = Links[K];
                    const int32 A = Particles[Link.A].HierarchyParent;
                    const int32 B = Particles[Link.B].HierarchyParent;
                    if (A != INDEX_NONE && Strip[Link.A] == Strip[Link.B] &&
                        (CandidateDegree[Link.A]>2 || CandidateDegree[Link.B]>2) &&
                        !WidthNeighbors[A].Contains(B)) continue;
                    WidthNeighbors[Link.A].Add(Link.B);
                    WidthNeighbors[Link.B].Add(Link.A);
                    Links[Write++] = Link;
                }
                Links.SetNum(Write, EAllowShrinking::No);
            }
            TArray<int32> Next;
            for (int32 I : Level) Next.Append(Children[I]);
            Level = MoveTemp(Next);
        }
    }
    TArray<int32> OrderedRoots;
    for (int32 Bone:RootOrder) if (Lookup[Bone]!=INDEX_NONE) OrderedRoots.Add(Lookup[Bone]);
    BuildSurface(RestPose,OrderedRoots);
    ResetDynamics(ETeleportType::ResetPhysics);
}

#if WITH_EDITOR
void FAnimNode_UCSBones::BuildPreviewTopology(const FBoneContainer& Bones, FUCSPreviewTopology& Out) const
{
    FAnimNode_UCSBones Preview;
    Preview.Mode = Mode;
    Preview.Connection = Connection;
    Preview.Roots = Roots;
    Preview.FixedBones = FixedBones;
    Preview.ExcludedBranches = ExcludedBranches;
    Preview.InitializeBoneReferences(Bones);
    Out = {};
    for (int32 I = 0; I < Preview.Particles.Num(); ++I)
    {
        const FParticle& P = Preview.Particles[I];
        Out.MeshBones.Add(Bones.MakeMeshPoseIndex(P.Bone).GetInt());
        Out.Depths.Add(P.Depth);
        Out.Fixed.Add(P.Parent == INDEX_NONE);
        if (P.HierarchyParent != INDEX_NONE) Out.Chains.Emplace(P.HierarchyParent, I);
    }
    auto Edge = [](int32 A, int32 B) { return FIntPoint(FMath::Min(A,B), FMath::Max(A,B)); };
    TSet<FIntPoint> Horizontal;
    for (const FCrossLink& Link : Preview.Links)
    {
        Out.CrossLinks.Emplace(Link.A,Link.B);
        Horizontal.Add(Edge(Link.A,Link.B));
    }
    TSet<FIntPoint> Structural=Horizontal;
    for(const FIntPoint& Chain:Out.Chains) Structural.Add(Edge(Chain.X,Chain.Y));
    for(const auto& Face:Preview.Faces)
        for (int K=0;K<3;++K)
        {
            const FIntPoint E=Edge(Face[K],Face[(K+1)%3]);
            if(!Structural.Contains(E)) {Out.Diagonals.Add(E); Structural.Add(E);}
        }
}
#endif

void FAnimNode_UCSBones::SolveClothLinks(TArrayView<const FVector> Targets,double Step,TFunctionRef<void()> ApplyEdgeContacts)
{
    const double Power = Step*90.;
    auto Correct = [](FParticle& P, const FVector& Delta,double Attenuation)
    {
        P.Position+=Delta;
        P.Previous+=Delta*Attenuation;
    };
    for (int32 I=0; I<Particles.Num(); ++I)
    {
        FParticle& P=Particles[I];
        if (P.Parent==INDEX_NONE) continue;
        const FVector Offset=Particles[P.Root].Position-P.Position;
        const double Rest=FVector::Dist(Targets[I],Targets[P.Root]);
        const double Current=Offset.Length();
        if (Rest<=UE_SMALL_NUMBER || Current<=UE_SMALL_NUMBER) continue;
        const double Ratio=Current/Rest;
        const double Excess=Ratio-FMath::Clamp(Ratio,1.-TetherCompression,1.03);
        Correct(P,Offset/Current*(Excess*Rest*FMath::Min(1.,FMath::Abs(Excess)/0.3)),0.7);
    }
    auto DistancePass = [&]()
    {
        auto Mass=[](const FParticle& P) { return P.Parent==INDEX_NONE ? 50. : 1.+3.*P.ContactWeight+5.*FMath::Square(1.-P.Depth); };
        const double K=FMath::Clamp(DistanceStiffness*(Power>1.?FMath::Sqrt(Power):Power),0.,1.);
        for (int32 I:SolveOrder)
        {
            FParticle& P=Particles[I];
            if (P.Parent==INDEX_NONE) continue;
            FVector Sum=FVector::ZeroVector;
            for (const int32 J : P.Neighbors)
            {
                const FParticle& Other=Particles[J];
                const FVector D=Other.Position-P.Position;
                const double Weight=Mass(Other)/(Mass(Other)+Mass(P));
                const bool Chain=P.HierarchyParent==J || Other.HierarchyParent==I;
                const double Strength=Chain?K:FMath::Clamp(K*CrossChainStiffness*.625,0.,1.);
                Sum+=D.GetSafeNormal()*((D.Length()-FVector::Dist(Targets[I],Targets[J]))*Weight*Strength);
            }
            Correct(P,Sum/P.Neighbors.Num(),0.3);
        }
    };
    DistancePass();
    TArray<FQuat,TInlineAllocator<64>> FrameRotation;
    TArray<double,TInlineAllocator<64>> LengthBefore;
    FrameRotation.Init(FQuat::Identity,Particles.Num());
    for (const FParticle& P : Particles)
        LengthBefore.Add(P.Parent==INDEX_NONE?0.:FVector::Dist(P.Position,Particles[P.Parent].Position));
    for (int32 Pass=0;Pass<3;++Pass)
    {
        for (int32 I=0;I<Particles.Num();++I)
        {
            FParticle& P=Particles[I];
            if (P.Parent==INDEX_NONE) continue;
            FParticle& Parent=Particles[P.Parent];
            const FVector Rest=Targets[I]-Targets[P.Parent];
            if (Rest.IsNearlyZero()) { Correct(P,Parent.Position-P.Position,1.); continue; }
            const FVector RestDir=Rest.GetSafeNormal();
            const FQuat ParentDelta=FrameRotation[P.Parent];
            const FVector TargetDir=ParentDelta.RotateVector(RestDir);
            FVector V=P.Position-Parent.Position;
            if (V.IsNearlyZero()) continue;
            const double Len=FMath::Lerp(V.Length(),LengthBefore[I],0.5);
            const FVector Dir=V.GetSafeNormal();
            const double Angle=FMath::Acos(FMath::Clamp(FVector::DotProduct(Dir,TargetDir),-1.,1.));
            const double Limit=FMath::DegreesToRadians(FMath::Clamp(AngleLimit*LimitByDepth.GetRichCurveConst()->Eval(P.Depth,1.f),0.f,180.f));
            const double Fraction=Angle>Limit?(1.-Limit/Angle)*AngleLimitStiffness:0.;
            const FVector Limited=ConstraintArc(Dir,TargetDir,Fraction).RotateVector(Dir)*Len;
            const FVector Pivot=Parent.Position+Dir*Len*0.4;
            Correct(P,(Pivot+Limited*0.6-P.Position)/(1.+3.*P.ContactWeight),0.9);
            if (Parent.Parent!=INDEX_NONE) Correct(Parent,(Pivot-Limited*0.4-Parent.Position)/(1.+3.*Parent.ContactWeight),0.9);
            V=P.Position-Parent.Position;
            if (V.IsNearlyZero()) continue;
            FrameRotation[I]=ConstraintArc(TargetDir,V.GetSafeNormal())*ParentDelta;
            const double Restore=FMath::Clamp(0.2*AngleRestoration*RestorationByDepth.GetRichCurveConst()->Eval(P.Depth,1.f)*FMath::Pow(Power,1.8),0.,1.);
            const FVector Rotated=ConstraintArc(V.GetSafeNormal(),RestDir,Restore).RotateVector(V);
            const double Center=0.1+Pass*0.2;
            const FVector Change=Rotated-V;
            Correct(P,Change*((1.-Center)/(1.+3.*P.ContactWeight)),AngleVelocityAttenuation);
            if (Parent.Parent!=INDEX_NONE) Correct(Parent,-Change*(Center/(1.+3.*Parent.ContactWeight)),AngleVelocityAttenuation);
        }
    }
    SolveBending(Step);
    ApplyEdgeContacts();
    DistancePass();
}

#if WITH_EDITOR
void FAnimNode_UCSBones::OnInitializeAnimInstance(const FAnimInstanceProxy* Proxy, const UAnimInstance* Instance)
{
    FAnimNode_SkeletalControlBase::OnInitializeAnimInstance(Proxy,Instance);
    const UWorld* World=Instance?Instance->GetWorld():nullptr;
    if (!World || World->WorldType!=EWorldType::EditorPreview) return;

    // Reinstancing can copy a null (or obsolete) setup into the running
    // preview while retaining the old group index. Restore only the compiler
    // output from the exact same property on the newly generated class.
    // This runs on the game thread before any group owner caches its members.
    UClass* Class=Instance->GetClass();
    const auto* Interface=IAnimClassInterface::GetFromClass(Class);
    const UObject* Defaults=Class->GetDefaultObject(false);
    if (!Interface || !Defaults) return;
    for (const FStructProperty* Property : Interface->GetAnimNodeProperties())
    {
        if (Property->Struct!=StaticStruct() ||
            Property->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Instance)!=this) continue;
        const auto* Compiled=Property->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Defaults);
        CompiledNodeGuid=Compiled->CompiledNodeGuid;
        CompiledMutual=Compiled->CompiledMutual;
        CompiledMutualGroupIndex=Compiled->CompiledMutualGroupIndex;
        MutualRuntime.Reset();
        break;
    }
}
#endif

bool FAnimNode_UCSBones::IsMutualOwner() const
{
    return CompiledMutual && CompiledMutualGroupIndex==CompiledMutual->MemberNodeIndices.Num()-1;
}

void FAnimNode_UCSBones::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
    MutualRuntime.Reset();
    FAnimNode_SkeletalControlBase::CacheBones_AnyThread(Context);
    if (!IsMutualOwner()) return;
    auto* Instance=Cast<UAnimInstance>(Context.AnimInstanceProxy->GetAnimInstanceObject());
    const auto* Interface=Instance?IAnimClassInterface::GetFromClass(Instance->GetClass()):nullptr;
    if (!Interface) return;
    auto Solver=MakeShared<FAnimNode_UCSJointBones>();
    const auto& Properties=Interface->GetAnimNodeProperties();
    for (int32 Index : CompiledMutual->MemberNodeIndices)
    {
        if (!Properties.IsValidIndex(Index) || Properties[Index]->Struct!=StaticStruct()) return;
        auto* Member=Properties[Index]->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Instance);
        if (Member->CompiledMutual!=CompiledMutual) return;
        Solver->ExternalNodes.Add(Member);
        auto& Config=Solver->Groups.AddDefaulted_GetRef();
        Config.Name=FName(*FString::Printf(TEXT("Cloth_%d"),Solver->Groups.Num()));
        Config.Roots=Member->Roots;
        Config.SurfaceThickness=Member->MutualCollision.SurfaceThickness;
        Config.ThicknessByDepth=Member->MutualCollision.ThicknessByDepth;
        Config.ClothMass=Member->MutualCollision.ClothMass;
    }
    for (FIntPoint Pair : CompiledMutual->Pairs)
    {
        if (!Solver->Groups.IsValidIndex(Pair.X) || !Solver->Groups.IsValidIndex(Pair.Y) || Pair.X==Pair.Y)
        {
#if WITH_EDITOR
            AddValidationVisualWarning(FText::FromString(TEXT("UCS 互碰撞分组已失效，请重新编译动画蓝图。")));
#endif
            return;
        }
        Solver->CollisionPairs.Add({Solver->Groups[Pair.X].Name,Solver->Groups[Pair.Y].Name});
    }
    Solver->InitializeBoneReferences(Context.AnimInstanceProxy->GetRequiredBones());
#if WITH_EDITOR
    if (!Solver->LastError.IsEmpty()) AddValidationVisualWarning(FText::FromString(Solver->LastError));
#endif
    MutualRuntime=MoveTemp(Solver);
}

void FAnimNode_UCSBones::UpdateComponentPose_AnyThread(const FAnimationUpdateContext& Context)
{
    FAnimNode_SkeletalControlBase::UpdateComponentPose_AnyThread(Context);
    if (IsMutualOwner() && MutualRuntime)
    {
        MutualRuntime->Frequency=30; MutualRuntime->MaxSteps=1;
        for (auto* Member : MutualRuntime->ExternalNodes)
        {
            MutualRuntime->Frequency=FMath::Max(MutualRuntime->Frequency,Member->Frequency);
            MutualRuntime->MaxSteps=FMath::Max(MutualRuntime->MaxSteps,Member->MaxSteps);
        }
        MutualRuntime->UpdateInternal(Context);
    }
}

void FAnimNode_UCSBones::EvaluateComponentPose_AnyThread(FComponentSpacePoseContext& Output)
{
    FAnimNode_SkeletalControlBase::EvaluateComponentPose_AnyThread(Output);
    if (!IsMutualOwner() || !MutualRuntime) return;
    if (IsHybridBridgeActive())
    {
        const float CapturedDelta = MutualRuntime->Pending;
        MutualRuntime->Pending = 0.f;
        for (FAnimNode_UCSBones* Member : MutualRuntime->ExternalNodes)
            Member->CaptureHybridFrame(Output, CapturedDelta);
        return;
    }
    const int32 CurrentLOD = Output.AnimInstanceProxy ? Output.AnimInstanceProxy->GetLODLevel() : 0;
    bool bAllMembersPaused = !MutualRuntime->ExternalNodes.IsEmpty();
    for (const FAnimNode_UCSBones* Member : MutualRuntime->ExternalNodes)
    {
        const bool bMemberLODSkipped = (Member->LODThreshold != INDEX_NONE && CurrentLOD > Member->LODThreshold);
        const bool bMemberZeroPaused = (Member->bPauseWhenZeroWeight && Member->BlendWeight <= UE_KINDA_SMALL_NUMBER);
        if (!bMemberLODSkipped && !bMemberZeroPaused)
        {
            bAllMembersPaused = false;
            break;
        }
    }
    if (bAllMembersPaused)
    {
        bPausedByZeroWeight = true;
        MutualRuntime->Pending = 0.f;
        return;
    }
    if (bPausedByZeroWeight)
    {
        bPausedByZeroWeight = false;
        // Discard paused history, but keep the delta already received on this update.
        const float ResumeDelta = MutualRuntime->Pending;
        MutualRuntime->ResetDynamics(ETeleportType::ResetPhysics);
        MutualRuntime->Pending = ResumeDelta;
    }
    if (MutualRuntime->IsValidToEvaluate(nullptr, Output.Pose.GetPose().GetBoneContainer()))
    {
        TArray<FBoneTransform> Transforms;
        MutualRuntime->EvaluateSkeletalControl_AnyThread(Output,Transforms);
        if (!Transforms.IsEmpty()) Output.Pose.LocalBlendCSBoneTransforms(Transforms,1.f);
    }
}

void FAnimNode_UCSBones::ResetStandaloneDynamics()
{
    bReset = true;
    Pending=SimTime=0; FrameTime=StepTime=LastUpdateTime=0; SmoothedVelocity=FVector::ZeroVector;
}

void FAnimNode_UCSBones::ResetDynamics(ETeleportType Type)
{
    ResetStandaloneDynamics();
    if (MutualRuntime) MutualRuntime->ResetDynamics(Type);
}

void FAnimNode_UCSBones::UpdateInternal(const FAnimationUpdateContext& Context)
{
    if (CompiledMutual) return;
    Pending += FMath::Max(0.f, Context.GetDeltaTime());
}

FVector FAnimNode_UCSBones::GravityAcceleration(const FQuat& RelativeRotation) const
{
    const double Falloff = FMath::Clamp(static_cast<double>(GravityFalloff), 0., 1.);
    if (Falloff == 0.) return Gravity;
    const FVector Direction = Gravity.GetSafeNormal();
    const double Alignment = FMath::Clamp(Direction.Dot(RelativeRotation.RotateVector(Direction)), -1., 1.);
    return Gravity * (1. - Falloff * (.5 + .5 * Alignment));
}

double FAnimNode_UCSBones::DampingVelocityScale(float Depth, double Step) const
{
    const double Multiplier = DampingByDepth.GetRichCurveConst()->Eval(Depth, 1.f);
    const double EffectiveDamping = FMath::Clamp(Damping * Multiplier, 0., 1.);
    const double Power = Step * 90.;
    return 1. - FMath::Clamp(.2 * EffectiveDamping * (Power > 1. ? FMath::Pow(Power, .3) : Power), 0., 1.);
}

void FAnimNode_UCSBones::LimitCrossChainDistance(double Scale, TFunctionRef<FVector&(int32)> Position) const
{
    if (Mode == EUCSBoneMode::BoneSpring || MaxCrossChainDistance <= 0 || Links.IsEmpty()) return;
    const double Limit = MaxCrossChainDistance * Scale;
    for (int32 Pass = 0; Pass < 32; ++Pass)
    {
        double MaxError = 0;
        for (const FCrossLink& Link : Links)
        {
            const bool MoveA = Particles[Link.A].Parent != INDEX_NONE;
            const bool MoveB = Particles[Link.B].Parent != INDEX_NONE;
            if (!MoveA && !MoveB) continue;
            FVector& A = Position(Link.A);
            FVector& B = Position(Link.B);
            const FVector Delta = B - A;
            const double Distance = Delta.Length();
            if (Distance <= Limit) continue;
            const double Error = Distance - Limit;
            MaxError = FMath::Max(MaxError, Error);
            const FVector Correction = Delta * (Error / (Distance * (int(MoveA) + int(MoveB))));
            if (MoveA) A += Correction;
            if (MoveB) B -= Correction;
        }
        if (MaxError <= .001 * Scale) break;
    }
}

bool FAnimNode_UCSBones::IsMutualParticleFixed(int32 Index) const
{
    return Particles[Index].Parent==INDEX_NONE &&
        (Mode==EUCSBoneMode::BoneCloth || SpringLimit<=0.f);
}

void FAnimNode_UCSBones::ReconcileMutualSpring(FSimulationFrame& Frame,bool bDisplay)
{
    if (Mode!=EUCSBoneMode::BoneSpring) return;
    auto Position=[&](int32 I)->FVector& {return bDisplay?Frame.Display[I]:Particles[I].Position;};
    auto Goal=[&](int32 I) {return bDisplay?Frame.Poses[I].GetLocation():Particles[I].SimTarget;};
    auto Move=[&](int32 I,const FVector& Delta)
    {
        Position(I)+=Delta;
        if (!bDisplay) {Particles[I].Previous+=Delta; Particles[I].StepStart+=Delta;}
    };
    // Backward distance projection transfers child contacts through the chain to
    // the movable spring root. The forward pass then restores exact local limits.
    for (int32 K=SolveOrder.Num()-1; K>=0; --K)
    {
        const int32 I=SolveOrder[K], Parent=Particles[I].Parent;
        if (Parent==INDEX_NONE || IsMutualParticleFixed(Parent)) continue;
        const FVector Link=Goal(I)-Goal(Parent);
        const FVector D=Position(I)-Position(Parent);
        FVector Correction=D.GetSafeNormal(UE_SMALL_NUMBER,Link.GetSafeNormal())*(D.Length()-Link.Length())*.5;
        if (Frame.bPlanar) Correction=FVector::VectorPlaneProject(Correction,Frame.PlaneNormal);
        Move(Parent,Correction); Move(I,-Correction);
    }
    // Reapply geometric limits without applying restoration or spring forces again.
    // SolveOrder is parent-first, including multiple independently moving spring roots.
    for (int32 I : SolveOrder)
    {
        const auto& P=Particles[I];
        FVector Next=Position(I);
        if (P.Parent==INDEX_NONE)
        {
            const FVector Axis=Frame.Poses[I].GetRotation().RotateVector(SpringNormalAxis.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector));
            if (Frame.bPlanar)
            {
                FVector Offset=FVector::VectorPlaneProject(Next-Goal(I),Frame.PlaneNormal);
                const double Radius=Frame.Scale*FMath::Max(0.f,SpringLimit);
                if (NormalLimitRatio<=UE_SMALL_NUMBER)
                {
                    const FVector InPlaneAxis=FVector::VectorPlaneProject(Axis,Frame.PlaneNormal);
                    if (!InPlaneAxis.IsNearlyZero()) Offset-=InPlaneAxis*(Offset.Dot(Axis)/InPlaneAxis.SquaredLength());
                    Offset=Offset.GetClampedToMaxSize(Radius);
                }
                else if (Radius>UE_SMALL_NUMBER)
                {
                    const double H=Offset.Dot(Axis);
                    const double Metric=((Offset-Axis*H).SquaredLength()+FMath::Square(H/NormalLimitRatio))/FMath::Square(Radius);
                    Offset/=FMath::Max(1.,FMath::Sqrt(Metric));
                }
                else Offset=FVector::ZeroVector;
                Next=Goal(I)+Offset;
            }
            else Next=Goal(I)+SpringOffset(Next-Goal(I),Axis,Frame.Scale*SpringLimit,NormalLimitRatio);
        }
        else
        {
            const FVector Link=Goal(I)-Goal(P.Parent);
            const FVector Rest=Link.GetSafeNormal();
            const FVector Direction=(Next-Position(P.Parent)).GetSafeNormal(UE_SMALL_NUMBER,Rest);
            const FQuat Swing=FQuat::FindBetweenNormals(Rest,Direction);
            const double Angle=Swing.GetAngle();
            const double Limit=FMath::DegreesToRadians(FMath::Clamp(AngleLimit*LimitByDepth.GetRichCurveConst()->Eval(P.Depth,1.f),0.f,180.f));
            const FQuat Limited=Angle>Limit && Angle>UE_SMALL_NUMBER?FQuat::Slerp(FQuat::Identity,Swing,Limit/Angle):Swing;
            Next=Link.IsNearlyZero()?Position(P.Parent):Position(P.Parent)+Limited.RotateVector(Link);
            if (Frame.bPlanar) Next=Goal(I)+FVector::VectorPlaneProject(Next-Goal(I),Frame.PlaneNormal);
        }
        const FVector Delta=Next-Position(I);
        Move(I,Delta);
    }
}

void FAnimNode_UCSBones::ProjectRemainingContacts(TArrayView<const FUCSContactShape> Shapes, double Scale,
    const FVector& PlaneNormal, TFunctionRef<const FVector&(int32)> Position,
    TFunctionRef<void(int32, const FVector&)> ApplyCorrection, TArray<FProjectionRegion>* Regions) const
{
    if (Shapes.IsEmpty()) return;
    const auto* RadiusCurve = RadiusByDepth.GetRichCurveConst();
    TArray<double, TInlineAllocator<64>> Radii;
    Radii.Reserve(Particles.Num());
    for (const FParticle& Particle : Particles)
        Radii.Add(Scale * ParticleRadius * FMath::Max(0.f, RadiusCurve->Eval(Particle.Depth, 1.f)));

    // Most legs and auxiliary capsules are far from each individual
    // segment. Re-test against the current endpoints after every push.
    auto Outside=[](const FUCSContactShape& Shape,const FVector& A,const FVector& B,double R)
    {
        if (Shape.Type==EUCSColliderType::Plane) return false;
        const double Pad=R+FMath::Max(Shape.Radius,Shape.EndRadius);
        const FVector& End=Shape.Type==EUCSColliderType::Sphere?Shape.A:Shape.B;
        for (int32 K=0; K<3; ++K)
            if (FMath::Max(A[K],B[K])+Pad<FMath::Min(Shape.A[K],End[K]) ||
                FMath::Min(A[K],B[K])-Pad>FMath::Max(Shape.A[K],End[K])) return true;
        return false;
    };
    // Only the mutual solver reuses a fixed set of shapes across trials.
    // Each region encloses a point or both endpoints. Larger sets use the
    // original ordered scan. The extra margin affects cache lifetime only.
    const bool bCache=Regions && Shapes.Num()>=4 && Shapes.Num()<=64;
    if (bCache && Regions->IsEmpty())
        Regions->SetNum(Particles.Num()+(bEdgeContacts?Particles.Num()+Links.Num():0));
    double Largest=0.;
    bool bFinalPoints=false;
    auto Correct = [&](int32 Index, const FVector& Delta)
    {
        const FVector AllowedDelta = FVector::VectorPlaneProject(Delta, PlaneNormal);
        if (AllowedDelta.IsNearlyZero(UE_SMALL_NUMBER)) return false;
        if (Regions && !bFinalPoints) Largest=FMath::Max(Largest,AllowedDelta.Length());
        ApplyCorrection(Index, AllowedDelta);
        return true;
    };
    auto Visit=[&](int32 Slot,const FVector& A,const FVector& B,double Radius,const auto& Test)
    {
        int32 Next=0;
        if (bCache)
        {
            auto& Region=(*Regions)[Slot];
            if (!Region.Bounds.IsValid || !Region.Bounds.IsInsideOrOn(A) || !Region.Bounds.IsInsideOrOn(B))
            {
                Region.Bounds=FBox(A.ComponentMin(B),A.ComponentMax(B)).ExpandBy(.5*Scale);
                Region.Mask=0;
                for (int32 K=0; K<Shapes.Num(); ++K)
                    if (!Outside(Shapes[K],Region.Bounds.Min,Region.Bounds.Max,Radius))
                        Region.Mask|=uint64(1)<<K;
            }
            uint64 Mask=Region.Mask;
            while (Mask)
            {
                const int32 K=FMath::CountTrailingZeros64(Mask);
                Mask&=Mask-1;
                if (Outside(Shapes[K],A,B,Radius) || !Test(Shapes[K])) continue;
                // A push can leave the region. Include every later collider
                // immediately, even ones absent from the original mask.
                if (!Region.Bounds.IsInsideOrOn(A) || !Region.Bounds.IsInsideOrOn(B))
                {
                    Next=K+1;
                    break;
                }
            }
            if (!Next) return;
        }
        for (int32 K=Next; K<Shapes.Num(); ++K)
            if (!Outside(Shapes[K],A,B,Radius)) Test(Shapes[K]);
    };
    auto ProjectPoints=[&]()
    {
        for (int32 Index=0; Index<Particles.Num(); ++Index)
        {
            if (Particles[Index].Parent==INDEX_NONE) continue;
            const FVector& X=Position(Index);
            Visit(Index,X,X,Radii[Index],[&](const FUCSContactShape& Shape)
            {
                const FVector Delta=PushOutside(Shape,X,Radii[Index])-X;
                if (bFinalPoints) Largest=FMath::Max(Largest,Delta.Length());
                return Correct(Index,Delta);
            });
        }
    };
    // Contact projection runs after the ordinary link solve. During a fast
    // sweep it may put neighbours on opposite sides of the same capsule.
    // Repair excessive strain only, never constrain a link's swing angle.
    auto RecoverStrain=[&]()
    {
        if (!bEdgeContacts || Faces.IsEmpty()) return;
        constexpr double MaxStretch=1.55, MinLength=.5, PinStretch=1.60;
        auto ProjectLink=[&](int32 I,int32 Parent,double MaxRatio,double MinRatio)
        {
            const FVector Rest=Particles[I].SimTarget-Particles[Parent].SimTarget;
            const double R2=Rest.SizeSquared();
            if (R2<=UE_SMALL_NUMBER) return false;
            const FVector D=Position(I)-Position(Parent);
            const double L2=D.SizeSquared();
            if (L2<=MaxRatio*MaxRatio*R2 && L2>=MinRatio*MinRatio*R2) return false;
            const double Target=FMath::Sqrt(R2)*(L2>R2?MaxRatio:MinRatio);
            const FVector Error=D-D.GetSafeNormal(UE_SMALL_NUMBER,Rest.GetSafeNormal())*Target;
            // All corrections use the caller's history handling. The joint
            // solver reconstructs velocity only once from the final iterate.
            if (Particles[Parent].Parent==INDEX_NONE) Correct(I,-Error);
            else
            {
                Correct(Parent,.5*Error);
                Correct(I,-.5*Error);
            }
            return true;
        };
        for (int32 Pass=0; Pass<2; ++Pass)
        {
            bool bChanged=false;
            for (int32 I=Particles.Num()-1; I>=0; --I)
            {
                const int32 Parent=Particles[I].Parent;
                if (Parent!=INDEX_NONE) bChanged|=ProjectLink(I,Parent,MaxStretch,MinLength);
            }
            if (!bChanged && !Pass) return;
        }
        // Restore point contact after redistributing strain. The first link
        // may not reach the surface at all when its pin is inside the body.
        ProjectPoints();
        for (int32 I=0; I<Particles.Num(); ++I)
        {
            const int32 Parent=Particles[I].Parent;
            if (Parent!=INDEX_NONE && Particles[Parent].Parent==INDEX_NONE)
                ProjectLink(I,Parent,PinStretch,0.);
        }
    };
    auto CorrectEdge=[&](int32 Slot,int32 A,int32 B)
    {
        const bool bMoveA=Particles[A].Parent!=INDEX_NONE;
        const bool bMoveB=Particles[B].Parent!=INDEX_NONE;
        if (!bMoveA && !bMoveB) return;
        const FVector& PA=Position(A);
        const FVector& PB=Position(B);
        Visit(Slot,PA,PB,FMath::Max(Radii[A],Radii[B]),[&](const FUCSContactShape& Shape)
        {
            FEdgePush Push;
            if (EdgeSeparation(Shape,Shape,PA,PB,Radii[A],Radii[B],Push,bMoveA,bMoveB)>=0.) return false;
            const bool bFirst=bMoveA && Correct(A,Push.First);
            const bool bSecond=bMoveB && Correct(B,Push.Second);
            return bFirst || bSecond;
        });
    };
    for (int32 Pass=0; Pass<(Regions?12:1); ++Pass)
    {
        Largest=0.;
        ProjectPoints();
        if (bEdgeContacts)
        {
            for (int32 Index=0; Index<Particles.Num(); ++Index)
                if (Particles[Index].Parent!=INDEX_NONE)
                    CorrectEdge(Particles.Num()+Index,Particles[Index].Parent,Index);
            for (int32 Index=0; Index<Links.Num(); ++Index)
                CorrectEdge(2*Particles.Num()+Index,Links[Index].A,Links[Index].B);
        }
        if (!Regions || Largest==0.)
        {
            RecoverStrain();
            return;
        }
        if (Largest<=.0001*Scale) break;
    }
    // An edge can push its endpoint back inside a shape tested earlier.
    for (int32 Pass=0; Pass<12; ++Pass)
    {
        Largest=0.;
        bFinalPoints=true;
        ProjectPoints();
        if (Largest<=.0001*Scale) break;
    }
    RecoverStrain();
}

void FAnimNode_UCSBones::EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output, TArray<FBoneTransform>& Out)
{
    if (CompiledMutual) return;
    if (bPauseWhenZeroWeight && BlendWeight <= UE_KINDA_SMALL_NUMBER)
    {
        bPausedByZeroWeight = true;
        Pending = 0.f;
        return;
    }
    if (bPausedByZeroWeight)
    {
        bPausedByZeroWeight = false;
        const float ResumeDelta = Pending;
        ResetStandaloneDynamics();
        Pending = ResumeDelta;
    }
    if (IsHybridBridgeActive())
    {
        CaptureHybridFrame(Output, float(Pending));
        Pending = 0;
        return;
    }
    FSimulationFrame Frame;
    if (!PrepareSimulationFrame(Output,Frame)) return;
    for (int32 S=0; S<Frame.Count; ++S)
    {
        AdvanceSimulationStep(Frame);
        FinishSimulationStep(Frame);
    }
    BuildSimulationDisplay(Frame);
    WriteSimulationPose(Output,Frame,Out);
}

void FAnimNode_UCSBones::SetHybridBridgeActive(bool bActive)
{
    check(IsInGameThread());
    if (bActive == IsHybridBridgeActive()) return;
    ResetDynamics(ETeleportType::ResetPhysics);
    HybridBridge.HybridBridgeActive.Store(bActive ? 1u : 0u);
}

bool FAnimNode_UCSBones::IsHybridBridgeActive() const
{
    return HybridBridge.HybridBridgeActive.Load() != 0;
}

uint64 FAnimNode_UCSBones::GetHybridCaptureSerial() const
{
    return HybridBridge.HybridCaptureSerial.Load();
}

void FAnimNode_UCSBones::CaptureHybridFrame(FComponentSpacePoseContext& Output, float CapturedDelta)
{
    check(IsHybridBridgeActive());
    auto& Captured = HybridBridge.HybridCaptured;
    const FBoneContainer& Bones = Output.Pose.GetPose().GetBoneContainer();
    Captured.ComponentTransform = Output.AnimInstanceProxy->GetComponentTransform();
    Captured.DeltaTime = CapturedDelta;
    Captured.Alpha = FMath::Clamp(GetAlpha(), 0.f, 1.f);
    Captured.BaseComponentSpacePoses.Reset(Particles.Num());
    Captured.MeshBoneIndices.Reset(Particles.Num());
    for (const FParticle& Particle : Particles)
    {
        Captured.BaseComponentSpacePoses.Add(Output.Pose.GetComponentSpaceTransform(Particle.Bone));
        Captured.MeshBoneIndices.Add(Bones.MakeMeshPoseIndex(Particle.Bone).GetInt());
    }
    FTransform ColliderWorld = Captured.ComponentTransform;
    if (MotionPlane != EUCSBonePlane::Off)
        ColliderWorld.SetScale3D(ColliderWorld.GetScale3D().GetAbs());
    ResolveAnimatedShapes(Output, ColliderWorld, Captured.AnimatedShapes);
    Captured.bValid = !Particles.IsEmpty() && !Captured.ComponentTransform.ContainsNaN();
    // TAtomic increment is sequentially consistent and publishes the completed frame.
    ++HybridBridge.HybridCaptureSerial;
}

void FAnimNode_UCSBones::ResolveAnimatedShapes(FComponentSpacePoseContext& Output, const FTransform& World,
    TArray<FUCSContactShape>& Shapes)
{
    const FBoneContainer& Bones = Output.Pose.GetPose().GetBoneContainer();
    if (ColliderAssetsChanged())
    {
        CacheSharedShapes(Bones);
        PreviousShapes.Reset();
    }
    Shapes.Reset();
    auto AddShape = [&](const FUCSBoneCollider& Collider)
    {
        if (Collider.Bone.IsValidToEvaluate(Bones))
            Shapes.Emplace(Collider, Output.Pose.GetComponentSpaceTransform(Collider.Bone.GetCompactPoseIndex(Bones)) * World);
    };
    if (bHasStaticAssets)
    {
        for (const FUCSBoneCollider& Collider : SharedShapes) AddShape(Collider);
    }
    else
    {
        for (const FUCSBoneCollider& Collider : Colliders) AddShape(Collider);
        for (const FUCSBoneCollider& Collider : MirroredColliders) AddShape(Collider);
    }
}

bool FAnimNode_UCSBones::PrepareSimulationSpace(FTransform World, FSimulationFrame& Frame, FVector& Motion, bool& bRestart)
{
    const bool bPlanar = MotionPlane != EUCSBonePlane::Off;
    const FVector ActualOrigin = World.GetLocation();
    const FVector Signs = World.GetScale3D().GetSignVector();
    if (MotionPlane != PreviousPlane || (bPlanar && Signs != PreviousPlanarSigns)) bReset = true;
    PreviousPlane = MotionPlane;
    PreviousPlanarSigns = Signs;
    if (bPlanar)
    {
        // Solve in a right-handed frame and let the renderer apply the component reflection once.
        World.SetScale3D(World.GetScale3D().GetAbs());
        const FVector Travel = ActualOrigin - PreviousPlanarOrigin;
        const FQuat Rotation = World.GetRotation();
        World.SetLocation(bReset ? ActualOrigin : LastOrigin + Rotation.RotateVector(Rotation.UnrotateVector(Travel) * Signs));
    }
    PreviousPlanarOrigin = ActualOrigin;
    const double Scale = World.GetMaximumAxisScale();
    if (Scale < UE_SMALL_NUMBER)
    {
        ResetDynamics(ETeleportType::ResetPhysics);
        return false;
    }
    const FVector Origin = World.GetLocation();
    bRestart = bReset || (TeleportDistance > 0 && FVector::DistSquared(LastOrigin, Origin) > FMath::Square(TeleportDistance));
    Motion = Origin - LastOrigin;
    LastOrigin = Origin;
    Frame.World = World;
    Frame.Signs = Signs;
    Frame.bPlanar = bPlanar;
    Frame.bSpring = Mode == EUCSBoneMode::BoneSpring;
    Frame.PlaneNormal = World.GetRotation().RotateVector(MotionPlane == EUCSBonePlane::XY ? FVector::UpVector :
        MotionPlane == EUCSBonePlane::XZ ? FVector::RightVector : FVector::ForwardVector);
    Frame.ContactPlaneNormal = bPlanar ? Frame.PlaneNormal : FVector::ZeroVector;
    Frame.Scale = Scale;
    return true;
}

void FAnimNode_UCSBones::PrepareSimulationParticles(FSimulationFrame& Frame, const FVector& Motion, bool bRestart, float Dt)
{
    Frame.DisplayDt=Dt;
    if (bRestart)
    {
        for (int32 Index = 0; Index < Particles.Num(); ++Index)
        {
            FParticle& Particle = Particles[Index];
            const FTransform& Pose = Frame.Poses[Index];
            if (Particle.Root == Index)
                Particle.InitialRotation = Particle.LastTargetRotation = Pose.GetRotation();
            Particle.Surface = FSurfaceHistory{};
            Particle.ContactWeight = Particle.StaticFriction = 0.;
            Particle.ContactNormal = FVector::ZeroVector;
            Particle.Previous = Particle.Position = Particle.LastTarget = Particle.SimTarget =
                Particle.StepStart = Particle.LastDisplay = Pose.GetLocation();
        }
        SimTime = 0;
        SmoothedVelocity = FVector::ZeroVector;
        bReset = false;
    }
    if (bRestart || PreviousShapes.Num() != Frame.Shapes.Num()) PreviousShapes = Frame.Shapes;
    Frame.FrameShapes = Frame.Shapes;
    Frame.StartShapes = PreviousShapes;
    if (!Frame.bSpring && !bRestart && Dt > UE_SMALL_NUMBER)
    {
        FVector Speed = Motion / Dt;
        if (MovementSpeedLimit >= 0) Speed = Speed.GetClampedToMaxSize(MovementSpeedLimit * Frame.Scale);
        if (MovementSmoothing > UE_SMALL_NUMBER && Frame.Count)
            SmoothedVelocity = FMath::Lerp(SmoothedVelocity, Speed, .01 + .99 * FMath::Pow(1. - MovementSmoothing, 3.));
        const FVector Shift = MovementSmoothing > UE_SMALL_NUMBER ? Motion - SmoothedVelocity * Dt : Motion - Speed * Dt;
        for (FParticle& Particle : Particles)
        {
            Particle.Position += Shift;
            Particle.Previous += Shift;
            Particle.StepStart += Shift;
            Particle.LastTarget += Shift;
            Particle.LastDisplay += Shift;
        }
    }
    Frame.Targets.SetNumUninitialized(Particles.Num());
    Frame.RootAccelerations.SetNumZeroed(Particles.Num());
}

bool FAnimNode_UCSBones::PrepareSimulationFrame(FComponentSpacePoseContext& Output, FSimulationFrame& Frame)
{
    FVector Motion;
    bool bRestart;
    if (!PrepareSimulationSpace(Output.AnimInstanceProxy->GetComponentTransform(), Frame, Motion, bRestart)) return false;
    for (const FParticle& Particle : Particles)
        Frame.Poses.Add(Output.Pose.GetComponentSpaceTransform(Particle.Bone) * Frame.World);
    ResolveAnimatedShapes(Output, Frame.World, Frame.Shapes);

    Frame.Step = 1.f / FMath::Clamp(Frequency, 30, 150);
    const float Dt = Pending;
    Pending = 0;
    Frame.PrevFrame = FrameTime;
    FrameTime += Dt;
    const int32 Due = FMath::Max(0, FMath::TruncToInt((FrameTime - StepTime) / Frame.Step));
    Frame.Count = FMath::Min(Due, FMath::Clamp(MaxSteps, 1, 5));
    FrameTime -= Frame.Step * (Due - Frame.Count);
    Frame.PreviousUpdate = LastUpdateTime;
    if (Frame.Count) LastUpdateTime = FrameTime;
    PrepareSimulationParticles(Frame, Motion, bRestart, Dt);
    return true;
}

bool FAnimNode_UCSBones::PrepareHybridSimulationFrame(const FHybridCapturedFrame& Captured, int32 FixedSteps,
    float FixedStep, float Remainder, float Dt, FSimulationFrame& Frame)
{
    if (!Captured.bValid || Particles.IsEmpty() || Captured.BaseComponentSpacePoses.Num() != Particles.Num()) return false;
    FVector Motion;
    bool bRestart;
    if (!PrepareSimulationSpace(Captured.ComponentTransform, Frame, Motion, bRestart)) return false;
    for (const FTransform& Pose : Captured.BaseComponentSpacePoses)
        Frame.Poses.Add(Pose * Frame.World);
    Frame.Shapes = Captured.AnimatedShapes;
    const FVector ColliderShift = Frame.World.GetLocation() - Captured.ComponentTransform.GetLocation();
    for (FUCSContactShape& Shape : Frame.Shapes)
    {
        Shape.A += ColliderShift;
        Shape.B += ColliderShift;
    }

    Frame.Step = FixedStep;
    Frame.Count = FixedSteps;
    Frame.PrevFrame = bRestart ? 0.f : FrameTime;
    Frame.PreviousUpdate = bRestart ? 0.f : LastUpdateTime;
    const float Advance = float(FixedSteps) * FixedStep + Remainder;
    if (bRestart)
    {
        StepTime = LastUpdateTime = 0.f;
        FrameTime = Advance;
    }
    else FrameTime = FMath::Max(FrameTime, StepTime + Advance);
    if (FixedSteps) LastUpdateTime = FrameTime;
    PrepareSimulationParticles(Frame, Motion, bRestart, Dt);
    return true;
}

void FAnimNode_UCSBones::BuildMutualContactTopology(TArray<FIntPoint>& OutEdges, TArray<uint8>& OutFixed,
    TArray<uint8>& OutPaint, TArray<float>& OutDepth) const
{
    OutEdges.Reset();
    OutFixed.Reset(Particles.Num());
    OutPaint.Reset(Particles.Num());
    OutDepth.Reset(Particles.Num());
    auto AddEdge = [&](int32 A, int32 B)
    {
        OutEdges.AddUnique(FIntPoint(FMath::Min(A, B), FMath::Max(A, B)));
    };
    for (int32 Index = 0; Index < Particles.Num(); ++Index)
    {
        const FParticle& Particle = Particles[Index];
        const bool bFixed = IsMutualParticleFixed(Index);
        OutFixed.Add(bFixed);
        OutPaint.Add(bFixed ? 1 : 2);
        OutDepth.Add(Particle.Depth);
        if (Particle.HierarchyParent != INDEX_NONE) AddEdge(Particle.HierarchyParent, Index);
    }
    for (const FCrossLink& Link : Links) AddEdge(Link.A, Link.B);
    for (const FIntVector& Face : Faces)
        for (int32 Index = 0; Index < 3; ++Index)
            AddEdge(Face[Index], Face[(Index + 1) % 3]);
    if (Mode == EUCSBoneMode::BoneSpring)
        for (int32 Index = 0; Index < Particles.Num(); ++Index)
            if (!OutEdges.ContainsByPredicate([Index](FIntPoint Edge) { return Edge.X == Index || Edge.Y == Index; }))
                OutEdges.Emplace(Index, Index);
}

void FAnimNode_UCSBones::AdvanceSimulationStep(FSimulationFrame& Frame)
{
    auto& Step = Frame.Step;
    auto& FrameShapes = Frame.FrameShapes;
    auto& StartShapes = Frame.StartShapes;
    auto& Shapes = Frame.Shapes;
    auto& Poses = Frame.Poses;
    auto& Targets = Frame.Targets;
    auto& RootAccelerations = Frame.RootAccelerations;
    auto& bPlanar = Frame.bPlanar;
    auto& bSpring = Frame.bSpring;
    auto& PlaneNormal = Frame.PlaneNormal;
    auto& ContactPlaneNormal = Frame.ContactPlaneNormal;
    auto& Scale = Frame.Scale;
    auto& PreviousUpdate = Frame.PreviousUpdate;
    auto ReflectDirection = [&](FVector V)
    {
        return Frame.World.GetRotation().RotateVector(Frame.World.GetRotation().UnrotateVector(V) * Frame.Signs);
    };
    StepTime+=Step;
    SimTime += Step;
    const double VelocityWeight=StabilizationSeconds>0 ? FMath::Min(1.,SimTime/StabilizationSeconds) : 1.;
    const double Fraction=FrameTime>PreviousUpdate?FMath::Clamp((StepTime-PreviousUpdate)/(FrameTime-PreviousUpdate),0.,1.):1.;
    for (int32 Index = 0; Index < Particles.Num(); ++Index)
    {
        const FParticle& Root = Particles[Index];
        if (Root.Root != Index) continue;
        const FQuat Rotation = FQuat::Slerp(Root.LastTargetRotation, Poses[Index].GetRotation(), Fraction);
        const FVector WorldAcceleration = WindAcceleration + (bSpring ? FVector::ZeroVector :
            GravityAcceleration(Rotation * Root.InitialRotation.Inverse()));
        RootAccelerations[Index] = bPlanar ?
            FVector::VectorPlaneProject(ReflectDirection(WorldAcceleration), PlaneNormal) : WorldAcceleration;
    }
    for(int32 J=0;J<Shapes.Num();++J)
    {
        const auto& A=StartShapes[J]; const auto& B=FrameShapes[J];
        auto& Shape=Shapes[J];
        Shape.Rotation=FQuat::Slerp(A.Rotation,B.Rotation,Fraction);
        Shape.A=FMath::Lerp(A.A,B.A,Fraction); Shape.B=FMath::Lerp(A.B,B.B,Fraction);
        // A live collider edit may change its local axis between evaluations.
        Shape.Normal=Shape.Rotation.RotateVector(B.Rotation.UnrotateVector(B.Normal));
    }
    for (int32 I=0; I<Particles.Num(); ++I)
    {
        FParticle& P = Particles[I];
        const FVector Goal = FMath::Lerp(P.LastTarget,Poses[I].GetLocation(),Fraction);
        Targets[I] = P.SimTarget = Goal;
        P.StepStart=P.Position;
        if (!bEdgeContacts) P.ContactNormal=FVector::ZeroVector;
        const bool bRoot = P.Parent==INDEX_NONE;
        if (bRoot && !bSpring)
        {
            P.Previous = P.Position = Goal;
            continue;
        }
        const double Drag = DampingVelocityScale(P.Depth, Step);
        FVector Next = P.Position + (P.Position-P.Previous)*(Drag*VelocityWeight) + RootAccelerations[P.Root]*Step*Step;
        P.Previous = P.Position;
        if (!bSpring) { P.Position=Next; continue; }
        if (!bRoot)
        {
            const FVector Link = Goal-Targets[P.Parent];
            const FVector Anchor = Particles[P.Parent].Position;
            const FVector Rest = Link.GetSafeNormal();
            const FVector Candidate = FMath::Lerp(Next-Anchor, Link, FMath::Clamp(AngleRestoration*RestorationByDepth.GetRichCurveConst()->Eval(P.Depth,1.f),0.f,1.f));
            const FVector Dir = Candidate.GetSafeNormal(UE_SMALL_NUMBER, Rest);
            const FQuat Swing = FQuat::FindBetweenNormals(Rest,Dir);
            const double Angle = Swing.GetAngle();
            const double MaxAngle = FMath::DegreesToRadians(FMath::Clamp(AngleLimit*LimitByDepth.GetRichCurveConst()->Eval(P.Depth,1.f),0.f,180.f));
            const FQuat Limited = Angle>MaxAngle && Angle>UE_SMALL_NUMBER ? FQuat::Slerp(FQuat::Identity,Swing,MaxAngle/Angle) : Swing;
            Next = Link.IsNearlyZero() ? Anchor : Anchor+Limited.RotateVector(Link);
        }
        if (!bSpring || P.bSpringCollision)
        {
            for (const FUCSContactShape& Shape : Shapes)
            {
                const FVector Pushed = PushOutside(Shape, Next, Scale*ParticleRadius*FMath::Max(0.f,RadiusByDepth.GetRichCurveConst()->Eval(P.Depth,1.f)));
                if (!Pushed.Equals(Next)) P.Previous = FMath::Lerp(P.Previous,Pushed,FMath::Clamp(Friction,0.f,1.f));
                Next = Pushed;
            }
        }
        if (bRoot)
        {
            const FVector Normal = Poses[I].GetRotation().RotateVector(SpringNormalAxis.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector));
            const double EffectiveSpring = SpringPower*(1.+0.6*SpringNoise*FMath::Sin(SimTime*2.+I));
            Next = Goal + SpringOffset(Next-Goal,Normal,Scale*SpringLimit,NormalLimitRatio)*(1.-FMath::Clamp(EffectiveSpring,0.,1.));
        }
        P.Position = Next;
    }
    if (!bSpring)
    {
        auto ApplyContacts=[&]()
        {
            if (Shapes.IsEmpty()) return;
            if (!bEdgeContacts)
            {
                for (FParticle& P : Particles)
                {
                    if (P.Parent==INDEX_NONE) continue;
                    const double Radius=FMath::Max(0.01,Scale*ParticleRadius*RadiusByDepth.GetRichCurveConst()->Eval(P.Depth,1.f));
                    FVector Delta=FVector::ZeroVector, HitNormal=FVector::ZeroVector, NearNormal=FVector::ZeroVector;
                    double MinGap=Radius;
                    int32 Hits=0;
                    for (int32 J=0;J<Shapes.Num();++J)
                    {
                        const auto& Shape=Shapes[J];
                        const auto& Old=PreviousShapes[J];
                        const bool Capsule=Shape.Type==EUCSColliderType::Capsule;
                        const double T=Capsule?SegmentRatio(Old.A,Old.B,P.Position):0.;
                        const FVector From=FMath::Lerp(Old.A,Old.B,T), To=FMath::Lerp(Shape.A,Shape.B,T);
                        FVector N=Shape.Normal;
                        double Gap;
                        if (Shape.Type==EUCSColliderType::Plane) Gap=(P.Position-To).Dot(N)-Radius;
                        else
                        {
                            N=(P.Position-From).GetSafeNormal(UE_SMALL_NUMBER,Shape.Normal);
                            if (Capsule) N=(Shape.Rotation*Old.Rotation.Inverse()).RotateVector(N);
                            Gap=(P.Position-To).Dot(N)-Radius-FMath::Lerp(Shape.Radius,Shape.EndRadius,T);
                        }
                        if (Gap<=0.) {Delta-=Gap*N; HitNormal+=N; ++Hits;}
                        if (Gap<=Radius) {MinGap=FMath::Min(MinGap,Gap); NearNormal+=N;}
                    }
                    if (Hits) P.Position+=Delta*(FMath::Min(1.,HitNormal.Length()/Hits)/Hits);
                    if (!NearNormal.IsNearlyZero())
                    {
                        P.ContactWeight=FMath::Max(P.ContactWeight,1.-FMath::Clamp(MinGap/Radius,0.,1.));
                        P.ContactNormal=NearNormal.GetSafeNormal();
                    }
                }
                return;
            }
            TArray<FVector,TInlineAllocator<64>> Delta;
            TArray<int32,TInlineAllocator<64>> Votes;
            TArray<FVector,TInlineAllocator<64>> ContactNormals;
            ContactNormals.Init(FVector::ZeroVector,Particles.Num());
            Delta.Init(FVector::ZeroVector,Particles.Num());
            Votes.Init(0,Particles.Num());
            auto Radius=[&](int32 I)
            {
                return Scale*ParticleRadius*FMath::Max(0.f,RadiusByDepth.GetRichCurveConst()->Eval(Particles[I].Depth,1.f));
            };
            auto ResolveEdge=[&](int32 I,int32 J)
            {
                FVector SumI=FVector::ZeroVector, SumJ=FVector::ZeroVector, Normals=FVector::ZeroVector;
                int32 Hits=0;
                const double RI=Radius(I), RJ=Radius(J);
                const double ContactRange=0.5*(RI+RJ);
                double Strength=0.;
                FVector NearNormals=FVector::ZeroVector;
                for (int32 JShape=0; JShape<Shapes.Num(); ++JShape)
                {
                    const auto& Shape=Shapes[JShape];
                    FEdgePush Push;
                    const double Gap=EdgeSeparation(PreviousShapes[JShape],Shape,Particles[I].Position,
                        Particles[J].Position,RI,RJ,Push,Particles[I].Parent!=INDEX_NONE,Particles[J].Parent!=INDEX_NONE);
                    if (Gap<=ContactRange && ContactRange>UE_SMALL_NUMBER)
                    {
                        Strength=FMath::Max(Strength,1.-FMath::Clamp(Gap/ContactRange,0.,1.));
                        NearNormals+=Push.Normal;
                    }
                    if (Gap>=0.) continue;
                    SumI+=Push.First; SumJ+=Push.Second; Normals+=Push.Normal; ++Hits;
                }
                if (Strength>0.)
                {
                    const FVector ContactNormal=NearNormals.GetSafeNormal();
                    for (int32 Index : {I,J})
                    {
                        FParticle& P=Particles[Index];
                        if (P.Parent==INDEX_NONE) continue;
                        // The reference edge job takes the integer part before the fixed-point maximum.
                        P.ContactWeight=FMath::Max(P.ContactWeight,FMath::FloorToDouble(Strength));
                        ContactNormals[Index]+=ContactNormal;
                    }
                }
                if (!Hits) return;
                const double Weight=FMath::Min(1.,Normals.Length()/Hits)/Hits;
                // Edge jobs aggregate corrections in integer millionths of a metre.
                auto Fixed=[](const FVector& V) {
                    return FVector(FMath::TruncToDouble(V.X*10000.),FMath::TruncToDouble(V.Y*10000.),FMath::TruncToDouble(V.Z*10000.))*.0001;
                };
                Delta[I]+=Fixed(SumI*Weight); Delta[J]+=Fixed(SumJ*Weight);
                ++Votes[I]; ++Votes[J];
            };
            for (int32 I=0; I<Particles.Num(); ++I)
                if (Particles[I].Parent!=INDEX_NONE) ResolveEdge(Particles[I].Parent,I);
            for (const FCrossLink& Link : Links) ResolveEdge(Link.A,Link.B);
            for (int32 I=0; I<Particles.Num(); ++I)
            {
                if (Votes[I] && Particles[I].Parent!=INDEX_NONE) Particles[I].Position+=Delta[I]/Votes[I];
                if (!ContactNormals[I].IsNearlyZero()) Particles[I].ContactNormal=ContactNormals[I].GetSafeNormal();
            }
        };
        SolveClothLinks(Targets,Step,ApplyContacts);
    }
    if (!bSpring)
    {
        const double StickSpeed=100.*Scale*Friction;
        for (FParticle& P : Particles)
        {
            const FVector N=P.ContactNormal.GetSafeNormal();
            if (!N.IsNearlyZero() && P.ContactWeight>1.e-8 && Friction>0.f)
            {
                const FVector Tangent=FVector::VectorPlaneProject(P.Position-P.StepStart,N);
                const double Speed=Tangent.Length()/Step;
                const double Change=Speed<StickSpeed ? 0.04 : -FMath::Max((Speed-StickSpeed)/20.,0.05);
                P.StaticFriction=FMath::Clamp(P.StaticFriction+Change,0.,1.);
                P.Position-=Tangent*P.StaticFriction;
                P.Previous-=Tangent*P.StaticFriction;
                const FVector Travel=P.Position-P.Previous;
                const double Align=0.5+0.5*FVector::DotProduct(N,Travel.GetSafeNormal());
                P.Previous+=Travel*((1.-FMath::Square(Align))*FMath::Clamp(Friction*P.ContactWeight,0.,1.));
            }
            else P.StaticFriction=FMath::Max(0.,P.StaticFriction-0.05);
            P.ContactWeight*=0.6;
        }
    }
    if (ParticleSpeedLimit>0.f)
    {
        const double MaxTravel=Step*Scale*ParticleSpeedLimit;
        for (FParticle& P : Particles)
            P.Previous=P.Position-(P.Position-P.Previous).GetClampedToMaxSize(MaxTravel);
    }
    if (bPlanar)
        for (FParticle& P : Particles)
        {
            P.Position=P.SimTarget+FVector::VectorPlaneProject(P.Position-P.SimTarget,PlaneNormal);
            P.Previous=P.SimTarget+FVector::VectorPlaneProject(P.Previous-P.SimTarget,PlaneNormal);
        }
    LimitCrossChainDistance(Scale, [&](int32 I) -> FVector& { return Particles[I].Position; });
    if (!bSpring)
    {
        ProjectRemainingContacts(Shapes, Scale, ContactPlaneNormal,
            [&](int32 Index) -> const FVector& { return Particles[Index].Position; },
            [&](int32 Index, const FVector& Delta)
            {
                // Move the integration history with the particle to preserve sliding velocity.
                FParticle& Particle = Particles[Index];
                Particle.Position += Delta;
                Particle.Previous += Delta;
                Particle.StepStart += Delta;
            });
    }
}

void FAnimNode_UCSBones::FinishSimulationStep(const FSimulationFrame& Frame)
{
    PreviousShapes=Frame.Shapes;
    const double VelocityWeight=StabilizationSeconds>0 ? FMath::Min(1.,SimTime/StabilizationSeconds) : 1.;
    if (VelocityWeight<1.)
        for (FParticle& P : Particles) P.Previous=FMath::Lerp(P.Position,P.Previous,VelocityWeight);
}

void FAnimNode_UCSBones::BuildSimulationDisplay(FSimulationFrame& Frame)
{
    auto& Step = Frame.Step;
    auto& Poses = Frame.Poses;
    auto& bPlanar = Frame.bPlanar;
    auto& bSpring = Frame.bSpring;
    auto& PlaneNormal = Frame.PlaneNormal;
    auto& ContactPlaneNormal = Frame.ContactPlaneNormal;
    auto& Scale = Frame.Scale;
    auto& PrevFrame = Frame.PrevFrame;
    auto& Count = Frame.Count;
    auto& FrameShapes = Frame.FrameShapes;
    // A fixed substep can end between display frames. Carry the animated anchor forward
    // so pinned roots stay attached even when a frame runs zero simulation steps.
    auto& Display = Frame.Display;
    Display.Reset();
    const double DisplayWeight=Frame.DisplayWeight=FMath::Clamp((StabilizationSeconds>0 ? FMath::Min(1.,SimTime/StabilizationSeconds) : 1.)*BlendWeight,0.,1.);
    for (int32 I=0; I<Particles.Num(); ++I)
    {
        FParticle& P = Particles[I];
        const FVector Goal = Poses[I].GetLocation();
        const bool bPinned = P.Parent==INDEX_NONE && !bSpring;
        FVector Render = Goal;
        if (!bPinned)
        {
            const double Interval=StepTime+Step-PrevFrame;
            const double T=Interval>UE_KINDA_SMALL_NUMBER?FMath::Clamp(double(FrameTime-PrevFrame)/double(Interval),0.,1.):1.;
            Render=FMath::Lerp(P.LastDisplay,P.Position+(P.Position-P.StepStart),T);
            const FVector RootPos=Poses[P.Root].GetLocation();
            if (P.Parent!=INDEX_NONE)
                Render=RootPos+(Render-RootPos).GetClampedToMaxSize(1.3*FVector::Dist(Goal,RootPos));
            else if (bSpring)
            {
                // Keep the displayed root inside the current, animated ellipsoid.
                const FVector Axis=Poses[I].GetRotation().RotateVector(SpringNormalAxis.GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector));
                Render=Goal+SpringOffset(Render-Goal,Axis,Scale*SpringLimit,NormalLimitRatio);
            }
        }
        if (bPlanar) Render=Goal+FVector::VectorPlaneProject(Render-Goal,PlaneNormal);
        P.LastDisplay=Render;
        Display.Add(FMath::Lerp(Goal,Render,DisplayWeight));
        if (Count)
        {
            P.LastTarget = Goal;
            if (P.Root == I) P.LastTargetRotation = Poses[I].GetRotation();
        }
    }
    // Continue simulating when requested, but never deform the input at zero output weight.
    if (DisplayWeight <= 0.) return;
    LimitCrossChainDistance(Scale, [&](int32 I) -> FVector& { return Display[I]; });
    if (!bSpring && DisplayWeight > 0.)
    {
        // Render extrapolation and the display distance cap can reintroduce overlap.
        ProjectRemainingContacts(FrameShapes, Scale, ContactPlaneNormal,
            [&](int32 Index) -> const FVector& { return Display[Index]; },
            [&](int32 Index, const FVector& Delta) { Display[Index] += Delta * DisplayWeight; });
    }
}

void FAnimNode_UCSBones::ComputeSimulationBoneTransforms(const FSimulationFrame& Frame,
    TArray<FTransform>& OutComponentSpaceTransforms)
{
    OutComponentSpaceTransforms.Reset(Particles.Num());
    auto& World = Frame.World;
    auto& Poses = Frame.Poses;
    auto& Display = Frame.Display;
    auto& DisplayWeight = Frame.DisplayWeight;
    TArray<FVector,TInlineAllocator<64>> ChildRest, ChildSim;
    ChildRest.Init(FVector::ZeroVector,Particles.Num()); ChildSim.Init(FVector::ZeroVector,Particles.Num());
    for (int32 I = 0; I < Particles.Num(); ++I)
    {
        const FParticle& P = Particles[I];
        const FVector Goal = Poses[I].GetLocation();
        if (P.Parent!=INDEX_NONE)
        {
            ChildRest[P.Parent] += (Goal-Poses[P.Parent].GetLocation());
            ChildSim[P.Parent] += (Display[I]-Display[P.Parent]);
        }
    }
    struct FSurfaceFrame
    {
        FVector Normal=FVector::ZeroVector, Tangent=FVector::ZeroVector;
        double Area=0.;
        bool bFast=false, bFastPatch=false, bThin=false, bCollapsed=false;
    };
    const double Dt=Frame.DisplayDt;
    const bool bTrackSurface=Connection==EUCSChainConnection::AutomaticProximity &&
        !Faces.IsEmpty() && DisplayWeight>0. && !Frame.bPlanar && Dt>=0. && Dt<.1;
    TArray<FSurfaceFrame,TInlineAllocator<64>> BindFrames,SimFrames;
    if(Faces.Num())
    {
        BindFrames.SetNum(Particles.Num()); SimFrames.SetNum(Particles.Num());
        if (bTrackSurface && Dt>0.)
        {
            // An adjacent segment moving rapidly relative to its animated bone
            // signals genuine bending (e.g. a collider lifting a fold).
            const double MinDot=FMath::Cos(FMath::DegreesToRadians(FMath::Min(16.,600.*Dt)));
            for (int32 I=0; I<Particles.Num(); ++I)
            {
                auto& P=Particles[I];
                if (P.Parent==INDEX_NONE) continue;
                const FVector Direction=Poses[I].GetRotation().UnrotateVector(
                    (Display[I]-Display[P.Parent]).GetSafeNormal());
                SimFrames[I].bFast=Direction.Dot(FVector(P.Surface.Direction))<MinDot;
                P.Surface.Direction=FVector3f(Direction);
            }
        }
        for(const FIntVector& F:Faces)
        {
            const FVector2D UV1=SurfaceUV[F.Y]-SurfaceUV[F.X],UV2=SurfaceUV[F.Z]-SurfaceUV[F.X];
            const double Area=UV1.X*UV2.Y-UV1.Y*UV2.X;
            auto SurfaceFrame=[&](FVector A,FVector B,FVector C)
            {
                FSurfaceFrame Basis;
                const FVector Cross=FVector::CrossProduct(B-A,C-A);
                Basis.Area=Cross.Size();
                Basis.Normal=Cross.GetSafeNormal();
                Basis.Tangent=((B-A)*UV2.Y-(C-A)*UV1.Y).GetSafeNormal()*(Area<0?-1.:1.);
                return Basis;
            };
            const auto Rest=SurfaceFrame(Poses[F.X].GetLocation(),Poses[F.Y].GetLocation(),Poses[F.Z].GetLocation());
            const auto Now=SurfaceFrame(Display[F.X],Display[F.Y],Display[F.Z]);
            // A narrow triangle can collapse and flip its unit normal between
            // samples while the joints move smoothly. Reduce its influence on
            // both frames together; never constrain the motion of the bones.
            const double Confidence=Connection==EUCSChainConnection::AutomaticProximity ?
                FMath::SmoothStep(0.,1.,Now.Area/FMath::Max(Rest.Area,UE_SMALL_NUMBER)) : 1.;
            const bool bThin=Rest.Area>UE_SMALL_NUMBER && Now.Area<.30*Rest.Area;
            const bool bFast=SimFrames[F.X].bFast || SimFrames[F.Y].bFast || SimFrames[F.Z].bFast;
            for(int32 I:{F.X,F.Y,F.Z})
            {
                SimFrames[I].bFastPatch|=bFast;
                SimFrames[I].bThin|=bThin;
                SimFrames[I].bCollapsed|=bThin && Now.Area<.25*Rest.Area;
                const double SignN=(BindFrames[I].Normal.Dot(Rest.Normal)<0)?-1.:1.;
                const double SignT=(BindFrames[I].Tangent.Dot(Rest.Tangent)<0)?-1.:1.;
                BindFrames[I].Normal+=Confidence*SignN*Rest.Normal;
                SimFrames[I].Normal+=Confidence*SignN*Now.Normal;
                BindFrames[I].Tangent+=Confidence*SignT*Rest.Tangent;
                SimFrames[I].Tangent+=Confidence*SignT*Now.Tangent;
                SimFrames[I].Area+=Confidence;
            }
        }
    }
    TArray<FQuat,TInlineAllocator<64>> InheritedSwing;
    InheritedSwing.Init(FQuat::Identity,Particles.Num());
    for (int32 I=0; I<Particles.Num(); ++I)
    {
        const FParticle& P=Particles[I];
        FQuat Incoming=FQuat::Identity;
        if (P.Parent!=INDEX_NONE)
        {
            const FQuat Parent=InheritedSwing[P.Parent];
            const FVector Target=Parent.RotateVector(Poses[I].GetLocation()-Poses[P.Parent].GetLocation());
            const FVector Actual=Display[I]-Display[P.Parent];
            Incoming=Target.IsNearlyZero()||Actual.IsNearlyZero()?Parent:FQuat::FindBetweenVectors(Target,Actual)*Parent;
        }
        InheritedSwing[I]=Incoming;
        const FVector Expected=Incoming.RotateVector(ChildRest[I]);
        const FQuat ToChildren=Expected.IsNearlyZero() || ChildSim[I].IsNearlyZero()?FQuat::Identity:FQuat::FindBetweenVectors(Expected,ChildSim[I]);
        const double Mix=P.Parent==INDEX_NONE?RootRotation:RotationInterpolation;
        FQuat Delta=FQuat::Slerp(FQuat::Identity,FQuat::Slerp(FQuat::Identity,ToChildren,Mix)*Incoming,DisplayWeight);
        if (BindFrames.IsValidIndex(I) && !BindFrames[I].Normal.IsNearlyZero() && !SimFrames[I].Normal.IsNearlyZero())
        {
            const FQuat RefFrame=FRotationMatrix::MakeFromZX(BindFrames[I].Normal,BindFrames[I].Tangent).ToQuat();
            const FQuat NewFrame=FRotationMatrix::MakeFromZX(SimFrames[I].Normal,SimFrames[I].Tangent).ToQuat();
            const FQuat SurfaceDelta=NewFrame*RefFrame.Inverse();
            Delta=SimFrames[I].Area>=1. ? SurfaceDelta :
                FQuat::Slerp(Delta,SurfaceDelta,SimFrames[I].Area);
        }
        auto& History=Particles[I].Surface;
        if (bTrackSurface && P.Parent!=INDEX_NONE)
        {
            const FQuat Input=Poses[I].GetRotation();
            const auto& Face=SimFrames[I];
            const FVector Segment=Poses[I].GetLocation()-Poses[P.Parent].GetLocation();
            const bool bRisk=(Face.bThin || History.bThin) && !Face.bFastPatch &&
                !Face.Normal.IsNearlyZero() && !BindFrames[I].Normal.IsNearlyZero();
            if (Dt>0.)
            {
                const FQuat Local=Input.Inverse()*Delta*Input;
                if ((bRisk || History.Remaining>0.f) && History.Raw.SizeSquared()>0.f)
                {
                    // Project the change onto the incoming bone axis (swing/twist
                    // decomposition). The sign of a quaternion is immaterial.
                    const FVector Axis=Input.UnrotateVector(Segment.GetSafeNormal());
                    const FQuat Step=FQuat(History.Raw).GetNormalized().Inverse()*Local;
                    const double Along=FVector(Step.X,Step.Y,Step.Z).Dot(Axis);
                    const double LengthSq=Along*Along+Step.W*Step.W;
                    // Require more than a quarter turn on a collapsed face. During
                    // recovery or milder compression only catch near-reversals.
                    // cos^2(45/2) = sin^2(135/2) in degrees.
                    constexpr double CosHalfSwingSq=.853553391;
                    const double TwistThreshold=Face.bCollapsed ? .5 : CosHalfSwingSq;
                    const bool bFlip=bRisk && LengthSq>CosHalfSwingSq && Along*Along>TwistThreshold*LengthSq;
                    History.Remaining=bFlip ? .2f : FMath::Max(0.f,History.Remaining-float(Dt));
                    if (History.Remaining>0.f && LengthSq>UE_SMALL_NUMBER && !Axis.IsNearlyZero())
                    {
                        const double Error=FMath::UnwindRadians(double(History.Twist)-2.*FMath::Atan2(Along,Step.W));
                        // Release the correction over a bounded time. Small twists
                        // immediately return to the unmodified surface orientation.
                        const double Amount=FMath::Max(0.,FMath::Abs(Error)*FMath::Exp(-10.*Dt)
                            -FMath::DegreesToRadians(270.*Dt));
                        History.Twist=float(FMath::Sign(Error)*FMath::Min(Amount,
                            FMath::DegreesToRadians(1200.*History.Remaining)));
                    }
                    else History.Twist=0.f;
                    if (History.Twist==0.f) History.Remaining=0.f;
                }
                History.Raw=FQuat4f(Local);
                History.bThin=Face.bThin;
            }
            // Right multiplication preserves the longitudinal axis exactly.
            if (History.Twist!=0.f && !Segment.IsNearlyZero())
                Delta=Delta*FQuat(Segment.GetSafeNormal(),double(History.Twist));
        }
        else if (History.Raw.SizeSquared()>0.f) History=FSurfaceHistory{};
        FTransform Solved = Poses[I];
        Solved.SetLocation(Display[I]); Solved.SetRotation((Delta*Solved.GetRotation()).GetNormalized());
        OutComponentSpaceTransforms.Add(Solved.GetRelativeTransform(World));
    }
}

void FAnimNode_UCSBones::WriteSimulationPose(FComponentSpacePoseContext& Output, const FSimulationFrame& Frame,
    TArray<FBoneTransform>& Out)
{
    TArray<FTransform> Solved;
    ComputeSimulationBoneTransforms(Frame, Solved);
    const auto& Display = Frame.Display;
    for (int32 I = 0; I < Particles.Num(); ++I)
    {
        const FParticle& P = Particles[I];
        if (bDrawBones)
        {
            Output.AnimInstanceProxy->AnimDrawDebugSphere(Display[I],0.6f,6,P.Parent==INDEX_NONE?FColor::Orange:FColor::Green);
            if (P.Parent!=INDEX_NONE) Output.AnimInstanceProxy->AnimDrawDebugLine(Display[P.Parent],Display[I],FColor::Cyan);
        }
        Out.Emplace(P.Bone, Solved[I]);
    }
    WrapSimulationClock();
}

void FAnimNode_UCSBones::WrapSimulationClock()
{
    if (FrameTime>7200.f) { FrameTime-=3600.f; StepTime-=3600.f; LastUpdateTime-=3600.f; }
}

#if WITH_EDITOR
void FAnimNode_UCSBones::CollectSimulatedBoneNames(const FBoneContainer& Bones, TSet<FName>& OutBoneNames) const
{
    if (!Bones.IsValid()) return;
    const FReferenceSkeleton& RefSkeleton = Bones.GetReferenceSkeleton();
    for (const FParticle& P : Particles)
    {
        if (!P.Bone.IsValid()) continue;
        const FMeshPoseBoneIndex MeshIdx = Bones.MakeMeshPoseIndex(P.Bone);
        if (MeshIdx.IsValid() && RefSkeleton.IsValidIndex(MeshIdx.GetInt()))
        {
            OutBoneNames.Add(RefSkeleton.GetBoneName(MeshIdx.GetInt()));
        }
    }
}
#endif


