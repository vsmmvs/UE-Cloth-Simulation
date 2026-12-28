// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"

namespace UCSMesh
{
struct FContactTeamInput
{
    TArrayView<FVector3f> Position;
    TConstArrayView<FVector3f> PhysicalPosition;
    TConstArrayView<uint8> Fixed, PaintAttributes;
    TConstArrayView<float> Depth, Friction;
    TConstArrayView<FIntPoint> ContactEdges;
    TConstArrayView<FIntVector> Triangles;
    // Radius samples in local metres along normalized cloth depth.
    float Thickness[16]{};
    TConstArrayView<TArray<float>> BindClearanceCm;
    // Per partner, sign of the line chain relative to each oriented bind face.
    TConstArrayView<TArray<int8>> LineSides;
    float BindOrientation = 1.f;
    float BindScale = 1.f;
    bool bBoneClothSurface = false;
    float ClothMass = 0.f;
    bool bRecoverInitialOverlaps = false;
    bool bRefreshEdgeParameters = false;
    int32 ContactRecoveryKey = 0;
    FVector3f SolverPlaneNormal = FVector3f::ZeroVector;
    FTransform3f LocalToSolver = FTransform3f::Identity;

    // The legacy stationary fixture can retain its exact authored metre pose.
    TConstArrayView<FVector3f> ResetMetres;
    const TBitArray<>* PreProjectedDirty = nullptr;
    using FStaticSurfaceProjection = TFunction<void(TArrayView<FVector3f>, TBitArray<>&)>;
    FStaticSurfaceProjection ProjectStaticSurface;
};

class UCSBONES_API FMultiTeamContactSolver
{
public:
    void Reset();
    void BeginUpdate();
    void InvalidateCandidates() { bBuilt=false; }
    // Views and callbacks are borrowed for this call. Empty Pairs means self
    // contacts when bSelf is set and there is exactly one team.
    FIntVector Solve(TConstArrayView<FContactTeamInput> Teams, TConstArrayView<FIntPoint> Pairs,
        bool bSelf = false, bool bLegacyBroadphase = false);
    int32 FinishIntersections(TConstArrayView<FContactTeamInput> Teams);
    const TBitArray<>& GetIntersectionFlags() const { return IntersectionFlags; }

private:
    struct FPrimitive
    {
        FIntVector Id;
        FBox3f Bounds;
        float Thickness, Clearance;
        uint8 VertexCount;
        bool bValid;
    };

    struct FGrid
    {
        float CellSize = 1.f, QueryPadding = 0.f;
        bool bCentreIndexed = false;
        TMap<FIntVector, TArray<int32, TInlineAllocator<4>>> Cells;
        TArray<int32> Oversized;
        struct FBoundsBlock
        {
            float Min[3][4], Max[3][4];
            uint32 Valid;
        };
        TArray<FBoundsBlock> Blocks;
        int32 FirstIndex = 0;
        FIntVector Cell(FVector3f Point) const;
        void Update(int32 Index, const FBox3f& OldBounds, const FBox3f& NewBounds);
        template<typename F> void Visit(const FBox3f& Bounds, F&& Visitor) const;
    };

    struct FTeam
    {
        int32 Offset = 0, ParticleCount = 0, EdgeCount = 0, FaceCount = 0, FaceOffset = 0;
        TArray<FPrimitive> Primitives;
        FGrid Grids[3];
        TArray<int32> AdjacencyOffsets, Adjacency;
        TArray<int32> DirtyPrimitives;
        TBitArray<> DirtyPrimitivesMask;
        TArray<int32> Partners;
        TArray<int32> PairBase;
        bool bUniquePrimitives = false;
        TArray<int32> EdgeOrder, EdgeRank;
        TArray<uint64> QueryStamps;
        TArray<FVector3f> WorkspacePositionsCm;
        TBitArray<> DirtyMask, ProjectionDirty;
        bool bStatic = false;
        bool bRecover = false;
        bool bRefresh = false;
        int32 RecoveryKey = 0;
    };

