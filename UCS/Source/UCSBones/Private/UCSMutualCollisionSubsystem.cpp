// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMutualCollisionSubsystem.h"
#include "AnimNode_UCSBones.h"
#include "AnimNode_UCSJointBones.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "UCSBoneMutualSetup.h"
#include "UCSGarmentComponent.h"
#include "UCSNativeMeshPlayer.h"
#include "GameFramework/Actor.h"

struct UUCSMutualCollisionSubsystem::FPreparedGarment
{
    FSlot Component;
    TWeakObjectPtr<UUCSNativeMeshPlayer> Player;
    TArray<FTransform3f> ColliderPoses;
    UUCSNativeMeshPlayer::FGarmentSampleFrame Samples;
    UCSMesh::FSurfaceSimulation::FStepFrame StepFrame;
    int64 Request = 0, StartSample = 0;
    int32 Steps = 0;
    TArray<FVector3f> FrozenPositions;
    TArray<uint8> FrozenParticles;
    bool bPresented = false, bPresentationOk = true;

    UCSMesh::FContactTeamInput MakeContactInput(const FTransform& SolverOrigin, bool bDisplay)
    {
        auto* Slot = Component.Get();
        auto& Simulation = Player->Simulation;
        auto Input = Simulation.MakeContactTeamInput(
            FTransform3f(Player->GarmentOrigin.GetRelativeTransform(SolverOrigin)), !bDisplay);
        FMemory::Memcpy(Input.Thickness, Slot->AppliedMutualThickness, sizeof(Input.Thickness));
        Input.ClothMass = Slot->AppliedMutualMass;
        Input.bRecoverInitialOverlaps = true;
        if (bDisplay)
        {
            FrozenPositions = Simulation.Position;
            FrozenParticles.Init(1, FrozenPositions.Num());
            Input.Position = FrozenPositions;
            Input.PhysicalPosition = FrozenPositions;
            Input.Fixed = FrozenParticles;
        }
        return Input;
    }

    bool IsCurrent() const
    {
        const auto* Slot=Component.Get();
        return Slot && Slot->IsRegistered() && Slot->IsActive() && Slot->IsComponentTickEnabled() &&
            Slot->TargetRig.IsValid() && Slot->RequestId==Request && Player.IsValid() &&
            Slot->Player.Get()==Player.Get() && Player->OwnsTarget();
    }
};

struct UUCSMutualCollisionSubsystem::FPreparedBone
{
    FBoneNodeKey Key;
    uint64 Serial = 0;
    FAnimNode_UCSBones::FSimulationFrame Frame;
    FTransform ComponentTransform;
    float Alpha = 1.f;
    TArray<int32> MeshBoneIndices;
    TArray<FTransform> SolvedTransforms;
    TArray<uint8> Fixed, Paint;
    TArray<FIntPoint> Edges;
    TArray<float> Depth, Friction;
    TArray<TArray<float>> BindClearance;
    TArray<TArray<int8>> LineSides;
    TArray<FVector> OldPositions, LastRender, PredictedWorld;
    TArray<FVector3f> ContactPositions, ContactOld, Predicted;

    FVector ReflectPlanarVector(const FVector& Vector) const
    {
        if (!Frame.bPlanar) return Vector;
        const FQuat Rotation = Frame.World.GetRotation();
        return Rotation.RotateVector(Rotation.UnrotateVector(Vector) * Frame.Signs);
    }

    FVector3f ToSolver(const FVector& Position, const FTransform& SolverOrigin) const
    {
        const FVector World = Frame.bPlanar ? ComponentTransform.GetLocation() +
            ReflectPlanarVector(Position - Frame.World.GetLocation()) : Position;
        return FVector3f(SolverOrigin.InverseTransformPosition(World));
    }

    FVector FromSolverDelta(const FVector3f& Delta, const FTransform& SolverOrigin) const
    {
        return ReflectPlanarVector(SolverOrigin.TransformVectorNoScale(FVector(Delta)));
    }

    UCSMesh::FContactTeamInput MakeContactInput(FAnimNode_UCSBones& Node, const FTransform& SolverOrigin, bool bDisplay)
    {
        const int32 Count = Node.Particles.Num();
        ContactPositions.SetNumUninitialized(Count);
        ContactOld.SetNumUninitialized(Count);
        PredictedWorld.SetNumUninitialized(Count);
        Friction.SetNumUninitialized(Count);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const auto& Particle = Node.Particles[Index];
            const FVector Current = bDisplay ? Frame.Display[Index] : Particle.Position;
            const FVector Previous = bDisplay ? (LastRender.IsValidIndex(Index) ? LastRender[Index] :
                Frame.Poses[Index].GetLocation()) : OldPositions[Index];
            PredictedWorld[Index] = Current;
            ContactPositions[Index] = ToSolver(Current, SolverOrigin);
            ContactOld[Index] = ToSolver(Previous, SolverOrigin);
            Friction[Index] = float(Particle.ContactWeight);
            Fixed[Index] = Node.IsMutualParticleFixed(Index) || (bDisplay && Frame.DisplayWeight <= 0.);
        }
        Predicted = ContactPositions;

        UCSMesh::FContactTeamInput Input;
        Input.Position = ContactPositions;
        Input.bBoneClothSurface = !Frame.bSpring;
        Input.BindClearanceCm = BindClearance;
        Input.LineSides = LineSides;
        Input.BindScale = float(Frame.Scale);
        // ToSolver restores the component reflection for planar bones.
        Input.BindOrientation = ComponentTransform.GetDeterminant()<0. ? -1.f : 1.f;
        Input.PhysicalPosition = ContactOld;
        Input.Fixed = Fixed;
        Input.PaintAttributes = Paint;
        Input.Depth = Depth;
        Input.Friction = Friction;
        Input.ContactEdges = Edges;
        Input.Triangles = Node.Faces;
        Input.bRecoverInitialOverlaps = true;
        Input.bRefreshEdgeParameters = Frame.bSpring;
        Input.SolverPlaneNormal = Frame.bPlanar ?
            FVector3f(SolverOrigin.InverseTransformVectorNoScale(ReflectPlanarVector(Frame.PlaneNormal))) : FVector3f::ZeroVector;
        const auto* Curve = Node.MutualCollision.ThicknessByDepth.GetRichCurveConst();
        for (int32 Sample = 0; Sample < UE_ARRAY_COUNT(Input.Thickness); ++Sample)
            Input.Thickness[Sample] = float(.01 * Frame.Scale * FMath::Max(.001f, Node.MutualCollision.SurfaceThickness) *
                FMath::Max(0.f, Curve->Eval(Sample / 15.f, 1.f)));
        Input.ClothMass = FMath::Clamp(Node.MutualCollision.ClothMass, 0.f, 1.f);

