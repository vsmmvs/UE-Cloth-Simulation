// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentComponent.h"
#include "UCSGarmentBuild.h"
#include "UCSGarmentTake.h"
#include "UCSLOD0Deformer.h"
#include "UCSGarmentViews.h"
#include "UCSGarmentCache.h"
#include "Engine/World.h"
#include "UCSMeshPrebuild.h"
#include "UCSMeshPreset.h"
#include "UCSNativeMeshPlayer.h"
#include "UCSMutualCollisionSubsystem.h"
#include "CoreGlobals.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"
#if WITH_EDITOR
#include "UObject/UnrealType.h"
#endif

struct FUCSPendingGarment
{
    TSharedPtr<FUCSCachedGarment> Entry;
    UCSMesh::FSkirtSettings Settings{};
};

UUCSGarmentComponent::UUCSGarmentComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
    // The world updates player cameras between physics and PostUpdateWork.
    PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UUCSGarmentComponent::OnRegister()
{
    Super::OnRegister();
    RegisterMutualCollision();
}

void UUCSGarmentComponent::RegisterMutualCollision()
{
    if (!IsTemplate() && !MutualSubsystem.IsValid())
        if (UWorld* World=GetWorld())
            if (auto* Subsystem=World->GetSubsystem<UUCSMutualCollisionSubsystem>())
            {
                CommitMutualControls();
                MutualSubsystem=Subsystem;
                Subsystem->RegisterGarment(*this);
            }
}

void UUCSGarmentComponent::BeginPlay()
{
    Super::BeginPlay();
    RegisterMutualCollision();
    if (!DefaultGarment || State != EUCSGarmentState::Empty) return;
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(GetOwner());
    USkeletalMeshComponent* Target = nullptr;
    for (auto* Mesh : Meshes)
    {
        if (!TargetComponentName.IsNone() && Mesh->GetFName() != TargetComponentName) continue;
        if (Target)
        {
            Target = nullptr;
            break;
        }
        Target = Mesh;
    }
    if (!Target)
    {
        RequestedGarment = DefaultGarment;
        Fail(TEXT("自动装备无法确定骨骼网格，请填写目标网格组件名"));
        return;
    }
    EquipGarment(Target, DefaultGarment, DefaultPreset);
}

bool UUCSGarmentComponent::CanAttach() const
{
    const auto* Rig = TargetRig.Get();
    if (!Rig || !Rig->IsRegistered() || Rig->GetOwner() != GetOwner() ||
        !ExpectedMesh.IsValid() || Rig->GetSkinnedAsset() != ExpectedMesh.Get() ||
        Rig->GetComponentMeshDeformer() || Rig->GetMeshDeformerInstance()) return false;
    TInlineComponentArray<UUCSGarmentComponent*> Slots(GetOwner());
    for (auto* Slot : Slots)
        if (Slot != this && Slot->TargetRig == TargetRig) return false;
    return true;
}

bool UUCSGarmentComponent::EquipGarment(USkeletalMeshComponent* Target, UUCSMeshPrebuild* Garment,
    UUCSMeshPreset* Preset, bool bForceRebuild)
{
    UnequipGarment();
    RequestedGarment = IsValid(Garment) ? Garment : nullptr;
    CharacterRig = Target;
    return StartEquip(Target, Garment, Preset, bForceRebuild);
}

bool UUCSGarmentComponent::EquipModularGarment(USkinnedMeshComponent* Character, UUCSMeshPrebuild* Garment,
    UUCSMeshPreset* Preset, bool bForceRebuild)
{
    UnequipGarment();
    RequestedGarment = IsValid(Garment) ? Garment : nullptr;
    if (!IsRegistered() || !IsValid(Character) || Character->GetOwner() != GetOwner() || !Character->IsRegistered() ||
        !IsValid(Garment)) return Fail(TEXT("Invalid modular garment or character"));
    CharacterRig = Character;
    ModularRig = NewObject<UUCSGarmentRig>(GetOwner(), NAME_None, RF_Transient);
    const FString Error = ModularRig->Bind(Character, Garment->TargetMesh.LoadSynchronous());
    if (!Error.IsEmpty()) return Fail(Error);
    GetOwner()->AddInstanceComponent(ModularRig);
    ModularRig->SetupAttachment(Character);
    ModularRig->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ModularRig->RegisterComponent();
    ModularRig->SetComponentTickEnabled(false);
    AddTickPrerequisiteComponent(Character);
    if (!ModularRig->UpdatePose()) return Fail(TEXT("Cannot initialize modular garment pose"));
    return StartEquip(ModularRig, Garment, Preset, bForceRebuild);
}

