// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "UCSLOD0Deformer.h"
#include "PrimitiveComponentId.h"
class FSkeletalMeshObject;
class FSceneInterface;

void UCSQueueGarmentFrame(const FSceneInterface* Scene, FPrimitiveComponentId Id, FSkeletalMeshObject* Expected,
    TSharedPtr<const FUCSLOD0Frame, ESPMode::ThreadSafe> Frame, TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Lifetime);