        const bool bBody = !(bDisplay ? Frame.FrameShapes : Frame.Shapes).IsEmpty();
        const bool bCrossChain = !bDisplay && Node.MaxCrossChainDistance > 0 && !Node.Links.IsEmpty();
        Frame.ProjectionRegions.Reset();
        if (Frame.bSpring || bBody || bCrossChain)
            Input.ProjectStaticSurface = [this, &Node, &SolverOrigin, bDisplay](TArrayView<FVector3f> Points, TBitArray<>& Dirty)
            {
                auto PositionAt = [&](int32 Index) -> FVector&
                {
                    return bDisplay ? Frame.Display[Index] : Node.Particles[Index].Position;
                };
                bool bMoved = false;
                for (int32 Index = 0; Index < Points.Num(); ++Index)
                {
                    const FVector Delta = FromSolverDelta(Points[Index] - Predicted[Index], SolverOrigin);
                    PositionAt(Index) = PredictedWorld[Index] + Delta;
                    bMoved |= !Delta.IsNearlyZero(1.e-8);
                }
                if (!bMoved) return;
                if (Frame.bSpring) Node.ReconcileMutualSpring(Frame, bDisplay);
                else
                {
                    if (!bDisplay) Node.LimitCrossChainDistance(Frame.Scale, PositionAt);
                    Node.ProjectRemainingContacts(bDisplay ? Frame.FrameShapes : Frame.Shapes, Frame.Scale, Frame.ContactPlaneNormal,
                        [&](int32 Index) -> const FVector& { return PositionAt(Index); },
                        [&](int32 Index, const FVector& Delta)
                        {
                            if (bDisplay) Frame.Display[Index] += Delta;
                            else
                            {
                                auto& Particle = Node.Particles[Index];
                                Particle.Position += Delta;
                            }
                        }, &Frame.ProjectionRegions);
                }
                for (int32 Index = 0; Index < Points.Num(); ++Index)
                    if (!Fixed[Index])
                    {
                        const FVector Before = PredictedWorld[Index] + FromSolverDelta(Points[Index] - Predicted[Index], SolverOrigin);
                        const FVector Delta = PositionAt(Index) - Before;
                        Points[Index] += FVector3f(SolverOrigin.InverseTransformVectorNoScale(ReflectPlanarVector(Delta)));
                        if (Delta.SquaredLength() > FMath::Square(.01)) Dirty[Index] = true;
                    }
            };
        return Input;
    }

    void ApplyContactResult(FAnimNode_UCSBones& Node, const FTransform& SolverOrigin, bool bDisplay)
    {
        bool bMoved = false;
        for (int32 Index = 0; Index < ContactPositions.Num(); ++Index)
        {
            const FVector Delta = FromSolverDelta(ContactPositions[Index] - Predicted[Index], SolverOrigin);
            FVector& Position = bDisplay ? Frame.Display[Index] : Node.Particles[Index].Position;
            Position = PredictedWorld[Index] + ((bDisplay && !Frame.bSpring) ? Frame.DisplayWeight * Delta : Delta);
            if (!bDisplay && !Frame.bSpring && !Delta.IsNearlyZero(1.e-8))
            {
                auto& P = Node.Particles[Index];
                const FVector Travel = PredictedWorld[Index] - P.Previous;
                const double Absorbed = FMath::Clamp(-Travel.Dot(Delta) / Delta.SquaredLength(), 0., 1.);
                P.Previous += Delta * (1.-Absorbed);
                P.StepStart += Delta;
            }
            bMoved |= !Delta.IsNearlyZero(1.e-8);
        }
        if (bMoved && Frame.bSpring) Node.ReconcileMutualSpring(Frame, bDisplay);
    }
};

FAnimNode_UCSBones* UUCSMutualCollisionSubsystem::ResolveBoneNode(const FBoneNodeKey& Key)
{
    auto* Mesh = Key.Mesh.Get();
    auto* Instance = Key.AnimInstance.Get();
    if (!Mesh || !Instance || Instance->GetOuter() != Mesh) return nullptr;
    const auto* Interface = IAnimClassInterface::GetFromClass(Instance->GetClass());
    if (!Interface) return nullptr;
    const auto& Properties = Interface->GetAnimNodeProperties();
    if (!Properties.IsValidIndex(Key.PropertyIndex) || Properties[Key.PropertyIndex]->Struct != FAnimNode_UCSBones::StaticStruct())
        return nullptr;
    auto* Node = Properties[Key.PropertyIndex]->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Instance);
    return Node->CompiledNodeGuid == Key.NodeGuid ? Node : nullptr;
}

bool UUCSMutualCollisionSubsystem::AreCompiledPartners(const FBoneNodeKey& A, const FBoneNodeKey& B)
{
    if (A.AnimInstance != B.AnimInstance) return false;
    const auto* First = ResolveBoneNode(A);
    const auto* Second = ResolveBoneNode(B);
    if (!First || !Second || !First->CompiledMutual || First->CompiledMutual != Second->CompiledMutual) return false;
    const int32 X = First->CompiledMutualGroupIndex;
    const int32 Y = Second->CompiledMutualGroupIndex;
    return First->CompiledMutual->Pairs.Contains(FIntPoint(FMath::Min(X, Y), FMath::Max(X, Y)));
}

bool UUCSMutualCollisionSubsystem::IsHybridGarmentActive(const UUCSGarmentComponent& Slot)
{
    return Slot.bEnableMutualCollision && Slot.IsMutualSimulationActive() &&
        !Slot.DesiredControls.bWritebackPaused && Slot.DesiredControls.TimeScale > 0.f;
}

bool UUCSMutualCollisionSubsystem::SharesHybridMesh(const FActorSlots& ActorSlots, const FSlot& A, const FSlot& B)
{
    const auto* First = ActorSlots.HybridBindings.FindByPredicate([&](const auto& Binding) { return Binding.Garment == A; });
    const auto* Second = ActorSlots.HybridBindings.FindByPredicate([&](const auto& Binding) { return Binding.Garment == B; });
    return First && Second && First->ProspectiveBones.ContainsByPredicate([&](const FBoneNodeKey& Bone)
    {
        return Second->ProspectiveBones.ContainsByPredicate([&](const FBoneNodeKey& Other) { return Other.Mesh == Bone.Mesh; });
    });
}

void UUCSMutualCollisionSubsystem::SetHybridPrerequisites(UUCSGarmentComponent& Slot, TArray<FSkeletalMesh> Meshes)
{
    Slot.bHasHybridBoneLinks = !Meshes.IsEmpty();
    Meshes.RemoveAll([&](const FSkeletalMesh& Mesh) { return Mesh.Get() == Slot.TargetRig.Get() || Mesh.Get() == Slot.CharacterRig.Get(); });
    for (const auto& Mesh : Slot.HybridTickPrerequisites)
        if (!Meshes.Contains(Mesh))
            if (auto* Component = Mesh.Get(); Component && Component != Slot.TargetRig.Get() && Component != Slot.CharacterRig.Get())
                Slot.RemoveTickPrerequisiteComponent(Component);
    for (const auto& Mesh : Meshes)
        if (!Slot.HybridTickPrerequisites.Contains(Mesh))
            if (auto* Component = Mesh.Get()) Slot.AddTickPrerequisiteComponent(Component);
    Slot.HybridTickPrerequisites = MoveTemp(Meshes);
}