bool UUCSGarmentComponent::SetPrivateBoneLocalTransform(FName FullPath, const FTransform& Transform)
{
    return IsValid(ModularRig) && ModularRig->SetPrivateLocal(FullPath, Transform);
}

bool UUCSGarmentComponent::StartEquip(USkinnedMeshComponent* Target, UUCSMeshPrebuild* Garment,
    UUCSMeshPreset* Preset, bool bForceRebuild)
{
    if (!IsRegistered() || !IsValid(Target) || !IsValid(Garment) || (Preset && !IsValid(Preset)))
        return Fail(TEXT("Invalid garment, target or component"));
    TargetRig = Target;
    ExpectedMesh = Cast<USkeletalMesh>(Target->GetSkinnedAsset());
    if (!CanAttach()) return Fail(TEXT("Target unavailable or already owned by another deformer"));
    const FString BindingError = Garment->ResolveEquipmentColliders(ExpectedMesh.Get(), EquipmentBones, &EquipmentShapes);
    if (!BindingError.IsEmpty()) return Fail(BindingError);
    AddTickPrerequisiteComponent(Target);
    RequestedGarment = Garment;
    SetComponentTickEnabled(true);
    auto* Cache = GetWorld()->GetSubsystem<UUCSGarmentCache>();
    if (!Cache) return Fail(TEXT("Garment cache unavailable"));
    FString Error;
    auto Entry = Cache->Acquire(Garment, ExpectedMesh.Get(), bForceRebuild, false, Error);
    if (!Entry) return Fail(Error);
    Pending = MakeShared<FUCSPendingGarment>();
    PendingPreset = Preset;
    Pending->Entry = Entry;
    Pending->Settings = Entry->BaseSettings;
    if (Preset && !Preset->Apply(Pending->Settings)) return Fail(TEXT("Invalid garment preset"));
    if (!Entry->bSource && Entry->IsComplete()) return AttachPrepared();
    State = EUCSGarmentState::Building;
    return true;
}

void UUCSGarmentComponent::Activate(bool bReset)
{
    Super::Activate(bReset);
    // UE enables component ticking before setting the active flag.
    if (auto* Subsystem = MutualSubsystem.Get()) Subsystem->RefreshHybridBindings(*this);
}

void UUCSGarmentComponent::Deactivate()
{
    Super::Deactivate();
    InvalidateMutualContacts();
}

void UUCSGarmentComponent::SetComponentTickEnabled(bool bEnabled)
{
    Super::SetComponentTickEnabled(bEnabled);
    if (!bEnabled) InvalidateMutualContacts();
    else if (auto* Subsystem = MutualSubsystem.Get()) Subsystem->RefreshHybridBindings(*this);
}

void UUCSGarmentComponent::TickComponent(float Delta,ELevelTick TickType,FActorComponentTickFunction* TickFunction)
{
    Super::TickComponent(Delta,TickType,TickFunction);
    if (LastGarmentTickFrame==GFrameCounter) return;
    if (!MutualLinks.IsEmpty() || !AppliedMutualBoneTargets.IsEmpty() || bHasHybridBoneLinks)
        if (auto* Subsystem=MutualSubsystem.Get(); Subsystem && Subsystem->TryTick(*this,Delta,GFrameCounter))
            return;
    TickIndependent(Delta);
}

bool UUCSGarmentComponent::UpdateGarmentRigPose()
{
    if (!ModularRig || LastRigPoseFrame==GFrameCounter) return true;
    if (!IsValid(ModularRig) || !ModularRig->UpdatePose()) return false;
    LastRigPoseFrame=GFrameCounter;
    return true;
}

bool UUCSGarmentComponent::PrepareGarmentTick(float Delta)
{
    if (!UpdateGarmentRigPose())
    { Fail(TEXT("Character mesh or modular garment changed"), Pending.IsValid()); return false; }
    const int64 FrameRequest = RequestId;
    if (Pending)
    {
        if (!CanAttach()) { Fail(TEXT("Target changed during garment build")); return false; }
        const auto& Entry = *Pending->Entry;
        if (!Entry.IsComplete()) return false;
        if (!IsValid(RequestedGarment)) { Fail(TEXT("Garment destroyed during build")); return false; }
        const bool bCurrent = Entry.bSource
            ? Entry.Hash == RequestedGarment->RuntimeSourceHash && RequestedGarment->CheckRuntimeSource(ExpectedMesh.Get()).IsEmpty()
            : Entry.Hash == RequestedGarment->PayloadHash && RequestedGarment->CheckCompatibility(ExpectedMesh.Get()).IsEmpty();
        if (!bCurrent) { Fail(TEXT("Garment changed during build")); return false; }
        if (!AttachPrepared()) return false;
    }
    if (FrameRequest != RequestId || !Player) return false;
    if (!Player->OwnsTarget() || !FMath::IsFinite(Delta))
    { Fail(TEXT("Garment target or frame delta unavailable"), false); return false; }
    CommitControls();
    // OnParametersChanged may deactivate the garment or destroy its target.
    if (FrameRequest != RequestId || !Player || !IsActive() || !IsRegistered()) return false;
    if (!TargetRig.IsValid() || !Player->OwnsTarget())
    { Fail(TEXT("Garment target changed during parameter update"), false); return false; }
    if (UpdateCulling(Delta)) return false;
    return true;
}