    struct FCandidateKey
    {
        FIntVector4 Id;
        bool bTriangle;
        bool operator==(const FCandidateKey& Other) const { return Id==Other.Id && bTriangle==Other.bTriangle; }
        friend uint32 GetTypeHash(const FCandidateKey& Key)
        {
            return HashCombineFast(HashCombineFast(GetTypeHash(Key.Id.X),GetTypeHash(Key.Id.Y)),
                HashCombineFast(HashCombineFast(GetTypeHash(Key.Id.Z),GetTypeHash(Key.Id.W)),GetTypeHash(Key.bTriangle)));
        }
    };

    struct FCandidate
    {
        FCandidateKey Key;
        float Thickness, Side;
        FVector3f RecoveryNormal;
        bool bRecover, bRefresh;
        int32 RecoverySign, FaceIndex;
        bool bClothPair;
    };

    struct FContact
    {
        // Snapshot immutable contact data once. A relaxation pass streams this
        // array without chasing indices into the larger dormant candidate set.
        FIntVector4 Id;
        FVector3f Normal;
        float Thickness;
        float SideOrU, W;
        int32 FaceIndex, RejectedAt;
        bool bRefresh, bClothPair;
    };

    struct FIntersection
    {
        FIntPoint Edge;
        FIntVector Face;
        int32 QueryIndex;
    };

    struct FLineContact
    {
        FIntPoint Edge;
        FIntVector Face;
        FVector3f Normal, Weights;
        float T, Gap, StepLimit, SheetReaction;
    };
    TArray<FLineContact> LineContacts;
    TArray<int32> ActiveLines;
    void FindLineContacts(FIntPoint Pair);
    void ProjectLineContacts(bool bReaction);
    void Build(TConstArrayView<FContactTeamInput> Teams);
    void Detect(int32 TeamIndex, int32 PrimitiveIndex, int32 PartnerIndex, bool bSupplement);
    void TestContact(int32 FirstTeam, int32 FirstIndex, int32 SecondTeam, int32 SecondIndex, bool bSupplement);
    bool Activate(FCandidate& Candidate, bool bSupplement);
    bool ActivateInto(FCandidate& Candidate, bool bSupplement, TArray<FContact>& Output,
        int32& PointFaces, bool& bRecovered) const;
    void ActivateRange(int32 First);
    void UpdateDirtyPrimitives();
    void MarkGridDirty(FTeam& Team, int32 Particle);
    float Relax();
    FBox3f BoundsFor(const FPrimitive& Primitive) const;

    // Scoped to Solve; TestContact can also run in supplemental grid passes.
    TConstArrayView<FContactTeamInput> ActiveInputs;
    TArray<FTeam> TeamState;
    TArray<FIntPoint> Pairs, NormalizedPairs;
    TArray<FVector3f> Now, Old, Predicted, PlaneNormals, GridSnapshotNow, GridSnapshotOld, FaceNormals;
    TArray<float> InverseMass;
    TArray<uint8> Pins;
    struct FAdjustment { int64 X, Y, Z; };
    TArray<FAdjustment> Change;
    TArray<int32> Counts, LastMoved;
    struct FRelaxShard
    {
        TArray<FAdjustment> Delta;
        TArray<int32> Contributions, Touched;
        float Residual = 0.f;
    };
    TArray<FRelaxShard> RelaxShards;
    int32 RelaxRevision = 0, NumPointFaceContacts = 0;
    TArray<FCandidate> Candidates;
    TMap<FCandidateKey, int32> KnownCandidates;
    TArray<int32> CandidateSlots;
    TArray<FContact> Contacts;
    // A byte per candidate allows workers to publish disjoint ranges safely.
    TArray<uint8> ActiveCandidates;
    TBitArray<> IntersectionFlags;
    struct FActivationShard
    {
        TArray<FContact> Output;
        int32 PointFaces = 0;
        bool bRecovered = false;
    };
    TArray<FActivationShard> ActivationShards;
    int32 FreshCandidates = 0;
    TArray<FIntersection> PriorIntersections, CurrentIntersections;
    int64 Frame = 0;
    uint64 QueryStamp = 0;
    bool bBoneSurfaces = false;
    bool bBuilt = false, bSelfContact = false, bRecoveredOverlap = false;
    bool bRefreshGrid = false, bGridDirty = false, bFaceNormalsCurrent = false;
    bool bCentreIndexed = false;
};
} // namespace UCSMesh