void UUCSMutualCollisionSubsystem::SynchronizeHybridBindings(FActorSlots& ActorSlots)
{
    check(IsInGameThread());
    if (ActorSlots.bSynchronizing)
    {
        ActorSlots.bSyncRequested = true;
        return;
    }
    TGuardValue<bool> Synchronizing(ActorSlots.bSynchronizing, true);
    do
    {
        ActorSlots.bSyncRequested = false;
        TArray<FHybridBinding> Bindings;
        TArray<FBoneNodeKey> DesiredBones;
        AActor* Owner = ActorSlots.Owner.Get();
        if (!bDeinitializing && Owner && Owner->GetWorld() == GetWorld() &&
            ActorSlots.Members.ContainsByPredicate([](const FSlot& Entry)
            {
                const auto* Slot = Entry.Get();
                return Slot && IsHybridGarmentActive(*Slot) && Slot->MutualCollision.OtherCloths.ContainsByPredicate(
                    [](const auto& Target) { return Target.TargetType == EUCSGarmentMutualTargetType::BoneAnimNode && Target.BoneNodeId.IsValid(); });
            }))
        {
            TArray<FBoneNodeKey> Available;
            const TInlineComponentArray<USkeletalMeshComponent*> Meshes(Owner);
            for (const USkeletalMeshComponent* Mesh : Meshes)
            {
                if (!Mesh->IsRegistered() || Mesh->GetWorld() != GetWorld()) continue;
                TArray<UAnimInstance*, TInlineAllocator<8>> Instances;
                Instances.AddUnique(Mesh->GetAnimInstance());
                Instances.AddUnique(Mesh->GetPostProcessInstance());
                for (UAnimInstance* Linked : Mesh->GetLinkedAnimInstances()) Instances.AddUnique(Linked);
                for (UAnimInstance* Instance : Instances)
                {
                    if (!IsValid(Instance)) continue;
                    const auto* Interface = IAnimClassInterface::GetFromClass(Instance->GetClass());
                    if (!Interface) continue;
                    const auto& Properties = Interface->GetAnimNodeProperties();
                    for (int32 Index = 0; Index < Properties.Num(); ++Index)
                        if (Properties[Index]->Struct == FAnimNode_UCSBones::StaticStruct())
                        {
                            const auto* Node = Properties[Index]->ContainerPtrToValuePtr<FAnimNode_UCSBones>(Instance);
                            Available.Add({FSkeletalMesh(const_cast<USkeletalMeshComponent*>(Mesh)), Instance, Index, Node->CompiledNodeGuid});
                        }
                }
            }
            for (const FSlot& Entry : ActorSlots.Members)
            {
                const auto* Slot = Entry.Get();
                if (!Slot || !IsHybridGarmentActive(*Slot)) continue;
                FHybridBinding Binding;
                Binding.Garment = Entry;
                for (const auto& Target : Slot->MutualCollision.OtherCloths)
                {
                    if (Target.TargetType != EUCSGarmentMutualTargetType::BoneAnimNode || !Target.BoneNodeId.IsValid()) continue;
                    const bool bApplied = Slot->bAppliedMutualEnabled && Slot->AppliedMutualBoneTargets.ContainsByPredicate(
                        [&](const auto& Applied) { return Applied.ComponentName == Target.ComponentName && Applied.BoneNodeId == Target.BoneNodeId; });
                    for (const FBoneNodeKey& Key : Available)
                    {
                        if (Key.NodeGuid != Target.BoneNodeId || (!Target.ComponentName.IsNone() && Key.Mesh->GetFName() != Target.ComponentName))
                            continue;
                        const auto* Node = ResolveBoneNode(Key);
                        if (!Node) continue;
                        TArray<FBoneNodeKey, TInlineAllocator<8>> Members{Key};
                        if (const auto* Setup = Node->CompiledMutual.Get())
                        {
                            Members.Reset(Setup->MemberNodeIndices.Num());
                            for (int32 Index : Setup->MemberNodeIndices)
                            {
                                const auto* Member = Available.FindByPredicate([&](const FBoneNodeKey& Other)
                                {
                                    return Other.AnimInstance == Key.AnimInstance && Other.PropertyIndex == Index;
                                });
                                const auto* MemberNode = Member ? ResolveBoneNode(*Member) : nullptr;
                                if (!MemberNode || MemberNode->CompiledMutual.Get() != Setup) break;
                                Members.Add(*Member);
                            }
                            if (Members.Num() != Setup->MemberNodeIndices.Num() || !Members.Contains(Key)) continue;
                        }
                        for (const auto& Member : Members)
                        {
                            Binding.ProspectiveBones.AddUnique(Member);
                            if (bApplied)
                            {
                                Binding.ActiveBones.AddUnique(Member);
                                DesiredBones.AddUnique(Member);
                            }
                        }
                        if (bApplied) Binding.Targets.AddUnique(Key);
                    }
                }
                if (!Binding.ProspectiveBones.IsEmpty()) Bindings.Add(MoveTemp(Binding));
            }
        }

        TArray<FSkeletalMesh, TInlineAllocator<8>> MeshesToFence;
        for (const auto& State : ActorSlots.Bones) MeshesToFence.AddUnique(State.Key.Mesh);
        for (const auto& Key : DesiredBones) MeshesToFence.AddUnique(Key.Mesh);
        // Post-evaluation notifies may change equipment or replace the anim instance.
        // Discover again after a completed task before changing bridge flags.
        for (const auto& Entry : MeshesToFence)
            if (auto* Mesh = Entry.Get())
                ActorSlots.bSyncRequested |= Mesh->HandleExistingParallelEvaluationTask(true, true);
        if (ActorSlots.bSyncRequested) continue;

        bool bBindingsChanged = ActorSlots.Bones.RemoveAll([&](const FBoneState& State)
        {
            if (DesiredBones.Contains(State.Key)) return false;
            if (auto* Node = ResolveBoneNode(State.Key)) Node->SetHybridBridgeActive(false);
            return true;
        }) > 0;
        for (const auto& Key : DesiredBones)
        {
            auto* Node = ResolveBoneNode(Key);
            if (!Node) continue;
            auto* State = ActorSlots.Bones.FindByPredicate([&](const FBoneState& Other) { return Other.Key == Key; });
            if (State && Node->IsHybridBridgeActive()) continue;
            if (!State) State = &ActorSlots.Bones.AddDefaulted_GetRef();
            State->Key = Key;
            State->LastConsumedSerial = Node->GetHybridCaptureSerial();
            State->LastRender.Reset();
            Node->SetHybridBridgeActive(true);
            bBindingsChanged = true;
        }
        if (bBindingsChanged)
            ActorSlots.Groups.RemoveAll([](const TSharedPtr<FGroup>& Group)
            {
                if (Group->Bones.IsEmpty()) return false;
                Group->Invalidate();
                return true;
            });

        ActorSlots.HybridBindings = MoveTemp(Bindings);
        for (const FSlot& Entry : ActorSlots.Members)
        {
            auto* Slot = Entry.Get();
            if (!Slot) continue;
            TArray<FSkeletalMesh> Meshes;
            if (!ActorSlots.HybridBindings.IsEmpty())
            {
                TArray<FSlot, TInlineAllocator<8>> Related{Entry};
                for (int32 Index = 0; Index < Related.Num(); ++Index)
                {
                    const FSlot Current = Related[Index];
                    const auto* CurrentSlot = Current.Get();
                    if (!CurrentSlot) continue;
                    for (const FSlot& Link : CurrentSlot->MutualLinks)
                        if (Link.IsValid()) Related.AddUnique(Link);
                    for (const auto& Binding : ActorSlots.HybridBindings)
                    {
                        if (Binding.Garment == Current)
                            for (const auto& Bone : Binding.ProspectiveBones) Meshes.AddUnique(Bone.Mesh);
                        else if (SharesHybridMesh(ActorSlots, Current, Binding.Garment)) Related.AddUnique(Binding.Garment);
                    }
                }
            }
            SetHybridPrerequisites(*Slot, MoveTemp(Meshes));
        }
    }
    while (ActorSlots.bSyncRequested);
}