void UUCSGarmentComponent::TickIndependent(float Delta)
{
    LastGarmentTickFrame=GFrameCounter;
    if (!PrepareGarmentTick(Delta)) return;
    const int64 FrameRequest=RequestId;
    const int32 Steps=Player->ConsumeGarmentSteps(double(Delta)*AppliedControls.TimeScale);
    if (Steps) OnBeforeSimulation.Broadcast(ActiveGarment,FrameRequest,Steps);
    if (FrameRequest==RequestId && Player && IsRegistered() && IsActive() && IsComponentTickEnabled())
        CompleteGarmentTick(FrameRequest,Steps,TargetRig.IsValid() && Player->OwnsTarget() && Advance(Steps));
}

void UUCSGarmentComponent::CompleteGarmentTick(int64 FrameRequest,int32 Steps,bool bAdvanced)
{
    if (FrameRequest!=RequestId || !Player) return;
    if (!bAdvanced && !(Player->OwnsTarget() && Player->LastMissingLOD!=INDEX_NONE))
    {
        Fail(TEXT("Garment target or skinning data unavailable"),false);
        return;
    }
    SimulationSteps+=Steps;
    if (Steps) OnAfterSimulation.Broadcast(ActiveGarment,FrameRequest,Steps);
}

bool UUCSGarmentComponent::AttachPrepared()
{
    if (!Pending->Entry->Build->Succeeded && !Pending->Entry->bSource)
        return StartEquip(TargetRig.Get(), RequestedGarment, PendingPreset, true);
    Player = NewObject<UUCSNativeMeshPlayer>(this);
    if (!Player->AdoptBuild(TargetRig.Get(), Pending->Entry, Pending->Settings))
        return Fail(TEXT("Garment build or attachment failed"));
    Pending.Reset();
    PendingPreset = nullptr;
    ActivateGarment();
    return true;
}

void UUCSGarmentComponent::ActivateGarment()
{
    bCulled = bCullReset = false;
    RecoveryWeight = DistanceWeight = 1.f;
    ActiveGarment = RequestedGarment;
    BaseColliderCount = Player->Simulation.GetColliders().Num();
    if (!EquipmentShapes.IsEmpty()) Registration = FGuid::NewGuid();
    State = EUCSGarmentState::Active;
    SetActiveFlag(true);
    InvalidateMutualContacts();
    OnBuildFinished.Broadcast(ActiveGarment, RequestId, true, FString());
}

int32 UUCSGarmentComponent::GetEquipmentColliderCount() const
{
    return Player ? Player->Simulation.GetColliders().Num() - BaseColliderCount : 0;
}

bool UUCSGarmentComponent::UpdateCulling(float Delta)
{
    DistanceWeight = (Culling.bCheckVisibility || Culling.MaxDistance > 0) ?
        GetWorld()->GetSubsystem<UUCSGarmentViews>()->GetViewWeight(*TargetRig.Get(), Culling) : 1.f;
    if (DistanceWeight <= 0.f)
    {
        Recording = nullptr;
        if (!bCulled)
        {
            bCulled = true;
            InvalidateMutualContacts();
            if (!Player) return true;
            Player->SuspendGarment();
        }
        if (!bCullReset && Culling.Mode == EUCSCullMode::Reset)
        {
            Player->ResetGarment();
            SimulationSteps = 0;
            bCullReset = true;
        }
        bCulled = true;
        RecoveryWeight = 0.f;
        return true;
    }
    if (bCulled)
    {
        bCulled = bCullReset = false;
        InvalidateMutualContacts();
        if (!Player) return true;
        Player->ResumeGarment();
        bForcePresentation = true;
        // No sweep connects equipment colliders across the skipped interval.
        PreviousProviders.Add(FGuid());
        RecoveryWeight = Culling.RecoverySeconds > 0 ? 0.f : 1.f;
    }
    else if (RecoveryWeight < 1.f)
    {
        RecoveryWeight = Culling.RecoverySeconds > 0 ?
            FMath::Min(1.f, RecoveryWeight + FMath::Max(0.f, Delta) / Culling.RecoverySeconds) : 1.f;
    }
    return false;
}

