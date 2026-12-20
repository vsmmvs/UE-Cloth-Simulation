// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "UCSGarmentCache.generated.h"

class USkeletalMesh;
class UUCSMeshPrebuild;
struct FUCSCachedGarment;

UENUM(BlueprintType, meta=(ScriptName="UCSPrewarmState", DisplayName="UCS 预热状态"))
enum class EUCSPrewarmState : uint8 { Released, Preparing, Ready, Failed };

USTRUCT(meta=(ScriptName="UCSGarmentPrewarm", DisplayName="UCS 服装预热"))
struct FUCSGarmentPrewarm
{
    GENERATED_BODY()
    UPROPERTY(Transient) TObjectPtr<UUCSMeshPrebuild> Garment;
    UPROPERTY(Transient) TObjectPtr<USkeletalMesh> Mesh;
    TSharedPtr<FUCSCachedGarment> Entry;
};

/** Each handle pins the asset, target mesh and prepared CPU data until release or world teardown. */
UCLASS(BlueprintType, meta=(ScriptName="UCSGarmentCache", DisplayName="UCS 服装缓存"))
class UCSBONES_API UUCSGarmentCache : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    /** Loads the target mesh for validation. CPU preparation continues without a renderer. */
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    FGuid PrewarmGarment(UUCSMeshPrebuild* Garment, FString& Error, bool bForceRebuild = false);
    UFUNCTION(BlueprintPure, Category="UCS|Mesh")
    EUCSPrewarmState GetPrewarmState(FGuid Handle) const;
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool ReleasePrewarm(FGuid Handle);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    void ReleaseAllPrewarms();
    UFUNCTION(BlueprintPure, Category="UCS|Mesh")
    int32 GetResidentEntryCount() const;
    uint64 GetPreparationCount() const { return Preparations; }
    virtual void Deinitialize() override;

private:
    friend class UUCSGarmentComponent;
    friend class UUCSNativeMeshPlayer;
    TSharedPtr<FUCSCachedGarment> Acquire(UUCSMeshPrebuild* Garment, USkeletalMesh* Mesh,
        bool bForceRebuild, bool bPrewarm, FString& Error, bool bAllowSource = true, TOptional<FVector2f> Distances = {});
    TMap<FString, TWeakPtr<FUCSCachedGarment>> Entries;
    UPROPERTY(Transient) TMap<FGuid, FUCSGarmentPrewarm> Pins;
    uint64 Preparations = 0;
};

// Source compatibility for callers compiled against the 0.3 headers.
