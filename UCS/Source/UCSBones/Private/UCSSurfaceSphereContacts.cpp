// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSSurfaceSimulation.h"
#include "UCSContactGeometry.h"
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/UnrealMathUtility.h"

namespace UCSMesh
{
namespace
{
using namespace ContactGeometry;

struct FSegmentTrianglePair
{
    float S;
    V Weights;
};

struct FTriangleAxisProjection
{
    V Start, Slope, Normal;
    float Lo=0.f, Hi=1.f;
};

bool ClipToPositive(float Start,float Slope,float& Lo,float& Hi)
{
    if (Slope>0.f) Lo=FMath::Max(Lo,-Start/Slope);
    else if (Slope<0.f) Hi=FMath::Min(Hi,-Start/Slope);
    else if (Start<0.f) return false;
    return Lo<=Hi;
}

bool ProjectAxisToTriangle(V A,V B,V P,V Q,V R,FTriangleAxisProjection& Projection)
{
    const V PQ=Q-P, PR=R-P;
    Projection.Normal=PQ^PR;
    const float NormalSquared=Projection.Normal.SizeSquared();
    if (NormalSquared<=1.e-12f) return false;
    auto PlaneWeights=[&](V Point)
    {
        const V Offset=Point-P;
        const float U=((Offset^PR)|Projection.Normal)/NormalSquared;
        const float W=((PQ^Offset)|Projection.Normal)/NormalSquared;
        return V(1.f-U-W,U,W);
    };
    Projection.Start=PlaneWeights(A);
    Projection.Slope=PlaneWeights(B)-Projection.Start;
    // Clip the projected axis to the three barycentric half-planes.
    for (int32 Corner=0; Corner<3; ++Corner)
        if (!ClipToPositive(Projection.Start[Corner],Projection.Slope[Corner],Projection.Lo,Projection.Hi))
            return false;
    return true;
}

FSegmentTrianglePair ClosestSegmentTriangle(V A,V B,V P,V Q,V R)
{
    if (A==B) return {0.f,TriangleWeights(A,P,Q,R)};
    FSegmentTrianglePair Best{0.f,V(1,0,0)};
    float BestSquared=MAX_flt;
    auto Test=[&](float S,V Weights)
    {
        const float Squared=(WeightedPoint(Weights,P,Q,R)-FMath::Lerp(A,B,S)).SizeSquared();
        if (Squared<BestSquared)
        {
            Best={S,Weights};
            BestSquared=Squared;
        }
    };
    FTriangleAxisProjection Projected;
    if (ProjectAxisToTriangle(A,B,P,Q,R,Projected))
    {
        const float Along=(B-A)|Projected.Normal;
        const float S=Along!=0.f?FMath::Clamp(((P-A)|Projected.Normal)/Along,Projected.Lo,Projected.Hi):
            .5f*(Projected.Lo+Projected.Hi);
        if (S>Projected.Lo && S<Projected.Hi) return {S,Projected.Start+S*Projected.Slope};
        Test(S,Projected.Start+S*Projected.Slope);
    }
    Test(0.f,TriangleWeights(A,P,Q,R));
    Test(1.f,TriangleWeights(B,P,Q,R));
    const V Corners[]={P,Q,R};
    for (int32 Corner=0; Corner<3; ++Corner)
    {
        const int32 Next=(Corner+1)%3;
        const FVector2f ST=SegmentParameters(A,B,Corners[Corner],Corners[Next],1.e-12f);
        V Weights=V::ZeroVector;
        Weights[Corner]=1.f-ST.Y;
        Weights[Next]=ST.Y;
        Test(ST.X,Weights);
    }
    return Best;
}

float PointAxisParameter(V Point,V A,V B,float StartRadius,float EndRadius)
{
    const V Axis=B-A;
    const float Length=Axis.Size();
    if (Length<=1.e-6f) return EndRadius>StartRadius?1.f:0.f;
    const V Direction=Axis/Length, Offset=Point-A;
    const float Along=Offset|Direction;
    const float RadiusDelta=EndRadius-StartRadius;
    if (FMath::Abs(RadiusDelta)>=Length) return RadiusDelta>0.f?1.f:0.f;
    const float Perpendicular=(Offset-Along*Direction).Size();
    const float SlopeMagnitude=FMath::Abs(RadiusDelta);
    const float TaperOffset=RadiusDelta*Perpendicular/FMath::Sqrt((Length-SlopeMagnitude)*(Length+SlopeMagnitude));
    return FMath::Clamp((Along+TaperOffset)/Length,0.f,1.f);
}

FSegmentTrianglePair RefineTaperedPair(V A,V B,float R0,float R1,const V (&Corners)[3],V Radii,
    FSegmentTrianglePair Best)
{
    const V Axis=B-A;
    const float RadiusSlope=R1-R0;
    auto GapAt=[&](float S,V Weights)
    {
        return FMath::Lerp(R0,R1,S)+(Radii|Weights)-
            (WeightedPoint(Weights,Corners[0],Corners[1],Corners[2])-FMath::Lerp(A,B,S)).Size();
    };
    float BestGap=GapAt(Best.S,Best.Weights);
    auto Test=[&](float S,V Weights)
    {
        const float Gap=GapAt(S,Weights);
        if (Gap>BestGap) { Best={S,Weights}; BestGap=Gap; }
    };
    FSegmentTrianglePair Refined=Best;
    for (int32 Iteration=0; Iteration<2; ++Iteration)
    {
        const V Point=WeightedPoint(Refined.Weights,Corners[0],Corners[1],Corners[2]);
        Refined.S=PointAxisParameter(Point,A,B,R0,R1);
        Refined.Weights=TriangleWeights(FMath::Lerp(A,B,Refined.S),Corners[0],Corners[1],Corners[2]);
        Test(Refined.S,Refined.Weights);
    }
    Test(0.f,TriangleWeights(A,Corners[0],Corners[1],Corners[2]));
    Test(1.f,TriangleWeights(B,Corners[0],Corners[1],Corners[2]));
    // The minimum along each projected feature has a closed form. Splitting
    // by vertex, edge and face keeps a wide tapered end from being missed
    // when the nearest point on the centreline lies toward the narrow end.
    for (int32 Corner=0; Corner<3; ++Corner)
    {
        V VertexWeights=V::ZeroVector;
        VertexWeights[Corner]=1.f;
        Test(PointAxisParameter(Corners[Corner],A,B,R0,R1),VertexWeights);
        const int32 Next=(Corner+1)%3;
        const V Edge=Corners[Next]-Corners[Corner];
        const float LengthSquared=Edge.SizeSquared();
        if (LengthSquared<=1.e-12f) continue;
        const V Offset=A-Corners[Corner];
        const float U=(Offset|Edge)/LengthSquared, USlope=(Axis|Edge)/LengthSquared;
        float Lo=0.f, Hi=1.f;
        if (!ClipToPositive(U,USlope,Lo,Hi) || !ClipToPositive(1.f-U,-USlope,Lo,Hi)) continue;
        const V Perpendicular=Offset-U*Edge, Direction=Axis-USlope*Edge;
        const float WeightSlope=USlope*(Radii[Next]-Radii[Corner]);
        const float S=FMath::Clamp(PointAxisParameter(V::ZeroVector,Perpendicular,Perpendicular+Direction,
            0.f,RadiusSlope+WeightSlope),Lo,Hi);
        const float T=FMath::Clamp(U+S*USlope,0.f,1.f);
        V EdgeWeights=V::ZeroVector;
        EdgeWeights[Corner]=1.f-T;
        EdgeWeights[Next]=T;
        Test(S,EdgeWeights);
    }
    FTriangleAxisProjection Projected;
    if (ProjectAxisToTriangle(A,B,Corners[0],Corners[1],Corners[2],Projected))
    {
        Test(Projected.Lo,Projected.Start+Projected.Lo*Projected.Slope);
        Test(Projected.Hi,Projected.Start+Projected.Hi*Projected.Slope);
        const float Along=Axis|Projected.Normal;
        if (Along!=0.f)
        {
            const float S=((Corners[0]-A)|Projected.Normal)/Along;
            if (S>Projected.Lo && S<Projected.Hi) Test(S,Projected.Start+S*Projected.Slope);
        }
    }
    return Best;
}

V SeparationNormal(V Delta,float Distance,V HistoricalDelta,V FaceNormal,V Axis)
{
    if (Distance>1.e-6f) return Delta/Distance;
    Axis=Axis.GetSafeNormal(1.e-12f);
    V Normal=V::VectorPlaneProject(HistoricalDelta,Axis).GetSafeNormal(1.e-12f);
    if (!Normal.IsNearlyZero()) return Normal;
    Normal=V::VectorPlaneProject(FaceNormal,Axis).GetSafeNormal(1.e-12f);
    if (!Normal.IsNearlyZero()) return Normal;
    if (Axis.IsNearlyZero()) return V::UpVector;
    const V Basis=FMath::Abs(Axis.Z)<.9f?V::UpVector:V(1,0,0);
    return (Axis^Basis).GetSafeNormal();
}
}

float FSurfaceSimulation::ProjectColliderSweep(TArrayView<V> Points,TBitArray<>* Dirty,bool bMeasureOnly,
    TConstArrayView<V> MeasurePoints,FVector2f& Residual)
{
    const auto& Samples=SubstepRadii;
    const TConstArrayView<V> Current=bMeasureOnly?MeasurePoints:MakeConstArrayView(Points.GetData(),Points.Num());
    if (Current.IsEmpty()) return FMath::Max(Residual.X,Residual.Y);

    FBox3f ClothBounds(ForceInit);
    float MaxClothRadius=0.f;
    for (int32 Particle=0; Particle<Current.Num(); ++Particle)
    {
        ClothBounds+=Current[Particle];
        MaxClothRadius=FMath::Max(MaxClothRadius,Samples[Particle]);
    }
    ClothBounds=ClothBounds.ExpandBy(MaxClothRadius);
    const bool bMultipleColliders=SubstepColliders.Num()>1;

    const auto ProjectShape=[&](const FSurfaceCollider& Shape,const FBox3f& ColliderBounds,float MaxRadius)
    {
        float MaxPush=0.f;
        const auto Apply=[&](int32 Particle,V Normal,float Push,float Weight)
        {
            V& Point=Points[Particle];
            Point+=Normal*Push;
            MaxPush=FMath::Max(MaxPush,Push);
            if (bMultipleColliders)
            {
                ClothBounds+=Point-V(MaxClothRadius);
                ClothBounds+=Point+V(MaxClothRadius);
            }
            if (Push>.01f) (*Dirty)[Particle]=true;
            SubstepContactNormals[Particle]+=Normal*Weight;
            SubstepContactNormals[Particle].Normalize();
            Friction[Particle]=FMath::Max(Friction[Particle],FMath::Min(1.f,Weight));
        };
        const V Axis=Shape.B-Shape.A;
        const bool bSphere=Shape.A==Shape.B && Shape.R0==Shape.R1;
        const V Min=ColliderBounds.Min, Max=ColliderBounds.Max;
        for (int32 Particle=0; Particle<Current.Num(); ++Particle)
        {
            if (Fixed[Particle]) continue;
            const V Point=Current[Particle];
            const float Radius=Samples[Particle];
            if (Point.X<Min.X-Radius || Point.X>Max.X+Radius ||
                Point.Y<Min.Y-Radius || Point.Y>Max.Y+Radius ||
                Point.Z<Min.Z-Radius || Point.Z>Max.Z+Radius) continue;
            const float S=bSphere?0.f:PointAxisParameter(Point,Shape.A,Shape.B,Shape.R0,Shape.R1);
            const V Delta=Point-FMath::Lerp(Shape.A,Shape.B,S);
            const float Distance=Delta.Size();
            const float Gap=FMath::Lerp(Shape.R0,Shape.R1,S)+Radius-Distance;
            Residual.X=FMath::Max(Residual.X,Gap);
            if (!bMeasureOnly && Gap>.001f)
            {
                const V History=PhysicalPosition[Particle]-FMath::Lerp(Shape.OldA,Shape.OldB,S);
                Apply(Particle,SeparationNormal(Delta,Distance,History,V::ZeroVector,Axis),Gap,1.f);
            }
        }
        for (const FIntVector& Face : Triangles)
        {
            if (!bMeasureOnly && Fixed[Face.X] && Fixed[Face.Y] && Fixed[Face.Z]) continue;
            const V P=Current[Face.X], Q=Current[Face.Y], R=Current[Face.Z];
            const V Radii(Samples[Face.X],Samples[Face.Y],Samples[Face.Z]);
            const float ClothRadius=Radii.GetMax();
            if (FMath::Max3(P.X,Q.X,R.X)+ClothRadius<Min.X || FMath::Min3(P.X,Q.X,R.X)-ClothRadius>Max.X ||
                FMath::Max3(P.Y,Q.Y,R.Y)+ClothRadius<Min.Y || FMath::Min3(P.Y,Q.Y,R.Y)-ClothRadius>Max.Y ||
                FMath::Max3(P.Z,Q.Z,R.Z)+ClothRadius<Min.Z || FMath::Min3(P.Z,Q.Z,R.Z)-ClothRadius>Max.Z) continue;
            FSegmentTrianglePair Pair=ClosestSegmentTriangle(Shape.A,Shape.B,P,Q,R);
            if (Shape.R0!=Shape.R1)
            {
                const V Corners[]={P,Q,R};
                Pair=RefineTaperedPair(Shape.A,Shape.B,Shape.R0,Shape.R1,Corners,Radii,Pair);
            }
            V W=Pair.Weights.ComponentMax(V::ZeroVector);
            W/=W.X+W.Y+W.Z;
            for (int32 Corner=1; Corner<3; ++Corner)
                for (int32 Earlier=0; Earlier<Corner; ++Earlier)
                    if (Face[Corner]==Face[Earlier]) { W[Earlier]+=W[Corner]; W[Corner]=0.f; break; }
            const V Delta=WeightedPoint(W,P,Q,R)-FMath::Lerp(Shape.A,Shape.B,Pair.S);
            const float Distance=Delta.Size();
            const float Gap=FMath::Lerp(Shape.R0,Shape.R1,Pair.S)+
                (W|Radii)-Distance;
            if (Gap<=.001f) continue;
            if (bMeasureOnly) { Residual.Y=FMath::Max(Residual.Y,Gap); continue; }
            V InvMass=V::ZeroVector;
            float Sum=0.f;
            for (int32 Corner=0; Corner<3; ++Corner)
            {
                const int32 Particle=Face[Corner];
                InvMass[Corner]=Fixed[Particle]?0.f:1.f/(1.f+3.f*Friction[Particle]+5.f*FMath::Square(1.f-Depth[Particle]));
                Sum+=InvMass[Corner]*FMath::Square(W[Corner]);
            }
            if (Sum<1.e-8f) continue;
            Residual.Y=FMath::Max(Residual.Y,Gap);
            V History=V::ZeroVector;
            if (Distance<=1.e-6f)
            {
                const V OldP=PhysicalPosition[Face.X], OldQ=PhysicalPosition[Face.Y], OldR=PhysicalPosition[Face.Z];
                const auto Previous=ClosestSegmentTriangle(Shape.OldA,Shape.OldB,OldP,OldQ,OldR);
                History=WeightedPoint(Previous.Weights,OldP,OldQ,OldR)-FMath::Lerp(Shape.OldA,Shape.OldB,Previous.S);
            }
            V Normal=Distance>1.e-6f?Delta/Distance:History.GetSafeNormal(1.e-12f);
            if (Normal.IsNearlyZero()) Normal=((Q-P)^(R-P)).GetSafeNormal(1.e-12f);
            if (Normal.IsNearlyZero()) Normal=SeparationNormal(Delta,Distance,History,V::ZeroVector,Axis);
            for (int32 Corner=0; Corner<3; ++Corner)
                if (InvMass[Corner]>0.f && W[Corner]>0.f)
                {
                    const float Push=FMath::Min(Gap*InvMass[Corner]*W[Corner]/Sum,MaxRadius+ClothRadius);
                    Apply(Face[Corner],Normal,Push,W[Corner]);
                }
        }
        return MaxPush;
    };

    // Keep settled shapes asleep until a different shape moves the cloth.
    TArray<int32,TInlineAllocator<8>> SettledAt;
    if (!bMeasureOnly) SettledAt.Init(INDEX_NONE,SubstepColliders.Num());
    int32 PositionRevision=0;
    const int32 MaxSweeps=bMeasureOnly?1:4;
    for (int32 Sweep=0; Sweep<MaxSweeps; ++Sweep)
    {
        if (Sweep) Residual=FVector2f::ZeroVector;
        for (int32 ShapeIndex=0; ShapeIndex<SubstepColliders.Num(); ++ShapeIndex)
        {
            if (!bMeasureOnly && SettledAt[ShapeIndex]==PositionRevision) continue;
            const FSurfaceCollider& Shape=SubstepColliders[ShapeIndex];
            const float MaxRadius=FMath::Max(Shape.R0,Shape.R1);
            const FBox3f ColliderBounds(Shape.A.ComponentMin(Shape.B)-V(MaxRadius),Shape.A.ComponentMax(Shape.B)+V(MaxRadius));
            const float Push=ColliderBounds.Intersect(ClothBounds)?ProjectShape(Shape,ColliderBounds,MaxRadius):0.f;
            if (!bMeasureOnly)
            {
                PositionRevision+=Push>0.f?1:0;
                SettledAt[ShapeIndex]=Push>.001f?INDEX_NONE:PositionRevision;
            }
        }
        if (FMath::Max(Residual.X,Residual.Y)<=.001f) break;
    }
    return FMath::Max(Residual.X,Residual.Y);
}

void FSurfaceSimulation::RecordColliderSurfaceContacts(int32 Stage,TConstArrayView<V> Points)
{
#if WITH_EDITOR
    if (SubstepColliders.IsEmpty()) return;
    FVector2f Residual=FVector2f::ZeroVector;
    ProjectColliderSweep({},nullptr,true,Points,Residual);
    SphereVertexPenetration[Stage]=FMath::Max(SphereVertexPenetration[Stage],Residual.X);
    SphereFacePenetration[Stage]=FMath::Max(SphereFacePenetration[Stage],Residual.Y);
#endif
}

void FSurfaceSimulation::ProjectColliderSurfaceContacts(TArrayView<V> Points,TBitArray<>& OutDirtyParticles)
{
    OutDirtyParticles.Init(false,Points.Num());
    if (SubstepColliders.IsEmpty()) return;
    StaticProjectionStart.Reset();
    StaticProjectionStart.Append(Points.GetData(),Points.Num());
    FVector2f Residual=FVector2f::ZeroVector;
    ProjectColliderSweep(Points,&OutDirtyParticles,false,{},Residual);
    for (int32 Particle=0; Particle<Points.Num(); ++Particle)
        if (!Fixed[Particle] && (Points[Particle]-StaticProjectionStart[Particle]).SizeSquared()>FMath::Square(.01f))
            OutDirtyParticles[Particle]=true;
}
} // namespace UCSMesh