bool UUCSGarmentComponent::Advance(int32 Steps)
{
    TArray<FTransform3f> Poses;
    return PrepareGarmentInputs(Poses) && AdvancePresentation(Steps,Poses);
}

bool UUCSGarmentComponent::PrepareGarmentInputs(TArray<FTransform3f>& Poses)
{
    auto* Target = TargetRig.Get();
    if (!Target || !Player->OwnsTarget()) return false;
    TArray<FGuid> Providers;
    TArray<UCSMesh::FSkirtCollider> Shapes;
    Poses.Reset();
    TInlineComponentArray<UUCSGarmentComponent*> Slots(GetOwner());
    for (auto* Slot : Slots)
    {
        if (Slot->CharacterRig != CharacterRig || !Slot->Registration.IsValid() || !Slot->Player ||
            !Slot->Player->OwnsTarget() || !Slot->UpdateGarmentRigPose()) continue;
        if (Poses.IsEmpty()) Poses.Init(FTransform3f::Identity, BaseColliderCount);
        Providers.Add(Slot->Registration);
        auto* Source = Slot->TargetRig.Get();
        for (int32 I = 0; I < Slot->EquipmentBones.Num(); ++I)
        {
            const auto& Shape = Slot->EquipmentShapes[I];
            const auto Bone = Source->GetBoneTransform(Slot->EquipmentBones[I]).GetRelativeTransform(Target->GetComponentTransform());
            const float Scale = Bone.GetScale3D().GetAbsMax();
            const FVector End = Shape.GetLocalEnd();
            const float StartRadius = Shape.Start.Equals(End) ? FMath::Max(Shape.StartRadius, Shape.EndRadius) : Shape.StartRadius;
            Shapes.Add({FVector3f(Shape.Start), FVector3f(End), StartRadius * Scale, Shape.EndRadius * Scale});
            Poses.Emplace(Bone);
        }
    }
    const bool bChanged = Providers != PreviousProviders;
    if (bChanged || !Shapes.IsEmpty())
        Player->Simulation.UpdateEquipmentColliders(BaseColliderCount, Shapes, Poses, bChanged);
    PreviousProviders = MoveTemp(Providers);
    Player->Simulation.ExternalAcceleration = FVector3f(
        Player->GarmentOrigin.InverseTransformVectorNoScale(AppliedControls.ExternalAcceleration));
    Player->GarmentRenderWeight = RecoveryWeight * DistanceWeight;
    return true;
}

namespace
{
bool SupportedRate(FFrameRate Rate)
{
    return Rate.Numerator > 0 && Rate.Denominator > 0 && int64(Rate.Numerator) <= 90ll * Rate.Denominator;
}

int64 DisplaySample(int64 Step, FFrameRate Rate)
{
    const int64 Period = 90ll * Rate.Denominator;
    return (Step / Period) * Rate.Numerator + int64((Step % Period) * double(Rate.Numerator) / Period);
}
}

bool UUCSGarmentComponent::BeginTakeRecording(FFrameRate Rate)
{
    if (!Player || bCulled || DesiredControls.bWritebackPaused || !SupportedRate(Rate) || Recording) return false;
    PresentationRate = Rate;
    Recording = NewObject<UUCSGarmentTake>(this);
    Recording->Mesh = ExpectedMesh.Get();
    Recording->MeshSignature = UUCSMeshPrebuild::GetMeshSignature(ExpectedMesh.Get());
    Recording->DisplayRate = Rate;
    InvalidateMutualContacts();
    bControlsDirty = bResetQueued = true;
    return true;
}

bool UUCSGarmentComponent::FinishTakeRecording(UUCSGarmentTake* Destination)
{
    if (!Recording) return false;
    if (!Destination || !Recording->GetSampleCount())
    {
        Recording = nullptr;
        return false;
    }
#if WITH_EDITOR
    Destination->Modify();
#endif
    Destination->Mesh = Recording->Mesh;
    Destination->MeshSignature = Recording->MeshSignature;
    Destination->DisplayRate = Recording->DisplayRate;
    Destination->Vertices = Recording->Vertices;
    Destination->Samples = MoveTemp(Recording->Samples);
    ++Destination->Revision;
    Recording = nullptr;
#if WITH_EDITOR
    Destination->MarkPackageDirty();
#endif
    return true;
}

void UUCSGarmentComponent::BeginPresentationUpdate()
{
    if (Recording && (PresentationRate!=Recording->DisplayRate || AppliedControls.bWritebackPaused)) Recording=nullptr;
}

