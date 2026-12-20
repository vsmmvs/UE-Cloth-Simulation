// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMultiTeamContacts.h"
#include "UCSContactGeometry.h"
#include "UCSPrimitiveSort.h"
#include "Async/ParallelFor.h"
#include "HAL/UnrealMemory.h"
#include "Math/Float16.h"
#include "Math/UnrealMathUtility.h"

namespace UCSMesh
{
using V = FVector3f;

namespace
{
constexpr float GridSnapshotDistance=2.e-3f; // 0.2 cm in solver metres.
constexpr float GridSnapshotDistanceSquared=GridSnapshotDistance*GridSnapshotDistance;
constexpr float StaticDirtyDistanceSquared=FMath::Square(5.e-4f); // (0.05 cm) squared.
constexpr int32 ContactsPerShard=1024;
constexpr int32 MaxRelaxShards=16;

FORCEINLINE bool PointOutsideAxis(float Point,float A,float B,float C,float Thickness)
{
    return Point<FMath::Min3(A,B,C)-Thickness || Point>FMath::Max3(A,B,C)+Thickness;
}

FORCEINLINE bool SegmentsOutsideAxis(float A,float B,float C,float D,float Thickness)
{
    return FMath::Max(A,B)+Thickness<FMath::Min(C,D) || FMath::Min(A,B)-Thickness>FMath::Max(C,D);
}

V ContactMetres(V Point) { return V(-Point.X, Point.Z, Point.Y)*.01f; }
V ContactCentimetres(V Point) { return V(-Point.X, Point.Z, Point.Y)*100.f; }

struct FCellRange
{
    FIntVector Min, Max;

    bool Contains(const FIntVector& Key) const
    {
        return Key.X>=Min.X && Key.X<=Max.X && Key.Y>=Min.Y && Key.Y<=Max.Y && Key.Z>=Min.Z && Key.Z<=Max.Z;
    }

    double Volume() const
    {
        return (double(Max.X)-Min.X+1)*(double(Max.Y)-Min.Y+1)*(double(Max.Z)-Min.Z+1);
    }

