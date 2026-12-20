// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "ConvexVolume.h"
#include "PrimitiveComponentId.h"
#include "Subsystems/WorldSubsystem.h"
#include "UCSGarmentViews.generated.h"

class USkinnedMeshComponent;
struct FUCSGarmentCulling;

UCLASS()
class UUCSGarmentViews : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    float GetViewWeight(const USkinnedMeshComponent& Rig, const FUCSGarmentCulling& Settings);
private:
    struct FView
    {
        FVector CameraLocation;
        FConvexVolume Frustum;
        TWeakObjectPtr<AActor> ViewActor;
        TSet<FPrimitiveComponentId> Hidden;
        bool bRenderPrimitives = true;
    };
    void Refresh();
    uint64 SampledFrame = MAX_uint64;
    TArray<FView> Views;
};