bool UUCSGarmentComponent::PresentGarmentSample(int64 Cursor,int64 End,bool& bSubmitted)
{
    const FFrameRate Rate=PresentationRate;
    if (!SupportedRate(Rate) || AppliedControls.bWritebackPaused)
    {
        if (Cursor!=End) return true;
        PresentedSample=-1;
        bSubmitted=Player->PresentGarment(AppliedControls.bWritebackPaused);
        return bSubmitted;
    }
    const int64 FinalSample=DisplaySample(End,Rate);
    const int64 Index = DisplaySample(Cursor, Rate);
    if ((!Recording && Index != FinalSample) ||
        (Index == PresentedSample && LastRate == Rate && !bForcePresentation)) return true;
    if (!Player->PresentGarment(false))
    {
        Recording = nullptr;
        if (Player->LastMissingLOD == INDEX_NONE) return false;
        PresentedSample = -1;
        return true;
    }
    auto* Instance = Cast<UUCSLOD0Instance>(TargetRig->GetMeshDeformerInstance());
    if (!Instance || !Instance->Frame) { Recording = nullptr; return true; }
    if (Recording && !bResetQueued)
    {
        const FTransform Transform = TargetRig->GetComponentTransform();
        if (!Recording->GetSampleCount()) CaptureOrigin = Transform;
        if (Index != Recording->GetSampleCount() || !Recording->Append(*Instance->Frame, Transform.GetRelativeTransform(CaptureOrigin)))
            Recording = nullptr;
    }
    PresentedSample = Index;
    LastRate = Rate;
    bForcePresentation = false;
    bSubmitted = true;
    return true;
}

bool UUCSGarmentComponent::FinishPresentationUpdate(bool bSubmitted)
{
    return bSubmitted || Player->PresentGarment(true);
}

bool UUCSGarmentComponent::AdvancePresentation(int32 Steps,TConstArrayView<FTransform3f> Poses)
{
    UCSMesh::FContactUpdateScope ContactUpdate(Player->Simulation);
    BeginPresentationUpdate();
    if (!SupportedRate(PresentationRate) || AppliedControls.bWritebackPaused)
    {
        Player->StepGarment(Steps,Poses);
        bool bSubmitted=false;
        return PresentGarmentSample(SimulationSteps+Steps,SimulationSteps+Steps,bSubmitted);
    }

    const int64 End=SimulationSteps+Steps;
    UUCSNativeMeshPlayer::FGarmentSampleFrame Samples;
    bool bSubmitted=false;
    for (int64 Cursor=SimulationSteps; Cursor<=End; ++Cursor)
    {
        if (Cursor!=SimulationSteps)
        {
            if (Cursor==SimulationSteps+1) Player->BeginGarmentSamples(Samples);
            Player->StepGarmentSample(Samples, int32(Cursor-SimulationSteps), Steps, Poses);
        }
        if (!PresentGarmentSample(Cursor,End,bSubmitted)) return false;
    }
    return FinishPresentationUpdate(bSubmitted);
}

int32 UUCSGarmentComponent::GetProxyVertexCount() const { return Player ? Player->Simulation.Rest.Num() : 0; }

bool UUCSGarmentComponent::GetProxyWorldPosition(int32 Index, FVector& Position) const
{
    Position = FVector::ZeroVector;
    if (!Player || !Player->Simulation.Position.IsValidIndex(Index)) return false;
    Position = Player->GarmentOrigin.TransformPosition(FVector(Player->Simulation.Position[Index]));
    return true;
}

float UUCSGarmentComponent::GetMaxLocalOffset() const { return Player ? Player->GetMaxLocalOffset() : 0.f; }

bool UUCSGarmentComponent::SetSimulationTimeScale(float Scale)
{
    if (!CanControl() || !FMath::IsFinite(Scale) || Scale < 0) return false;
    const bool bChangedActivity = (DesiredControls.TimeScale > 0.f) != (Scale > 0.f);
    bControlsDirty |= Scale != DesiredControls.TimeScale;
    DesiredControls.TimeScale = Scale;
    if (bChangedActivity) InvalidateMutualContacts();
    return true;
}

bool UUCSGarmentComponent::SetExternalAcceleration(FVector WorldAcceleration)
{
    if (!CanControl() || WorldAcceleration.ContainsNaN() || FVector3f(WorldAcceleration).ContainsNaN()) return false;
    bControlsDirty |= WorldAcceleration != DesiredControls.ExternalAcceleration;
    DesiredControls.ExternalAcceleration = WorldAcceleration;
    return true;
}

