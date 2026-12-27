// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSSurfaceSimulation.h"
#include "UCSPrimitiveSort.h"
#include "UCSContactGeometry.h"
#include "Serialization/MemoryReader.h"

namespace UCSMesh
{
using V = FVector3f;
using Q = FQuat4f;

void FSkirtBoneWeights::Merge(const FSkirtBoneWeights& Other)
{
    for (int J=0; J<4; ++J)
    {
        float W=Other.Weight[J];
        if (W<1.e-6f) continue;
        int K=0;
        while (K<4 && Weight[K]>0 && Id[K]!=Other.Id[J]) ++K;
        if (K<4 && Id[K]==Other.Id[J]) Weight[K]+=W;
        else
        {
            K=3;
            if (Weight[K]>=W) continue;
            Id[K]=Other.Id[J];
            Weight[K]=W;
        }
        while (K>0 && Weight[K]>Weight[K-1])
        {
            Swap(Id[K],Id[K-1]); Swap(Weight[K],Weight[K-1]); --K;
        }
    }
}
void FSkirtBoneWeights::Normalize()
{
    // Accumulate the four influences before rounding their total to a float.
    const float Total = float(double(Weight[0]) + Weight[1] + Weight[2] + Weight[3]);
    if (Total > 0.f)
    {
        const float Scale = 1.f / Total;
        for (float& W : Weight) W *= Scale;
    }
}
float FSkirtBoneWeights::DrivenWeight() const
{
    float Sum=0;
    for (int J=0;J<4;++J) if (Id[J]>0) Sum+=Weight[J];
    return Sum;
}

float FSurfaceSimulation::Curve(const float (&Values)[16], float T)
{
    constexpr float Interval = 1.f / 15.f;
    const float Time = FMath::Clamp(T, 0.f, 1.f);
    const int32 I = FMath::FloorToInt(Time * 15.f);
    return FMath::Lerp(Values[I], Values[FMath::Min(I + 1, 15)], (Time - I * Interval) / Interval);
}

FVector2f FSurfaceSimulation::SegmentParameters(V A,V B,V C,V D,float MinSquared)
{
    return ContactGeometry::SegmentParameters(A,B,C,D,MinSquared);
}

// UCS samples both coordinates of its 2D gradient noise at the same phase.
static float WindNoise(float P)
{
    auto Mod = [](float X) { return X - FMath::FloorToFloat(X*(1.f/289.f))*289.f; };
    auto Hash = [&](float X) { return Mod((34.f*X+1.f)*X); };
    float Cell = FMath::FloorToFloat(P), X = P-Cell;
    float Fade = X*X*X*(X*(X*6.f-15.f)+10.f);
    float Corner[2][2];
    for (int Y=0; Y<2; ++Y)
        for (int I=0; I<2; ++I)
        {
            float H = Hash(Hash(Mod(Cell+I))+Mod(Cell+Y)) * (1.f/41.f);
            float GX = 2.f*(H-FMath::FloorToFloat(H))-1.f;
            float GY = FMath::Abs(GX)-.5f;
            GX -= FMath::FloorToFloat(GX+.5f);
            float Scale = 1.79284291400159f-.85373472095314f*(GX*GX+GY*GY);
            Corner[Y][I] = (GX*(X-I)+GY*(X-Y))*Scale;
        }
    return 2.3f*FMath::Lerp(FMath::Lerp(Corner[0][0],Corner[0][1],Fade),FMath::Lerp(Corner[1][0],Corner[1][1],Fade),Fade);
}

static V WindForce(const FSkirtSettings& S,float Phase,float Time,V Direction,float Speed)
{
    if (Speed < .01f) return V::ZeroVector;
    float Wave = FMath::Lerp(FMath::Sin(Phase+Time*10.f),2.3f*WindNoise(Phase+Time*2.3132f),S.WindBlend);
    float Pitch = FMath::DegreesToRadians(Wave*45.f*S.WindTurbulence);
    float Yaw = Pitch * FMath::Lerp(.1f,.5f,S.WindBlend);
    V Forward = Direction.GetSafeNormal();
    V Right = (Forward ^ V::UpVector).GetSafeNormal();
    if (Right.IsNearlyZero()) Right = V(-1,0,0);
    // Align lateral wind axis with Unreal Engine coordinate handedness.
    Right = -Right;
    V Up = (Forward ^ Right).GetSafeNormal();
    V W = FMath::Cos(Pitch)*(FMath::Cos(Yaw)*Forward+FMath::Sin(Yaw)*Right)-FMath::Sin(Pitch)*Up;
    return W * (Speed*(1.f-FMath::Max(0.f,1.f-Speed/7.5f)*(.5f+.5f*Wave)*S.WindTurbulence));
}

static uint64 PairKey(int32 A, int32 B)
{
    return (uint64(FMath::Min(A, B)) << 32) | uint32(FMath::Max(A, B));
}

static float AngleAround(V Axis, V C, V D)
{
    C -= Axis * V::DotProduct(C, Axis);
    D -= Axis * V::DotProduct(D, Axis);
    return FMath::Atan2(V::DotProduct(Axis, V::CrossProduct(C, D)), V::DotProduct(C, D));
}

// Match the source interpolation in single precision. Normalization is explicit
// at the step boundary. The intermediate length also affects angular speed.
static Q InertiaSlerp(Q A, Q B, float T)
{
    float Dot = A | B;
    if (Dot < 0.f) { B = B * -1.f; Dot = -Dot; }
    if (Dot >= .9995f)
        return (A + (B - A) * T).GetNormalized();
    const float Angle = FMath::Acos(Dot);
    const float Scale = 1.f / FMath::Sqrt(1.f - Dot * Dot);
    return A * (FMath::Sin(Angle * (1.f - T)) * Scale) + B * (FMath::Sin(Angle * T) * Scale);
}

static Q RelativeTurn(Q Old, Q Now)
{
    Q Inverse(-Old.X, -Old.Y, -Old.Z, Old.W);
    return Now * (Inverse * (1.f / Old.SizeSquared()));
}

static float Dihedral(V Edge, V N0, V N1)
{
    if (N0.IsZero() || N1.IsZero()) return 0.f;
    N0 *= 1.f / FMath::Sqrt(N0.SizeSquared());
    N1 *= 1.f / FMath::Sqrt(N1.SizeSquared());
    const float Dot = FMath::Clamp(V::DotProduct(N0, N1), -1.f, 1.f);
    return FMath::Acos(Dot) * FMath::Sign(V::DotProduct(V::CrossProduct(N0, N1), Edge));
}

static Q ConstraintArc(V From, V To, float Fraction = 1.f)
{
    float Dot = FMath::Clamp(V::DotProduct(From, To), -1.f, 1.f);
    if (Dot > 1.f - 1.e-6f) return Q::Identity;
    if (Dot < -1.f + 1.e-6f)
        return Q::Slerp(Q::Identity, Q::FindBetweenNormals(From, To), Fraction);
    return Q(V::CrossProduct(From, To).GetSafeNormal(), FMath::Acos(Dot) * Fraction);
}

struct FReductionPair
{
    float Cost;
    int32 A, B;
};

static bool CanCollapseEdge(const TArray<TSet<int32>>& Links, int32 A, int32 B)
{
    TSet<int32> Ring = Links[A].Union(Links[B]);
    Ring.Remove(A);
    Ring.Remove(B);
    if (Ring.IsEmpty()) return false;
    TArray<int32> Stack{*Ring.CreateConstIterator()};
    while (!Stack.IsEmpty())
    {
        const int32 Next = Stack.Pop(EAllowShrinking::No);
        if (!Ring.Remove(Next)) continue;
        for (int32 Adjacent : Links[Next])
            if (Ring.Contains(Adjacent)) Stack.Add(Adjacent);
    }
    return Ring.IsEmpty();
}

static uint32 FaceHash(FIntVector F)
{
    int Lo = FMath::Min3(F.X, F.Y, F.Z), Hi = FMath::Max3(F.X, F.Y, F.Z);
    int Mid = F.X + F.Y + F.Z - Lo - Hi;
    return (Lo * 0x4C7F6DD1u + Mid * 0x4822A3E9u + Hi * 0xAAC3C25Du + 0xD21D0945u);
}

// UCS visits reduced faces in hash-bucket order. Bucket growth reverses the
// existing chains. The order matters for seven-face caps and RMS edge sampling.
template <class GetHash>
static TArray<int> MeshBucketOrder(int Count, int Capacity, GetHash Hash)
{
    TArray<int> Heads, Next, Ordered;
    Heads.Init(INDEX_NONE, FMath::RoundUpToPowerOfTwo(2u * Capacity));
    Next.SetNumUninitialized(Count);
    auto Insert = [&](int I) {
        int& Head = Heads[Hash(I) & (Heads.Num() - 1)];
        Next[I] = Head;
        Head = I;
    };
    for (int I = 0; I < Count; ++I)
    {
        if (I == Capacity)
        {
            Capacity *= 2;
            TArray<int> Old = MoveTemp(Heads);
            Heads.Init(INDEX_NONE, FMath::RoundUpToPowerOfTwo(2u * Capacity));
            for (int J : Old)
                while (J != INDEX_NONE)
                {
                    int Following = Next[J];
                    Insert(J);
                    J = Following;
                }
        }
        Insert(I);
    }
    Ordered.Reserve(Count);
    for (int J : Heads)
        while (J != INDEX_NONE)
        {
            Ordered.Add(J);
            J = Next[J];
        }
    return Ordered;
}

// Column-major authoring matrices act on a position before its influence is weighted.
struct FBindInfluence
{
    FVector4f Bind[4], Bone[4];
    static FVector4f Transform(const FVector4f (&Columns)[4], FVector4f P)
    {
        return Columns[0]*P.X + Columns[1]*P.Y + Columns[2]*P.Z + Columns[3]*P.W;
    }
};

static bool ReadBindSkin(TConstArrayView<uint8> Bytes, int32 VertexCount,
                         TArray<FBindInfluence>& Bones, TArray<FSkirtBoneWeights>& Weights)
{
    if (Bytes.Num() < 8) return false;
    FMemoryReaderView Reader(Bytes);
    int32 Count, BoneCount;
    Reader << Count << BoneCount;
    if (Count != VertexCount || BoneCount <= 0 || Bytes.Num() != 8 + 128LL*BoneCount + 32LL*Count) return false;
    Bones.SetNumUninitialized(BoneCount);
    for (auto& Bone : Bones)
    {
        for (auto& Column : Bone.Bind) { Reader << Column; if (Column.ContainsNaN()) return false; }
        for (auto& Column : Bone.Bone) { Reader << Column; if (Column.ContainsNaN()) return false; }
    }
    Weights.SetNum(Count);
    for (auto& W : Weights)
    {
        float Total = 0.f;
        for (int K = 0; K < 4; ++K)
        {
            Reader << W.Id[K] << W.Weight[K];
            if (!Bones.IsValidIndex(W.Id[K]) || !FMath::IsFinite(W.Weight[K]) || W.Weight[K] < 0.f) return false;
            Total += W.Weight[K];
            // The merge and initial-pose passes consume a dense, descending prefix.
            for (int J = K; J > 0 && W.Weight[J] > W.Weight[J-1]; --J)
            {
                Swap(W.Weight[J], W.Weight[J-1]);
                Swap(W.Id[J], W.Id[J-1]);
            }
        }
        if (!FMath::IsNearlyEqual(Total, 1.f, .001f)) return false;
    }
    return !Reader.IsError();
}

bool FSurfaceSimulation::Build(TConstArrayView<V> Surface, TConstArrayView<V> Normals,
                               TConstArrayView<FIntVector> Faces, const FSkirtSettings& InSettings,
                               TConstArrayView<V> AuthoringMetres, const TAtomic<bool>* Cancelled, TConstArrayView<uint8> BindSkin,
                               TOptional<V> StationaryOffset)
{
    if (Surface.IsEmpty() || Surface.Num() != Normals.Num() || Faces.IsEmpty() || InSettings.Paint.IsEmpty())
        return false;
    for (const V& P : Surface) if (P.ContainsNaN()) return false;
    for (const V& P : Normals) if (P.ContainsNaN()) return false;
    for (const V& P : AuthoringMetres) if (P.ContainsNaN()) return false;
    for (const auto& Paint : InSettings.Paint) if (Paint.Point.ContainsNaN()) return false;
    for (const auto& Face : Faces)
        if (!Surface.IsValidIndex(Face.X) || !Surface.IsValidIndex(Face.Y) || !Surface.IsValidIndex(Face.Z)) return false;
    *this = FSurfaceSimulation();
    Settings = InSettings;
    if (!AuthoringMetres.IsEmpty() && AuthoringMetres.Num() != Surface.Num())
        return false;
    TArray<V> Centers;
    Centers.Reserve(Surface.Num());
    for (int I = 0; I < Surface.Num(); ++I)
    {
        const V P = Surface[I];
        Centers.Add(AuthoringMetres.IsEmpty() ? V(-P.X, P.Z, P.Y) * .01f : AuthoringMetres[I]);
    }
    TArray<FSkirtBoneWeights> Skin = Settings.Skin;
    TArray<FBindInfluence> BindBones;
    TArray<FSkirtBoneWeights> BindWeights;
    if (!BindSkin.IsEmpty() && (AuthoringMetres.IsEmpty() || !ReadBindSkin(BindSkin, Surface.Num(), BindBones, BindWeights))) return false;
    TArray<V> AssetCenters(Surface);
    if (!Skin.IsEmpty() && Skin.Num()!=Surface.Num()) return false;
    BoneWeights.Reset();
    TArray<int32> Owner;
    FBox3f Box(ForceInit);
    for (int I = 0; I < Centers.Num(); ++I)
    {
        Owner.Add(I);
        Box += Centers[I];
    }
    for (const auto& F : Faces)
        if (!Centers.IsValidIndex(F.X) || !Centers.IsValidIndex(F.Y) || !Centers.IsValidIndex(F.Z))
            return false;
    const float Span = Box.GetSize().GetMax();
    if (!(Span > 0.f) || !FMath::IsFinite(Span)) return false;
    const float End = Span * Settings.Reduction;
    // Weld coincident section/UV vertices, then use disjoint pairs ordered by the UCS distance/valence cost.
    auto Merge = [&](float Radius, bool bWeld, bool bShape = false) {
        TArray<TSet<int32>> Links;
        Links.SetNum(Centers.Num());
        // The initial weld map contains one entry per triangle incidence, including shared edges.
        TArray<TArray<int32>> WeldLinks;
        if (bWeld && (!Skin.IsEmpty() || !BindWeights.IsEmpty())) WeldLinks.SetNum(Centers.Num());
        for (const auto& F : Faces)
            for (int K = 0; K < 3; ++K)
            {
                int A = Owner[F[K]], B = Owner[F[(K + 1) % 3]];
                if (A != B)
                {
                    Links[A].Add(B);
                    Links[B].Add(A);
                    if (!WeldLinks.IsEmpty())
                    {
                        WeldLinks[A].Add(B);
                        WeldLinks[B].Add(A);
                    }
                }
            }
        TArray<FReductionPair> Pairs;
        TMap<FIntVector, TArray<int>> Cells;
        auto Cell = [&](V P) {
            const V Grid = P / (2.f * Radius);
            return FIntVector(FMath::FloorToInt(Grid.X), FMath::FloorToInt(Grid.Y), FMath::FloorToInt(Grid.Z));
        };
        if (!bShape)
        for (int I = 0; I < Centers.Num(); ++I)
            if (Owner[I] == I)
                Cells.FindOrAdd(Cell(Centers[I])).Add(I);
        for (int A = 0; A < Centers.Num(); ++A)
        {
            if (Cancelled && Cancelled->Load()) return;
            if (Owner[A] != A) continue;
            if (bShape)
            {
                FReductionPair Best{MAX_flt, A, INDEX_NONE};
                for (int B : Links[A])
                {
                    const float Distance = V::Dist(Centers[A], Centers[B]);
                    const float Cost = Distance * (1 + .5f * (FMath::Max(1, Links[A].Num()-1) +
                                                              FMath::Max(1, Links[B].Num()-1)));
                    if (Distance <= Radius && Cost < Best.Cost && CanCollapseEdge(Links, A, B))
                        Best = {Cost, A, B};
                }
                if (Best.B != INDEX_NONE) Pairs.Add(Best);
                continue;
            }
            const FIntVector Low = Cell(Centers[A] - V(Radius)), High = Cell(Centers[A] + V(Radius));
            for (int Z = Low.Z; Z <= High.Z; ++Z)
                for (int Y = Low.Y; Y <= High.Y; ++Y)
                    for (int X = Low.X; X <= High.X; ++X)
                        if (const auto* Bucket = Cells.Find(FIntVector(X, Y, Z)))
                            for (int K = Bucket->Num() - 1; K >= 0; --K)
                            {
                                int B = (*Bucket)[K];
                                if (A == B) continue;
                                float D = V::Dist(Centers[A], Centers[B]);
                                if (D <= Radius)
                                    Pairs.Add({D * (1 + .5f * (FMath::Max(1, Links[A].Num() - 1) +
                                                              FMath::Max(1, Links[B].Num() - 1))), A, B});
                            }
        }
        if (!bWeld && !Pairs.IsEmpty())
            SortClothPrimitives(MakeArrayView(Pairs), 2 * FMath::FloorLog2(uint32(Pairs.Num())),
                                [](const FReductionPair& A,const FReductionPair& B){return A.Cost<B.Cost;});
        TBitArray<> Used(false, Centers.Num());
        for (const auto& P : Pairs)
        {
            if (Used[P.A] || Used[P.B])
                continue;
            if (bWeld)
            {
                Owner[P.B] = P.A;
                // Each surviving neighbor transferred by JoinJob2 contributes the dead vertex's weights.
                if (!WeldLinks.IsEmpty())
                {
                    WeldLinks[P.A].Remove(P.B);
                    for (int32 Neighbor : WeldLinks[P.B])
                    {
                        if (Owner[Neighbor] != Neighbor || Neighbor == P.A) continue;
                        WeldLinks[Neighbor].Remove(P.B);
                        WeldLinks[Neighbor].AddUnique(P.A);
                        WeldLinks[P.A].AddUnique(Neighbor);
                        if (!Skin.IsEmpty()) Skin[P.A].Merge(Skin[P.B]);
                        if (!BindWeights.IsEmpty()) BindWeights[P.A].Merge(BindWeights[P.B]);
                    }
                }
            }
            else
            {
                Owner[P.A] = P.B;
                if (!Skin.IsEmpty()) Skin[P.B].Merge(Skin[P.A]);
                if (!BindWeights.IsEmpty()) BindWeights[P.B].Merge(BindWeights[P.A]);
                Centers[P.B] += (Centers[P.A] - Centers[P.B]) * .5f;
                if (Settings.UseSourceSurface) AssetCenters[P.B] += (AssetCenters[P.A] - AssetCenters[P.B]) * .5f;
                Used[P.A] = true;
            }
            Used[P.B] = true;
        }
        for (int& I : Owner)
            while (Owner[I] != I)
                I = Owner[I];
    };
    Merge(Span * .001f, true);
    for (auto& Weights : Skin) Weights.Normalize();
    for (auto& W : BindWeights) W.Normalize();
    auto Reduce = [&](float Radius, float Limit, bool bShape)
    {
        float Growth = 2;
        for (int K = 0; K < 100; ++K)
        {
            if (Cancelled && Cancelled->Load()) return;
            Merge(Radius, false, bShape);
            if (Radius >= Limit)
            {
                if (K < 99) Merge(Limit, false, bShape);
                break;
            }
            Growth = FMath::Max(Growth * .93f, 1.1f);
            Radius = FMath::Min(Radius * Growth, Limit);
        }
        for (auto& W : BindWeights) W.Normalize();
    };
    if (End > Span * .001f) Reduce(FMath::Min(Span * .002f, End), End, false);
    const float ShapeEnd = Span * FMath::Clamp(Settings.ShapeDistance, 0.f, 1.f);
    if (ShapeEnd > End) Reduce(FMath::Min(FMath::Max(Span * .002f, End), ShapeEnd), ShapeEnd, true);
    if (Cancelled && Cancelled->Load()) return false;
    TArray<FBindInfluence> PlacedBones;
    if (StationaryOffset.IsSet() && !BindBones.IsEmpty())
    {
        ContactResetOffset = StationaryOffset.GetValue();
        const V Offset(-ContactResetOffset.X, ContactResetOffset.Z, ContactResetOffset.Y);
        PlacedBones = BindBones;
        for (auto& Bone : PlacedBones)
            Bone.Bone[3] += FVector4f(Offset * .01f, 0.f);
    }
    TArray<V> GeometricMetres;
    TArray<int32> Compact;
    Compact.Init(INDEX_NONE, Centers.Num());
    for (int I = 0; I < Centers.Num(); ++I)
        if (Owner[I] == I)
        {
            GeometricMetres.Add(Settings.UseSourceSurface ? V(-AssetCenters[I].X, AssetCenters[I].Z, AssetCenters[I].Y) / 100.f : Centers[I]);
            Compact[I] = Rest.Add(Settings.UseSourceSurface ? AssetCenters[I] : V(-Centers[I].X, Centers[I].Z, Centers[I].Y) * 100.f);
            if (!BindWeights.IsEmpty())
            {
                const auto& W = BindWeights[I];
                FVector4f P(0,0,0,0), Placed(0,0,0,0);
                for (int K = 0; K < 4 && W.Weight[K] > 0.f; ++K)
                {
                    const auto& Bone = BindBones[W.Id[K]];
                    const auto Local = FBindInfluence::Transform(Bone.Bind, FVector4f(Centers[I], 1.f));
                    P += FBindInfluence::Transform(Bone.Bone, Local) * W.Weight[K];
                    if (!PlacedBones.IsEmpty())
                        Placed += FBindInfluence::Transform(PlacedBones[W.Id[K]].Bone, Local) * W.Weight[K];
                }
                SkinnedRest.Add(V(-P.X, P.Z, P.Y) * 100.f);
                if (!PlacedBones.IsEmpty() || Settings.SyncMode)
                {
                    const auto& World = PlacedBones.IsEmpty() ? P : Placed;
                    ContactResetMetres.Add(V(World.X, World.Y, World.Z));
                }
            }
            if (!Skin.IsEmpty())
            {
                Skin[I].Normalize();
                BoneWeights.Add(Skin[I].DrivenWeight());
            }
        }
    for (int& I : Owner)
        I = Compact[I];
    const int N = Rest.Num();
    Neighbors.SetNum(N);
    RestNormal.Init(V::ZeroVector, N);
    TSet<FIntVector> Unique;
    TMap<uint64, int32> Opposite;
    TArray<FIntVector> SourceFaces;
    TArray<int32> Representative;
    if (Settings.UseSourceSurface)
    {
        // The reducer reconstructs faces from the surviving links. Both diagonals of a
        // flattened four-point patch can survive a weld (e.g. the lining of a sleeve).
        TArray<TSet<int32>> Links;
        Links.SetNum(N);
        Representative.Init(INDEX_NONE, N);
        for (int I = 0; I < Owner.Num(); ++I) Representative[Owner[I]] = I;
        for (const auto& F : Faces)
            for (int K = 0; K < 3; ++K)
            {
                int A = Owner[F[K]], B = Owner[F[(K+1)%3]];
                if (A != B) { Links[A].Add(B); Links[B].Add(A); }
            }
        TArray<uint64> Keys;
        for (int A = 0; A < N; ++A)
            for (int B : Links[A]) if (A < B) Keys.Add(PairKey(A,B));
        Keys.Sort();
        auto HashEdge = [](uint64 Key) {
            return uint32(Key >> 32)*0x83B58237u + uint32(Key)*0x833E3E29u + 0xA9D919BFu;
        };
        TArray<FIntVector> Candidates;
        TSet<FIntVector> Discovered;
        for (int J : MeshBucketOrder(Keys.Num(), 2*N, [&](int I) { return HashEdge(Keys[I]); }))
        {
            int A = int(Keys[J] >> 32), B = int(uint32(Keys[J]));
            TArray<int32> Common = Links[A].Intersect(Links[B]).Array();
            Common.Sort();
            for (int C : Common)
            {
                int Lo = FMath::Min(A,C), Hi = FMath::Max(B,C);
                FIntVector F(Lo,A+B+C-Lo-Hi,Hi);
                if (!Discovered.Contains(F)) { Discovered.Add(F); Candidates.Add(F); }
            }
        }
        TMap<uint64,TArray<int>> OnEdge;
        TArray<uint64> Insertion;
        auto FaceOrder = MeshBucketOrder(Candidates.Num(), N, [&](int I) { return FaceHash(Candidates[I]); });
        for (int I : FaceOrder)
            for (int K=0; K<3; ++K)
            {
                uint64 Key=PairKey(Candidates[I][K], Candidates[I][(K+1)%3]);
                if (!OnEdge.Contains(Key)) Insertion.Add(Key);
                OnEdge.FindOrAdd(Key).Add(I);
            }
        TSet<FIntVector4> SeenQuads;
        TSet<int32> Removed;
        for (int J : MeshBucketOrder(Insertion.Num(), Candidates.Num()*2, [&](int I) { return HashEdge(Insertion[I]); }))
        {
            uint64 Key=Insertion[J];
            int A=int(Key >> 32), B=int(uint32(Key));
            const auto& List=OnEdge[Key];
            for (int I=0; I<List.Num(); ++I)
                for (int K=I+1; K<List.Num(); ++K)
                {
                    auto Third = [&](int Index) { auto F=Candidates[Index]; return F.X+F.Y+F.Z-A-B; };
                    int C=Third(List[I]), D=Third(List[K]);
                    V AB=Rest[B]-Rest[A];
                    V Left=(AB ^ (Rest[C]-Rest[A])).GetSafeNormal();
                    V Right=((Rest[D]-Rest[A]) ^ AB).GetSafeNormal();
                    if ((Left | Right) < .93969262f) continue;
                    auto ST=SegmentParameters(Rest[A], Rest[B], Rest[C], Rest[D], SMALL_NUMBER);
                    if (ST.X<=0 || ST.X>=1 || ST.Y<=0 || ST.Y>=1) continue;
                    int32 Ids[4]={A,B,C,D};
                    Algo::Sort(Ids);
                    FIntVector4 Quad(Ids[0],Ids[1],Ids[2],Ids[3]);
                    if (SeenQuads.Contains(Quad)) { Removed.Add(List[I]); Removed.Add(List[K]); }
                    else SeenQuads.Add(Quad);
                }
        }
        for (int I : FaceOrder)
            if (!Removed.Contains(I))
            {
                auto F=Candidates[I];
                SourceFaces.Emplace(Representative[F.X],Representative[F.Y],Representative[F.Z]);
            }
    }
    for (const auto& F : (Settings.UseSourceSurface ? MakeConstArrayView(SourceFaces) : Faces))
    {
        int A = Owner[F.X], B = Owner[F.Y], C = Owner[F.Z];
        if (A == B || A == C || B == C)
            continue;
        int Min = FMath::Min3(A, B, C), Max = FMath::Max3(A, B, C);
        FIntVector Key(Min, A + B + C - Min - Max, Max);
        if (Unique.Contains(Key))
            continue;
        Unique.Add(Key);
        FIntVector Tri(A, B, C);
        // Consistent outward orientation on this wraparound skirt, including its coincident lining.
        V Face = V::CrossProduct(Rest[B] - Rest[A], Rest[C] - Rest[A]);
        V Out = Rest[A] + Rest[B] + Rest[C];
        Out.Z = 0;
        if (Settings.UseSourceSurface || Settings.OrientToRenderNormals)
            Out = Normals[F.X] + Normals[F.Y] + Normals[F.Z];
        if (V::DotProduct(Face, Out) < 0)
        {
            Swap(Tri.Y, Tri.Z);
            Face = -Face;
        }
        Triangles.Add(Tri);
        for (int K = 0; K < 3; ++K)
        {
            int U = Tri[K], W = Tri[(K + 1) % 3], T = Tri[(K + 2) % 3];
            RestNormal[U] += Face.GetSafeNormal();
            uint64 Edge = PairKey(U, W);
            if (int32* Other = Opposite.Find(Edge))
            {
                if (*Other != INDEX_NONE)
                {
                    V N0 = V::CrossProduct(GeometricMetres[U] - GeometricMetres[*Other], GeometricMetres[W] - GeometricMetres[*Other]);
                    V N1 = V::CrossProduct(GeometricMetres[W] - GeometricMetres[T], GeometricMetres[U] - GeometricMetres[T]);
                    float Angle = Dihedral(GeometricMetres[W] - GeometricMetres[U], N0, N1);
                    if (FMath::IsFinite(Angle) && FMath::Abs(Angle) < FMath::DegreesToRadians(120.f))
                        Hinges.Add({U, W, *Other, T, Angle});
                    *Other = INDEX_NONE;
                }
            }
            else
            {
                Opposite.Add(Edge, T);
                Edges.Add({U, W, V::Dist(Rest[U], Rest[W])});
                Neighbors[U].Add(W);
                Neighbors[W].Add(U);
            }
        }
    }
    Fixed.SetNum(N);
    Parent.Init(INDEX_NONE, N);
    Root.Init(INDEX_NONE, N);
    Depth.Init(MAX_flt, N);
    TArray<uint64> EdgeKeys;
    TMap<uint64, TArray<int>> IncidentFaces;
    for (int I = 0; I < Triangles.Num(); ++I)
        for (int K = 0; K < 3; ++K)
            IncidentFaces.FindOrAdd(PairKey(Triangles[I][K], Triangles[I][(K + 1) % 3])).Add(I);
    IncidentFaces.GetKeys(EdgeKeys);
    EdgeKeys.Sort();
    auto EdgeOrder = MeshBucketOrder(EdgeKeys.Num(), 2 * N, [&](int I) {
        uint64 Key = EdgeKeys[I];
        return uint32(Key >> 32) * 0x83B58237u + uint32(Key) * 0x833E3E29u + 0xA9D919BFu;
    });
    TBitArray<> Added(false, Triangles.Num());
    TArray<FIntVector> Inserted;
    for (int I : EdgeOrder)
    {
        auto& FacesOnEdge = IncidentFaces[EdgeKeys[I]];
        FacesOnEdge.Sort([&](int A, int B) {
            auto L = Triangles[A], R = Triangles[B];
            return L.X + L.Y + L.Z < R.X + R.Y + R.Z;
        });
        for (int J : FacesOnEdge)
            if (!Added[J])
            {
                Inserted.Add(Triangles[J]);
                Added[J] = true;
            }
    }
    auto FaceOrder = MeshBucketOrder(Inserted.Num(), N, [&](int I) { return FaceHash(Inserted[I]); });
    Triangles.Reset();
    for (int I : FaceOrder) Triangles.Add(Inserted[I]);
    TArray<uint64> ProxyEdges;
    TSet<uint64> Seen;
    for (const auto& Face : Triangles)
        for (int K=0; K<3; ++K)
        {
            const uint64 Key=PairKey(Face[K],Face[(K+1)%3]);
            if (!Seen.Contains(Key)) { Seen.Add(Key); ProxyEdges.Add(Key); }
        }
    const auto ProxyOrder=MeshBucketOrder(ProxyEdges.Num(),2*N,[&](int I) {
        const uint64 Key=ProxyEdges[I];
        return uint32(Key>>32)*0x83B58237u+uint32(Key)*0x833E3E29u+0xA9D919BFu;
    });
    for (int I : ProxyOrder)
        ContactEdges.Emplace(int32(ProxyEdges[I]>>32),int32(uint32(ProxyEdges[I])));
    const V SourceCenter = Box.GetCenter();
    const V AssetCenter = V(-SourceCenter.X, SourceCenter.Z, SourceCenter.Y) * 100.f;
    TArray<FVector2f> UV;
    for (int I = 0; I < N; ++I)
    {
        V Direction = (Rest[I] - AssetCenter).GetSafeNormal();
        UV.Add(FVector2f(5 * (1 - Direction.Z), 5 * (1 + FMath::Atan2(-Direction.X, Direction.Y) / PI)) +
               FVector2f(I * .0001234f));
    }
    TArray<int> IncidentCount;
    IncidentCount.Init(0, N);
    RestNormal.Init(V::ZeroVector, N);
    TArray<V> FaceNormals, FaceTangents;
    RestTangent.Init(V::ZeroVector, N);
    for (auto F : Triangles)
    {
        auto BA = UV[F.Y] - UV[F.X], CA = UV[F.Z] - UV[F.X];
        float Det = BA.X * CA.Y - BA.Y * CA.X;
        float Sign = Det < 0 ? -1.f : 1.f;
        auto Coeff = FVector2f(CA.Y, -BA.Y) * Sign;
        TangentCoefficients.Add(Coeff);
        V AB = Rest[F.Y] - Rest[F.X], AC = Rest[F.Z] - Rest[F.X];
        V Tangent = (Coeff.X * AB + Coeff.Y * AC).GetSafeNormal();
        FaceTangents.Add(Tangent);
        FaceNormals.Add(V::CrossProduct(AB, AC).GetSafeNormal());
        for (int K = 0; K < 3; ++K)
            if (++IncidentCount[F[K]] <= 7)
            {
                RestTangent[F[K]] += Tangent;
                RestNormal[F[K]] += FaceNormals.Last();
            }
    }
    TArray<V> NormalSums = RestNormal, TangentSums = RestTangent;
    IncidentCount.Init(0, N);
    RestNormal.Init(V::ZeroVector, N);
    RestTangent.Init(V::ZeroVector, N);
    for (int F = 0; F < Triangles.Num(); ++F)
    {
        FIntVector NS, TS;
        for (int K = 0; K < 3; ++K)
        {
            int I = Triangles[F][K];
            if (++IncidentCount[I] > 7) { NS[K] = TS[K] = 0; continue; }
            NS[K] = V::DotProduct(NormalSums[I], FaceNormals[F]) < 0 ? -1 : 1;
            TS[K] = V::DotProduct(TangentSums[I], FaceTangents[F]) < 0 ? -1 : 1;
            RestNormal[I] += NS[K] * FaceNormals[F];
            RestTangent[I] += TS[K] * FaceTangents[F];
        }
        NormalSigns.Add(NS);
        TangentSigns.Add(TS);
    }
    for (int I = 0; I < N; ++I)
    {
        if (Neighbors[I].IsEmpty())
            return false;
        RestNormal[I].Normalize();
        const FSkirtPaint* Nearest = nullptr;
        float Best = MAX_flt;
        for (const auto& Paint : Settings.Paint)
        {
            float D = V::DistSquared(Rest[I], Paint.Point);
            if (D < Best)
            {
                Best = D;
                Nearest = &Paint;
            }
        }
        if (!Nearest) return false;
        MotionEnabled.Add((Nearest->Attribute & 8) == 0);
        PaintAttributes.Add(Nearest->Attribute);
        Fixed[I] = (Nearest->Attribute & 2) == 0;
        if (Fixed[I])
        {
            Root[I] = I;
            Depth[I] = 0;
        }
    }
    int AnchorCount = 0;
    for (int I = 0; I < N; ++I)
        if (Fixed[I] && Neighbors[I].ContainsByPredicate([&](int J) { return !Fixed[J]; }))
        {
            RestCenter += Rest[I];
            ++AnchorCount;
        }
    if (AnchorCount) RestCenter /= float(AnchorCount);
    // UCS visits one ring at a time. A movable parent is ranked by how
    // straight it continues its own branch; fixed parents use distance in metres.
    TArray<int32> Frontier;
    for (int I = 0; I < N; ++I)
        if (Fixed[I])
            Frontier.Add(I);
    TArray<float> NextDistance;
    NextDistance.Init(MAX_flt, N);
    float MaxDepth = 0;
    while (!Frontier.IsEmpty())
    {
        for (int I : Frontier)
        {
            if (!Fixed[I])
            {
                float Best = MAX_flt;
                for (int J : Neighbors[I])
                {
                    if (Root[J] == INDEX_NONE)
                        continue;
                    const V D = Rest[J] - Rest[I];
                    float Cost =
                        Fixed[J] ? D.Size() * .01f
                                 : FMath::Acos(FMath::Clamp(
                                       V::DotProduct(D.GetSafeNormal(), (Rest[Parent[J]] - Rest[J]).GetSafeNormal()),
                                       -1.f, 1.f));
                    if (Cost < Best)
                    {
                        Best = Cost;
                        Parent[I] = J;
                    }
                }
                if (Parent[I] == INDEX_NONE)
                    return false;
                Root[I] = Root[Parent[I]];
                Depth[I] = Depth[Parent[I]] + V::Dist(GeometricMetres[I], GeometricMetres[Parent[I]]);
                MaxDepth = FMath::Max(MaxDepth, Depth[I]);
            }
            Order.Add(I);
        }
        TArray<int32> Next;
        for (int I : Frontier)
            for (int J : Neighbors[I])
                if (Root[J] == INDEX_NONE)
                {
                    if (NextDistance[J] == MAX_flt)
                        Next.Add(J);
                    NextDistance[J] = FMath::Min(NextDistance[J], V::DistSquared(Rest[I], Rest[J]));
                }
        Next.StableSort([&](int A, int B) { return NextDistance[A] < NextDistance[B]; });
        Frontier = MoveTemp(Next);
    }
    if (MaxDepth <= SMALL_NUMBER || Order.Num() != N)
        return false;
    for (float& D : Depth)
        D /= MaxDepth;
    TArray<TArray<int>> Children;
    Children.SetNum(N);
    for (int I : Order)
        if (Parent[I] != INDEX_NONE) Children[Parent[I]].Add(I);
    Order.Reset();
    for (int I = 0; I < N; ++I)
        if (Fixed[I])
        {
            TArray<int> Stack{I};
            while (!Stack.IsEmpty())
            {
                int J = Stack.Pop(EAllowShrinking::No);
                Order.Add(J);
                for (int K = Children[J].Num() - 1; K >= 0; --K) Stack.Add(Children[J][K]);
            }
        }
    DistanceLinks = Neighbors;
    for (const auto& H : Hinges)
    {
        float Ratio = V::Dist(Rest[H.C], Rest[H.D]) / V::Dist(Rest[H.A], Rest[H.B]);
        if (FMath::Abs(FMath::Cos(H.Angle)) >= .9396926f && FMath::Abs(Ratio - 1.f) <= .3f)
        {
            DistanceLinks[H.C].AddUnique(H.D);
            DistanceLinks[H.D].AddUnique(H.C);
        }
    }
    float SquaredLengths = 0;
    int Samples = 0;
    const int Stride = FMath::Max(Triangles.Num() / 100, 1);
    for (int J = 0; J < Triangles.Num(); J += Stride)
        for (int K = 0; K < 3; ++K)
        {
            const auto F = Triangles[J];
            SquaredLengths += V::DistSquared(Rest[F[K]], Rest[F[(K + 1) % 3]]);
            ++Samples;
        }
    if (!Samples) return false;
    const float Reach = 1.5f * FMath::Sqrt(SquaredLengths / Samples);
    for (int I = 0; I < Surface.Num(); ++I)
    {
        const int A = Owner[I];
        if (Cancelled && Cancelled->Load()) return false;
        if (Fixed[A])
            continue;
        TArray<int> Stack{A}, Candidates;
        TBitArray<> Visited(false, N);
        while (!Stack.IsEmpty())
        {
            int J = Stack.Pop(EAllowShrinking::No);
            if (Visited[J])
                continue;
            Visited[J] = true;
            if (V::Dist(Surface[I], Rest[J]) >= Reach)
                continue;
            Candidates.Add(J);
            for (int K : Neighbors[J])
                if (!Visited[K])
                    Stack.Add(K);
        }
        Candidates.Sort(
            [&](int L, int R) { return V::DistSquared(Surface[I], Rest[L]) < V::DistSquared(Surface[I], Rest[R]); });
        if (Candidates.IsEmpty())
            Candidates.Add(A);
        FBinding B;
        B.RenderIndex = I;
        B.Count = FMath::Min(4, Candidates.Num());
        float Sum = 0;
        for (int K = 0; K < B.Count; ++K)
        {
            auto& W = B.Influences[K];
            W.ProxyIndex = Candidates[K];
            W.LocalOffset = Surface[I] - Rest[W.ProxyIndex];
            W.LocalNormal = Normals[I];
            W.Weight = FMath::Pow(FMath::Max(0.f, 1 - W.LocalOffset.Size() / Reach), 3.f);
            Sum += W.Weight;
        }
        if (Sum <= SMALL_NUMBER)
        {
            B.Count = 1;
            B.Influences[0].Weight = 1;
        }
        else
            for (int K = 0; K < B.Count; ++K)
                B.Influences[K].Weight /= Sum;
        Bindings.Add(B);
    }
    if (!ValidateBindings(Bindings, N, Surface.Num()))
        return false;
    Reset();
    return true;
}

void FSurfaceSimulation::SerializeBuiltData(FArchive& Ar)
{
    // Only immutable output of Build. Clocks, velocities, contacts and poses belong to each player.
    Ar << Rest << Fixed << PaintAttributes << Triangles << Bindings << RestCenter << RestNormal << RestTangent
       << TangentCoefficients << TangentSigns << NormalSigns << ContactEdges << MotionEnabled << BoneWeights
       << Edges << Hinges << DistanceLinks << Parent << Root << Order << Depth;
    if (Ar.IsLoading() ? !Ar.AtEnd() : !SkinnedRest.IsEmpty()) Ar << SkinnedRest;
}

bool FSurfaceSimulation::StartFromBuiltData(const FSkirtSettings& InSettings, int32 RenderCount)
{
    const int32 N = Rest.Num(), F = Triangles.Num();
    if ((!SkinnedRest.IsEmpty() && SkinnedRest.Num() != N) || !ValidateBindings(Bindings, N, RenderCount) || F == 0 || Fixed.Num() != N || PaintAttributes.Num() != N ||
        RestNormal.Num() != N || RestTangent.Num() != N || TangentCoefficients.Num() != F || TangentSigns.Num() != F ||
        NormalSigns.Num() != F || MotionEnabled.Num() != N || (!BoneWeights.IsEmpty() && BoneWeights.Num() != N) ||
        Parent.Num() != N || Root.Num() != N || Order.Num() != N || Depth.Num() != N || DistanceLinks.Num() != N)
        return false;
    for (const auto& Face : Triangles)
        if (!Rest.IsValidIndex(Face.X) || !Rest.IsValidIndex(Face.Y) || !Rest.IsValidIndex(Face.Z)) return false;
    // Serialized constraints are indexed every substep. Validate once, before Reset uses the pose.
    TBitArray<> Seen(false, N);
    if (RestCenter.ContainsNaN()) return false;
    for (int32 I : Order)
    {
        if (!Rest.IsValidIndex(I) || Seen[I] || !Rest.IsValidIndex(Root[I]) || !Fixed[Root[I]] ||
            Rest[I].ContainsNaN() || RestNormal[I].ContainsNaN() || RestTangent[I].ContainsNaN() ||
            InitialPose()[I].ContainsNaN() || !FMath::IsFinite(Depth[I]) ||
            (!BoneWeights.IsEmpty() && !FMath::IsFinite(BoneWeights[I]))) return false;
        const int32 P = Parent[I];
        if (Fixed[I] ? (P != INDEX_NONE || Root[I] != I) :
            (!Rest.IsValidIndex(P) || !Seen[P] || Root[P] != Root[I])) return false;
        for (int32 J : DistanceLinks[I]) if (!Rest.IsValidIndex(J)) return false;
        Seen[I] = true;
    }
    for (const auto& E : ContactEdges)
        if (!Rest.IsValidIndex(E.X) || !Rest.IsValidIndex(E.Y)) return false;
    for (const auto& E : Edges)
        if (!Rest.IsValidIndex(E.A) || !Rest.IsValidIndex(E.B) || !FMath::IsFinite(E.Length)) return false;
    for (const auto& H : Hinges)
        if (!Rest.IsValidIndex(H.A) || !Rest.IsValidIndex(H.B) || !Rest.IsValidIndex(H.C) ||
            !Rest.IsValidIndex(H.D) || !FMath::IsFinite(H.Angle)) return false;
    Settings = InSettings;
    Reset();
    return true;
}

void FSurfaceSimulation::SetStationaryPartner(FSurfaceSimulation* InPartner, V Offset, bool bEnableContacts)
{
    MutualContacts.Reset();
    Partner = InPartner;
    bPartnerContacts = bEnableContacts;
    PartnerOffset = Offset;
    if (Partner)
    {
        Partner->Reset();
        Partner->FrameOrigin = Partner->PreviousOrigin = Partner->SubstepOrigin = Partner->OldSubstepOrigin = Offset;
        Partner->StepCenter = Partner->RestCenter + Offset;
        const bool UsePlacedPose = Partner->ContactResetOffset == Offset && !Partner->ContactResetMetres.IsEmpty();
        for (int I=0; I<Partner->Rest.Num(); ++I)
        {
            V P = Partner->InitialPose()[I] + Offset;
            if (UsePlacedPose)
            {
                const V World = Partner->ContactResetMetres[I];
                P = V(-World.X, World.Z, World.Y) * 100.f;
            }
            Partner->Position[I] = Partner->PhysicalPosition[I] = Partner->DisplayPosition[I] = P;
        }
    }
}

void FSurfaceSimulation::Reset()
{
    LastColliderFrame.Reset();
    PreviousColliderStep.Reset();
    CurrentColliderStep.Reset();
    SubstepColliders.Reset();
    SubstepContactNormals.Reset();
    SphereVertexPenetration = SphereFacePenetration = FVector4f(0,0,0,0);
    StepTurn = PriorFrameTurn = ComponentTurn = Q::Identity;
    FrameTime = SolverTime = PriorUpdatedTime = 0;
    SelfContacts.Reset();
    MutualContacts.Reset();
    ContactCounts = FIntVector::ZeroValue;
    bContactUpdateHasSteps = false;
    LastBoneShift = StepBoneShift = 0;
    Steps = 0;
    FrameOrigin = PreviousOrigin = SubstepOrigin = OldSubstepOrigin = SmoothedVelocity = MovingAir = V::ZeroVector;
    ZoneTime = -10000.f;
    MovingTime = -10000.f;
    StepCenter = RestCenter;
    Position = InitialPose();
    PhysicalPosition = Position;
    DisplayPosition = Position;
    RealDelta.Init(V::ZeroVector, Rest.Num());
    Velocity.Init(V::ZeroVector, Rest.Num());
    Friction.Init(0, Rest.Num());
    StaticFriction.Init(0, Rest.Num());
    Poses.SetNum(Rest.Num());
    UpdateFrames();
    if (Partner) SetStationaryPartner(Partner,PartnerOffset,bPartnerContacts);
}

void FSurfaceSimulation::ResetClothPose()
{
    // A running UCS team resets its particle clock and pose. Its intersection
    // grid and the flags produced on the previous frame still belong to the team.
    auto SelfHistory=MoveTemp(SelfContacts);
    auto MutualHistory=MoveTemp(MutualContacts);
    Reset();
    SelfHistory.InvalidateCandidates();
    MutualHistory.InvalidateCandidates();
    SelfContacts=MoveTemp(SelfHistory);
    MutualContacts=MoveTemp(MutualHistory);
}

void FSurfaceSimulation::ApplyRuntimeSettings(FSkirtSettings NewSettings)
{
    NewSettings.Colliders = MoveTemp(Settings.Colliders);
    Settings = MoveTemp(NewSettings);
}

void FSurfaceSimulation::UpdateFrames()
{
    TArray<V> Normals;
    Normals.Init(V::ZeroVector, Rest.Num());
    TArray<V> Tangents;
    Tangents.Init(V::ZeroVector, Rest.Num());
    for (int J = 0; J < Triangles.Num(); ++J)
    {
        auto F = Triangles[J];
        V AB = Position[F.Y] - Position[F.X], AC = Position[F.Z] - Position[F.X];
        V N = V::CrossProduct(AB, AC).GetSafeNormal();
        V T = (TangentCoefficients[J].X * AB + TangentCoefficients[J].Y * AC).GetSafeNormal();
        for (int K = 0; K < 3; ++K)
        {
            Normals[F[K]] += NormalSigns[J][K] * N;
            Tangents[F[K]] += TangentSigns[J][K] * T;
        }
    }
    for (int I = 0; I < Rest.Num(); ++I)
    {
        V N = Normals[I].GetSafeNormal();
        Q Swing = Q::FindBetweenNormals(RestNormal[I], N);
        V T = Swing.RotateVector(RestTangent[I]);
        Poses[I] = {Position[I], Q(N, AngleAround(N, T, Tangents[I])) * Swing};
    }
}

void FSurfaceSimulation::Map(TArrayView<V> Surface, TArrayView<V> Normals) const
{
    ApplyBindings(Bindings, Poses, Surface, Normals);
}

void FSurfaceSimulation::UpdateEquipmentColliders(int32 BaseCount, TConstArrayView<FSkirtCollider> Shapes,
    TConstArrayView<FTransform3f> ShapePoses, bool bNewRegistration)
{
    Settings.Colliders.SetNum(BaseCount, EAllowShrinking::No);
    Settings.Colliders.Append(Shapes.GetData(), Shapes.Num());
    if (bNewRegistration)
    {
        // A replacement has no swept segment connecting it to the old garment.
        LastColliderFrame = TArray<FTransform3f>(ShapePoses);
        PreviousColliderStep = CurrentColliderStep = LastColliderFrame;
    }
}

void FSurfaceSimulation::BeginContactUpdate()
{
    if (ContactUpdateDepth++ == 0)
    {
        SelfContacts.BeginUpdate();
        MutualContacts.BeginUpdate();
        if (Partner) Partner->BeginContactUpdate();
        bContactUpdateHasSteps = false;
    }
}

void FSurfaceSimulation::EndContactUpdate()
{
    check(ContactUpdateDepth > 0);
    if (--ContactUpdateDepth != 0) return;
    if (Partner) Partner->EndContactUpdate();
    if (bContactUpdateHasSteps)
    {
        // Publish intersection flags after all substeps for the next update; broadphase and inverse masses stay frozen within it.
        if (Settings.SelfMode)
        {
            const auto Input=MakeContactTeamInput(FTransform3f::Identity,false);
            ContactCounts.Z=SelfContacts.FinishIntersections(MakeArrayView(&Input,1));
        }
        if (Partner && bPartnerContacts)
        {
            const FContactTeamInput Inputs[]={MakeContactTeamInput(FTransform3f::Identity,false),
                Partner->MakeContactTeamInput(FTransform3f::Identity,false)};
            MutualContacts.FinishIntersections(Inputs);
            ContactCounts.Z=0;
            const auto& Flags=MutualContacts.GetIntersectionFlags();
            for (int32 Index=0; Index<Position.Num() && Index<Flags.Num(); ++Index)
                if (Flags[Index]) ++ContactCounts.Z;
        }
    }
}

void FSurfaceSimulation::Step(float YawDegrees,TArray<V>* StagePositions,TConstArrayView<FTransform3f> ColliderPose,
    V Translation,float WindSpeed,float BoneShift,TConstArrayView<V> AnimatedRest,bool bExactFixedSample)
{
    FContactUpdateScope ContactUpdate(*this);
    const FStepFrame Frame=BeginStepFrame(YawDegrees,ColliderPose,Translation,WindSpeed,BoneShift,AnimatedRest,bExactFixedSample);
    if (StagePositions) StagePositions->Reset();
    TArray<V> Stages;
    for (int32 Index=0; Index<Frame.Count; ++Index)
    {
        AdvanceSubstepPreMutual(PrepareSubstep(Frame),StagePositions?&Stages:nullptr,AnimatedRest);
        if (Partner)
        {
            Partner->AdvanceSubstepPreMutual({Q::Identity,PartnerOffset+Partner->RestCenter},nullptr,{});
            Partner->bContactUpdateHasSteps=true;
            if (bPartnerContacts) SolveClothContacts(Partner);
            else
            {
                ProjectColliderSurfaceContacts(Position,StaticDirty);
                Partner->ProjectColliderSurfaceContacts(Partner->Position,Partner->StaticDirty);
            }
            Partner->FinalizeSubstepPostMutual();
        }
        else ProjectColliderSurfaceContacts(Position,StaticDirty);
        FinalizeSubstepPostMutual(StagePositions?&Stages:nullptr);
        if (StagePositions) StagePositions->Append(Stages);
    }
    FinalizeDisplayPose(Frame);
}

FSurfaceSimulation::FStepFrame FSurfaceSimulation::BeginStepFrame(float YawDegrees,
    TConstArrayView<FTransform3f> ColliderPose,V Translation,float WindSpeed,float BoneShift,
    TConstArrayView<V> AnimatedRest,bool bExactFixedSample)
{
    check(AnimatedRest.IsEmpty() || AnimatedRest.Num() == Rest.Num());
    const auto Targets = AnimatedRest.IsEmpty() ? MakeConstArrayView(InitialPose()) : AnimatedRest;
    if (FrameTime == 0 && !AnimatedRest.IsEmpty())
        for (int32 I = 0; I < Rest.Num(); ++I)
            PhysicalPosition[I] = DisplayPosition[I] = Targets[I];
    check(ColliderPose.IsEmpty() || ColliderPose.Num()==Settings.Colliders.Num());
    if(LastColliderFrame.Num()!=ColliderPose.Num())
    {
        LastColliderFrame.Init(FTransform3f::Identity,ColliderPose.Num());
        CurrentColliderStep=LastColliderFrame;
    }
    constexpr float Dt = 1.f / 90;
    const float PreviousTime = FrameTime;
    FrameTime += Dt;
    const int Count = bExactFixedSample ? 1 : FMath::TruncToInt((FrameTime - SolverTime) / Dt);
    const Q Turn(V::UpVector, FMath::DegreesToRadians(YawDegrees));
    ZoneSpeed = WindSpeed;
    const V FrameDelta = Translation - FrameOrigin;
    const Q Relative = RelativeTurn(ComponentTurn, Turn);
    const float FrameAngle = FMath::RadiansToDegrees(2.f * FMath::Acos(FMath::Min(1.f,FMath::Abs(Relative.W))));
    const float Residual = 1.f - Settings.AnchorFollow;
    const bool Teleport = Steps > 0 && Settings.TeleportMode && (FrameDelta.Size() * Residual >= Settings.TeleportDistance ||
                          FrameAngle * Residual >= Settings.TeleportRotation);
    const bool Restart = Teleport && Settings.TeleportMode == 1;
    V EffectiveDelta = FrameDelta * Residual;
    if (Settings.Smoothing > SMALL_NUMBER && !Teleport)
    {
        if (Count)
        {
            V Speed = EffectiveDelta / Dt;
            if (Settings.MovementLimit >= 0) Speed = Speed.GetClampedToMaxSize(Settings.MovementLimit);
            SmoothedVelocity = FMath::Lerp(SmoothedVelocity, Speed, .01f + .99f * FMath::Pow(1.f - Settings.Smoothing, 3.f));
        }
        EffectiveDelta = SmoothedVelocity * Dt;
    }
    V Unshifted = EffectiveDelta * Settings.WorldInertia;
    if (Settings.MovementLimit >= 0) Unshifted = Unshifted.GetClampedToMaxSize(Settings.MovementLimit * Dt);
    if (Teleport) Unshifted = V::ZeroVector;
    const V FrameShiftVector = FrameDelta - Unshifted;
    MovingAir = -Unshifted / Dt / 100.f;
    if (Restart)
    {
        Steps = 0;
        SmoothedVelocity = V::ZeroVector;
        Velocity.Init(V::ZeroVector, Rest.Num());
        RealDelta.Init(V::ZeroVector, Rest.Num());
        Friction.Init(0, Rest.Num());
        StaticFriction.Init(0, Rest.Num());
        for (int I=0; I<Rest.Num(); ++I)
            DisplayPosition[I] = PhysicalPosition[I] = ComponentTurn.RotateVector(Targets[I]) + FrameOrigin;
    }
    float ShiftRatio = 1.f - Settings.WorldInertia * Residual;
    if (Settings.RotationSpeedLimit >= 0)
    {
        const float Degrees = FrameAngle * (1.f - ShiftRatio);
        if (Degrees > Settings.RotationSpeedLimit * Dt)
            ShiftRatio = 1.f - Settings.RotationSpeedLimit * Dt * (1.f - ShiftRatio) / Degrees;
    }
    // UCS takes component-world inertia from the synchronization target. The
    // animated fixed vertices still advance with this cloth's own transform.
    const Q FrameShift = Partner ? Q::Identity : InertiaSlerp(Q::Identity, Relative, Teleport ? 1.f : ShiftRatio);
    auto ShiftPoint = [&](V P) { return FrameOrigin + FrameShiftVector + FrameShift.RotateVector(P - FrameOrigin); };
    for (int I = 0; I < Rest.Num(); ++I)
    {
        PhysicalPosition[I] = ShiftPoint(PhysicalPosition[I]);
        DisplayPosition[I] = ShiftPoint(DisplayPosition[I]);
        Velocity[I] = FrameShift.RotateVector(Velocity[I]);
        RealDelta[I] = FrameShift.RotateVector(RealDelta[I]);
    }
    StepCenter = ShiftPoint(StepCenter);
    PreviousOrigin = ShiftPoint(PreviousOrigin);
    SubstepOrigin = ShiftPoint(SubstepOrigin);
    FrameOrigin = Translation;
    PriorFrameTurn = FrameShift * PriorFrameTurn;
    StepTurn = FrameShift * StepTurn;
    ComponentTurn = Turn;
    return {ColliderPose,AnimatedRest,Turn,PreviousTime,BoneShift,Count,bExactFixedSample};
}

FSurfaceSimulation::FPreparedSubstep FSurfaceSimulation::PrepareSubstep(const FStepFrame& Frame)
{
    constexpr float Dt=1.f/90;
    SolverTime = Frame.bExactFixedSample ? FrameTime : SolverTime + Dt;
    float T = Frame.bExactFixedSample ? 1.f : FMath::Clamp((SolverTime - PriorUpdatedTime) / (FrameTime - PriorUpdatedTime), 0.f, 1.f);
    PreviousColliderStep=CurrentColliderStep;
    for(int I=0;I<Frame.ColliderPose.Num();++I) CurrentColliderStep[I].Blend(LastColliderFrame[I],Frame.ColliderPose[I],T);

    const V OldFrameCenter = PriorFrameTurn.RotateVector(RestCenter) + PreviousOrigin;
    const V FrameCenter = Frame.Turn.RotateVector(RestCenter) + FrameOrigin;
    StepBoneShift = FMath::Lerp(LastBoneShift,Frame.BoneShift,T);
    OldSubstepOrigin = SubstepOrigin;
    SubstepOrigin = FMath::Lerp(PreviousOrigin, FrameOrigin, T);
    return {InertiaSlerp(PriorFrameTurn,Frame.Turn,T).GetNormalized(),FMath::Lerp(OldFrameCenter,FrameCenter,T)};
}

void FSurfaceSimulation::FinalizeDisplayPose(const FStepFrame& Frame)
{
    constexpr float Dt=1.f/90;
    const auto Targets=Frame.AnimatedRest.IsEmpty()?MakeConstArrayView(InitialPose()):Frame.AnimatedRest;
    const Q Turn=Frame.Turn;
    const float BoneShift=Frame.BoneShift, PreviousTime=Frame.PreviousTime;
    const auto ColliderPose=Frame.ColliderPose;
    if (Frame.Count)
    {
        bContactUpdateHasSteps = true;
        LastColliderFrame.Reset(ColliderPose.Num());
        LastColliderFrame.Append(ColliderPose.GetData(),ColliderPose.Num());
        PriorUpdatedTime = FrameTime;
        PriorFrameTurn = Turn;
        PreviousOrigin = FrameOrigin;
        LastBoneShift = BoneShift;
    }
    else { ContactCounts.X=0; ContactCounts.Y=0; }
    const float Interval = SolverTime + Dt - PreviousTime;
    const float T = Interval > SMALL_NUMBER ? (FrameTime - PreviousTime) / Interval : 1.f;
    // Keep the three relative clocks on the same epoch while 1/90 is still representable.
    if (FrameTime > 1024.f)
    {
        FrameTime -= 512.f;
        SolverTime -= 512.f;
        PriorUpdatedTime -= 512.f;
    }
    const float Blend = FMath::Min(1.f, Steps * Dt / FMath::Max(Settings.StabilizationTime, SMALL_NUMBER));
    for (int I = 0; I < Rest.Num(); ++I)
    {
        V Base = FrameOrigin + Turn.RotateVector(Targets[I]);
        if (!BoneWeights.IsEmpty()) Base.X += BoneShift*BoneWeights[I];
        if (Fixed[I])
        {
            Position[I] = DisplayPosition[I] = Base;
            continue;
        }
        V Forecast = FMath::Lerp(DisplayPosition[I], PhysicalPosition[I] + RealDelta[I], T);
        V RootP = FrameOrigin + Turn.RotateVector(Targets[Root[I]]);
        if (!BoneWeights.IsEmpty()) RootP.X += BoneShift*BoneWeights[Root[I]];
        DisplayPosition[I] = RootP + (Forecast - RootP).GetClampedToMaxSize(1.3f * V::Dist(Base, RootP));
        Position[I] = FMath::Lerp(Base, DisplayPosition[I], Blend * Settings.BlendWeight);
    }
    UpdateFrames();
}

void FSurfaceSimulation::AdvanceSubstepPreMutual(const FPreparedSubstep& Prepared,TArray<V>* StagePositions,
    TConstArrayView<V> AnimatedRest,bool bExternalMutual)
{
    const Q Turn=Prepared.Turn;
    const V EndCenter=Prepared.Center;
    constexpr float Dt = 1.f / 90;
    const float GravityDot = .5f + .5f * V::DotProduct(Turn.RotateVector(Settings.GravityDirection), Settings.GravityDirection);
    const Q OldTurn = StepTurn;
    const Q Relative = RelativeTurn(OldTurn, Turn);
    const float Dot = OldTurn | Turn;
    const float AngularSpeed = FMath::Abs(Dot) < .9999f ? 2.f * FMath::Acos(FMath::Abs(Dot)) / Dt : 0.f;
    const float HalfAngle = FMath::Abs(Relative.W) < .9999f ? FMath::Acos(Relative.W) : 0.f;
    const float SinHalf = FMath::Sin(HalfAngle);
    const V RotationAxis = FMath::Abs(SinHalf) > 1.e-6f ? V(Relative.X, Relative.Y, Relative.Z) / SinHalf : V::ZeroVector;
    const float TranslationSpeed = (EndCenter - StepCenter).Size() / Dt;
    auto LocalFollow = [&](float Speed, float Limit) {
        float Inertia = Settings.LocalInertia;
        if (Limit >= 0 && Speed * Inertia > Limit) Inertia = Limit / Speed;
        return 1.f - Inertia;
    };
    const float MoveFollow = LocalFollow(TranslationSpeed, Settings.LocalMovementLimit);
    const float TurnFollow = LocalFollow(FMath::RadiansToDegrees(AngularSpeed), Settings.LocalRotationLimit);
    const Q LocalShift = InertiaSlerp(Q::Identity, Relative, TurnFollow);
    auto AdvanceWind = [&](float& Time,float Speed) {
        Time += Dt * FMath::Min(1.5f,(.2f + .5f * Speed/7.5f)*Settings.WindFrequency);
    };
    if (ZoneSpeed > 0) AdvanceWind(ZoneTime, ZoneSpeed);
    float MovingSpeed = MovingAir.Size()*Settings.MovingWind;
    if (Settings.MovingWind > .01f) AdvanceWind(MovingTime, MovingSpeed);
    StepTurn = Turn;
    ++Steps;
    const float Blend = FMath::Min(1.f, Steps * Dt / FMath::Max(Settings.StabilizationTime, SMALL_NUMBER));
    const int N = Rest.Num();
    Position = PhysicalPosition;
    auto& ContactNormal = SubstepContactNormals;
    ContactNormal.Init(V::ZeroVector, N);
    if (StagePositions)
        StagePositions->SetNumUninitialized(8 * N);
    auto SampleRange = [&](int Stage, int Begin, int End) {
        if (StagePositions)
            FMemory::Memcpy(StagePositions->GetData() + Stage*N + Begin, Position.GetData() + Begin, (End-Begin)*sizeof(V));
    };
    auto Sample = [&](int Stage) { SampleRange(Stage,0,N); };
    SubstepEndCenter=EndCenter;
    SubstepRotationAxis=RotationAxis;
    SubstepAngularSpeed=AngularSpeed;
    SubstepBlend=Blend;
    TArray<V> Base, Change;
    auto& Origin=SubstepVelocityOrigins;
    Base.SetNumUninitialized(N);
    Origin.SetNumUninitialized(N);
    Change.SetNumZeroed(N);
    TArray<float> Mass;
    Mass.SetNumUninitialized(N);
    for (int I = 0; I < N; ++I)
    {
        Base[I] = SubstepOrigin + Turn.RotateVector(AnimatedRest.IsEmpty() ? InitialPose()[I] : AnimatedRest[I]);
        if (!BoneWeights.IsEmpty()) Base[I].X += StepBoneShift*BoneWeights[I];
        Mass[I] = Fixed[I] ? 0.f : 1.f / (1.f + 3.f * Friction[I] + 5.f * FMath::Square(1.f - Depth[I]));
        if (Fixed[I])
        {
            Origin[I] = Position[I] = Base[I];
            continue;
        }
        float DepthFollow = Settings.DepthInertia * (1 - Depth[I] * Depth[I]);
        float Carry = FMath::Lerp(MoveFollow, 1.f, DepthFollow);
        const Q Shift = InertiaSlerp(LocalShift, Relative, DepthFollow);
        Origin[I] = StepCenter + Shift.RotateVector(Position[I] - StepCenter) + Carry * (EndCenter - StepCenter);
        // UCS converts the authored damping to a per-step coefficient at 20% strength.
        const float Damping = Settings.HasDepthCurves ? Curve(Settings.DepthCurves[0], Depth[I]) : Settings.Damping;
        Velocity[I] = Shift.RotateVector(Velocity[I]) * ((1 - .2f * Damping) * Blend);
        Velocity[I] += Settings.GravityDirection * ((1.f - Settings.GravityFalloff * GravityDot) * Settings.Gravity * Dt);
        Velocity[I] += ExternalAcceleration * Dt;
        if ((ZoneSpeed > 0 || MovingSpeed > 0) && Settings.WindInfluence > 0)
        {
            float Phase = 2.f*4.19230645f + Root[I]*.0023963f*(1.f-Settings.WindSync)*100.f;
            V Air = WindForce(Settings,Phase,ZoneTime,V(0,1,0),ZoneSpeed) + WindForce(Settings,Phase,MovingTime,MovingAir,MovingSpeed);
            Velocity[I] += Air*(Dt*100.f*Settings.WindInfluence*(1-Friction[I])*FMath::Lerp(1.f,Depth[I]*Depth[I],Settings.WindDepth));
        }
        Position[I] = Origin[I] + Velocity[I] * Dt;
    }
    TArray<V> Basic;
    if (!AnimatedRest.IsEmpty())
        Basic = Base;
    else if (!BoneWeights.IsEmpty())
    {
        Basic.SetNumUninitialized(N);
        for (int I : Order)
        {
            int R=Root[I];
            Basic[I]=FMath::Lerp(Base[R]+Turn.RotateVector(Rest[I]-Rest[R]),Base[I],Settings.AnimationPoseRatio);
        }
    }
    Sample(0);
    auto TetherPass = [&](int Begin, int End) {
        for (int I = Begin; I < End; ++I)
        {
            if (Fixed[I])
                continue;
            int R = Root[I];
            const V RootP = Base[R];
            V T = Position[I] - RootP;
            float D = T.Size(), L = Basic.IsEmpty() ? V::Dist(Rest[I], Rest[R]) : V::Dist(Basic[I],Basic[R]);
            float Target = FMath::Clamp(D, L * (1 - Settings.Compression), L * 1.03f);
            V Correction =
                T.GetSafeNormal() * (Target - D) * FMath::Min(1.f, FMath::Abs(Target - D) / FMath::Max(.01f, .3f * L));
            Position[I] += Correction;
            Origin[I] += .7f * Correction;
        }
    };
    auto DistancePass = [&](int Begin, int End) {
        for (int I = Begin; I < End; ++I)
        {
            if (Fixed[I])
                continue;
            V C = V::ZeroVector;
            int32 Contributions = 0;
            const float Stiffness = Curve(Settings.Curves[0], Depth[I]);
            for (int J : DistanceLinks[I])
            {
                const V D = Position[J] - Position[I];
                const float L = D.Size();
                if (L < 1.e-6f) continue;
                const bool Vertical = Parent[J] == I || Parent[I] == J;
                const float Strength = FMath::Clamp(Vertical ? Stiffness : .5f * Stiffness, 0.f, 1.f);
                const float CombinedMass = Mass[I] + (Fixed[J] ? .02f : Mass[J]);
                float Length = V::Dist(Rest[I], Rest[J]);
                if (!Basic.IsEmpty()) Length = FMath::Lerp(Length,V::Dist(Base[I],Base[J]),Settings.AnimationPoseRatio);
                const V Normal = D * (1.f / L);
                const V Correction = (L - Length) * Strength * Normal / CombinedMass;
                C += Mass[I] * Correction;
                ++Contributions;
            }
            if (!Contributions) continue;
            C /= float(Contributions);
            Position[I] += C;
            Origin[I] += .3f * C;
        }
    };
    // UCS split jobs run both constraints of a particle range before the next range.
    // Use the serial reference schedule for teams participating in cloth contacts.
    const int RangeCount = Settings.SelfMode || Partner || bExternalMutual ? FMath::Min(5,N) : 1;
    auto ForEachRange = [&](auto&& Apply) {
        const float Stride = float(N) / RangeCount;
        for (int K=0; K<RangeCount; ++K)
            Apply(int(Stride*K), K+1==RangeCount ? N : int(Stride*(K+1)));
    };
    ForEachRange([&](int Begin, int End) {
        TetherPass(Begin,End);
        SampleRange(1,Begin,End);
        DistancePass(Begin,End);
    });
    Sample(2);
    TArray<Q> ParentRotation;
    ParentRotation.Init(Turn, N);
    TArray<float> InitialLength;
    InitialLength.SetNumZeroed(N);
    for (int I : Order)
        if (Parent[I] != INDEX_NONE)
            InitialLength[I] = V::Dist(Position[I], Position[Parent[I]]);
    for (int Iter = 0; Iter < 3; ++Iter)
    {
        for (int I : Order)
        {
            int P = Parent[I];
            if (P == INDEX_NONE)
                continue;
            V D = Position[I] - Position[P];
            const V RestDir = Basic.IsEmpty() ? (Rest[I]-Rest[P]).GetSafeNormal() : Turn.UnrotateVector((Basic[I]-Basic[P]).GetSafeNormal());
            V Target = ParentRotation[P].RotateVector(RestDir);
            float L = D.Size();
            if (L < SMALL_NUMBER)
                continue;
            float Angle = FMath::Acos(FMath::Clamp(V::DotProduct(D / L, Target), -1.f, 1.f));
            float Limit = FMath::DegreesToRadians(Curve(Settings.Curves[2], Depth[I]));
            float LimitRatio = Angle > Limit ? Settings.LimitStrength * (1 - Limit / Angle) : 0.f;
            const Q LimitArc = ConstraintArc(D / L, Target, LimitRatio);
            V Scaled = D * (FMath::Lerp(L, InitialLength[I], .5f) / L);
            V Rotated = LimitArc.RotateVector(Scaled);
            auto Correct = [&](V Child, V Par, float Attenuation) {
                Child /= 1 + 3 * Friction[I];
                Position[I] += Child;
                Origin[I] += Attenuation * Child;
                if (!Fixed[P])
                {
                    Par /= 1 + 3 * Friction[P];
                    Position[P] += Par;
                    Origin[P] += Attenuation * Par;
                }
            };
            if (Settings.UseAngleLimit)
                Correct(.4f * Scaled + .6f * Rotated - D, .4f * (Scaled - Rotated), .9f);
            D = Position[I] - Position[P];
            const V CurrentDir = D.GetSafeNormal();
            ParentRotation[I] = ConstraintArc(Target, CurrentDir) * ParentRotation[P];
            if (!Settings.UseRestoration) continue;
            const V AnimatedDir = Turn.RotateVector(RestDir);
            const Q RestoreArc = ConstraintArc(CurrentDir, AnimatedDir, .2f * Curve(Settings.Curves[1], Depth[I]) * FMath::Lerp(1.f - Settings.RestorationFalloff, 1.f, GravityDot));
            V C = RestoreArc.RotateVector(D) - D;
            float Pivot = .1f + .2f * Iter;
            Correct((1 - Pivot) * C, -Pivot * C, Settings.RestoreAttenuation);
        }
    }
    TArray<int> Counts;
    Sample(3);
    Counts.Init(0, N);
    // Compute the signed angle and quantize each correction in authoring metres.
    TArray<V> BendingPositions;
    BendingPositions.Reserve(N);
    for (const V& P : Position) BendingPositions.Add(V(-P.X, P.Z, P.Y) / 100.f);
    for (const auto& H : Hinges)
    {
        const V A = BendingPositions[H.A], B = BendingPositions[H.B], C = BendingPositions[H.C], D = BendingPositions[H.D];
        const V Edge = B - A;
        float Length = Edge.Size();
        V N0 = V::CrossProduct(A - C, B - C), N1 = V::CrossProduct(B - D, A - D);
        if (Length < 1.e-8f || N0.SizeSquared() == 0.f || N1.SizeSquared() == 0.f)
            continue;
        N0 /= N0.SizeSquared();
        N1 /= N1.SizeSquared();
        const float Error = Dihedral(Edge, N0, N1) - H.Angle;
        const float InverseLength = 1.f / Length;
        const int32 Indices[] = {H.C, H.D, H.A, H.B};
        const V Gradient[] = {Length * N0, Length * N1,
                              V::DotProduct(C - B, Edge) * InverseLength * N0 + V::DotProduct(D - B, Edge) * InverseLength * N1,
                              V::DotProduct(A - C, Edge) * InverseLength * N0 + V::DotProduct(A - D, Edge) * InverseLength * N1};
        float Sum = 0;
        for (int K = 0; K < 4; ++K)
            Sum += (Fixed[Indices[K]] ? .01f : Mass[Indices[K]]) * Gradient[K].SizeSquared();
        if (Sum == 0.f)
            continue;
        const float Lambda = (Error / Sum) * Settings.Bending;
        for (int K = 0; K < 4; ++K)
        {
            int I = Indices[K];
            const V Corr = Gradient[K] * (Mass[I] * Lambda);
            // Burst accumulates each correction in millionths of a metre.
            Change[I] += V(FMath::TruncToFloat(Corr.X * 1000000.f), FMath::TruncToFloat(Corr.Y * 1000000.f),
                           FMath::TruncToFloat(Corr.Z * 1000000.f));
            ++Counts[I];
        }
    }
    for (int I = 0; I < N; ++I)
    {
        if (Counts[I] && !Fixed[I])
        {
            const V Add = (Change[I] / Counts[I]) * 1.e-6f;
            Position[I] += V(-Add.X, Add.Z, Add.Y) * 100.f;
        }
        Change[I] = V::ZeroVector;
    }
    // Evaluate tapered capsules and spheres against the current substep transforms.
    Sample(4);
    const Q ContactOldTurn = InertiaSlerp(OldTurn, Turn, TurnFollow);
    struct FContactShape { V OldA, OldB, A, B; float R0, R1; Q NormalRotation; };
    TArray<FContactShape> Shapes;
    for (int J=0; J<Settings.Colliders.Num(); ++J)
    {
        if (DisabledColliders.Contains(J)) continue;
        const auto& Shape = Settings.Colliders[J];
        const FTransform3f& Old = CurrentColliderStep.IsEmpty() ? FTransform3f::Identity : PreviousColliderStep[J];
        const FTransform3f& Now = CurrentColliderStep.IsEmpty() ? FTransform3f::Identity : CurrentColliderStep[J];
        auto OldPoint = [&](V P) { return OldSubstepOrigin + OldTurn.RotateVector(Old.TransformPosition(P)); };
        auto NewPoint = [&](V P) { return SubstepOrigin + Turn.RotateVector(Now.TransformPosition(P)); };
        const V A = NewPoint(Shape.A), B = NewPoint(Shape.B);
        const Q NormalRotation = Turn * Now.GetRotation() * Old.GetRotation().Inverse() * ContactOldTurn.Inverse();
        Shapes.Add({FMath::Lerp(OldPoint(Shape.A), A, MoveFollow), FMath::Lerp(OldPoint(Shape.B), B, MoveFollow),
                    A,B,Shape.R0,Shape.R1,NormalRotation});
    }
    auto RadiusAt = [&](int I) {
        return FMath::Max(.01f, Settings.HasDepthCurves ? 100.f * Curve(Settings.DepthCurves[1],Depth[I]) : Settings.Radius);
    };
    SubstepColliders.Reset();
    if (Settings.CollisionMode == 1 || Settings.CollisionMode == 2)
        for (const auto& Shape : Shapes)
            if (FMath::Max(Shape.R0,Shape.R1)>0.f)
                SubstepColliders.Add({Shape.OldA,Shape.OldB,Shape.A,Shape.B,Shape.R0,Shape.R1});
    PrimaryColliderDirty.Reset();
    if (!SubstepColliders.IsEmpty())
    {
        SubstepRadii.SetNumUninitialized(N);
        for (int32 I=0; I<N; ++I) SubstepRadii[I]=RadiusAt(I);
        StaticProjectionStart=Position;
        PrimaryColliderDirty.Init(false,N);
    }
    for (int I = 0; I < N; ++I)
    {
        if (Fixed[I]) continue;
        V Push = V::ZeroVector, PushNormal = V::ZeroVector;
        int Contacts = 0;
        const float Radius = RadiusAt(I);
        if (Settings.CollisionMode == 1)
        for (const auto& Shape : Shapes)
        {
            const V Axis = Shape.OldB - Shape.OldA;
            const bool Capsule = Axis.SizeSquared() > SMALL_NUMBER;
            float T = Capsule ? FMath::Clamp(V::DotProduct(Position[I]-Shape.OldA,Axis) / Axis.SizeSquared(),0.f,1.f) : 0.f;
            V Normal = (Position[I] - Shape.OldA - T*Axis).GetSafeNormal();
            if (Capsule) Normal = Shape.NormalRotation.RotateVector(Normal);
            V Center = FMath::Lerp(Shape.A,Shape.B,T);
            float Gap = V::DotProduct(Position[I]-Center,Normal) - FMath::Lerp(Shape.R0,Shape.R1,T) - Radius;
            if (Gap <= 0)
            {
                Push -= Normal * Gap;
                PushNormal += Normal;
                ++Contacts;
            }
            if (Gap <= Radius)
            {
                ContactNormal[I] += Normal;
                Friction[I] = FMath::Max(Friction[I], 1 - FMath::Clamp(Gap / Radius, 0.f, 1.f));
            }
        }
        if (Contacts)
            Position[I] += Push / Contacts * FMath::Min(1.f, PushNormal.Size() / Contacts);
        ContactNormal[I].Normalize();
        Mass[I] = 1.f / (1.f + 3 * Friction[I] + 5 * FMath::Square(1 - Depth[I]));
    }
    if (Settings.CollisionMode == 2)
    {
        Counts.Init(0,N);
        for (const auto& Edge : Edges)
        {
            int A = Edge.A, B = Edge.B;
            if (Fixed[A] && Fixed[B]) continue;
            const V P = Position[A], Qp = Position[B];
            const float RA = RadiusAt(A), RB = RadiusAt(B), Band = .5f*(RA+RB);
            FBox3f EdgeBox(P-V(RA),P+V(RA));
            EdgeBox += Qp-V(RB); EdgeBox += Qp+V(RB);
            EdgeBox = EdgeBox.ExpandBy(Band);
            float MinGap = MAX_flt;
            int Hits = 0;
            V PushA{},PushB{},PushNormal{},NearNormal{};
            PushA = PushB = PushNormal = NearNormal = V::ZeroVector;
            for (const auto& Shape : Shapes)
            {
                FBox3f ColBox(ForceInit);
                for (const V End : {Shape.OldA,Shape.A}) { ColBox+=End-V(Shape.R0); ColBox+=End+V(Shape.R0); }
                for (const V End : {Shape.OldB,Shape.B}) { ColBox+=End-V(Shape.R1); ColBox+=End+V(Shape.R1); }
                if (!EdgeBox.Intersect(ColBox)) continue;
                auto ST = SegmentParameters(P,Qp,Shape.OldA,Shape.OldB);
                V Cloth = FMath::Lerp(P,Qp,ST.X);
                V Axis = FMath::Lerp(Shape.OldA,Shape.OldB,ST.Y);
                V Normal = (Cloth-Axis).GetSafeNormal();
                if (Shape.R0 != Shape.R1)
                {
                    ST = SegmentParameters(P,Qp,Shape.OldA+Shape.R0*Normal,Shape.OldB+Shape.R1*Normal);
                    Cloth = FMath::Lerp(P,Qp,ST.X);
                    Normal = (Cloth-FMath::Lerp(Shape.OldA,Shape.OldB,ST.Y)).GetSafeNormal();
                }
                if (Normal.IsNearlyZero()) continue;
                float Gap = ((Cloth-FMath::Lerp(Shape.A,Shape.B,ST.Y)) | Normal)
                    - FMath::Lerp(RA,RB,ST.X) - FMath::Lerp(Shape.R0,Shape.R1,ST.Y);
                if (Gap <= Band)
                {
                    NearNormal += Normal;
                    MinGap = FMath::Min(MinGap,Gap);
                }
                if (Gap <= 0)
                {
                    V Push = Normal * (-Gap / (FMath::Square(1-ST.X)+FMath::Square(ST.X)));
                    PushA += Push*(1-ST.X);
                    PushB += Push*ST.X;
                    PushNormal += Normal;
                    ++Hits;
                }
            }
            if (Hits && !PushNormal.IsNearlyZero())
            {
                float Scale = FMath::Min(1.f,PushNormal.Size()/Hits)/Hits;
                auto Accumulate = [&](int I,V Push) {
                    V D = Push * (Scale * 10000.f);
                    Change[I] += V(FMath::TruncToFloat(D.X),FMath::TruncToFloat(D.Y),FMath::TruncToFloat(D.Z));
                    ++Counts[I];
                };
                Accumulate(A,PushA);
                Accumulate(B,PushB);
            }
            if (MinGap <= Band && NearNormal.Normalize())
                for (int I : {A,B})
                    if (!Fixed[I])
                    {
                        ContactNormal[I] += NearNormal;
                        // Clamp edge friction to full contact when penetration occurs.
                        if (MinGap <= 0) Friction[I] = 1.f;
                    }
        }
        for (int I=0; I<N; ++I)
        {
            if (Counts[I]) Position[I] += .0001f * Change[I] / Counts[I];
            ContactNormal[I].Normalize();
            if (!Fixed[I]) Mass[I] = 1.f/(1.f+3.f*Friction[I]+5.f*FMath::Square(1-Depth[I]));
        }
    }
    for (int32 I=0; I<PrimaryColliderDirty.Num(); ++I)
        PrimaryColliderDirty[I]=!Fixed[I] && (Position[I]-StaticProjectionStart[I]).SizeSquared()>FMath::Square(.01f);
    Sample(5);
    RecordColliderSurfaceContacts(0,Position);
    ForEachRange([&](int Begin, int End) {
        DistancePass(Begin,End);
        SampleRange(6,Begin,End);
        for (int I = Begin; I < End; ++I)
            if (!Fixed[I])
            {
                if (MotionEnabled[I] && (Settings.UseMaxDistance || Settings.BackstopRadius > 0))
                {
                    V Projected = Position[I];
                    const float DepthSquared = FMath::Square(Depth[I]);
                    if (Settings.UseMaxDistance)
                        Projected = Base[I] + (Projected - Base[I]).GetClampedToMaxSize(100.f * Curve(Settings.DepthCurves[2], DepthSquared));
                    if (Settings.BackstopRadius > 0)
                    {
                        V Normal = RestNormal[I];
                        const V Forward = V::CrossProduct(RestTangent[I], Normal).GetSafeNormal();
                        switch (Settings.NormalAxis % 3)
                        {
                            case 0: Normal = V::CrossProduct(Normal, Forward); break;
                            case 2: Normal = Forward; break;
                            default: break;
                        }
                        if (Settings.NormalAxis >= 3) Normal = -Normal;
                        Normal = Turn.RotateVector(Normal);
                        float Gap = 100.f * Curve(Settings.Curves[3], DepthSquared);
                        V Center = Base[I] - (Gap + Settings.BackstopRadius) * Normal;
                        V D = Projected - Center;
                        float L = D.Size();
                        if (L > SMALL_NUMBER && L < Settings.BackstopRadius)
                            Projected = Center + D * (Settings.BackstopRadius / L);
                    }
                    const V Correction = (Projected - Position[I]) * Settings.BackstopStrength;
                    Position[I] += Correction;
                    Origin[I] += .95f * Correction;
                }
                if (StagePositions)
                    (*StagePositions)[7 * N + I] = Position[I];
            }
    });
    RecordColliderSurfaceContacts(1,Position);
    if (Settings.SelfMode) SolveClothContacts(nullptr,!bExternalMutual);
    // Apply positional friction before the final shared contact solve. Applying
    // it afterwards can move a repaired triangle back inside the collider.
    for (int I=0; I<N; ++I)
        if (!Fixed[I])
        {
            const V Contact = ContactNormal[I];
            const bool HasContact = !Contact.IsNearlyZero() && Friction[I] > 1.e-8f;
            if (HasContact && Settings.Friction > 0.f)
            {
                V Tangent = V::VectorPlaneProject(Position[I] - PhysicalPosition[I], Contact);
                float Speed = Tangent.Size() / Dt;
                StaticFriction[I] = FMath::Clamp(
                    StaticFriction[I] + (Speed < Settings.Friction * 100
                                             ? .04f
                                             : -FMath::Max((Speed - Settings.Friction * 100) / 20.f, .05f)),
                    0.f, 1.f);
                Position[I] -= Tangent * StaticFriction[I];
                Origin[I] -= Tangent * StaticFriction[I];
            }
            else
                StaticFriction[I] = FMath::Max(0.f, StaticFriction[I] - .05f);
        }
}

void FSurfaceSimulation::FinalizeSubstepPostMutual(TArray<V>* StagePositions)
{
    constexpr float Dt=1.f/90;
    const int32 N=Rest.Num();
    const auto& Origin=SubstepVelocityOrigins;
    const auto& ContactNormal=SubstepContactNormals;
    const V EndCenter=SubstepEndCenter, RotationAxis=SubstepRotationAxis;
    const float AngularSpeed=SubstepAngularSpeed, Blend=SubstepBlend;
    RecordColliderSurfaceContacts(3,Position);
    // All participants now share the final constrained positions. Reconstruct
    // velocities without any further positional edits on either side.
    for (int I=0; I<N; ++I)
        if (!Fixed[I])
        {
            const V Contact=ContactNormal[I];
            const bool HasContact=!Contact.IsNearlyZero() && Friction[I]>1.e-8f;
            V NewVelocity = (Position[I] - Origin[I]) / Dt;
            if (HasContact && Settings.Friction > 0.f && NewVelocity.SizeSquared() >= .0001f)
            {
                float Incidence = .5f + .5f * V::DotProduct(Contact, NewVelocity.GetSafeNormal());
                NewVelocity *= 1 - (1 - Incidence * Incidence) * Friction[I] * Settings.Friction;
            }
            Friction[I] *= .6f;
            const V Offset = Position[I] - EndCenter;
            const V Radial = Offset - V::DotProduct(Offset, RotationAxis) * RotationAxis;
            const V TangentialDir = V::CrossProduct(RotationAxis, Radial).GetSafeNormal();
            const float Alignment = FMath::Max(0.f, V::DotProduct(NewVelocity.GetSafeNormal(), TangentialDir));
            Velocity[I] = ((Settings.UseSpeedLimit ? NewVelocity.GetClampedToMaxSize(Settings.SpeedLimit) : NewVelocity) +
                           Radial * ((2 - Depth[I]) * FMath::Square(AngularSpeed) * Alignment *
                                     Settings.Centrifugal * .02f)) * Blend;
        }
    if (StagePositions)
        for (int I = 0; I < N; ++I)
            if (Fixed[I])
                (*StagePositions)[7 * N + I] = Position[I];
    for (int I = 0; I < N; ++I)
        RealDelta[I] = Position[I] - PhysicalPosition[I];
    PhysicalPosition = Position;
    StepCenter = EndCenter;
}
} // namespace UCSMesh