void UUCSMutualCollisionSubsystem::RegisterGarment(UUCSGarmentComponent& Component)
{
    AActor* Owner = Component.GetOwner();
    if (bDeinitializing || !Owner || Component.GetWorld() != GetWorld()) return;
    auto& Entry = Actors.FindOrAdd(TWeakObjectPtr<AActor>(Owner));
    if (!Entry) Entry = MakeShared<FActorSlots>();
    const auto ActorSlots = Entry;
    ActorSlots->Owner = Owner;
    ActorSlots->Members.AddUnique(FSlot(&Component));
    RebuildLinks(*ActorSlots);
}

void UUCSMutualCollisionSubsystem::UnregisterGarment(UUCSGarmentComponent& Component)
{
    const TWeakObjectPtr<AActor> Key(Component.GetOwner());
    const auto ActorSlots = Actors.FindRef(Key);
    Component.MutualLinks.Reset();
    SetHybridPrerequisites(Component, {});
    if (!ActorSlots) return;
    ActorSlots->Members.RemoveSingleSwap(FSlot(&Component));
    InvalidateGarment(Component);
    RebuildLinks(*ActorSlots);
    if (ActorSlots->Members.IsEmpty() && Actors.FindRef(Key) == ActorSlots) Actors.Remove(Key);
}

void UUCSMutualCollisionSubsystem::RefreshRelationships(UUCSGarmentComponent& Component)
{
    if (const auto ActorSlots = Actors.FindRef(TWeakObjectPtr<AActor>(Component.GetOwner())))
    {
        for (const auto& Group : ActorSlots->Groups) Group->Invalidate();
        ActorSlots->Groups.Reset();
        RebuildLinks(*ActorSlots);
    }
}

void UUCSMutualCollisionSubsystem::RefreshHybridBindings(UUCSGarmentComponent& Component)
{
    if (const auto ActorSlots = Actors.FindRef(TWeakObjectPtr<AActor>(Component.GetOwner())))
        SynchronizeHybridBindings(*ActorSlots);
}

void UUCSMutualCollisionSubsystem::InvalidateGarment(UUCSGarmentComponent& Component)
{
    if (const auto ActorSlots = Actors.FindRef(TWeakObjectPtr<AActor>(Component.GetOwner())))
    {
        ActorSlots->Groups.RemoveAllSwap([&](const TSharedPtr<FGroup>& Group)
        {
            if (!Group->Members.Contains(FSlot(&Component))) return false;
            Group->Invalidate();
            return true;
        }, EAllowShrinking::No);
        SynchronizeHybridBindings(*ActorSlots);
    }
}

TArray<FGuid> UUCSMutualCollisionSubsystem::GetActiveBoneNodeIds(const UUCSGarmentComponent& Component) const
{
    TArray<FGuid> Ids;
    if (IsHybridGarmentActive(Component))
        if (const auto ActorSlots = Actors.FindRef(TWeakObjectPtr<AActor>(Component.GetOwner())))
            if (const auto* Binding = ActorSlots->HybridBindings.FindByPredicate(
                [&](const auto& Entry) { return Entry.Garment.Get() == &Component; }))
                for (const auto& Key : Binding->Targets)
                    if (const auto* Node = ResolveBoneNode(Key); Node && Node->IsHybridBridgeActive())
                        Ids.AddUnique(Key.NodeGuid);
    return Ids;
}

void UUCSMutualCollisionSubsystem::RebuildLinks(FActorSlots& ActorSlots)
{
    ActorSlots.Members.RemoveAllSwap([](const FSlot& Slot){ return !Slot.IsValid(); },EAllowShrinking::No);
    TMap<FName,UUCSGarmentComponent*> Names;
    for (const FSlot& Entry : ActorSlots.Members)
    {
        auto* Slot=Entry.Get();
        Slot->MutualLinks.Reset();
        Names.Add(Slot->GetFName(),Slot);
    }
    for (const FSlot& Entry : ActorSlots.Members)
    {
        auto* Slot=Entry.Get();
        if (!Slot->bEnableMutualCollision && !Slot->bAppliedMutualEnabled) continue;
        auto AddLink=[&](FName Name)
        {
            if (Name.IsNone()) return;
            auto* const* Found=Names.Find(Name);
            if (!Found || *Found==Slot) return;
            Slot->MutualLinks.AddUnique(FSlot(*Found));
            (*Found)->MutualLinks.AddUnique(Entry);
        };
        // Include queued relationships for scheduling preflight. Only committed
        // declarations are turned into solver pairs after every slot preflights.
        if (Slot->bEnableMutualCollision)
            for (const auto& Target : Slot->MutualCollision.OtherCloths)
                if (Target.TargetType==EUCSGarmentMutualTargetType::MeshComponent) AddLink(Target.ComponentName);
        if (Slot->bAppliedMutualEnabled)
            for (FName Name : Slot->AppliedMutualPartners) AddLink(Name);
    }
    SynchronizeHybridBindings(ActorSlots);
}