bool UUCSGarmentComponent::SetWritebackPaused(bool bPaused)
{
    if (!CanControl()) return false;
    const bool bChanged = bPaused != DesiredControls.bWritebackPaused;
    bControlsDirty |= bChanged;
    DesiredControls.bWritebackPaused = bPaused;
    if (bChanged) InvalidateMutualContacts();
    return true;
}

bool UUCSGarmentComponent::ResetSimulation()
{
    if (!CanControl()) return false;
    Recording = nullptr;
    bControlsDirty = bResetQueued = true;
    return true;
}

bool UUCSGarmentComponent::SetSimulationPreset(UUCSMeshPreset* Preset)
{
    if (!CanControl() || (Preset && !IsValid(Preset))) return false;
    auto Settings = (Pending ? Pending->Entry : Player->CachedGarment)->BaseSettings;
    if (Preset && !Preset->Apply(Settings)) return false;
    QueuedPreset = MoveTemp(Settings);
    bControlsDirty = true;
    return true;
}

bool UUCSGarmentComponent::SetEquipmentColliders(const TArray<FUCSGarmentCollider>& Shapes, FString& Error)
{
    Error.Reset();
    if (!CanControl()) { Error = TEXT("No equipped garment"); return false; }
    TArray<int32> Bones;
    Error = UUCSMeshPrebuild::ResolveColliders(ExpectedMesh.Get(), Shapes, Bones);
    if (!Error.IsEmpty()) return false;
    QueuedBones = MoveTemp(Bones);
    QueuedShapes = Shapes;
    bControlsDirty = true;
    return true;
}

bool UUCSGarmentComponent::GetBuildDistances(float& SimpleDistance, float& ShapeDistance) const
{
    SimpleDistance = ShapeDistance = 0;
    if (!CanControl()) return false;
    const auto& Settings = (Pending ? Pending->Entry : Player->CachedGarment)->BaseSettings;
    SimpleDistance = Settings.Reduction;
    ShapeDistance = Settings.ShapeDistance;
    return true;
}

bool UUCSGarmentComponent::SetBuildDistances(float SimpleDistance, float ShapeDistance, FString& Error)
{
    Error.Reset();
    float OldSimple, OldShape;
    if (!GetBuildDistances(OldSimple, OldShape)) { Error = TEXT("No equipped garment"); return false; }
    if (!FMath::IsFinite(SimpleDistance) || !FMath::IsFinite(ShapeDistance) ||
        SimpleDistance < 0 || SimpleDistance > 1 || ShapeDistance < 0 || ShapeDistance > 1)
    { Error = TEXT("Build distances must be finite and in [0,1]"); return false; }
    if (OldSimple == SimpleDistance && OldShape == ShapeDistance) return true;
    auto* Cache = GetWorld()->GetSubsystem<UUCSGarmentCache>();
    auto Entry = Cache->Acquire(RequestedGarment, ExpectedMesh.Get(), true, false, Error, true,
        FVector2f(SimpleDistance, ShapeDistance));
    if (!Entry) return false;
    auto Next = MakeShared<FUCSPendingGarment>();
    Next->Entry = Entry;
    Next->Settings = Pending ? Pending->Settings : Player->Simulation.GetSettings();
    Next->Settings.Reduction = SimpleDistance;
    Next->Settings.ShapeDistance = ShapeDistance;
    Next->Settings.Colliders = Entry->BaseSettings.Colliders;
    if (QueuedPreset)
    {
        QueuedPreset->Reduction = SimpleDistance;
        QueuedPreset->ShapeDistance = ShapeDistance;
    }
    ++RequestId;
    State = EUCSGarmentState::Building;
    InvalidateMutualContacts();
    Recording = nullptr;
    PresentedSample = -1;
    if (Player) Player->DetachGarment();
    Player = nullptr;
    ActiveGarment = nullptr;
    Registration.Invalidate();
    PreviousProviders.Reset();
    Pending = MoveTemp(Next);
    bCulled = bCullReset = false;
    RecoveryWeight = DistanceWeight = 1.f;
    SimulationSteps = 0;
    bControlsDirty = true;
    return true;
}

