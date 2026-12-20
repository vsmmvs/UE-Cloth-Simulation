// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "UCSMeshPrebuild.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "UObject/StrongObjectPtr.h"

class SUCSProxyCanvas : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SUCSProxyCanvas) {}
        SLATE_ARGUMENT(UUCSMeshPrebuild*, Asset)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args);
    enum class EBrush { Fixed, Move, Invalid, MotionOn, MotionOff };
    EBrush Brush = EBrush::Fixed;
    float Radius = 16;
    bool bSourceSurface = false;
    void Fill(bool bFixed);
    bool HasFillDraft() const { return !FillDraft.IsEmpty(); }
    void ApplySimplification(float Value);
    void SetShowColliders(bool bShow);
    bool bShowNormals = false;
    bool bShowInertiaCenter = false;
    FText Status() const;
    void Refresh();
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(640, 440); }
    virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&,
        int32, const FWidgetStyle&, bool) const override;
    virtual void Tick(const FGeometry&, double, float) override;
    virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
    virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
    virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
    virtual bool SupportsKeyboardFocus() const override { return true; }
private:
    bool bShowColliders = false;
    void FrameGeometry();
    FUCSProxyDiagnostics Diagnostics;
    TStrongObjectPtr<UUCSMeshPrebuild> Asset;
    TArray<FVector3f> Points;
    TArray<FIntVector> Faces;
    TArray<uint8> Saved, Preview, FillDraft;
    void CommitStroke();
    FString Revision, Message;
    int32 ProxyCount = 0, ProxyFaces = 0;
    FVector Center = FVector::ZeroVector;
    double Extent = 1, Yaw = 0.45, Pitch = 0.86, Zoom = 1;
    FVector2D Pan = FVector2D::ZeroVector, Last = FVector2D::ZeroVector;
    FKey Drag;
    struct FProjection
    {
        TArray<FVector> Screen;
        TArray<FVector2f> NormalTips;
        FVector2f InertiaCenter = FVector2f::ZeroVector;
        TBitArray<> Visible;
        FVector2D Size = FVector2D::ZeroVector, Pan = FVector2D::ZeroVector;
        double Yaw = 0, Pitch = 0, Zoom = 0;
    };
    mutable FProjection Projection;
    const TArray<FVector>& Project(FVector2D Size) const;
    void DrawColliders(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer) const;
    bool IsVisible(int32 Index, const TArray<FVector>& Projected) const;
    void Stamp(FVector2D From, FVector2D To, FVector2D Size);
    FLinearColor Color(uint8 Attribute) const;
};

void OpenUCSProxyPainter(UUCSMeshPrebuild* Asset);
void RegisterUCSProxyPaintDetails();
void UnregisterUCSProxyPaintDetails();
