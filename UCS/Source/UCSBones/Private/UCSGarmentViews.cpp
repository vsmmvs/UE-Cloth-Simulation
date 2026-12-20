// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentViews.h"
#include "UCSGarmentComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"

void UUCSGarmentViews::Refresh()
{
    if (SampledFrame == GFrameCounter) return;
    SampledFrame = GFrameCounter;
    Views.Reset();
    const auto* Game = GetWorld()->GetGameInstance();
    if (!Game) return;
    for (const auto* Local : Game->GetLocalPlayers())
    {
        if (!Local || !Local->ViewportClient || !Local->PlayerController ||
            Local->PlayerController->GetWorld() != GetWorld() || Local->Size.X <= 0 || Local->Size.Y <= 0) continue;
        FSceneViewProjectionData Projection;
        if (!Local->GetProjectionData(Local->ViewportClient->Viewport, Projection)) continue;
        FView& View = Views.AddDefaulted_GetRef();
        View.ViewActor = Local->PlayerController->GetViewTarget();
        View.bRenderPrimitives = Local->PlayerController->bRenderPrimitiveComponents;
        FRotator Rotation;
        Local->PlayerController->GetPlayerViewPoint(View.CameraLocation, Rotation);
        if (View.bRenderPrimitives) Local->PlayerController->BuildHiddenComponentList(View.CameraLocation, View.Hidden);
        GetViewFrustumBounds(View.Frustum, Projection.ComputeViewProjectionMatrix(), true);
    }
}

float UUCSGarmentViews::GetViewWeight(const USkinnedMeshComponent& Rig, const FUCSGarmentCulling& Settings)
{
    Refresh();
    if (Views.IsEmpty()) return 1.f;
    float BestWeight = 0.f;
    const float FadeLength = Settings.MaxDistance * FMath::Clamp(Settings.DistanceFadeRatio, 0.f, 1.f);
    const bool bRendered = Rig.ShouldRender();
    const bool bShadow = Settings.bKeepShadowCasters && Rig.CastShadow && Rig.bCastDynamicShadow &&
        (bRendered || Rig.bCastHiddenShadow);
    for (const FView& View : Views)
    {
        if (Settings.bCheckVisibility)
        {
            if (!View.bRenderPrimitives || View.Hidden.Contains(Rig.GetPrimitiveSceneId())) continue;
            const bool bViewOwnsRig = View.ViewActor.IsValid() && Rig.GetOwner()->IsOwnedBy(View.ViewActor.Get());
            if ((Rig.bOnlyOwnerSee && !bViewOwnsRig) || (Rig.bOwnerNoSee && bViewOwnsRig)) continue;
            if (!bShadow && !(bRendered && View.Frustum.IntersectBox(Rig.Bounds.Origin, Rig.Bounds.BoxExtent))) continue;
        }
        if (!(Settings.MaxDistance > 0)) return 1.f;
        const double Distance = FMath::Sqrt(Rig.Bounds.GetBox().ComputeSquaredDistanceToPoint(View.CameraLocation));
        if (Distance > Settings.MaxDistance) continue;
        if (FadeLength <= 0 || Distance <= Settings.MaxDistance - FadeLength) return 1.f;
        BestWeight = FMath::Max(BestWeight, float((Settings.MaxDistance - Distance) / FadeLength));
    }
    return BestWeight;
}