void UUCSGarmentComponent::CommitControls()
{
    if (!bControlsDirty) return;
    bControlsDirty = false;
    bForcePresentation |= AppliedControls.bWritebackPaused && !DesiredControls.bWritebackPaused;
    const bool bChangedActivity = AppliedControls.bWritebackPaused != DesiredControls.bWritebackPaused ||
        (AppliedControls.TimeScale > 0.f) != (DesiredControls.TimeScale > 0.f);
    AppliedControls = DesiredControls;
    if (bChangedActivity) InvalidateMutualContacts();
    if (bMutualControlsDirty)
    {
        CommitMutualControls();
        if (auto* Subsystem=MutualSubsystem.Get()) Subsystem->RefreshRelationships(*this);
    }
    if (QueuedPreset)
    {
        InvalidateMutualContacts();
        Player->Simulation.ApplyRuntimeSettings(MoveTemp(QueuedPreset.GetValue()));
        QueuedPreset.Reset();
    }
    if (QueuedShapes)
    {
        InvalidateMutualContacts();
        EquipmentBones = MoveTemp(QueuedBones);
        EquipmentShapes = MoveTemp(QueuedShapes.GetValue());
        QueuedShapes.Reset();
        Registration = EquipmentShapes.IsEmpty() ? FGuid() : FGuid::NewGuid();
    }
    if (bResetQueued)
    {
        InvalidateMutualContacts();
        // Force the first sample to seed collider history even for unchanged equipment.
        PreviousProviders.Add(FGuid());
        Player->ResetGarment();
        SimulationSteps = 0;
        PresentedSample = -1;
        bResetQueued = false;
    }
    OnParametersChanged.Broadcast(ActiveGarment, RequestId);
}

void UUCSGarmentComponent::InvalidateMutualContacts()
{
    if (auto* Subsystem=MutualSubsystem.Get()) Subsystem->InvalidateGarment(*this);
}

void UUCSGarmentComponent::QueueMutualControls()
{
    bControlsDirty=bMutualControlsDirty=true;
    if (auto* Subsystem=MutualSubsystem.Get()) Subsystem->RefreshRelationships(*this);
}

void UUCSGarmentComponent::CommitMutualControls()
{
    bMutualControlsDirty=false;
    bAppliedMutualEnabled=bEnableMutualCollision;
    AppliedMutualPartners.Reset();
    AppliedMutualBoneTargets.Reset();
    for (const auto& Target : MutualCollision.OtherCloths)
    {
        if (Target.TargetType == EUCSGarmentMutualTargetType::MeshComponent &&
            !Target.ComponentName.IsNone() && Target.ComponentName != GetFName())
            AppliedMutualPartners.AddUnique(Target.ComponentName);
        if (Target.TargetType == EUCSGarmentMutualTargetType::BoneAnimNode && Target.BoneNodeId.IsValid())
            AppliedMutualBoneTargets.Add(Target);
    }
    const auto* Curve=MutualCollision.ThicknessByDepth.GetRichCurveConst();
    for (int32 Sample=0; Sample<16; ++Sample)
        AppliedMutualThickness[Sample]=.01f*FMath::Max(.001f,MutualCollision.SurfaceThickness)*
            FMath::Max(0.f,Curve->Eval(Sample/15.f,1.f));
    AppliedMutualMass=FMath::Clamp(MutualCollision.ClothMass,0.f,1.f);
}

void UUCSGarmentComponent::SetMutualCollisionEnabled(bool bEnabled)
{
    if (bEnableMutualCollision==bEnabled) return;
    bEnableMutualCollision=bEnabled;
    QueueMutualControls();
}

void UUCSGarmentComponent::SetCollisionPartners(const TArray<FName>& PartnerComponentNames)
{
    MutualCollision.OtherCloths.Reset();
    TSet<FName> Seen;
    for (const FName Name : PartnerComponentNames)
    {
        if (Name.IsNone() || Name==GetFName() || Seen.Contains(Name)) continue;
        Seen.Add(Name);
        auto& Target=MutualCollision.OtherCloths.AddDefaulted_GetRef();
        Target.ComponentName=Name;
    }
    QueueMutualControls();
}

void UUCSGarmentComponent::SetMutualTargets(const TArray<FUCSGarmentMutualTarget>& Targets)
{
    MutualCollision.OtherCloths = Targets;
    QueueMutualControls();
}

TArray<FGuid> UUCSGarmentComponent::GetActiveMutualBoneNodeIds() const
{
    if (const auto* Subsystem = MutualSubsystem.Get()) return Subsystem->GetActiveBoneNodeIds(*this);
    return {};
}

void UUCSGarmentComponent::ClearCollisionPartners()
{
    if (MutualCollision.OtherCloths.IsEmpty()) return;
    MutualCollision.OtherCloths.Reset();
    QueueMutualControls();
}

bool UUCSGarmentComponent::DeclaresMutualPartner(FName Name) const
{
    return bAppliedMutualEnabled && AppliedMutualPartners.Contains(Name);
}

bool UUCSGarmentComponent::IsMutualSimulationActive() const
{
    return IsRegistered() && IsActive() && PrimaryComponentTick.IsTickFunctionEnabled() && State==EUCSGarmentState::Active &&
        Player && !bCulled && !AppliedControls.bWritebackPaused && AppliedControls.TimeScale>0.f;
}

