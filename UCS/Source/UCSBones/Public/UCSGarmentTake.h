// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "UCSGarmentTake.generated.h"

class USkeletalMesh;
class USkeletalMeshComponent;
class UUCSLOD0Deformer;
class UUCSLOD0Instance;
struct FUCSLOD0Frame;

USTRUCT(meta=(ScriptName="UCSGarmentSample", DisplayName="UCS 服装采样"))
struct FUCSGarmentSample
{
    GENERATED_BODY()
    UPROPERTY() TArray<uint8> Compressed;
    UPROPERTY() FTransform RelativeMotion = FTransform::Identity;
};

/** Lossless, independently seekable samples of the final component-space skinned output. */
UCLASS(BlueprintType, meta=(ScriptName="UCSGarmentTake", DisplayName="UCS 服装录制"))
class UCSBONES_API UUCSGarmentTake : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="UCS") TObjectPtr<USkeletalMesh> Mesh;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="UCS") FFrameRate DisplayRate;
    UFUNCTION(BlueprintPure, Category="UCS") int32 GetSampleCount() const { return Samples.Num(); }
private:
    friend class UUCSGarmentComponent;
    friend class AUCSGarmentTakeActor;
    bool Append(const FUCSLOD0Frame& Frame, const FTransform& RelativeMotion);
    TSharedPtr<FUCSLOD0Frame, ESPMode::ThreadSafe> Decode(int32 Index) const;
    uint32 Revision = 0;
    UPROPERTY() int32 Vertices = 0;
    UPROPERTY() FString MeshSignature;
    UPROPERTY() TArray<FUCSGarmentSample> Samples;
};

/** Place or spawn in Sequencer and animate Sample Frame with a linear numeric track. */
UCLASS(meta=(ScriptName="UCSGarmentTakeActor", DisplayName="UCS 服装回放角色"))
class UCSBONES_API AUCSGarmentTakeActor : public AActor
{
    GENERATED_BODY()
public:
    AUCSGarmentTakeActor();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="UCS") TObjectPtr<USkeletalMeshComponent> GarmentMesh;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS") TObjectPtr<UUCSGarmentTake> Take;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS") bool bApplyRecordedMotion = true;
    UPROPERTY(EditAnywhere, Interp, BlueprintReadWrite, Setter=SetSampleFrame, Category="UCS") double SampleFrame = 0;
    UFUNCTION(BlueprintCallable, Category="UCS") void SetSampleFrame(double Value);
    UFUNCTION(BlueprintPure, Category="UCS") int32 GetPresentedSample() const { return Presented; }
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void Tick(float Delta) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return true; }
private:
    void Present();
    UPROPERTY(Transient) TObjectPtr<UUCSLOD0Deformer> Deformer;
    TWeakObjectPtr<UUCSGarmentTake> LoadedTake;
    TWeakObjectPtr<UUCSLOD0Instance> PresentedInstance;
    uint32 LoadedRevision = 0;
    int32 Presented = INDEX_NONE;
    bool bCompatible = false;
};

// Source compatibility for callers compiled against the 0.3 headers.
