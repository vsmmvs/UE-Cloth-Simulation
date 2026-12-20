// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "UCSMeshNamespace.h"

#include "CoreMinimal.h"

namespace UCSMesh
{
struct FProxyPose
{
    FVector3f Position;
    FQuat4f Rotation;
};

struct FInfluence
{
    int32 ProxyIndex = INDEX_NONE;
    float Weight = 0;
    FVector3f LocalOffset = FVector3f::ZeroVector;
    FVector3f LocalNormal = FVector3f::ZeroVector;
};

struct FBinding
{
    int32 RenderIndex = INDEX_NONE;
    int32 Count = 0;
    FInfluence Influences[4];
    friend FArchive& operator<<(FArchive& Ar, FBinding& B)
    {
        Ar << B.RenderIndex << B.Count;
        for (auto& W : B.Influences)
            Ar << W.ProxyIndex << W.Weight << W.LocalOffset << W.LocalNormal;
        return Ar;
    }
};

// Validate once when binding the source LOD. The caller supplies only movable vertices.
UCSBONES_API bool ValidateBindings(TConstArrayView<FBinding> Bindings, int32 ProxyCount, int32 RenderCount);

// Positions and rotations are expressed in the same space as the output skinning buffers.
// Fixed and unselected render vertices retain the caller's animated input.
UCSBONES_API void ApplyBindings(TConstArrayView<FBinding> Bindings, TConstArrayView<FProxyPose> Poses,
    TArrayView<FVector3f> Positions, TArrayView<FVector3f> Normals);
}
