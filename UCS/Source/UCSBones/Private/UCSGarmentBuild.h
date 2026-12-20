// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "UCSSurfaceSimulation.h"
#include "Tasks/Task.h"

// Owned CPU data only. No component, render resource or UObject crosses the task boundary.
struct FUCSGarmentBuild
{
    static constexpr uint32 NativeSettingsV1 = 0x31434555; // UEC1
    TArray<int32> Mapping;
    TArray<FVector3f> Surface, Normals, AuthoringMetres;
    TArray<FIntVector> Faces;
    TArray<int32> Selection;
    TArray<uint8> BindSkin;
    UCSMesh::FSkirtSettings Settings{};
    UCSMesh::FSurfaceSimulation Simulation;
    TAtomic<bool> Cancelled{false};
    bool Succeeded = false;

    bool Build();
    static int64 ReadHeader(TArray<uint8>& Encoded, UCSMesh::FSkirtSettings& Settings);
    bool Prepare(TArray<uint8>& Encoded, int64 Offset, bool bSource, int32 RenderVertices);
};

struct FUCSCachedGarment
{
    TSharedRef<FUCSGarmentBuild, ESPMode::ThreadSafe> Build = MakeShared<FUCSGarmentBuild, ESPMode::ThreadSafe>();
    UCSMesh::FSkirtSettings BaseSettings{};
    UE::Tasks::FTask Task;
    FString Hash;
    bool bSource = false;
    bool IsComplete() const { return !Task.IsValid() || Task.IsCompleted(); }
    ~FUCSCachedGarment() { Build->Cancelled.Store(true); }
};