bool UUCSMutualCollisionSubsystem::TryTick(UUCSGarmentComponent& Component, float Delta, uint64 Frame)
{
    AActor* Owner = Component.GetOwner();
    if (!Owner || Component.GetWorld() != GetWorld()) return false;
    const auto ActorSlots = Actors.FindRef(TWeakObjectPtr<AActor>(Owner));
    if (!ActorSlots) return false;
    auto Eligible = [&](const UUCSGarmentComponent& Slot)
    {
        return Slot.GetOwner() == Owner && Slot.GetWorld() == GetWorld() && Slot.IsRegistered() && Slot.IsActive() &&
            Slot.IsComponentTickEnabled() && Slot.State == EUCSGarmentState::Active && Slot.Player &&
            Slot.LastGarmentTickFrame != Frame;
    };
    if (!Eligible(Component)) return false;
    SynchronizeHybridBindings(*ActorSlots);
    if (!Eligible(Component)) return false;

    TArray<FSlot, TInlineAllocator<8>> Graph{FSlot(&Component)};
    for (int32 Index = 0; Index < Graph.Num(); ++Index)
    {
        const FSlot Current = Graph[Index];
        for (const FSlot& Link : Current->MutualLinks)
            if (auto* Slot = Link.Get(); Slot && Eligible(*Slot)) Graph.AddUnique(Link);
        for (const auto& Binding : ActorSlots->HybridBindings)
            if (auto* Slot = Binding.Garment.Get(); Slot && Eligible(*Slot) && SharesHybridMesh(*ActorSlots, Current, Binding.Garment))
                Graph.AddUnique(Binding.Garment);
    }
    if (Graph.Num() < 2 && !Component.bHasHybridBoneLinks) return false;
    Graph.Sort([](const FSlot& A, const FSlot& B) { return A->GetFName().LexicalLess(B->GetFName()); });
    // Preflight can broadcast delegates. Claim every prospective mesh slot first.
    for (const FSlot& Entry : Graph)
        if (auto* Slot = Entry.Get()) Slot->LastGarmentTickFrame = Frame;

    TArray<FPreparedGarment, TInlineAllocator<8>> Ready;
    Ready.Reserve(Graph.Num());
    for (const FSlot& Entry : Graph)
    {
        auto* Slot = Entry.Get();
        if (!Slot || !Slot->IsRegistered() || !Slot->IsComponentTickEnabled() || !Slot->PrepareGarmentTick(Delta)) continue;
        auto& Prepared = Ready.AddDefaulted_GetRef();
        Prepared.Component = Entry;
        Prepared.Player = Slot->Player.Get();
        Prepared.Request = Slot->RequestId;
        Prepared.StartSample = Slot->SimulationSteps;
    }
    for (auto& Prepared : Ready)
        if (Prepared.IsCurrent() && !Prepared.Component->PrepareGarmentInputs(Prepared.ColliderPoses))
        {
            Prepared.Component->CompleteGarmentTick(Prepared.Request, 0, false);
            Prepared.Player.Reset();
        }

    // Reconcile culling, queued controls and instance changes after preflight.
    // Synchronization fences all bound skeletal meshes before we read the captures.
    SynchronizeHybridBindings(*ActorSlots);
    TArray<FPreparedBone> Bones;
    for (const FBoneState& State : ActorSlots->Bones)
    {
        const bool bLinkedToReadyMesh = ActorSlots->HybridBindings.ContainsByPredicate([&](const FHybridBinding& Binding)
        {
            return Binding.ActiveBones.Contains(State.Key) && Ready.ContainsByPredicate([&](const FPreparedGarment& Mesh)
            {
                return Mesh.Component == Binding.Garment && Mesh.IsCurrent() && IsHybridGarmentActive(*Mesh.Component);
            });
        });
        if (!bLinkedToReadyMesh) continue;
        const auto* Node = ResolveBoneNode(State.Key);
        if (!Node || !Node->IsHybridBridgeActive() || Node->Particles.IsEmpty()) continue;
        const uint64 Serial = Node->GetHybridCaptureSerial();
        const auto& Captured = Node->HybridBridge.HybridCaptured;
        if (Serial == State.LastConsumedSerial || !Captured.bValid ||
            Captured.ComponentTransform.GetMaximumAxisScale() < UE_SMALL_NUMBER ||
            Captured.BaseComponentSpacePoses.Num() != Node->Particles.Num() ||
            Captured.MeshBoneIndices.Num() != Node->Particles.Num()) continue;
        auto& Bone = Bones.AddDefaulted_GetRef();
        Bone.Key = State.Key;
        Bone.Serial = Serial;
    }

    const int32 MeshCount = Ready.Num();
    TArray<FIntPoint> GraphPairs;
    TArray<TArray<int32, TInlineAllocator<4>>> Neighbors;
    Neighbors.SetNum(MeshCount + Bones.Num());
    auto AddPair = [&](int32 A, int32 B)
    {
        GraphPairs.Emplace(A, B);
        Neighbors[A].Add(B);
        Neighbors[B].Add(A);
    };
    for (int32 A = 0; A < MeshCount; ++A)
    {
        if (!Ready[A].IsCurrent() || !Ready[A].Component->IsMutualSimulationActive()) continue;
        const auto& First = *Ready[A].Component.Get();
        for (int32 B = A + 1; B < MeshCount; ++B)
        {
            if (!Ready[B].IsCurrent() || !Ready[B].Component->IsMutualSimulationActive()) continue;
            const auto& Second = *Ready[B].Component.Get();
            if (First.DeclaresMutualPartner(Second.GetFName()) || Second.DeclaresMutualPartner(First.GetFName())) AddPair(A, B);
        }
        const auto* Binding = ActorSlots->HybridBindings.FindByPredicate(
            [&](const FHybridBinding& Other) { return Other.Garment == Ready[A].Component; });
        if (Binding)
            for (int32 B = 0; B < Bones.Num(); ++B)
                if (Binding->Targets.Contains(Bones[B].Key)) AddPair(A, MeshCount + B);
    }
    for (int32 A = 0; A < Bones.Num(); ++A)
        for (int32 B = A + 1; B < Bones.Num(); ++B)
            if (AreCompiledPartners(Bones[A].Key, Bones[B].Key)) AddPair(MeshCount + A, MeshCount + B);

    TBitArray<> Visited(false, Neighbors.Num());
    TArray<FPreparedGarment*, TInlineAllocator<8>> HybridPresentation;
    for (int32 Start = 0; Start < MeshCount; ++Start)
    {
        auto& First = Ready[Start];
        if (Visited[Start] || !First.IsCurrent()) continue;
        Visited[Start] = true;
        TArray<int32, TInlineAllocator<8>> Teams{Start};
        for (int32 Index = 0; Index < Teams.Num(); ++Index)
            for (int32 Neighbor : Neighbors[Teams[Index]])
            {
                if (Visited[Neighbor] || (Neighbor < MeshCount && !Ready[Neighbor].IsCurrent())) continue;
                Visited[Neighbor] = true;
                Teams.Add(Neighbor);
            }
        if (Teams.Num() == 1)
        {
            auto* Slot = First.Component.Get();
            const int32 Steps = First.Player->ConsumeGarmentSteps(double(Delta) * Slot->AppliedControls.TimeScale);
            if (Steps) Slot->OnBeforeSimulation.Broadcast(Slot->ActiveGarment, First.Request, Steps);
            if (First.IsCurrent())
                Slot->CompleteGarmentTick(First.Request, Steps, Slot->AdvancePresentation(Steps, First.ColliderPoses));
            continue;
        }
        Teams.Sort();
        TArray<FPreparedGarment*, TInlineAllocator<8>> Members;
        TArray<FPreparedBone*, TInlineAllocator<8>> BoneMembers;
        TArray<int32, TInlineAllocator<16>> TeamIndices;
        TeamIndices.Init(INDEX_NONE, Neighbors.Num());
        for (int32 Index = 0; Index < Teams.Num(); ++Index)
        {
            const int32 Team = Teams[Index];
            TeamIndices[Team] = Index;
            if (Team < MeshCount) Members.Add(&Ready[Team]);
            else BoneMembers.Add(&Bones[Team - MeshCount]);
        }
        TArray<FIntPoint> Pairs;
        for (const FIntPoint& Pair : GraphPairs)
            if (TeamIndices[Pair.X] != INDEX_NONE && TeamIndices[Pair.Y] != INDEX_NONE)
                Pairs.Emplace(TeamIndices[Pair.X], TeamIndices[Pair.Y]);
        if (AdvanceGroup(*ActorSlots, Members, BoneMembers, Pairs, Delta))
        {
            if (BoneMembers.IsEmpty()) FinishGroupPresentation(Members);
            else HybridPresentation.Append(Members);
        }
    }

    TArray<FSkeletalMesh> WrittenMeshes;
    WriteHybridBonePoses(Bones, WrittenMeshes);
    for (auto* Member : HybridPresentation)
        if (Member->IsCurrent())
        {
            auto* Slot = Member->Component.Get();
            if (Slot->ModularRig && WrittenMeshes.ContainsByPredicate(
                [Slot](const FSkeletalMesh& Mesh) { return Mesh.Get() == Slot->CharacterRig.Get(); }))
                Member->bPresentationOk &= Slot->ModularRig->UpdatePose(true);
        }
    FinishGroupPresentation(HybridPresentation);
    return true;
}

