// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UCSMultiTeamContacts.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UCSMutualCollisionSubsystem.generated.h"

class AActor;
struct FReferenceSkeleton;
class UAnimInstance;
class UUCSGarmentComponent;
class USkeletalMeshComponent;
struct FAnimNode_UCSBones;

UCLASS()
class UCSBONES_API UUCSMutualCollisionSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    void RegisterGarment(UUCSGarmentComponent& Component);
    void UnregisterGarment(UUCSGarmentComponent& Component);
    void RefreshRelationships(UUCSGarmentComponent& Component);
    void InvalidateGarment(UUCSGarmentComponent& Component);
    bool TryTick(UUCSGarmentComponent& Component,float Delta,uint64 Frame);
    virtual void Deinitialize() override;

private:
    friend class UUCSGarmentComponent;
    using FSlot = TWeakObjectPtr<UUCSGarmentComponent>;
    using FSkeletalMesh = TWeakObjectPtr<USkeletalMeshComponent>;

    struct FBoneNodeKey
    {
        FSkeletalMesh Mesh;
        TWeakObjectPtr<UAnimInstance> AnimInstance;
        int32 PropertyIndex = INDEX_NONE;
        FGuid NodeGuid;

        bool operator==(const FBoneNodeKey& Other) const
        {
            return Mesh == Other.Mesh && AnimInstance == Other.AnimInstance &&
                PropertyIndex == Other.PropertyIndex && NodeGuid == Other.NodeGuid;
        }
    };

    struct FBoneState
    {
        FBoneNodeKey Key;
        uint64 LastConsumedSerial = 0;
        TArray<FVector> LastRender;
    };

    struct FHybridBinding
    {
        FSlot Garment;
        TArray<FBoneNodeKey> Targets;
        TArray<FBoneNodeKey> ActiveBones;
        TArray<FBoneNodeKey> ProspectiveBones;
    };

    struct FGroup
    {
        TArray<FSlot> Members;
        TArray<FBoneNodeKey> Bones;
        TArray<FIntPoint> Pairs;
        UCSMesh::FMultiTeamContactSolver Solver, DisplaySolver;
        TArray<UCSMesh::FContactTeamInput> Inputs;
        bool bInvalidated = false;

        void Invalidate()
        {
            bInvalidated = true;
            Solver.Reset();
            DisplaySolver.Reset();
            Inputs.Reset();
        }
    };

    struct FActorSlots
    {
        TWeakObjectPtr<AActor> Owner;
        TArray<FSlot> Members;
        TArray<TSharedPtr<FGroup>> Groups;
        TArray<FHybridBinding> HybridBindings;
        TArray<FBoneState> Bones;
        bool bSynchronizing = false;
        bool bSyncRequested = false;
    };

    struct FPreparedGarment;
    struct FPreparedBone;
    bool AdvanceGroup(FActorSlots& ActorSlots, TArrayView<FPreparedGarment*> Members,
        TArrayView<FPreparedBone*> Bones, const TArray<FIntPoint>& Pairs, float Delta);
    static void FinishGroupPresentation(TArrayView<FPreparedGarment*> Members);
    static void WriteHybridBonePoses(TArrayView<FPreparedBone> Bones, TArray<FSkeletalMesh>& WrittenMeshes);
    static void PropagateBoneTransforms(const FReferenceSkeleton& Skeleton, TConstArrayView<FTransform> OriginalBases,
        const TBitArray<>& SimulatedMask, TBitArray<>& ModifiedMask, TArrayView<FTransform> SpaceBases);
    static FAnimNode_UCSBones* ResolveBoneNode(const FBoneNodeKey& Key);
    static bool AreCompiledPartners(const FBoneNodeKey& A, const FBoneNodeKey& B);
    static bool IsHybridGarmentActive(const UUCSGarmentComponent& Slot);
    static bool SharesHybridMesh(const FActorSlots& ActorSlots, const FSlot& A, const FSlot& B);
    static void SetHybridPrerequisites(UUCSGarmentComponent& Slot, TArray<FSkeletalMesh> Meshes);
    void RebuildLinks(FActorSlots& ActorSlots);
    void SynchronizeHybridBindings(FActorSlots& ActorSlots);
    void RefreshHybridBindings(UUCSGarmentComponent& Component);
    TArray<FGuid> GetActiveBoneNodeIds(const UUCSGarmentComponent& Component) const;

    TMap<TWeakObjectPtr<AActor>, TSharedPtr<FActorSlots>> Actors;
    bool bDeinitializing = false;
};
