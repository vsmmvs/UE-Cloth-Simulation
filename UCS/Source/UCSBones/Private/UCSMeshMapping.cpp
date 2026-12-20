// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMeshMapping.h"

namespace UCSMesh
{
bool ValidateBindings(TConstArrayView<FBinding> Bindings, int32 ProxyCount, int32 RenderCount)
{
    if (ProxyCount <= 0 || RenderCount <= 0 || Bindings.IsEmpty()) return false;
    TBitArray<> Seen(false, RenderCount);
    for (const FBinding& Binding : Bindings)
    {
        if (!Seen.IsValidIndex(Binding.RenderIndex) || Seen[Binding.RenderIndex] ||
            Binding.Count < 1 || Binding.Count > 4) return false;
        Seen[Binding.RenderIndex] = true;
        float Sum = 0;
        for (int32 I = 0; I < Binding.Count; ++I)
        {
            const FInfluence& Item = Binding.Influences[I];
            if (Item.ProxyIndex < 0 || Item.ProxyIndex >= ProxyCount || !FMath::IsFinite(Item.Weight) ||
                Item.Weight <= 0 || Item.LocalOffset.ContainsNaN() || Item.LocalNormal.ContainsNaN()) return false;
            Sum += Item.Weight;
        }
        if (!FMath::IsNearlyEqual(Sum, 1.f, 1.e-4f)) return false;
    }
    return true;
}

void ApplyBindings(TConstArrayView<FBinding> Bindings, TConstArrayView<FProxyPose> Poses,
    TArrayView<FVector3f> Positions, TArrayView<FVector3f> Normals)
{
    for (const FBinding& Binding : Bindings)
    {
        FVector3f Position = FVector3f::ZeroVector;
        FVector3f Normal = FVector3f::ZeroVector;
        for (int32 I = 0; I < Binding.Count; ++I)
        {
            const FInfluence& Item = Binding.Influences[I];
            const FProxyPose& Pose = Poses[Item.ProxyIndex];
            Position += (Pose.Position + Pose.Rotation.RotateVector(Item.LocalOffset)) * Item.Weight;
            Normal += Pose.Rotation.RotateVector(Item.LocalNormal) * Item.Weight;
        }
        Positions[Binding.RenderIndex] = Position;
        Normals[Binding.RenderIndex] = Normal.GetSafeNormal();
    }
}
}