bool UUCSMutualCollisionSubsystem::AdvanceGroup(FActorSlots& ActorSlots, TArrayView<FPreparedGarment*> Members,
    TArrayView<FPreparedBone*> Bones, const TArray<FIntPoint>& Pairs, float Delta)
{
    TArray<FSlot> Slots;
    TArray<FBoneNodeKey> BoneKeys;
    float TimeScale = Members[0]->Component->AppliedControls.TimeScale;
    for (const auto* Member : Members)
    {
        Slots.Add(Member->Component);
        TimeScale = FMath::Min(TimeScale, Member->Component->AppliedControls.TimeScale);
    }
    for (const auto* Bone : Bones) BoneKeys.Add(Bone->Key);

    TSharedPtr<FGroup> Group;
    for (const auto& Existing : ActorSlots.Groups)
        if (Existing->Members == Slots && Existing->Bones == BoneKeys && Existing->Pairs == Pairs)
        {
            Group = Existing;
            break;
        }
    if (!Group)
    {
        Group = MakeShared<FGroup>();
        Group->Members = MoveTemp(Slots);
        Group->Bones = MoveTemp(BoneKeys);
        Group->Pairs = Pairs;
        ActorSlots.Groups.Add(Group);
    }
    auto* Clock = Members[0]->Player.Get();
    const int32 Steps = Clock->ConsumeGarmentSteps(double(Delta) * TimeScale);
    constexpr float Step = 1.f / 90.f;
    const float Remainder = float(Clock->GarmentRemainder);
    for (auto* Member : Members)
    {
        Member->Steps = Steps;
        Member->Player->GarmentRemainder = Clock->GarmentRemainder;
    }
    if (Steps)
        for (auto* Member : Members)
            if (Member->IsCurrent())
            {
                auto* Slot = Member->Component.Get();
                Slot->OnBeforeSimulation.Broadcast(Slot->ActiveGarment, Member->Request, Steps);
            }

    if (!Bones.IsEmpty() && Steps) SynchronizeHybridBindings(ActorSlots);
    const bool bCurrent = !Group->bInvalidated && !Members.ContainsByPredicate([](const FPreparedGarment* Member)
    {
        return !Member->IsCurrent() || !Member->Component->IsMutualSimulationActive();
    });
    auto FindBoneState = [&](const FBoneNodeKey& Key)
    {
        return ActorSlots.Bones.FindByPredicate([&](const FBoneState& State) { return State.Key == Key; });
    };
    TArray<FAnimNode_UCSBones*, TInlineAllocator<8>> Nodes;
    if (bCurrent)
        for (const auto* Bone : Bones)
        {
            const auto* State = FindBoneState(Bone->Key);
            auto* Node = ResolveBoneNode(Bone->Key);
            if (!State || !Node || !Node->IsHybridBridgeActive() || Node->GetHybridCaptureSerial() != Bone->Serial ||
                State->LastConsumedSerial == Bone->Serial) break;
            const auto& Captured = Node->HybridBridge.HybridCaptured;
            if (!Captured.bValid || Node->Particles.IsEmpty() || Captured.BaseComponentSpacePoses.Num() != Node->Particles.Num() ||
                Captured.ComponentTransform.GetMaximumAxisScale() < UE_SMALL_NUMBER) break;
            Nodes.Add(Node);
        }

    auto FallBackToGarmentPresentation = [&]()
    {
        Group->Invalidate();
        ActorSlots.Groups.RemoveSingleSwap(Group, EAllowShrinking::No);
        for (auto* Member : Members)
            if (Member->IsCurrent())
            {
                auto* Slot = Member->Component.Get();
                Slot->CompleteGarmentTick(Member->Request, Steps, Slot->AdvancePresentation(Steps, Member->ColliderPoses));
            }
        return false;
    };

    AActor* Owner = ActorSlots.Owner.Get();
    if (!bCurrent || Nodes.Num() != Bones.Num() || !Owner) return FallBackToGarmentPresentation();

    // There are no gameplay delegates between resolving the nodes and completing the solve.
    const FTransform SolverOrigin(Owner->GetActorQuat(), Owner->GetActorLocation());
    for (int32 Index = 0; Index < Bones.Num(); ++Index)
    {
        auto& Bone = *Bones[Index];
        auto& Node = *Nodes[Index];
        const auto& Captured = Node.HybridBridge.HybridCaptured;
        Bone.ComponentTransform = Captured.ComponentTransform;
        Bone.MeshBoneIndices = Captured.MeshBoneIndices;
        Bone.Alpha = Captured.Alpha;
        if (!Node.PrepareHybridSimulationFrame(Captured, Steps, Step, Remainder, Captured.DeltaTime, Bone.Frame))
            return FallBackToGarmentPresentation();
    }
    for (int32 Index = 0; Index < Bones.Num(); ++Index)
    {
        auto& Bone = *Bones[Index];
        auto& Node = *Nodes[Index];
        auto& State = *FindBoneState(Bone.Key);
        State.LastConsumedSerial = Bone.Serial;
        if (Bone.Frame.PrevFrame == 0.f) State.LastRender.Reset();
        Bone.LastRender = State.LastRender;
        Node.BuildMutualContactTopology(Bone.Edges, Bone.Fixed, Bone.Paint, Bone.Depth);
    }

    // A hybrid group can reorder the members of a compiled bone group.
    // Restore only limits and side tables for pairs belonging to that same owner.
    for (const auto* Node : Nodes)
    {
        const auto* Joint=Node->MutualRuntime.Get();
        if (!Joint || !Joint->LastError.IsEmpty()) continue;
        for (const auto Pair : Joint->Pairs)
        {
            const int32 A=Nodes.IndexOfByKey(Joint->Runtime[Pair.X].ExternalNode);
            const int32 B=Nodes.IndexOfByKey(Joint->Runtime[Pair.Y].ExternalNode);
            if (A==INDEX_NONE || B==INDEX_NONE) continue;
            Bones[A]->BindClearance.SetNum(Members.Num()+Bones.Num());
            Bones[B]->BindClearance.SetNum(Members.Num()+Bones.Num());
            Bones[A]->BindClearance[Members.Num()+B]=Joint->Runtime[Pair.X].BindClearance[Pair.Y];
            Bones[B]->BindClearance[Members.Num()+A]=Joint->Runtime[Pair.Y].BindClearance[Pair.X];
            auto RestoreSides=[&](int32 Line,int32 Surface,int32 Source,int32 Partner)
            {
                const auto& Tables=Joint->Runtime[Source].LineSides;
                if (!Tables.IsValidIndex(Partner) || Tables[Partner].IsEmpty()) return;
                auto& Remapped=Bones[Line]->LineSides;
                Remapped.SetNum(Members.Num()+Bones.Num());
                auto& Table=Remapped[Members.Num()+Surface];
                if (Table.IsEmpty()) Table=Tables[Partner];
            };
            RestoreSides(A,B,Pair.X,Pair.Y);
            RestoreSides(B,A,Pair.Y,Pair.X);
        }
    }

    if (Steps)
    {
        Group->Solver.BeginUpdate();
        Group->Inputs.SetNum(Members.Num() + Bones.Num(), EAllowShrinking::No);
    }
    for (auto* Member : Members)
    {
        auto* Slot = Member->Component.Get();
        auto* Player = Member->Player.Get();
        Slot->BeginPresentationUpdate();
        if (Steps)
        {
            // Record the initial held sample when a take starts before this tick.
            if (Slot->Recording)
                Member->bPresentationOk = Slot->PresentGarmentSample(Member->StartSample, Member->StartSample + Steps, Member->bPresented);
            Player->BeginGarmentSamples(Member->Samples);
            Player->Simulation.BeginContactUpdate();
        }
    }
    for (int32 Sample = 1; Sample <= Steps; ++Sample)
    {
        for (int32 Index = 0; Index < Members.Num(); ++Index)
        {
            auto& Member = *Members[Index];
            auto* Player = Member.Player.Get();
            auto& Simulation = Player->Simulation;
            Member.StepFrame = Player->BeginGarmentSample(Member.Samples, Sample, Steps, Member.ColliderPoses);
            Simulation.AdvanceSubstepPreMutual(Simulation.PrepareSubstep(Member.StepFrame), nullptr, Member.StepFrame.AnimatedRest, true);
            Group->Inputs[Index] = Member.MakeContactInput(SolverOrigin, false);
            Group->Inputs[Index].ContactRecoveryKey = Index + 1;
        }
        for (int32 Index = 0; Index < Bones.Num(); ++Index)
        {
            auto& Bone = *Bones[Index];
            auto& Node = *Nodes[Index];
            Bone.OldPositions.Reset(Node.Particles.Num());
            for (const auto& Particle : Node.Particles) Bone.OldPositions.Add(Particle.Position);
            Node.AdvanceSimulationStep(Bone.Frame);
            auto& Input = Group->Inputs[Members.Num() + Index];
            Input = Bone.MakeContactInput(Node, SolverOrigin, false);
            Input.ContactRecoveryKey = Members.Num() + Index + 1;
        }

        const FIntVector Counts = Group->Solver.Solve(Group->Inputs, Pairs);
        for (auto* Member : Members)
        {
            auto* Player = Member->Player.Get();
            Player->Simulation.ContactCounts = Counts;
            Player->Simulation.FinalizeSubstepPostMutual();
            Player->FinishGarmentSample(Member->StepFrame, Member->Samples);
        }
        for (int32 Index = 0; Index < Bones.Num(); ++Index)
        {
            auto& Bone = *Bones[Index];
            auto& Node = *Nodes[Index];
            Bone.ApplyContactResult(Node, SolverOrigin, false);
            Node.FinishSimulationStep(Bone.Frame);
        }
        if (Sample < Steps)
            for (auto* Member : Members)
                if (Member->bPresentationOk && Member->Component->Recording)
                    Member->bPresentationOk = Member->Component->PresentGarmentSample(Member->StartSample + Sample,
                        Member->StartSample + Steps, Member->bPresented);
    }
    if (Steps)
    {
        for (int32 Index = 0; Index < Members.Num(); ++Index)
        {
            auto* Player = Members[Index]->Player.Get();
            Group->Inputs[Index] = Player->Simulation.MakeContactTeamInput(
                FTransform3f(Player->GarmentOrigin.GetRelativeTransform(SolverOrigin)), false);
            Player->Simulation.EndContactUpdate();
        }
        for (int32 Index = 0; Index < Bones.Num(); ++Index)
        {
            auto& Bone = *Bones[Index];
            const auto& Node = *Nodes[Index];
            for (int32 Particle = 0; Particle < Node.Particles.Num(); ++Particle)
                Bone.ContactOld[Particle] = Bone.ToSolver(Node.Particles[Particle].Position, SolverOrigin);
        }
        const int32 Intersections = Group->Solver.FinishIntersections(Group->Inputs);
        for (auto* Member : Members) Member->Player->Simulation.ContactCounts.Z = Intersections;
        Group->Inputs.Reset();
    }

    if (!Bones.IsEmpty())
    {
        Group->Inputs.SetNum(Members.Num() + Bones.Num(), EAllowShrinking::No);
        for (int32 Index = 0; Index < Members.Num(); ++Index)
            Group->Inputs[Index] = Members[Index]->MakeContactInput(SolverOrigin, true);
        for (int32 Index = 0; Index < Bones.Num(); ++Index)
        {
            auto& Bone = *Bones[Index];
            auto& Node = *Nodes[Index];
            {
                TGuardValue<float> WeightedBlend(Node.BlendWeight, Node.BlendWeight * Bone.Alpha);
                Node.BuildSimulationDisplay(Bone.Frame);
            }
            Node.WrapSimulationClock();
            Group->Inputs[Members.Num() + Index] = Bone.MakeContactInput(Node, SolverOrigin, true);
        }
        for (int32 Index = 0; Index < Group->Inputs.Num(); ++Index)
            Group->Inputs[Index].ContactRecoveryKey = Index + 1;
        Group->DisplaySolver.BeginUpdate();
        Group->DisplaySolver.Solve(Group->Inputs, Pairs);
        for (int32 Index = 0; Index < Bones.Num(); ++Index)
        {
            auto& Bone = *Bones[Index];
            auto& Node = *Nodes[Index];
            Bone.ApplyContactResult(Node, SolverOrigin, true);
            for (int32 Particle = 0; Particle < Bone.Frame.Display.Num(); ++Particle)
                Bone.ContactOld[Particle] = Bone.ToSolver(Bone.Frame.Display[Particle], SolverOrigin);
            auto& LastRender = FindBoneState(Bone.Key)->LastRender;
            LastRender.Reset(Bone.Frame.Display.Num());
            LastRender.Append(Bone.Frame.Display.GetData(), Bone.Frame.Display.Num());
            Node.ComputeSimulationBoneTransforms(Bone.Frame, Bone.SolvedTransforms);
        }
        Group->DisplaySolver.FinishIntersections(Group->Inputs);
        Group->Inputs.Reset();
    }
    return true;
}

