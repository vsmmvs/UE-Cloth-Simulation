// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerInstance.h"
#include "PackedNormal.h"
#include "UCSLOD0Deformer.generated.h"

class USkinnedMeshComponent;
class FSkeletalMeshObject;
struct FUCSRenderChannels
{
    uint32 CurrentCRC=0, PreviousCRC=0;
    bool HasPrevious=false, CurrentBound=false, HasBLAS=false;
    int32 RaySegments=0, MatchingRaySegments=0;
};
struct FUCSLOD0Frame
{
    int32 LOD = 0;
    uint64 ProfileFrame = 0;
    int32 ProfileParticles = 0, ProfileSteps = 0;
    bool bRuntimeGarment = false;
    bool bHoldSample = false;
    // Accessed only by the render thread after this immutable sample is published.
    mutable const FSkeletalMeshObject* SubmittedObject = nullptr;
    mutable TWeakPtr<TAtomic<bool>, ESPMode::ThreadSafe> SubmittedLifetime;
    TArray<FVector3f> Positions;
    // UE passthrough vertex factory layout: X, Z (including handedness) per vertex.
    TArray<FPackedRGBA16N> Tangents;
    // Optional validation receipt. Read on the game thread after FlushRenderingCommands.
    TSharedPtr<bool, ESPMode::ThreadSafe> VerifiedUpload;
    TSharedPtr<FUCSRenderChannels, ESPMode::ThreadSafe> Channels;
};

UCLASS(meta=(ScriptName="UCSLOD0Deformer", DisplayName="UCS LOD0 变形器"))
class UCSBONES_API UUCSLOD0Deformer : public UMeshDeformer
{
    GENERATED_BODY()
public:
    virtual UMeshDeformerInstanceSettings* CreateSettingsInstance(UMeshComponent*) override { return nullptr; }
    virtual UMeshDeformerInstance* CreateInstance(UMeshComponent* Component, UMeshDeformerInstanceSettings*) override;
};

UCLASS(Transient, meta=(ScriptName="UCSLOD0Instance", DisplayName="UCS LOD0 变形实例"))
class UCSBONES_API UUCSLOD0Instance : public UMeshDeformerInstance
{
    GENERATED_BODY()
public:
    TWeakObjectPtr<USkinnedMeshComponent> Component;
    bool bWritebackPaused = false;
    TSharedPtr<const FUCSLOD0Frame, ESPMode::ThreadSafe> Frame;
    TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> ResourceLifetime;
    virtual void AllocateResources() override { ResourceLifetime = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true); }
    virtual void ReleaseResources() override { if (ResourceLifetime) ResourceLifetime->Store(false); }
    virtual UMeshDeformerInstance* GetInstanceForSourceDeformer() override { return this; }
#if WITH_EDITORONLY_DATA
    virtual bool RequestReadbackDeformerGeometry(TUniquePtr<FMeshDeformerGeometryReadbackRequest>) override { return false; }
#endif
    virtual void EnqueueWork(const FEnqueueWorkDesc& Desc) override;
    virtual EMeshDeformerOutputBuffer GetOutputBuffers() const override
    {
        return EMeshDeformerOutputBuffer::SkinnedMeshPosition | EMeshDeformerOutputBuffer::SkinnedMeshTangents;
    }
};

// Source compatibility for callers compiled against the 0.3 headers.
