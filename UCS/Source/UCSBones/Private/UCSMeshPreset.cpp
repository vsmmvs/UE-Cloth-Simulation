// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMeshPreset.h"
#include "UCSSurfaceSimulation.h"

UUCSMeshPreset::UUCSMeshPreset()
{
    Damping.Value = .1f;
    Radius.Value = .02f;
    RestorationStiffness.Value = .2f;
    LimitAngle.Value = 60.f;
    MaxDistance.Value = .3f;
    BackstopDistance.Value = 0;
}

bool FUCSDepthParameter::Sample(float (&Out)[16]) const
{
    if (!FMath::IsFinite(Value)) return false;
    if (bUseCurve && (Keys.IsEmpty() || Keys[0].Time > 0 || Keys.Last().Time < 1)) return false;
    for (int32 Index = 0; Index < Keys.Num(); ++Index)
    {
        const auto& Key = Keys[Index];
        if (!FMath::IsFinite(Key.Time) || !FMath::IsFinite(Key.Value) ||
            !FMath::IsFinite(Key.InSlope) || !FMath::IsFinite(Key.OutSlope) ||
            (Index > 0 && Key.Time <= Keys[Index - 1].Time)) return false;
    }
    int32 Segment = 0;
    for (int32 I = 0; I < 16; ++I)
    {
        Out[I] = Value;
        if (bUseCurve)
        {
            const float T = I / 15.f;
            while (Segment + 2 < Keys.Num() && T > Keys[Segment + 1].Time) ++Segment;
            const auto& A = Keys[Segment];
            const auto& B = Keys[Segment + 1];
            const float Span = B.Time - A.Time;
            Out[I] *= FMath::CubicInterp(A.Value, A.OutSlope * Span, B.Value, B.InSlope * Span, (T - A.Time) / Span);
        }
        if (!FMath::IsFinite(Out[I])) return false;
    }
    return true;
}

bool UUCSMeshPreset::Apply(UCSMesh::FSkirtSettings& S) const
{
    if (!FMath::IsFinite(Gravity * 100.f) || !FMath::IsFinite(GravityFalloff) || !FMath::IsFinite(BendingStiffness))
        return false;
    if (!DistanceStiffness.Sample(S.Curves[0]) || !RestorationStiffness.Sample(S.Curves[1]) ||
        !LimitAngle.Sample(S.Curves[2]) || !BackstopDistance.Sample(S.Curves[3]) ||
        !Damping.Sample(S.DepthCurves[0]) || !Radius.Sample(S.DepthCurves[1]) || !MaxDistance.Sample(S.DepthCurves[2]))
        return false;
    S.HasDepthCurves = true;
    S.Gravity = Gravity * 100.f;
    S.GravityFalloff = GravityFalloff;
    S.Bending = BendingStiffness;
    S.Damping = Damping.Value;
    S.Radius = Radius.Value * 100.f;
    return true;
}