void UUCSMutualCollisionSubsystem::FinishGroupPresentation(TArrayView<FPreparedGarment*> Members)
{
    for (auto* Member : Members)
        if (Member->bPresentationOk && Member->IsCurrent())
        {
            auto* Slot = Member->Component.Get();
            const int64 End = Member->StartSample + Member->Steps;
            Member->bPresentationOk = Slot->PresentGarmentSample(End, End, Member->bPresented) &&
                Slot->FinishPresentationUpdate(Member->bPresented);
        }
    for (auto* Member : Members)
        if (Member->IsCurrent())
            Member->Component->CompleteGarmentTick(Member->Request, Member->Steps, Member->bPresentationOk);
}

void UUCSMutualCollisionSubsystem::PropagateBoneTransforms(const FReferenceSkeleton& Skeleton,
    TConstArrayView<FTransform> OriginalBases, const TBitArray<>& SimulatedMask, TBitArray<>& ModifiedMask,
    TArrayView<FTransform> SpaceBases)
{
    const int32 Count = FMath::Min(SpaceBases.Num(), Skeleton.GetRawBoneNum());
    for (int32 Bone = 0; Bone < Count; ++Bone)
    {
        if (SimulatedMask[Bone]) continue;
        const int32 Parent = Skeleton.GetRawParentIndex(Bone);
        if (Parent == INDEX_NONE || !ModifiedMask[Parent]) continue;
        SpaceBases[Bone] = OriginalBases[Bone].GetRelativeTransform(OriginalBases[Parent]) * SpaceBases[Parent];
        ModifiedMask[Bone] = true;
    }
}

