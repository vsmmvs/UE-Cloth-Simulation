// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentCache.h"
#include "UCSGarmentBuild.h"
#include "UCSMeshPrebuild.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace
{
TArray<UE::Tasks::FTask> GarmentTasks;
}

void UCSDrainGarmentBuilds()
{
    for (auto& Task : GarmentTasks) Task.Wait();
    GarmentTasks.Empty();
}

TSharedPtr<FUCSCachedGarment> UUCSGarmentCache::Acquire(UUCSMeshPrebuild* Garment, USkeletalMesh* Mesh,
    bool bForceRebuild, bool bPrewarm, FString& Error, bool bAllowSource, TOptional<FVector2f> Distances)
{
    Error.Reset();
    if (!IsValid(Garment)) { Error = TEXT("Invalid garment"); return {}; }
    if (!bForceRebuild) Error = Garment->CheckCompatibility(Mesh);
    if (!bAllowSource && !Error.IsEmpty()) return {};
    const bool bSource = bForceRebuild || !Error.IsEmpty();
    if (bSource)
    {
        Error = Garment->CheckRuntimeSource(Mesh);
        if (!Error.IsEmpty()) return {};
    }
    const FString& Hash = bSource ? Garment->RuntimeSourceHash : Garment->PayloadHash;
    FString Key = (bSource ? TEXT("source/") : TEXT("built/")) + Garment->LODSignature + TEXT("/") + Hash;
    if (Distances) Key += TEXT("/") + BytesToHex(reinterpret_cast<const uint8*>(&Distances.GetValue()), sizeof(FVector2f));
    for (auto It = Entries.CreateIterator(); It; ++It)
        if (!It.Value().IsValid()) It.RemoveCurrent();
    if (const auto* Weak = Entries.Find(Key))
    {
        auto Existing = Weak->Pin();
        if (Existing && (!Existing->IsComplete() || Existing->Build->Succeeded)) return Existing;
    }

    auto Entry = MakeShared<FUCSCachedGarment>();
    auto& Bytes = bSource ? Garment->RuntimeSource : Garment->Payload;
    const int64 Offset = FUCSGarmentBuild::ReadHeader(Bytes, Entry->BaseSettings);
    if (Offset < 0)
    {
        if (!bSource && bAllowSource) return Acquire(Garment, Mesh, true, bPrewarm, Error);
        Error = TEXT("Invalid garment settings");
        return {};
    }
    if (Distances)
    {
        Entry->BaseSettings.Reduction = Distances->X;
        Entry->BaseSettings.ShapeDistance = Distances->Y;
    }
    Entry->Hash = Hash;
    Entry->bSource = bSource;
    auto Build = Entry->Build;
    Build->Settings = Entry->BaseSettings;
    const int32 Vertices = Mesh->GetResourceForRendering()->LODRenderData[0].GetNumVertices();
    ++Preparations;
    if (bPrewarm || bSource)
    {
        GarmentTasks.RemoveAll([](const UE::Tasks::FTask& Task) { return Task.IsCompleted(); });
        Entry->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Build, Data = Bytes, Offset, bSource, Vertices]() mutable
        {
            Build->Succeeded = Build->Prepare(Data, Offset, bSource, Vertices);
        });
        GarmentTasks.Add(Entry->Task);
    }
    else if (!(Build->Succeeded = Build->Prepare(Bytes, Offset, false, Vertices)))
    {
        if (bAllowSource) return Acquire(Garment, Mesh, true, false, Error);
        Error = TEXT("Invalid prebuild payload");
        return {};
    }
    Entries.Add(Key, Entry);
    return Entry;
}

FGuid UUCSGarmentCache::PrewarmGarment(UUCSMeshPrebuild* Garment, FString& Error, bool bForceRebuild)
{
    auto* Mesh = IsValid(Garment) ? Garment->TargetMesh.LoadSynchronous() : nullptr;
    auto Entry = Acquire(Garment, Mesh, bForceRebuild, true, Error);
    if (!Entry) return {};
    const FGuid Handle = FGuid::NewGuid();
    auto& Pin = Pins.Add(Handle);
    Pin.Garment = Garment;
    Pin.Mesh = Mesh;
    Pin.Entry = MoveTemp(Entry);
    return Handle;
}

EUCSPrewarmState UUCSGarmentCache::GetPrewarmState(FGuid Handle) const
{
    const auto* Pin = Pins.Find(Handle);
    if (!Pin) return EUCSPrewarmState::Released;
    if (!Pin->Entry->IsComplete()) return EUCSPrewarmState::Preparing;
    return Pin->Entry->Build->Succeeded ? EUCSPrewarmState::Ready : EUCSPrewarmState::Failed;
}

bool UUCSGarmentCache::ReleasePrewarm(FGuid Handle) { return Pins.Remove(Handle) != 0; }
void UUCSGarmentCache::ReleaseAllPrewarms() { Pins.Empty(); }

int32 UUCSGarmentCache::GetResidentEntryCount() const
{
    int32 Count = 0;
    for (const auto& Pair : Entries) if (Pair.Value.IsValid()) ++Count;
    return Count;
}

void UUCSGarmentCache::Deinitialize()
{
    for (const auto& Pair : Entries)
        if (auto Entry = Pair.Value.Pin()) Entry->Build->Cancelled.Store(true);
    ReleaseAllPrewarms();
    Entries.Empty();
    Super::Deinitialize();
}