    template<typename F> void Visit(F&& Visitor) const
    {
        for (int64 X=Min.X; X<=Max.X; ++X)
            for (int64 Y=Min.Y; Y<=Max.Y; ++Y)
                for (int64 Z=Min.Z; Z<=Max.Z; ++Z)
                    Visitor(FIntVector(int32(X),int32(Y),int32(Z)));
    }
};

float RadiusAt(const float (&Thickness)[16],float Depth)
{
    constexpr float Interval=1.f/15.f;
    const float Time=FMath::Clamp(Depth,0.f,1.f);
    const int32 Sample=FMath::FloorToInt(Time*15.f);
    return FMath::Lerp(Thickness[Sample],Thickness[FMath::Min(Sample+1,15)],(Time-Sample*Interval)/Interval);
}

bool HasSharedVertex(FIntPoint Edge,FIntVector Face)
{
    return Edge.X==Face.X || Edge.X==Face.Y || Edge.X==Face.Z ||
        Edge.Y==Face.X || Edge.Y==Face.Y || Edge.Y==Face.Z;
}
}

FIntVector FMultiTeamContactSolver::FGrid::Cell(V Point) const
{
    return FIntVector(FMath::FloorToInt(Point.X/CellSize),FMath::FloorToInt(Point.Y/CellSize),
                      FMath::FloorToInt(Point.Z/CellSize));
}

void FMultiTeamContactSolver::FGrid::Update(int32 Index,const FBox3f& OldBounds,const FBox3f& NewBounds)
{
    auto RangeFor=[&](const FBox3f& Bounds)
    {
        if (bCentreIndexed)
        {
            const FIntVector Center=Cell(Bounds.GetCenter());
            return FCellRange{Center,Center};
        }
        return FCellRange{Cell(Bounds.Min),Cell(Bounds.Max)};
    };
    const FCellRange Before=RangeFor(OldBounds), After=RangeFor(NewBounds);
    if (OldBounds.IsValid && NewBounds.IsValid && Before.Min==After.Min && Before.Max==After.Max) return;
    const bool bWasLarge=OldBounds.IsValid && Before.Volume()>64;
    const bool bIsLarge=NewBounds.IsValid && After.Volume()>64;
    if (bWasLarge && !bIsLarge) Oversized.RemoveSingleSwap(Index,EAllowShrinking::No);
    if (bIsLarge && !bWasLarge) Oversized.Add(Index);
    if (OldBounds.IsValid && !bWasLarge)
        Before.Visit([&](const FIntVector& Key)
        {
            if (NewBounds.IsValid && !bIsLarge && After.Contains(Key)) return;
            auto& Bucket=Cells.FindChecked(Key);
            Bucket.RemoveSingleSwap(Index,EAllowShrinking::No);
            if (Bucket.IsEmpty()) Cells.Remove(Key);
        });
    if (NewBounds.IsValid && !bIsLarge)
        After.Visit([&](const FIntVector& Key)
        {
            if (!OldBounds.IsValid || bWasLarge || !Before.Contains(Key))
                Cells.FindOrAdd(Key).Add(Index);
        });
}

template<typename F>
void FMultiTeamContactSolver::FGrid::Visit(const FBox3f& Bounds,F&& Visitor) const
{
    const FCellRange Range{Cell(Bounds.Min-V(QueryPadding)),Cell(Bounds.Max+V(QueryPadding))};
    for (int32 Index : Oversized) Visitor(Index);
    if (Range.Volume()>Cells.Num())
    {
        for (const auto& Entry : Cells)
            if (Range.Contains(Entry.Key))
                for (int32 Index : Entry.Value) Visitor(Index);
        return;
    }
    Range.Visit([&](const FIntVector& Key)
    {
        if (const auto* Bucket=Cells.Find(Key))
            for (int32 Index : *Bucket) Visitor(Index);
    });
}

void FMultiTeamContactSolver::Reset()
{
    *this=FMultiTeamContactSolver();
}

void FMultiTeamContactSolver::BeginUpdate()
{
    ++Frame;
    bBuilt=false;
}

FBox3f FMultiTeamContactSolver::BoundsFor(const FPrimitive& Primitive) const
{
    const auto& SnapshotNow=bRefreshGrid?GridSnapshotNow:Now;
    const auto& SnapshotOld=bRefreshGrid?GridSnapshotOld:Old;
    FBox3f Bounds(ForceInit);
    for (int32 Corner=0; Corner<Primitive.VertexCount; ++Corner)
    {
        Bounds+=SnapshotOld[Primitive.Id[Corner]];
        Bounds+=SnapshotNow[Primitive.Id[Corner]];
    }
    // Each primitive covers the unsynchronized motion of its own endpoints.
    return Bounds.ExpandBy(Primitive.Thickness+(bRefreshGrid?GridSnapshotDistance:0.f));
}

void FMultiTeamContactSolver::Build(TConstArrayView<FContactTeamInput> Teams)
{
    bBuilt=true;
    Swap(PriorIntersections,CurrentIntersections);
    CurrentIntersections.Reset();
    Candidates.Reset();
    KnownCandidates.Reset();
    InverseMass.SetNumUninitialized(Now.Num());
    if (bRefreshGrid) { GridSnapshotNow=Now; GridSnapshotOld=Old; }
    if (IntersectionFlags.Num()!=Now.Num()) IntersectionFlags.Init(false,Now.Num());
    int32 FaceOffset=0;
    for (int32 TeamIndex=0; TeamIndex<Teams.Num(); ++TeamIndex)
    {
        FTeam& Team=TeamState[TeamIndex];
        const FContactTeamInput& Input=Teams[TeamIndex];
        Team.FaceOffset=FaceOffset;
        FaceOffset+=Team.FaceCount;
        Team.Primitives.Reset();
        Team.Partners.Reset();
        const float Scale=Input.LocalToSolver.GetScale3D().GetAbsMax();
        float EdgeSize=0.f, MaxRadius=0.f;
        auto AddPrimitive=[&](int32 A,int32 B,int32 C,uint8 VertexCount)
        {
            const FIntVector Id(A+Team.Offset,B+Team.Offset,C+Team.Offset);
            float DepthSum=0.f;
            bool bValid=true;
            for (int32 Corner=0; Corner<VertexCount; ++Corner)
            {
                const int32 Particle=Id[Corner]-Team.Offset;
                DepthSum+=Input.Depth[Particle];
                bValid &= (Input.PaintAttributes[Particle]&3)!=0;
            }
            const float Radius=FMath::Max(0.f,RadiusAt(Input.Thickness,DepthSum/VertexCount))*Scale;
            auto& Primitive=Team.Primitives.Add_GetRef({Id,FBox3f(ForceInit),Radius,VertexCount,bValid});
            if (bValid)
            {
                Primitive.Bounds=BoundsFor(Primitive);
                MaxRadius=FMath::Max(MaxRadius,Radius);
                if (VertexCount==2)
                {
                    // A coherent sweep length says nothing about primitive size.
                    if (bRefreshGrid)
                        EdgeSize=FMath::Max3(EdgeSize,(Now[Id.X]-Now[Id.Y]).GetAbsMax(),
                            (Old[Id.X]-Old[Id.Y]).GetAbsMax());
                    else
                        EdgeSize=FMath::Max(EdgeSize,(Primitive.Bounds.GetSize()-V(2.f*Radius)).GetMax());
                    if (A==B && bCentreIndexed) EdgeSize=FMath::Max(EdgeSize,2.f*Radius);
                }
            }
        };
        for (int32 Particle=0; Particle<Team.ParticleCount; ++Particle)
        {
            AddPrimitive(Particle,Particle,Particle,1);
            const float Mass=Input.Fixed[Particle]?100.f:1.f+10.f*Input.Friction[Particle];
            InverseMass[Team.Offset+Particle]=1.f/(Mass+50.f*Input.ClothMass);
        }
        for (const FIntPoint& Edge : Input.ContactEdges) AddPrimitive(Edge.X,Edge.Y,Edge.Y,2);
        for (const FIntVector& Face : Input.Triangles) AddPrimitive(Face.X,Face.Y,Face.Z,3);
        for (FGrid& Grid : Team.Grids)
        {
            Grid.Cells.Reset();
            Grid.Oversized.Reset();
            Grid.bCentreIndexed=bCentreIndexed;
            Grid.QueryPadding=bCentreIndexed?.5f*EdgeSize:0.f;
            Grid.CellSize=bCentreIndexed?FMath::Max(3.f*EdgeSize,1.e-8f):
                FMath::Max3((bRefreshGrid?1.5f:3.f)*EdgeSize,6.f*MaxRadius,1.e-5f);
        }
        for (int32 Index=0; Index<Team.Primitives.Num(); ++Index)
        {
            const FPrimitive& Primitive=Team.Primitives[Index];
            if (Primitive.bValid)
                Team.Grids[Primitive.VertexCount-1].Update(Index,FBox3f(ForceInit),Primitive.Bounds);
        }
        Team.AdjacencyOffsets.Init(0,Team.ParticleCount+1);
        for (const FPrimitive& Primitive : Team.Primitives)
            if (Primitive.bValid)
                for (int32 Corner=0; Corner<Primitive.VertexCount; ++Corner)
                    ++Team.AdjacencyOffsets[Primitive.Id[Corner]-Team.Offset+1];
        for (int32 Index=1; Index<Team.AdjacencyOffsets.Num(); ++Index)
            Team.AdjacencyOffsets[Index]+=Team.AdjacencyOffsets[Index-1];
        Team.Adjacency.SetNumUninitialized(Team.AdjacencyOffsets.Last());
        // Use the adjacency starts as write cursors, then restore them by shifting.
        for (int32 Index=0; Index<Team.Primitives.Num(); ++Index)
        {
            const FPrimitive& Primitive=Team.Primitives[Index];
            if (Primitive.bValid)
                for (int32 Corner=0; Corner<Primitive.VertexCount; ++Corner)
                    Team.Adjacency[Team.AdjacencyOffsets[Primitive.Id[Corner]-Team.Offset]++]=Index;
        }
        for (int32 Index=Team.ParticleCount; Index>0; --Index)
            Team.AdjacencyOffsets[Index]=Team.AdjacencyOffsets[Index-1];
        Team.AdjacencyOffsets[0]=0;
        Team.DirtyPrimitives.Reset();
        Team.DirtyPrimitivesMask.Init(false,Team.Primitives.Num());
        Team.QueryStamps.SetNumZeroed(Team.Primitives.Num());
        if (bSelfContact && Team.EdgeCount)
        {
            if (Team.EdgeOrder.Num()!=Team.EdgeCount)
            {
                Team.EdgeOrder.Reset();
                for (int32 Index=0; Index<Team.EdgeCount; ++Index) Team.EdgeOrder.Add(Index);
            }
            SortClothPrimitives(MakeArrayView(Team.EdgeOrder),2*FMath::FloorLog2(uint32(Team.EdgeCount)),
                [&](int32 LeftIndex,int32 RightIndex)
                {
                    auto CellForEdge=[&](int32 EdgeIndex)
                    {
                        const FPrimitive& Edge=Team.Primitives[Team.ParticleCount+EdgeIndex];
                        return Edge.bValid?Team.Grids[1].Cell(Edge.Bounds.GetCenter()):FIntVector(1000000);
                    };
                    const FIntVector Left=CellForEdge(LeftIndex), Right=CellForEdge(RightIndex);
                    return Left.X!=Right.X?Left.X<Right.X:(Left.Y!=Right.Y?Left.Y<Right.Y:Left.Z<Right.Z);
                });
            Team.EdgeRank.SetNumUninitialized(Team.EdgeCount);
            for (int32 Rank=0; Rank<Team.EdgeCount; ++Rank) Team.EdgeRank[Team.EdgeOrder[Rank]]=Rank;
        }
    }
    FaceNormals.SetNumUninitialized(FaceOffset,EAllowShrinking::No);
    for (const FIntPoint& Pair : Pairs)
    {
        TeamState[Pair.X].Partners.Add(Pair.Y);
        if (Pair.Y!=Pair.X) TeamState[Pair.Y].Partners.Add(Pair.X);
        for (int32 Index=0; Index<TeamState[Pair.X].Primitives.Num(); ++Index)
            Detect(Pair.X,Index,Pair.Y,false);
    }
}

void FMultiTeamContactSolver::Detect(int32 TeamIndex,int32 PrimitiveIndex,int32 PartnerIndex,bool bSupplement)
{
    const FTeam& Team=TeamState[TeamIndex];
    FTeam& Partner=TeamState[PartnerIndex];
    const FPrimitive& Source=Team.Primitives[PrimitiveIndex];
    if (!Source.bValid) return;
    const FBox3f& SearchBounds=Source.Bounds;
    const auto Visit=[&](int32 TargetKind,const auto& Test)
    {
        const uint64 Stamp=++QueryStamp;
        Partner.Grids[TargetKind].Visit(SearchBounds,[&](int32 TargetIndex)
        {
            if (Partner.QueryStamps[TargetIndex]==Stamp) return;
            Partner.QueryStamps[TargetIndex]=Stamp;
            if (SearchBounds.Intersect(Partner.Primitives[TargetIndex].Bounds)) Test(TargetIndex);
        });
    };
    if (Source.VertexCount!=3 || bSupplement || TeamIndex!=PartnerIndex)
        Visit(3-Source.VertexCount,[&](int32 TargetIndex)
        {
            if (!bSupplement && TeamIndex==PartnerIndex && Source.VertexCount==2 &&
                Team.EdgeRank[TargetIndex-Team.ParticleCount]<=Team.EdgeRank[PrimitiveIndex-Team.ParticleCount]) return;
            TestContact(TeamIndex,PrimitiveIndex,PartnerIndex,TargetIndex,bSupplement);
        });
    if (bSupplement || Source.VertexCount==1 || (Source.VertexCount==3 && TeamIndex==PartnerIndex)) return;
    Visit(Source.VertexCount==2?2:1,[&](int32 TargetIndex)
    {
        const FPrimitive& Target=Partner.Primitives[TargetIndex];
        const FIntVector Edge=Source.VertexCount==2?Source.Id:Target.Id;
        const FIntVector Face=Source.VertexCount==3?Source.Id:Target.Id;
        if (HasSharedVertex(FIntPoint(Edge.X,Edge.Y),Face)) return;
        if (Pins[Edge.X] && Pins[Edge.Y] && Pins[Face.X] && Pins[Face.Y] && Pins[Face.Z]) return;
        const int32 QueryIndex=TeamIndex==PartnerIndex?
            Team.ParticleCount+Team.EdgeRank[PrimitiveIndex-Team.ParticleCount]:PrimitiveIndex;
        CurrentIntersections.Add({FIntPoint(Edge.X,Edge.Y),Face,QueryIndex});
    });
}

void FMultiTeamContactSolver::TestContact(int32 FirstTeam,int32 FirstIndex,int32 SecondTeam,int32 SecondIndex,bool bSupplement)
{
    const FTeam& TeamFirst=TeamState[FirstTeam];
    const FTeam& TeamSecond=TeamState[SecondTeam];
    const FPrimitive& First=TeamFirst.Primitives[FirstIndex];
    const FPrimitive& Second=TeamSecond.Primitives[SecondIndex];
    const bool bTriangle=First.VertexCount!=2;
    const bool bSwap=bTriangle?First.VertexCount==3:FirstTeam>SecondTeam ||
        (FirstTeam==SecondTeam && TeamFirst.EdgeRank[FirstIndex-TeamFirst.ParticleCount]>
            TeamSecond.EdgeRank[SecondIndex-TeamSecond.ParticleCount]);
    const FIntVector A=bSwap?Second.Id:First.Id, B=bSwap?First.Id:Second.Id;
    const FIntVector4 Id=bTriangle?FIntVector4(A.X,B.X,B.Y,B.Z):FIntVector4(A.X,A.Y,B.X,B.Y);
    if (Id.X==Id.Z || Id.X==Id.W || (bTriangle?Id.X==Id.Y:(Id.Y==Id.Z || Id.Y==Id.W))) return;
    if (Pins[Id.X] && Pins[Id.Y] && Pins[Id.Z] && Pins[Id.W]) return;
    const FCandidateKey Key{Id,bTriangle};
    if (const int32* Index=KnownCandidates.Find(Key))
    {
        if (!ActiveCandidates[*Index] && Activate(Candidates[*Index],*Index,bSupplement))
            ActiveCandidates[*Index]=true;
        return;
    }
    const FTeam& TeamA=TeamState[bSwap?SecondTeam:FirstTeam];
    const FTeam& TeamB=TeamState[bSwap?FirstTeam:SecondTeam];
    const int32 FaceIndex=bTriangle?TeamB.FaceOffset+(bSwap?FirstIndex:SecondIndex)-TeamB.ParticleCount-TeamB.EdgeCount:INDEX_NONE;
    FCandidate Candidate{Key,FFloat16(First.Thickness+Second.Thickness).GetFloat(),0.f,V::ZeroVector,
        TeamA.bRecover || TeamB.bRecover,TeamA.bRefresh || TeamB.bRefresh || TeamA.bStatic || TeamB.bStatic,
        TeamA.RecoveryKey>TeamB.RecoveryKey?-1:1,FaceIndex};
    const int32 Index=Candidates.Num();
    if (Activate(Candidate,Index,bSupplement))
    {
        KnownCandidates.Add(Key,Index);
        Candidates.Add(Candidate);
        ActiveCandidates.Add(true);
    }
}

bool FMultiTeamContactSolver::Activate(FCandidate& Candidate,int32 CandidateIndex,bool bSupplement)
{
    using namespace ContactGeometry;
    const FIntVector4 Id=Candidate.Key.Id;
    const V A=Old[Id.X], B=Old[Id.Y], C=Old[Id.Z], D=Old[Id.W];
    const float Thickness=Candidate.Thickness;
    if (Candidate.Key.bTriangle)
    {
        const V W=TriangleWeights(A,B,C,D);
        const V Separation=A-WeightedPoint(W,B,C,D);
        const float Distance=Separation.Size();
        const V FaceNormal=((C-B)^(D-B)).GetSafeNormal(1.e-30f);
        V Normal;
        if (Distance<=(Candidate.bRecover?1.e-6f:1.e-8f))
        {
            if (!Candidate.bRecover || FaceNormal.IsNearlyZero()) return false;
            const V Motion=Now[Id.X]-A-WeightedPoint(W,Now[Id.Y]-B,Now[Id.Z]-C,Now[Id.W]-D);
            const float Side=Candidate.Side!=0.f?Candidate.Side:((FaceNormal|Motion)<0.f?-1.f:1.f);
            Normal=Side*FaceNormal;
            bRecoveredOverlap=true;
        }
        else Normal=Separation/Distance;
        const V Motion=Now[Id.X]-A-WeightedPoint(W,Now[Id.Y]-B,Now[Id.Z]-C,Now[Id.W]-D);
        if (Distance+(Normal|Motion)>=3.f*Thickness)
        {
            if (!bSupplement) return false;
            const V P=Now[Id.X], Q=Now[Id.Y], R=Now[Id.Z], S=Now[Id.W];
            if ((P-WeightedPoint(TriangleWeights(P,Q,R,S),Q,R,S)).Size()>=3.f*Thickness) return false;
        }
        if (Candidate.Side==0.f)
        {
            const float Alignment=FaceNormal|Normal;
            if (FMath::Abs(Alignment)<.5f) return false;
            Candidate.Side=FMath::Sign(Alignment);
        }
        Contacts.Add({CandidateIndex,0,FVector4f(1.f,-W.X,-W.Y,-W.Z),V::ZeroVector});
        ++NumPointFaceContacts;
        return true;
    }

    const FVector2f ST=SegmentParameters(A,B,C,D,1.e-8f);
    const V Separation=FMath::Lerp(A,B,ST.X)-FMath::Lerp(C,D,ST.Y);
    const float Distance=Separation.Size();
    V Normal;
    if (Distance<(Candidate.bRecover?1.e-6f:1.e-9f))
    {
        if (!Candidate.bRecover) return false;
        if (Candidate.RecoveryNormal.IsNearlyZero())
        {
            const V AxisA=B-A, AxisB=D-C;
            Candidate.RecoveryNormal=(AxisA^AxisB).GetSafeNormal(1.e-20f);
            if (Candidate.RecoveryNormal.IsNearlyZero())
            {
                V Axis=(AxisA.SizeSquared()>=AxisB.SizeSquared()?AxisA:AxisB).GetSafeNormal();
                if (Axis.IsNearlyZero()) Axis=V(1,0,0);
                const V Magnitude=Axis.GetAbs();
                const int32 Main=Magnitude.X>=Magnitude.Y?(Magnitude.X>=Magnitude.Z?0:2):(Magnitude.Y>=Magnitude.Z?1:2);
                if (Axis[Main]<0.f) Axis=-Axis;
                const V Basis=FMath::Abs(Axis.X)<.9f?V(1,0,0):V(0,1,0);
                Candidate.RecoveryNormal=(Axis^Basis).GetSafeNormal()*float(Candidate.RecoverySign);
            }
        }
        Normal=Candidate.RecoveryNormal;
        bRecoveredOverlap=true;
    }
    else Normal=Separation/Distance;
    const V MotionA=FMath::Lerp(Now[Id.X]-A,Now[Id.Y]-B,ST.X);
    const V MotionB=FMath::Lerp(Now[Id.Z]-C,Now[Id.W]-D,ST.Y);
    float DistanceAtPrediction=Distance+(Normal|MotionA)-(Normal|MotionB);
    if (Candidate.bRefresh || bSupplement)
    {
        const auto Current=SegmentParameters(Now[Id.X],Now[Id.Y],Now[Id.Z],Now[Id.W],1.e-8f);
        DistanceAtPrediction=FMath::Min(DistanceAtPrediction,
            (FMath::Lerp(Now[Id.X],Now[Id.Y],Current.X)-FMath::Lerp(Now[Id.Z],Now[Id.W],Current.Y)).Size());
    }
    if (DistanceAtPrediction>3.f*Thickness) return false;
    const float U=FFloat16(ST.X).GetFloat(), W=FFloat16(ST.Y).GetFloat();
    Normal=V(FFloat16(Normal.X).GetFloat(),FFloat16(Normal.Y).GetFloat(),FFloat16(Normal.Z).GetFloat());
    Contacts.Add({CandidateIndex,0,FVector4f(1.f-U,U,W-1.f,-W),Normal});
    return true;
}

void FMultiTeamContactSolver::MarkGridDirty(FTeam& Team,int32 Particle)
{
    Team.DirtyMask[Particle]=true;
    bGridDirty=true;
}

void FMultiTeamContactSolver::UpdateDirtyPrimitives()
{
    bGridDirty=false;
    // Update both sides before issuing any query. A shared pair can have moved
    // across multiple cells on both sides during the same projection pass.
    for (FTeam& Team : TeamState)
    {
        for (int32 Index : Team.DirtyPrimitives) Team.DirtyPrimitivesMask[Index]=false;
        Team.DirtyPrimitives.Reset();
        for (TConstSetBitIterator<> Dirty(Team.DirtyMask); Dirty; ++Dirty)
        {
            const int32 Particle=Dirty.GetIndex();
            const int32 Global=Team.Offset+Particle;
            GridSnapshotNow[Global]=Now[Global];
            GridSnapshotOld[Global]=Old[Global];
            for (int32 Entry=Team.AdjacencyOffsets[Particle]; Entry<Team.AdjacencyOffsets[Particle+1]; ++Entry)
            {
                const int32 Index=Team.Adjacency[Entry];
                if (Team.DirtyPrimitivesMask[Index]) continue;
                Team.DirtyPrimitivesMask[Index]=true;
                Team.DirtyPrimitives.Add(Index);
            }
        }
        for (int32 Index : Team.DirtyPrimitives)
        {
            FPrimitive& Primitive=Team.Primitives[Index];
            const FBox3f Updated=BoundsFor(Primitive);
            Team.Grids[Primitive.VertexCount-1].Update(Index,Primitive.Bounds,Updated);
            Primitive.Bounds=Updated;
        }
        Team.DirtyMask.Init(false,Team.ParticleCount);
    }
    for (int32 TeamIndex=0; TeamIndex<TeamState.Num(); ++TeamIndex)
        for (int32 Index : TeamState[TeamIndex].DirtyPrimitives)
            for (int32 PartnerIndex : TeamState[TeamIndex].Partners)
                Detect(TeamIndex,Index,PartnerIndex,true);
}

float FMultiTeamContactSolver::Relax()
{
    using namespace ContactGeometry;
    if (Contacts.IsEmpty()) return 0.f;

    // Every contact on the same face uses the same geometry in this Jacobi pass.
    if (NumPointFaceContacts)
    {
        for (const FTeam& Team : TeamState)
            for (int32 Face=0; Face<Team.FaceCount; ++Face)
            {
                const FPrimitive& Primitive=Team.Primitives[Team.ParticleCount+Team.EdgeCount+Face];
                if (!Primitive.bValid) continue;
                const FIntVector Id=Primitive.Id;
                if (bFaceNormalsCurrent && LastMoved[Id.X]!=RelaxRevision &&
                    LastMoved[Id.Y]!=RelaxRevision && LastMoved[Id.Z]!=RelaxRevision) continue;
                FaceNormals[Team.FaceOffset+Face]=((Now[Id.Y]-Now[Id.X])^(Now[Id.Z]-Now[Id.X])).GetSafeNormal(1.e-30f);
            }
        bFaceNormalsCurrent=true;
    }

    FMemory::Memzero(Counts.GetData(),Counts.Num()*sizeof(int32));
    const auto RelaxRange=[&](int32 Begin,int32 End,TArray<FAdjustment>& LocalChange,
        TArray<int32>& LocalCounts,TArray<int32>* Touched)
    {
        float Residual=0.f;
        for (int32 ContactIndex=Begin; ContactIndex<End; ++ContactIndex)
        {
            FContact& Contact=Contacts[ContactIndex];
            const FCandidate& Candidate=Candidates[Contact.CandidateIndex];
            const FIntVector4 Id=Candidate.Key.Id;
            if (Contact.RejectedAt && LastMoved[Id.X]<=Contact.RejectedAt && LastMoved[Id.Y]<=Contact.RejectedAt &&
                LastMoved[Id.Z]<=Contact.RejectedAt && LastMoved[Id.W]<=Contact.RejectedAt) continue;

            const V A=Now[Id.X], B=Now[Id.Y], C=Now[Id.Z], D=Now[Id.W];
            const float Thickness=Candidate.Thickness;
            FVector4f W=Contact.Weight;
            V Normal=Contact.Normal;
            float Penetration;
            if (Candidate.Key.bTriangle)
            {
                const bool bSeparated=!bCentreIndexed &&
                    (PointOutsideAxis(A.X,B.X,C.X,D.X,Thickness) ||
                     PointOutsideAxis(A.Y,B.Y,C.Y,D.Y,Thickness) ||
                     PointOutsideAxis(A.Z,B.Z,C.Z,D.Z,Thickness));
                Normal=FaceNormals[Candidate.FaceIndex]*Candidate.Side;
                const float SignedDistance=Normal|(A-B);
                // Retain unilateral recovery when a point has crossed the face plane.
                if ((bSeparated && SignedDistance>=0.f) || SignedDistance>=Thickness || Normal.IsNearlyZero())
                {
                    Contact.RejectedAt=RelaxRevision;
                    continue;
                }
                const V Bary=TriangleWeights(A,B,C,D);
                W=FVector4f(1.f,-Bary.X,-Bary.Y,-Bary.Z);
                Penetration=Thickness-SignedDistance;
            }
            else
            {
                const bool bSeparated=!bCentreIndexed &&
                    (SegmentsOutsideAxis(A.X,B.X,C.X,D.X,Thickness) ||
                     SegmentsOutsideAxis(A.Y,B.Y,C.Y,D.Y,Thickness) ||
                     SegmentsOutsideAxis(A.Z,B.Z,C.Z,D.Z,Thickness));
                if (bSeparated)
                {
                    // The old normal still orients the constraint. Its projection interval
                    // tells us whether a separated pair can have swapped sides.
                    const float MinA=FMath::Min((A-C)|Normal,(B-C)|Normal);
                    const float MaxB=FMath::Max(0.f,(D-C)|Normal);
                    if (MinA>=MaxB)
                    {
                        Contact.RejectedAt=RelaxRevision;
                        continue;
                    }
                }
                if (Candidate.bRefresh)
                {
                    const FVector2f ST=SegmentParameters(A,B,C,D,1.e-8f);
                    const V Separation=FMath::Lerp(A,B,ST.X)-FMath::Lerp(C,D,ST.Y);
                    const V CurrentNormal=Separation.GetSafeNormal(1.e-20f);
                    if (!CurrentNormal.IsNearlyZero()) Normal=(CurrentNormal|Normal)<0.f?-CurrentNormal:CurrentNormal;
                    W=FVector4f(1.f-ST.X,ST.X,ST.Y-1.f,-ST.Y);
                }
                const V Delta=FMath::Lerp(A,B,W.Y)-FMath::Lerp(C,D,-W.W);
                const float SignedDistance=Normal|Delta;
                Penetration=Thickness-SignedDistance;
                if (Penetration<0.f || (bSeparated && SignedDistance>=0.f))
                {
                    Contact.RejectedAt=RelaxRevision;
                    continue;
                }
            }

            bool Duplicate[4]{};
            if (Candidate.Key.bTriangle?(Id.Y==Id.Z || Id.Y==Id.W || Id.Z==Id.W):(Id.X==Id.Y || Id.Z==Id.W))
                for (int32 K=1; K<4; ++K)
                    for (int32 J=0; J<K; ++J)
                        if (Id[J]==Id[K]) { W[J]+=W[K]; W[K]=0.f; Duplicate[K]=true; break; }
            float Weight=0.f;
            for (int32 K=0; K<4; ++K) Weight+=InverseMass[Id[K]]*W[K]*W[K];
            if (Weight<=0.f) continue;
            const float Correction=Penetration/Weight;
            for (int32 K=0; K<4; ++K)
            {
                const int32 Index=Id[K];
                if (Duplicate[K] || Pins[Index] || IntersectionFlags[Index]) continue;
                const V Push=(Normal*W[K])*(Correction*InverseMass[Index])*1.e6f;
                FAdjustment& Sum=LocalChange[Index];
                if (LocalCounts[Index]++==0)
                {
                    Sum={};
                    if (Touched) Touched->Add(Index);
                }
                Sum.X+=int64(Push.X);
                Sum.Y+=int64(Push.Y);
                Sum.Z+=int64(Push.Z);
                Residual=FMath::Max(Residual,Penetration);
            }
        }
        return Residual;
    };

    float Residual=0.f;
    const int32 ContactCount=Contacts.Num();
    if (ContactCount<ContactsPerShard)
        Residual=RelaxRange(0,ContactCount,Change,Counts,nullptr);
    else
    {
        const int32 NumShards=FMath::Clamp(1+(ContactCount-1)/ContactsPerShard,2,MaxRelaxShards);
        if (RelaxShards.Num()<NumShards) RelaxShards.SetNum(NumShards);
        for (int32 Index=0; Index<NumShards; ++Index)
        {
            FRelaxShard& Shard=RelaxShards[Index];
            if (Shard.Contributions.Num()!=Now.Num())
            {
                Shard.Delta.SetNumUninitialized(Now.Num(),EAllowShrinking::No);
                Shard.Contributions.Init(0,Now.Num());
                Shard.Touched.Reserve(Now.Num());
            }
        }

        ParallelFor(TEXT("UCS.RelaxContacts"),NumShards,1,[&](int32 Index)
        {
            // Fixed contiguous ranges are independent of task scheduling.
            const int32 Begin=int32(int64(ContactCount)*Index/NumShards);
            const int32 End=int32(int64(ContactCount)*(Index+1)/NumShards);
            FRelaxShard& Shard=RelaxShards[Index];
            Shard.Residual=RelaxRange(Begin,End,Shard.Delta,Shard.Contributions,&Shard.Touched);
        });
        for (int32 ShardIndex=0; ShardIndex<NumShards; ++ShardIndex)
        {
            FRelaxShard& Shard=RelaxShards[ShardIndex];
            Residual=FMath::Max(Residual,Shard.Residual);
            for (int32 Index : Shard.Touched)
            {
                FAdjustment& Sum=Change[Index];
                if (!Counts[Index]) Sum={};
                const FAdjustment& Partial=Shard.Delta[Index];
                Sum.X+=Partial.X;
                Sum.Y+=Partial.Y;
                Sum.Z+=Partial.Z;
                Counts[Index]+=Shard.Contributions[Index];
                Shard.Contributions[Index]=0;
            }
            Shard.Touched.Reset();
        }
    }

    ++RelaxRevision;
    for (FTeam& Team : TeamState)
        for (int32 Local=0; Local<Team.ParticleCount; ++Local)
        {
            const int32 Index=Team.Offset+Local;
            if (!Counts[Index]) continue;
            const FAdjustment& Sum=Change[Index];
            if (Sum.X==0 && Sum.Y==0 && Sum.Z==0) continue;
            const V Delta=(V(float(Sum.X),float(Sum.Y),float(Sum.Z))/Counts[Index])*1.e-6f;
            const V Move=V::VectorPlaneProject(Delta,PlaneNormals[Index]);
            if (Move==V::ZeroVector) continue;
            Now[Index]+=Move;
            LastMoved[Index]=RelaxRevision;
            if (bRefreshGrid && (Now[Index]-GridSnapshotNow[Index]).SizeSquared()>GridSnapshotDistanceSquared)
                MarkGridDirty(Team,Local);
        }
    return Residual;
}

FIntVector FMultiTeamContactSolver::Solve(TConstArrayView<FContactTeamInput> Teams,TConstArrayView<FIntPoint> InPairs,bool bSelf,bool bLegacyBroadphase)
{
    NormalizedPairs.Reset();
    for (FIntPoint Pair : InPairs)
    {
        if (Pair.X>Pair.Y) Swap(Pair.X,Pair.Y);
        if (Teams.IsValidIndex(Pair.X) && Teams.IsValidIndex(Pair.Y) && Pair.X!=Pair.Y) NormalizedPairs.Add(Pair);
    }
    bSelf=bSelf && Teams.Num()==1;
    if (bSelf) NormalizedPairs.Add(FIntPoint(0,0));
    NormalizedPairs.Sort([](FIntPoint A,FIntPoint B){return A.X!=B.X?A.X<B.X:A.Y<B.Y;});
    int32 Unique=0;
    for (const FIntPoint Pair : NormalizedPairs)
        if (Unique==0 || NormalizedPairs[Unique-1]!=Pair) NormalizedPairs[Unique++]=Pair;
    NormalizedPairs.SetNum(Unique,EAllowShrinking::No);
    bool bChanged=TeamState.Num()!=Teams.Num() || Pairs!=NormalizedPairs || bSelf!=bSelfContact;
    TeamState.SetNum(Teams.Num(),EAllowShrinking::No);
    int32 Total=0;
    bool bStatic=false;
    for (int32 Index=0; Index<Teams.Num(); ++Index)
    {
        const FContactTeamInput& Input=Teams[Index];
        FTeam& Team=TeamState[Index];
        const int32 Count=Input.Position.Num();
        check(Input.PhysicalPosition.Num()==Count && Input.Fixed.Num()==Count &&
              Input.PaintAttributes.Num()==Count && Input.Depth.Num()==Count && Input.Friction.Num()==Count);
        bChanged |= Team.ParticleCount!=Count || Team.EdgeCount!=Input.ContactEdges.Num() ||
            Team.FaceCount!=Input.Triangles.Num() || Team.bStatic!=bool(Input.ProjectStaticSurface) ||
            Team.bRecover!=Input.bRecoverInitialOverlaps || Team.bRefresh!=Input.bRefreshEdgeParameters ||
            Team.RecoveryKey!=Input.ContactRecoveryKey;
        Team.Offset=Total;
        Team.ParticleCount=Count;
        Team.DirtyMask.Init(false,Count);
        Team.EdgeCount=Input.ContactEdges.Num();
        Team.FaceCount=Input.Triangles.Num();
        Team.bStatic=bool(Input.ProjectStaticSurface);
        Team.bRecover=Input.bRecoverInitialOverlaps;
        Team.bRefresh=Input.bRefreshEdgeParameters;
        Team.RecoveryKey=Input.ContactRecoveryKey;
        bStatic |= Team.bStatic;
        Total+=Count;
    }
    const bool bUseCentres=bSelf || (bLegacyBroadphase && !bStatic);
    bChanged |= bCentreIndexed!=bUseCentres;
    bCentreIndexed=bUseCentres;
    if (bChanged)
    {
        Pairs=NormalizedPairs;
        bSelfContact=bSelf;
        bBuilt=false;
        PriorIntersections.Reset();
        CurrentIntersections.Reset();
        IntersectionFlags.Reset();
    }
    if (Total==0) return FIntVector::ZeroValue;
    bRefreshGrid=bStatic && !bSelfContact;
    bGridDirty=false;
    Now.SetNumUninitialized(Total);
    Old.SetNumUninitialized(Total);
    Pins.SetNumUninitialized(Total);
    PlaneNormals.SetNumUninitialized(Total);
    Change.SetNumUninitialized(Total);
    Counts.SetNumUninitialized(Total);
    LastMoved.Init(0,Total);
    RelaxRevision=1;
    for (int32 Index=0; Index<Teams.Num(); ++Index)
    {
        const auto& Input=Teams[Index];
        FTeam& Team=TeamState[Index];
        const int32 Offset=Team.Offset;
        const bool bIdentity=Input.LocalToSolver.Equals(FTransform3f::Identity,0.f);
        const V Plane(-Input.SolverPlaneNormal.X,Input.SolverPlaneNormal.Z,Input.SolverPlaneNormal.Y);
        for (int32 Particle=0; Particle<Input.Position.Num(); ++Particle)
        {
            const int32 Global=Offset+Particle;
            PlaneNormals[Global]=Plane;
            const V LocalOld=Input.PhysicalPosition[Particle];
            Now[Global]=ContactMetres(bIdentity?Input.Position[Particle]:Input.LocalToSolver.TransformPosition(Input.Position[Particle]));
            Old[Global]=ContactMetres(bIdentity?LocalOld:Input.LocalToSolver.TransformPosition(LocalOld));
            if (bIdentity && Input.ResetMetres.IsValidIndex(Particle) && LocalOld==ContactCentimetres(Input.ResetMetres[Particle]))
                Old[Global]=Input.ResetMetres[Particle];
            Pins[Global]=Input.Fixed[Particle];
            if (bBuilt && bRefreshGrid &&
                ((Now[Global]-GridSnapshotNow[Global]).SizeSquared()>GridSnapshotDistanceSquared ||
                 (Old[Global]-GridSnapshotOld[Global]).SizeSquared()>GridSnapshotDistanceSquared))
                MarkGridDirty(Team,Particle);
        }
    }
    Predicted=Now;
    Contacts.Reset();
    NumPointFaceContacts=0;
    bFaceNormalsCurrent=false;
    ActiveCandidates.Init(false,bBuilt?Candidates.Num():0);
    bRecoveredOverlap=false;
    if (!bBuilt) Build(Teams);
    else
    {
        for (int32 Index=0; Index<Candidates.Num(); ++Index)
            ActiveCandidates[Index]=Activate(Candidates[Index],Index,false);
        if (bRefreshGrid)
        {
            for (int32 Index=0; Index<Teams.Num(); ++Index)
            {
                FTeam& Team=TeamState[Index];
                if (const auto* Dirty=Teams[Index].PreProjectedDirty; Dirty && Dirty->Num()==Team.ParticleCount)
                    for (TConstSetBitIterator<> Particle(*Dirty); Particle; ++Particle)
                        MarkGridDirty(Team,Particle.GetIndex());
            }
            if (bGridDirty) UpdateDirtyPrimitives();
        }
    }
    auto ProjectStaticTeam=[&](int32 Index)
    {
        FTeam& Team=TeamState[Index];
        Team.WorkspacePositionsCm.SetNumUninitialized(Team.ParticleCount);
        Team.ProjectionDirty.Init(false,Team.ParticleCount);
        for (int32 Particle=0; Particle<Team.ParticleCount; ++Particle)
            Team.WorkspacePositionsCm[Particle]=ContactCentimetres(Now[Team.Offset+Particle]);
        Teams[Index].ProjectStaticSurface(Team.WorkspacePositionsCm,Team.ProjectionDirty);
        check(Team.ProjectionDirty.Num()==Team.ParticleCount);
        float CorrectionSquared=0.f;
        for (int32 Particle=0; Particle<Team.ParticleCount; ++Particle)
        {
            const int32 Global=Team.Offset+Particle;
            if (Pins[Global]) continue;
            const V Before=ContactCentimetres(Now[Global]);
            const V After=Team.WorkspacePositionsCm[Particle];
            if (After==Before) continue;
            const V Projected=ContactMetres(After);
            const float PushSquared=(Projected-Now[Global]).SizeSquared();
            CorrectionSquared=FMath::Max(CorrectionSquared,(After-Before).SizeSquared());
            Now[Global]=Projected;
            LastMoved[Global]=RelaxRevision;
            if (bRefreshGrid && (PushSquared>StaticDirtyDistanceSquared ||
                (Projected-GridSnapshotNow[Global]).SizeSquared()>GridSnapshotDistanceSquared))
                MarkGridDirty(Team,Particle);
        }
        return FMath::Sqrt(CorrectionSquared);
    };
    const int32 Baseline=bRecoveredOverlap?16:4;
    const int32 Maximum=bStatic?24:Baseline;
    bool bSignificantStatic=false, bStaticPressure=false;
    for (int32 Iteration=0; Iteration<Maximum; ++Iteration)
    {
        const float Residual=Relax()*100.f;
        if (!bStatic) continue;
        float StaticCorrection=0.f;
        for (int32 Index=0; Index<Teams.Num(); ++Index)
            if (TeamState[Index].bStatic)
                StaticCorrection=FMath::Max(StaticCorrection,ProjectStaticTeam(Index));
        const int32 Before=Contacts.Num();
        if (bGridDirty && (Iteration==0 || Iteration%4==3)) UpdateDirtyPrimitives();
        bSignificantStatic |= StaticCorrection>.01f;
        bStaticPressure |= StaticCorrection>.001f;
        const int32 Minimum=bStaticPressure?FMath::Max(Baseline,8):Baseline;
        if (Iteration+1>=Minimum && Residual<.01f && StaticCorrection<.01f && !bGridDirty && Before==Contacts.Num()) break;
    }

    // Allow ordinary collision separation while bounding the correction passed
    // to velocity reconstruction when a collider traps overlapping cloth.
    if (bSignificantStatic && !bSelfContact && !Pairs.IsEmpty())
        for (int32 Index=0; Index<TeamState.Num(); ++Index)
        {
            const FTeam& Team=TeamState[Index];
            bool bClamped=false;
            for (int32 Particle=0; Particle<Team.ParticleCount; ++Particle)
            {
                const int32 Global=Team.Offset+Particle;
                const V Delta=Now[Global]-Predicted[Global];
                if (Delta.SizeSquared()<=.01f) continue;
                float Limit=.1f;
                for (int32 Entry=Team.AdjacencyOffsets[Particle]; Entry<Team.AdjacencyOffsets[Particle+1]; ++Entry)
                {
                    const FPrimitive& Primitive=Team.Primitives[Team.Adjacency[Entry]];
                    if (Primitive.VertexCount==2)
                        Limit=FMath::Max(Limit,2.f*V::Dist(Predicted[Primitive.Id.X],Predicted[Primitive.Id.Y]));
                }
                if (Delta.SizeSquared()>FMath::Square(Limit))
                {
                    Now[Global]=Predicted[Global]+Delta.GetClampedToMaxSize(Limit);
                    bClamped=true;
                }
            }
            if (bClamped && Team.bStatic) ProjectStaticTeam(Index);
        }
    for (int32 Index=0; Index<Teams.Num(); ++Index)
    {
        const auto& Input=Teams[Index];
        const int32 Offset=TeamState[Index].Offset;
        const bool bIdentity=Input.LocalToSolver.Equals(FTransform3f::Identity,0.f);
        for (int32 Particle=0; Particle<Input.Position.Num(); ++Particle)
        {
            const int32 Global=Offset+Particle;
            if (Now[Global]==Predicted[Global]) continue;
            if (bIdentity) Input.Position[Particle]=ContactCentimetres(Now[Global]);
            else Input.Position[Particle]+=Input.LocalToSolver.InverseTransformVector(ContactCentimetres(Now[Global]-Predicted[Global]));
        }
    }
    FIntVector Result(NumPointFaceContacts,Contacts.Num()-NumPointFaceContacts,0);
    for (TConstSetBitIterator<> Flag(IntersectionFlags); Flag; ++Flag) ++Result.Z;
    return Result;
}

int32 FMultiTeamContactSolver::FinishIntersections(TConstArrayView<FContactTeamInput> Teams)
{
    if (!bBuilt || Teams.Num()!=TeamState.Num()) return 0;
    IntersectionFlags.Init(false,Now.Num());
    if (PriorIntersections.IsEmpty()) return 0;
    for (int32 Index=0; Index<Teams.Num(); ++Index)
    {
        const auto& Input=Teams[Index];
        const FTeam& Team=TeamState[Index];
        if (Input.PhysicalPosition.Num()!=Team.ParticleCount) return 0;
        for (int32 Particle=0; Particle<Team.ParticleCount; ++Particle)
            Now[Team.Offset+Particle]=Input.LocalToSolver.TransformPosition(Input.PhysicalPosition[Particle]);
    }
    for (const FIntersection& Pair : PriorIntersections)
    {
        if ((Pair.QueryIndex&1)!=((Frame-1)&1)) continue;
        V P=Now[Pair.Edge.X], Q=Now[Pair.Edge.Y], A=Now[Pair.Face.X];
        const V AB=Now[Pair.Face.Y]-A, AC=Now[Pair.Face.Z]-A, Normal=AB^AC;
        V QP=P-Q;
        float Divisor=QP|Normal;
        // The reference epsilon is 1e-8 in metres cubed.
        if (FMath::Abs(Divisor)<.01f) continue;
        if (Divisor<0.f) { P=Q; QP=-QP; Divisor=-Divisor; }
        const V AP=P-A;
        const float Along=AP|Normal;
        if (Along<0.f || Along>Divisor) continue;
        const V E=QP^AP;
        const float U=AC|E, W=-(AB|E);
        if (U<0.f || U>Divisor || W<0.f || U+W>Divisor) continue;
        IntersectionFlags[Pair.Edge.X]=true;
        IntersectionFlags[Pair.Edge.Y]=true;
    }
    int32 Intersections=0;
    for (TConstSetBitIterator<> Flag(IntersectionFlags); Flag; ++Flag) ++Intersections;
    return Intersections;
}
} // namespace UCSMesh