void UUCSMutualCollisionSubsystem::WriteHybridBonePoses(TArrayView<FPreparedBone> Bones, TArray<FSkeletalMesh>& WrittenMeshes)
{
    check(IsInGameThread());
    TArray<FSkeletalMesh, TInlineAllocator<8>> Meshes;
    for (const auto& Bone : Bones)
        if (!Bone.SolvedTransforms.IsEmpty()) Meshes.AddUnique(Bone.Key.Mesh);
    for (const auto& Entry : Meshes)
    {
        auto* Mesh = Entry.Get();
        const auto* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
        if (!Asset || !Mesh->IsRegistered()) continue;
        bool bModified = false;
        {
            USkinnedMeshComponent::FRenderStateLockScope Lock(Mesh);
            auto& SpaceBases = const_cast<TArray<FTransform>&>(Mesh->GetComponentSpaceTransforms());
            const TArray<FTransform> OriginalBases = SpaceBases;
            TBitArray<> SimulatedMask(false, SpaceBases.Num());
            TBitArray<> ModifiedMask(false, SpaceBases.Num());
            for (const auto& Bone : Bones)
            {
                if (Bone.Key.Mesh != Entry || Bone.SolvedTransforms.IsEmpty()) continue;
                const auto* Node = ResolveBoneNode(Bone.Key);
                if (!Node || !Node->IsHybridBridgeActive() || Node->GetHybridCaptureSerial() != Bone.Serial) continue;
                for (int32 Index = 0; Index < Bone.SolvedTransforms.Num(); ++Index)
                {
                    const int32 MeshBone = Bone.MeshBoneIndices[Index];
                    if (!SpaceBases.IsValidIndex(MeshBone)) continue;
                    if (SimulatedMask[MeshBone] && Node->CompiledMutual && Node->IsMutualParticleFixed(Index)) continue;
                    SpaceBases[MeshBone] = Bone.SolvedTransforms[Index];
                    SimulatedMask[MeshBone] = true;
                    ModifiedMask[MeshBone] = true;
                    bModified = true;
                }
            }
            if (bModified) PropagateBoneTransforms(Asset->GetRefSkeleton(), OriginalBases, SimulatedMask, ModifiedMask, SpaceBases);
        }
        if (!bModified) continue;
        WrittenMeshes.Add(Entry);
        Mesh->InvalidateCachedBounds();
        Mesh->UpdateBounds();
        Mesh->UpdateChildTransforms(EUpdateTransformFlags::OnlyUpdateIfUsingSocket);
        Mesh->MarkRenderDynamicDataDirty();
        Mesh->MarkRenderTransformDirty();
        Mesh->RefreshFollowerComponents();
    }
}

void UUCSMutualCollisionSubsystem::Deinitialize()
{
    bDeinitializing = true;
    TArray<TSharedPtr<FActorSlots>> AllSlots;
    Actors.GenerateValueArray(AllSlots);
    Actors.Reset();
    for (const auto& ActorSlots : AllSlots)
    {
        for (const auto& Group : ActorSlots->Groups) Group->Invalidate();
        for (const FSlot& Entry : ActorSlots->Members)
            if (auto* Slot = Entry.Get())
            {
                Slot->MutualLinks.Reset();
                SetHybridPrerequisites(*Slot, {});
            }
        ActorSlots->Members.Reset();
        SynchronizeHybridBindings(*ActorSlots);
    }
    Super::Deinitialize();
}