TArray<FName> UUCSGarmentComponent::GetActiveMutualPartnerNames() const
{
    TArray<FName> Names;
    if (IsMutualSimulationActive())
        for (const auto& Link : MutualLinks)
            if (const auto* Other=Link.Get(); Other && Other->IsMutualSimulationActive() &&
                (DeclaresMutualPartner(Other->GetFName()) || Other->DeclaresMutualPartner(GetFName())))
                Names.Add(Other->GetFName());
    Names.Sort(FNameLexicalLess());
    return Names;
}

#if WITH_EDITOR
void UUCSGarmentComponent::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    const FName Member=Event.GetMemberPropertyName();
    if (Member==GET_MEMBER_NAME_CHECKED(UUCSGarmentComponent,bEnableMutualCollision) ||
        Member==GET_MEMBER_NAME_CHECKED(UUCSGarmentComponent,MutualCollision))
        QueueMutualControls();
    Super::PostEditChangeProperty(Event);
}

bool UUCSGarmentComponent::IsDiagnosing(const UUCSMeshPrebuild* Asset) const
{
    return Asset && (RequestedGarment==Asset || FailedGarment.Get()==Asset);
}

FString UUCSGarmentComponent::DescribeSimulation() const
{
    return FString::Printf(TEXT("%s / %s · %s\n剔除 %s (%s) · 距离权重 %.3f · 恢复权重 %.3f\n代理 %d · 固定步 %lld · 展示样本 %lld · 最大形变 %.3f cm%s%s"),
        *GetNameSafe(GetWorld()),*GetPathName(),*UEnum::GetValueAsString(State),
        bCulled?TEXT("是"):TEXT("否"),Culling.Mode==EUCSCullMode::Keep?TEXT("Keep"):TEXT("Reset"),
        DistanceWeight,RecoveryWeight,GetProxyVertexCount(),SimulationSteps,PresentedSample,GetMaxLocalOffset(),
        LastError.IsEmpty()?TEXT(""):TEXT("\n失败："),*LastError);
}
#endif

void UUCSGarmentComponent::UnequipGarment()
{
    ++RequestId;
    ClearGarment();
}

void UUCSGarmentComponent::ClearGarment()
{
    State = EUCSGarmentState::Empty;
    InvalidateMutualContacts();
    LastRigPoseFrame=MAX_uint64;
    bCulled = bCullReset = false;
    RecoveryWeight = DistanceWeight = 1.f;
    AppliedControls = DesiredControls = {};
    Recording = nullptr;
    PresentedSample = -1;
    bForcePresentation = false;
    QueuedPreset.Reset();
    QueuedShapes.Reset();
    QueuedBones.Reset();
    bControlsDirty = bMutualControlsDirty;
    bResetQueued = false;
    SimulationSteps = 0;
    Pending.Reset();
    PendingPreset = nullptr;
    if (Player) Player->DetachGarment();
    if (TargetRig.IsValid()) RemoveTickPrerequisiteComponent(TargetRig.Get());
    if (ModularRig && CharacterRig.IsValid()) RemoveTickPrerequisiteComponent(CharacterRig.Get());
    if (IsValid(ModularRig)) ModularRig->DestroyComponent();
    ModularRig = nullptr;
    CharacterRig.Reset();
    Registration.Invalidate();
    EquipmentShapes.Reset();
    EquipmentBones.Reset();
    PreviousProviders.Reset();
    BaseColliderCount = 0;
    TargetRig.Reset();
    ExpectedMesh.Reset();
    Player = nullptr;
    RequestedGarment = nullptr;
#if WITH_EDITOR
    FailedGarment.Reset();
#endif
    ActiveGarment = nullptr;
    SetActiveFlag(false);
    LastError.Reset();
    SetComponentTickEnabled(false);
}

bool UUCSGarmentComponent::Fail(FString Reason, bool bBuildFailure)
{
    auto* Garment = RequestedGarment.Get();
    ClearGarment();
#if WITH_EDITOR
    FailedGarment=Garment;
#endif
    State = EUCSGarmentState::Failed;
    LastError = Reason;
    if (bBuildFailure) OnBuildFinished.Broadcast(Garment, RequestId, false, Reason);
    return false;
}

void UUCSGarmentComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    if (auto* Subsystem=MutualSubsystem.Get()) Subsystem->UnregisterGarment(*this);
    MutualSubsystem.Reset();
    UnequipGarment();
    Super::EndPlay(Reason);
}

void UUCSGarmentComponent::OnUnregister()
{
    if (auto* Subsystem=MutualSubsystem.Get()) Subsystem->UnregisterGarment(*this);
    MutualSubsystem.Reset();
    UnequipGarment();
    Super::OnUnregister();
}
