// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSProxyPaint.h"
#include "DetailCategoryBuilder.h"
#include "EditorReimportHandler.h"
#include "Engine/SkeletalMesh.h"
#include "UCSGarmentComponent.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "IDetailCustomization.h"
#include "PropertyEditorModule.h"
#include "Rendering/DrawElements.h"
#include "ScopedTransaction.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
using EBrush = SUCSProxyCanvas::EBrush;
const TCHAR* BrushLabel(EBrush Mode)
{
    switch (Mode)
    {
        case EBrush::Fixed: return TEXT("固定");
        case EBrush::Move: return TEXT("移动");
        case EBrush::Invalid: return TEXT("无效");
        case EBrush::MotionOn: return TEXT("限制开启");
        default: return TEXT("限制禁用");
    }
}

EReimportResult::Type ApplyImport(UUCSMeshPrebuild* Asset,bool Confirm,bool UseSourcePaint=false)
{
    FScopedTransaction Tx(FText::FromString(TEXT("UCS 重新导入代理")));
    const auto Result=Asset->ReimportSources(Confirm,UseSourcePaint);
    if (Result==EUCSReimportResult::Applied) return EReimportResult::Succeeded;
    Tx.Cancel();
    return Result==EUCSReimportResult::NeedsConfirmation ? EReimportResult::Cancelled : EReimportResult::Failed;
}

class FProxyReimportHandler : public FReimportHandler
{
public:
    bool CanReimport(UObject* Object,TArray<FString>& Paths) override
    {
        auto* Asset=Cast<UUCSMeshPrebuild>(Object);
        FString Input, Base;
        if (!Asset || !Asset->GetSourcePaths(Input,Base)) return false;
        Paths.Add(Input);
        return true;
    }
    void SetReimportPaths(UObject* Object,const TArray<FString>& Paths) override
    {
        if (auto* Asset=Cast<UUCSMeshPrebuild>(Object); Asset && Paths.Num()==1) Asset->SetReimportInput(Paths[0]);
    }
    EReimportResult::Type Reimport(UObject* Object) override
    {
        auto* Asset=CastChecked<UUCSMeshPrebuild>(Object);
        auto Result=ApplyImport(Asset,false);
        if (Result!=EReimportResult::Succeeded && !IsAutomatedReimport() && !FApp::IsUnattended() && GEditor)
            GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
        return Result;
    }
};
TUniquePtr<FProxyReimportHandler> ProxyReimportHandler;
FDelegateHandle TargetReimportHandle;

struct FProxyInspection
{
    TWeakObjectPtr<UUCSMeshPrebuild> Asset;
    FString Sources, Live, SeenRevision;
    double NextUpdate=0;
    uint32 InspectionRevision=0;
    void Refresh()
    {
        if (!Asset.IsValid()) return;
        Sources=Asset->DescribeSources();
        SeenRevision=Asset->GetPaintRevision();
        InspectionRevision=Asset->GetInspectionRevision();
        NextUpdate=0;
    }
    FText Text()
    {
        if (!Asset.IsValid()) return FText::GetEmpty();
        if (SeenRevision!=Asset->GetPaintRevision() || InspectionRevision!=Asset->GetInspectionRevision()) Refresh();
        if (FPlatformTime::Seconds()>=NextUpdate)
        {
            NextUpdate=FPlatformTime::Seconds()+.5;
            TArray<FString> Rows;
            for (TObjectIterator<UUCSGarmentComponent> It; It; ++It)
                if (It->IsRegistered() && It->IsDiagnosing(Asset.Get())) Rows.Add(It->DescribeSimulation());
            Rows.Sort();
            Live=Rows.IsEmpty()?TEXT("当前无装备或请求此资产的槽位"):FString::Join(Rows,TEXT("\n"));
        }
        const FString& Report=Asset->GetReimportMessage();
        return FText::FromString((Report.IsEmpty()?FString():Report+TEXT("\n"))+Sources+TEXT("\n")+Live);
    }
};

class FProxyDetails : public IDetailCustomization
{
public:
    void CustomizeDetails(IDetailLayoutBuilder& Layout) override
    {
        TArray<TWeakObjectPtr<UObject>> Objects;
        Layout.GetObjectsBeingCustomized(Objects);
        if (Objects.Num() != 1) return;
        TWeakObjectPtr<UUCSMeshPrebuild> WeakAsset = Cast<UUCSMeshPrebuild>(Objects[0].Get());
        auto Inspect=MakeShared<FProxyInspection>();
        Inspect->Asset=WeakAsset;
        Inspect->Refresh();
        auto& Category=Layout.EditCategory("UCS Proxy",FText::FromString(TEXT("UCS 网格代理")),ECategoryPriority::Important);
        Category
            .AddCustomRow(FText::FromString(TEXT("UCS Proxy Paint 网格代理绘制"))).WholeRowContent()
            [SNew(SButton).Tag(TEXT("UCS.OpenProxyPaint")).HAlign(HAlign_Center).Text(FText::FromString(TEXT("打开网格代理绘制")))
                .OnClicked_Lambda([WeakAsset]()
                {
                    if (WeakAsset.IsValid()) OpenUCSProxyPainter(WeakAsset.Get());
                    return FReply::Handled();
                })];
        enum class EAction { Reimport, Transfer, Source, Cancel, Refresh };
        auto Action=[Inspect](EAction Command)
        {
            if (auto* Asset=Inspect->Asset.Get())
            {
                switch (Command)
                {
                    case EAction::Reimport: ApplyImport(Asset,false); break;
                    case EAction::Transfer: ApplyImport(Asset,true); break;
                    case EAction::Source: ApplyImport(Asset,true,true); break;
                    case EAction::Cancel: Asset->CancelRemap(); break;
                    case EAction::Refresh: break;
                }
                Inspect->Refresh();
            }
            return FReply::Handled();
        };
        auto Pending=[WeakAsset](){ return WeakAsset.IsValid() && WeakAsset->HasPendingRemap() ? EVisibility::Visible : EVisibility::Collapsed; };
        Category.AddCustomRow(FText::FromString(TEXT("重导入"))).WholeRowContent()
        [SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Visibility(WeakAsset.IsValid() && WeakAsset->IsNativeGarment() ? EVisibility::Collapsed : EVisibility::Visible).Text(FText::FromString(TEXT("重导入来源"))).OnClicked_Lambda([Action]{return Action(EAction::Reimport);})]
            +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag(TEXT("UCS.ConfirmRemap")).Visibility_Lambda(Pending).Text(FText::FromString(TEXT("接受映射"))).OnClicked_Lambda([Action]{return Action(EAction::Transfer);})]
            +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Visibility_Lambda(Pending).Text(FText::FromString(TEXT("采用来源绘制")))
                .ToolTipText(FText::FromString(TEXT("移除 UE 绘制覆盖，采用新来源的顶点类型和移动限制；可撤销")))
                .OnClicked_Lambda([Action]{return Action(EAction::Source);})]
            +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Visibility_Lambda(Pending).Text(FText::FromString(TEXT("取消"))).OnClicked_Lambda([Action]{return Action(EAction::Cancel);})]
            +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag(TEXT("UCS.RefreshDiagnostics")).Text(FText::FromString(TEXT("刷新诊断"))).OnClicked_Lambda([Action]{return Action(EAction::Refresh);})]];
        Category.AddCustomRow(FText::FromString(TEXT("来源 诊断 剔除 模拟"))).WholeRowContent()
            [SNew(STextBlock).Tag(TEXT("UCS.AssetDiagnostics")).AutoWrapText(true).Text_Lambda([Inspect]{ return Inspect->Text(); })];
    }
};
}

void RegisterUCSProxyPaintDetails()
{
    ProxyReimportHandler=MakeUnique<FProxyReimportHandler>();
    TargetReimportHandle=FReimportManager::Instance()->OnPostReimport().AddLambda([](UObject* Object,bool Success)
    {
        if (auto* Mesh=Cast<USkeletalMesh>(Object); Success && Mesh)
            for (TObjectIterator<UUCSMeshPrebuild> It; It; ++It) It->OnTargetReimported(Mesh);
    });
    auto& Module = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    Module.RegisterCustomClassLayout(UUCSMeshPrebuild::StaticClass()->GetFName(),
        FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FProxyDetails>(); }));
    Module.NotifyCustomizationModuleChanged();
}

void UnregisterUCSProxyPaintDetails()
{
    FReimportManager::Instance()->OnPostReimport().Remove(TargetReimportHandle);
    ProxyReimportHandler.Reset();
    if (auto* Module = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        Module->UnregisterCustomClassLayout(UUCSMeshPrebuild::StaticClass()->GetFName());
}

void SUCSProxyCanvas::Construct(const FArguments& Args)
{
    Asset.Reset(Args._Asset);
    bSourceSurface = false;
    SetClipping(EWidgetClipping::ClipToBounds);
    Refresh();
}

void SUCSProxyCanvas::Refresh()
{
    FillDraft.Reset();
    Projection = {};
    Revision = Asset->GetPaintRevision();
    Points.Reset();
    Faces.Reset();
    Saved.Reset();
    Diagnostics = {};
    Message = Asset->ReadProxy(Points, Faces, Saved, &Diagnostics);
    ProxyCount = Points.Num();
    ProxyFaces = Faces.Num();
    if (Message.IsEmpty() && bSourceSurface)
        Message = Asset->ReadSourceSurface(Points, Faces, Saved, Diagnostics.RestNormals);
    if (!Message.IsEmpty())
    {
        Points.Reset();
        Faces.Reset();
        Saved.Reset();
        Diagnostics = {};
    }
    Preview = Saved;
    FrameGeometry();
}

void SUCSProxyCanvas::SetShowColliders(bool bShow)
{
    bShowColliders = bShow;
    Zoom = 1;
    Pan = FVector2D::ZeroVector;
    Projection = {};
    FrameGeometry();
}

void SUCSProxyCanvas::FrameGeometry()
{
    if (Points.IsEmpty()) return;
    FBox Bounds(ForceInit);
    for (auto P : Points) Bounds += FVector(P);
    if (bShowColliders)
    {
        USkeletalMesh* Mesh = Asset->GetPreviewMesh();
        TArray<FUCSGarmentCollider> Shapes;
        TArray<int32> Bones;
        if (Mesh && Asset->ResolveEquipmentColliders(Mesh, Bones, &Shapes).IsEmpty())
            for (int32 I = 0; I < Shapes.Num(); ++I)
            {
                const auto Bone = Mesh->GetRefSkeleton().GetBoneAbsoluteTransform(Bones[I]);
                const auto& Shape = Shapes[I];
                Bounds += FBox::BuildAABB(Bone.TransformPosition(Shape.Start), FVector(Shape.StartRadius*Bone.GetMaximumAxisScale()));
                Bounds += FBox::BuildAABB(Bone.TransformPosition(Shape.GetLocalEnd()), FVector(Shape.EndRadius*Bone.GetMaximumAxisScale()));
            }
    }
    Center = Bounds.GetCenter();
    Extent = FMath::Max(1.0, Bounds.GetExtent().Size());
}

void SUCSProxyCanvas::Tick(const FGeometry&, double, float)
{
    if (Revision != Asset->GetPaintRevision())
    {
        Drag = FKey();
        Refresh();
    }
}

FText SUCSProxyCanvas::Status() const
{
    if (!Message.IsEmpty()) return FText::FromString(Message);
    FString Text = FString::Printf(TEXT("%d 个代理点 · %d 个三角形    当前笔刷：%s"),
        ProxyCount, ProxyFaces, BrushLabel(Brush));
    if (Asset->IsNativeGarment())
        Text += bSourceSurface ? FString::Printf(TEXT("    原始衣物：%d 点"), Points.Num()) : TEXT("    代理绘制");
    if (bShowInertiaCenter && !Points.IsEmpty())
    {
        const auto& C = Diagnostics.InertiaCenter;
        Text += FString::Printf(TEXT("    惯性中心（组件空间 cm） X %.2f   Y %.2f   Z %.2f"), C.X, C.Y, C.Z);
    }
    return FText::FromString(Text);
}

const TArray<FVector>& SUCSProxyCanvas::Project(FVector2D Size) const
{
    if (Projection.Zoom == Zoom && Projection.Pitch == Pitch && Projection.Yaw == Yaw &&
        Projection.Size == Size && Projection.Pan == Pan) return Projection.Screen;
    Projection.Size = Size;
    Projection.Pan = Pan;
    Projection.Yaw = Yaw;
    Projection.Pitch = Pitch;
    Projection.Zoom = Zoom;
    const FVector Right(-FMath::Sin(Yaw), FMath::Cos(Yaw), 0);
    const FVector View(FMath::Cos(Yaw)*FMath::Cos(Pitch), FMath::Sin(Yaw)*FMath::Cos(Pitch), FMath::Sin(Pitch));
    const FVector Up = FVector::CrossProduct(View, Right);
    const double Scale = .47 * FMath::Min(Size.X, Size.Y) * Zoom / Extent;
    const FVector2D Origin = Size * .5 + Pan;
    auto& Out = Projection.Screen;
    Out.Reset(Points.Num());
    auto ProjectLocal = [&](FVector Point)
    {
        const FVector D = Point - Center;
        return FVector(Origin.X + (D | Right)*Scale, Origin.Y - (D | Up)*Scale, D | View);
    };
    const double NormalLength = Extent * .09;
    Projection.NormalTips.Reset(Points.Num());
    for (int32 I = 0; I < Points.Num(); ++I)
    {
        const FVector P(Points[I]);
        Out.Add(ProjectLocal(P));
        const FVector Tip = ProjectLocal(P + FVector(Diagnostics.RestNormals[I]) * NormalLength);
        Projection.NormalTips.Emplace(Tip.X, Tip.Y);
    }
    const FVector Pivot = ProjectLocal(FVector(Diagnostics.InertiaCenter));
    Projection.InertiaCenter = FVector2f(Pivot.X, Pivot.Y);
    Projection.Visible.Init(false,Points.Num());
    for (int32 I=0; I<Points.Num(); ++I) Projection.Visible[I] = IsVisible(I,Out);
    return Out;
}

bool SUCSProxyCanvas::IsVisible(int32 I, const TArray<FVector>& P) const
{
    const FVector V = P[I];
    for (const FIntVector& F : Faces)
    {
        if (F.X == I || F.Y == I || F.Z == I) continue;
        const FVector A = P[F.X], AB = P[F.Y]-A, AC = P[F.Z]-A, D = V-A;
        const double Det = AB.X*AC.Y - AB.Y*AC.X;
        if (FMath::Abs(Det) < UE_SMALL_NUMBER) continue;
        const double U = (D.X*AC.Y-D.Y*AC.X)/Det, W = (AB.X*D.Y-AB.Y*D.X)/Det;
        if (U >= 0 && W >= 0 && U+W <= 1 && A.Z+U*AB.Z+W*AC.Z > V.Z+.001) return false;
    }
    return true;
}

FLinearColor SUCSProxyCanvas::Color(uint8 A) const
{
    if (Brush == EBrush::MotionOn || Brush == EBrush::MotionOff)
        return (A & 8) ? FLinearColor(1,.22f,.05f) : FLinearColor(.1f,.85f,.32f);
    if (A & 2) return FLinearColor(.12f,.68f,1);
    if (A & 1) return FLinearColor(1,.64f,.04f);
    return FLinearColor(.48f,.48f,.48f);
}

void SUCSProxyCanvas::DrawColliders(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer) const
{
    USkeletalMesh* Mesh = Asset->GetPreviewMesh();
    if (!Mesh) return;
    TArray<FUCSGarmentCollider> Shapes;
    TArray<int32> Bones;
    if (!Asset->ResolveEquipmentColliders(Mesh, Bones, &Shapes).IsEmpty()) return;
    const auto& Skeleton = Mesh->GetRefSkeleton();
    const FVector Right(-FMath::Sin(Yaw), FMath::Cos(Yaw), 0);
    const FVector View(FMath::Cos(Yaw)*FMath::Cos(Pitch), FMath::Sin(Yaw)*FMath::Cos(Pitch), FMath::Sin(Pitch));
    const FVector Up = FVector::CrossProduct(View, Right);
    const FVector2D Size = G.GetLocalSize();
    const double Scale = .47 * FMath::Min(Size.X, Size.Y) * Zoom / Extent;
    auto Screen = [&](const FVector& Point)
    {
        const FVector D = Point - Center;
        return FVector2f(Size*.5 + Pan + Scale * FVector2D(D|Right, -(D|Up)));
    };
    for (int32 I = 0; I < Shapes.Num(); ++I)
    {
        const auto Bone = Skeleton.GetBoneAbsoluteTransform(Bones[I]);
        const auto& Shape = Shapes[I];
        const FVector2f A = Screen(Bone.TransformPosition(Shape.Start));
        const FVector2f B = Screen(Bone.TransformPosition(Shape.GetLocalEnd()));
        const float Unit = Scale * Bone.GetMaximumAxisScale();
        // The support point of the projected tapered capsule is on one of its two end discs.
        TArray<FVector2f> Outline;
        for (int32 J=0; J<=64; ++J)
        {
            const double Angle = J * UE_TWO_PI / 64.;
            const FVector2f N(FMath::Cos(Angle), FMath::Sin(Angle));
            const bool UseEnd = FVector2f::DotProduct(B-A,N) + Unit*(Shape.EndRadius-Shape.StartRadius) > 0;
            Outline.Add(UseEnd ? B + N*(Unit*Shape.EndRadius) : A + N*(Unit*Shape.StartRadius));
        }
        FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Outline,
            ESlateDrawEffect::None, FLinearColor::Green, true, 1.8f);
    }
}

int32 SUCSProxyCanvas::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out,
    int32 Layer, const FWidgetStyle&, bool) const
{
    const auto* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), White, ESlateDrawEffect::None, FLinearColor(.022f,.025f,.031f));
    const auto& P = Project(G.GetLocalSize());
    for (const auto& F : Faces)
    {
        TArray<FVector2f> Line;
        for (int I : {F.X,F.Y,F.Z,F.X}) Line.Emplace(P[I].X,P[I].Y);
        FSlateDrawElement::MakeLines(Out, Layer+1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, FLinearColor(.18f,.20f,.22f), true);
    }
    for (int32 I=0; I<P.Num(); ++I)
    {
        if (!Projection.Visible[I]) continue;
        if (bShowNormals && !Diagnostics.RestNormals[I].IsNearlyZero())
        {
            const FVector2f Start(P[I].X, P[I].Y);
            const FVector2f Tip = Projection.NormalTips[I];
            const FVector2f Shaft = Tip - Start;
            const FVector2f Direction = Shaft.GetSafeNormal();
            const FVector2f Side(-Direction.Y, Direction.X);
            const float Head = FMath::Min(5.f, Shaft.Size() * .4f);
            const FVector2f Base = Tip - Direction * Head;
            const TArray<FVector2f> Arrow{Start, Tip, Base + Side*Head*.5f, Tip, Base - Side*Head*.5f};
            FSlateDrawElement::MakeLines(Out, Layer+2, G.ToPaintGeometry(), Arrow,
                ESlateDrawEffect::None, FLinearColor(.02f,1.f,.72f), true, 1.5f);
        }
        const FVector2f TopLeft(P[I].X-3, P[I].Y-3);
        FSlateDrawElement::MakeBox(Out, Layer+3, G.ToPaintGeometry(FVector2f(6,6), FSlateLayoutTransform(TopLeft)),
            White, ESlateDrawEffect::None, Color(Preview[I]));
    }
    if (bShowInertiaCenter && !Points.IsEmpty())
    {
        const FVector2f C = Projection.InertiaCenter;
        const FVector2f X(8.f,0.f), Y(0.f,8.f);
        const TArray<FVector2f> Diamond{C-X, C-Y, C+X, C+Y, C-X};
        const FLinearColor Pink(1.f,.06f,.75f);
        FSlateDrawElement::MakeLines(Out, Layer+4, G.ToPaintGeometry(), Diamond, ESlateDrawEffect::None, Pink, true, 2.f);
        FSlateDrawElement::MakeBox(Out, Layer+4, G.ToPaintGeometry(FVector2f(4,4), FSlateLayoutTransform(C-FVector2f(2,2))),
            White, ESlateDrawEffect::None, Pink);
    }
    if (bShowColliders) DrawColliders(G, Out, Layer+4);
    if (IsHovered() || Drag == EKeys::LeftMouseButton)
    {
        TArray<FVector2f> Circle;
        for (int32 I=0; I<=48; ++I)
        {
            const float A = I*2*PI/48;
            Circle.Emplace(Last.X+Radius*FMath::Cos(A), Last.Y+Radius*FMath::Sin(A));
        }
        FSlateDrawElement::MakeLines(Out, Layer+5, G.ToPaintGeometry(), Circle, ESlateDrawEffect::None, FLinearColor::White, true);
    }
    return Layer+5;
}

void SUCSProxyCanvas::Stamp(FVector2D From, FVector2D To, FVector2D Size)
{
    const auto& P = Project(Size);
    const FVector2D Line = To-From;
    const double Length2 = Line.SizeSquared();
    for (int32 I=0; I<P.Num(); ++I)
    {
        const FVector2D D = FVector2D(P[I].X,P[I].Y)-From;
        const double T = Length2 > 0 ? FMath::Clamp((D|Line)/Length2,0.,1.) : 0;
        if (!Projection.Visible[I] || (D-Line*T).SizeSquared() > FMath::Square(Radius)) continue;
        uint8& A = Preview[I];
        switch (Brush)
        {
            case EBrush::Fixed: A = (A & ~3) | 1; break;
            case EBrush::Move: A = (A & ~3) | 2; break;
            case EBrush::Invalid: A &= ~3; break;
            case EBrush::MotionOn: A &= ~8; break;
            case EBrush::MotionOff: A |= 8; break;
        }
    }
}

FReply SUCSProxyCanvas::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
    const auto Key = E.GetEffectingButton();
    if (Drag.IsValid() || (Key != EKeys::LeftMouseButton && Key != EKeys::RightMouseButton && Key != EKeys::MiddleMouseButton))
        return FReply::Unhandled();
    Drag = Key;
    Last = G.AbsoluteToLocal(E.GetScreenSpacePosition());
    if (Drag == EKeys::LeftMouseButton && !Points.IsEmpty()) { Message.Reset(); Stamp(Last,Last,G.GetLocalSize()); }
    return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
}

FReply SUCSProxyCanvas::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
    const FVector2D Pos = G.AbsoluteToLocal(E.GetScreenSpacePosition()), Delta = Pos-Last;
    if (Drag == EKeys::LeftMouseButton) Stamp(Last, Pos, G.GetLocalSize());
    else if (Drag == EKeys::RightMouseButton)
    {
        Yaw -= Delta.X*.012;
        Pitch = FMath::Clamp(Pitch+Delta.Y*.012,-1.55,1.55);
    }
    else if (Drag == EKeys::MiddleMouseButton) Pan += Delta;
    Last = Pos;
    return FReply::Handled();
}

FReply SUCSProxyCanvas::OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E)
{
    if (Drag != E.GetEffectingButton()) return FReply::Unhandled();
    if (Drag == EKeys::LeftMouseButton)
    {
        Stamp(Last,G.AbsoluteToLocal(E.GetScreenSpacePosition()),G.GetLocalSize());
        CommitStroke();
    }
    Drag = FKey();
    return FReply::Handled().ReleaseMouseCapture();
}

void SUCSProxyCanvas::Fill(bool bFixed)
{
    if (Saved.IsEmpty()) return;
    FillDraft = Preview;
    for (uint8& A : FillDraft) A = (A & ~3) | (bFixed ? 1 : 2);
    Preview = FillDraft;
    Brush = bFixed ? EBrush::Move : EBrush::Fixed;
    Message = TEXT("填充草稿：请补画另一种点完成烘焙，Esc 取消填充。");
}

void SUCSProxyCanvas::CommitStroke()
{
    if (Preview == Saved) { FillDraft.Reset(); Message.Reset(); return; }
    if (HasFillDraft())
    {
        FillDraft = Preview;
        const bool HasMove = Preview.ContainsByPredicate([](uint8 A){ return (A & 3) == 2; });
        const bool HasFixed = Preview.ContainsByPredicate([](uint8 A){ return (A & 3) == 1; });
        if (!HasMove || !HasFixed)
        {
            Message = TEXT("填充草稿需要固定点和移动点，Esc 取消填充。");
            return;
        }
    }
    FScopedTransaction Tx(FText::FromString(TEXT("UCS 代理绘制")));
    const FString Error = bSourceSurface ? Asset->PaintSourceSurface(Revision, Saved, Preview)
        : Asset->IsNativeGarment() ? Asset->PaintNativeProxy(Revision, Saved, Preview)
        : Asset->PaintProxy(Revision, Saved, Preview);
    if (!Error.IsEmpty())
    {
        Tx.Cancel();
        if (HasFillDraft()) { Message = Error; return; }
    }
    Refresh();
    if (!Error.IsEmpty()) Message = Error;
}

void SUCSProxyCanvas::OnMouseCaptureLost(const FCaptureLostEvent&)
{
    Drag = FKey();
    Preview = HasFillDraft() ? FillDraft : Saved;
}

FReply SUCSProxyCanvas::OnMouseWheel(const FGeometry&, const FPointerEvent& E)
{
    if (!Drag.IsValid()) Zoom = FMath::Clamp(Zoom*FMath::Pow(1.18,E.GetWheelDelta()),.25,15.);
    return FReply::Handled();
}

FReply SUCSProxyCanvas::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
    if (!Drag.IsValid() && HasFillDraft() && (E.GetKey() == EKeys::Escape ||
        (E.IsControlDown() && E.GetKey() == EKeys::Z)))
    {
        Refresh();
        return FReply::Handled();
    }
    if (E.GetKey() == EKeys::Escape && Drag.IsValid())
    {
        Preview = HasFillDraft() ? FillDraft : Saved;
        Drag = FKey();
        return FReply::Handled().ReleaseMouseCapture();
    }
    if (!Drag.IsValid() && E.IsControlDown())
    {
        const FKey K = E.GetKey();
        if (K == EKeys::Z && !E.IsShiftDown()) GEditor->UndoTransaction();
        else if (K == EKeys::Y || (K == EKeys::Z && E.IsShiftDown())) GEditor->RedoTransaction();
        else if (K == EKeys::S && !HasFillDraft()) FEditorFileUtils::PromptForCheckoutAndSave({Asset->GetPackage()}, true, false);
        else return FReply::Unhandled();
        Refresh();
        return FReply::Handled();
    }
    return FReply::Unhandled();
}

void SUCSProxyCanvas::ApplySimplification(float Value)
{
    FScopedTransaction Tx(FText::FromString(TEXT("UCS 调整代理密度")));
    const FString Error = Asset->SetSimplification(Value);
    if (!Error.IsEmpty()) Tx.Cancel();
    Refresh();
    Message = Error;
}

void OpenUCSProxyPainter(UUCSMeshPrebuild* Asset)
{
    auto Canvas = SNew(SUCSProxyCanvas).Tag(TEXT("UCS.ProxyCanvas")).Asset(Asset);
    auto Tools = SNew(SHorizontalBox);
    for (const auto Mode : {EBrush::Fixed,EBrush::Move,EBrush::Invalid,EBrush::MotionOn,EBrush::MotionOff})
        Tools->AddSlot().AutoWidth().Padding(2)
        [SNew(SButton).Text(FText::FromString(BrushLabel(Mode))).OnClicked_Lambda([Canvas,Mode]()
            { Canvas->Brush = Mode; return FReply::Handled().SetUserFocus(Canvas); })];
    Tools->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)[SNew(STextBlock).Text(FText::FromString(TEXT("半径 (px)")))];
    Tools->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(68)[SNew(SSpinBox<float>).MinValue(1).MaxValue(180)
        .Value_Lambda([Canvas] { return Canvas->Radius; }).OnValueChanged_Lambda([Canvas](float V){ Canvas->Radius=V; })]];
    Tools->AddSlot().AutoWidth().Padding(10,0,3,0)
        [SNew(SCheckBox).Tag(TEXT("UCS.ProxyNormals"))
            .ToolTipText(FText::FromString(TEXT("青绿色箭头显示可见代理点的静止姿态表面法线")))
            .OnCheckStateChanged_Lambda([Canvas](ECheckBoxState State) { Canvas->bShowNormals = State == ECheckBoxState::Checked; })
            [SNew(STextBlock).Text(FText::FromString(TEXT("法线")))]];
    Tools->AddSlot().AutoWidth().Padding(6,0)
        [SNew(SCheckBox).Tag(TEXT("UCS.InertiaCenter"))
            .ToolTipText(FText::FromString(TEXT("粉色菱形标记求解器在静止姿态使用的惯性中心")))
            .OnCheckStateChanged_Lambda([Canvas](ECheckBoxState State) { Canvas->bShowInertiaCenter = State == ECheckBoxState::Checked; })
            [SNew(STextBlock).Text(FText::FromString(TEXT("惯性中心")))]];
    auto FillTools = SNew(SHorizontalBox);
    FillTools->AddSlot().AutoWidth().Padding(4,0)[SNew(SCheckBox)
        .OnCheckStateChanged_Lambda([Canvas](ECheckBoxState State){ Canvas->SetShowColliders(State == ECheckBoxState::Checked); })
        [SNew(STextBlock).Text(FText::FromString(TEXT("预览碰撞体")))]];
    for (bool bFixed : {true, false})
        FillTools->AddSlot().AutoWidth().Padding(2)
        [SNew(SButton).Text(FText::FromString(bFixed ? TEXT("全部固定（Fill）") : TEXT("全部移动（Fill）")))
            .OnClicked_Lambda([Canvas,bFixed]{ Canvas->Fill(bFixed); return FReply::Handled().SetUserFocus(Canvas); })];
    auto Density = SNew(SHorizontalBox);
    Density->SetEnabled(TAttribute<bool>::CreateLambda([Canvas]{ return !Canvas->HasFillDraft(); }));
    if (Asset->IsNativeGarment())
    {
        Density->AddSlot().AutoWidth().Padding(6,2)[SNew(SCheckBox)
            .IsChecked_Lambda([Canvas]{ return Canvas->bSourceSurface ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
            .OnCheckStateChanged_Lambda([Canvas](ECheckBoxState State){
                Canvas->bSourceSurface = State != ECheckBoxState::Checked;
                Canvas->Refresh();
            })[SNew(STextBlock).Text(FText::FromString(TEXT("在代理上绘制")))]];
        Density->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8,0)[SNew(STextBlock).Text(FText::FromString(TEXT("简化距离（越小越密）")))];
        auto DragValue = MakeShared<TOptional<float>>();
        Density->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(110)[SNew(SSpinBox<float>)
            .Tag(TEXT("UCS.Simplification")).MinValue(0).MaxValue(1).MaxSliderValue(.2f).Delta(.001f)
            .Value_Lambda([Asset,DragValue]{ return DragValue->Get(Asset->GetSimplification()); })
            .OnBeginSliderMovement_Lambda([Asset,DragValue]{ *DragValue = Asset->GetSimplification(); })
            .OnValueChanged_Lambda([DragValue](float V){ if (DragValue->IsSet()) *DragValue = V; })
            .OnValueCommitted_Lambda([Canvas,DragValue](float V,ETextCommit::Type){ DragValue->Reset(); Canvas->ApplySimplification(V); })]];
        Density->AddSlot().AutoWidth().Padding(10,0)[SNew(SButton).Text(FText::FromString(TEXT("保存服装")))
            .OnClicked_Lambda([Asset]{ FEditorFileUtils::PromptForCheckoutAndSave({Asset->GetPackage()},false,false); return FReply::Handled(); })];
    }
    auto Window = SNew(SWindow).Title(FText::FromString(TEXT("UCS 网格代理绘制 · ")+Asset->GetName())).ClientSize(FVector2D(800,600))
        [SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Density]
            +SVerticalBox::Slot().AutoHeight().Padding(4)[Tools]
            +SVerticalBox::Slot().AutoHeight()[FillTools]
            +SVerticalBox::Slot().FillHeight(1)[Canvas]
            +SVerticalBox::Slot().AutoHeight().Padding(6,3)[SNew(STextBlock).Text_Lambda([Canvas]{return Canvas->Status();})]
            +SVerticalBox::Slot().AutoHeight().Padding(6,2)[SNew(STextBlock).Text(FText::FromString(TEXT("固定 黄   移动 蓝   无效 灰     |     限制开启 绿   限制禁用 橙")))]
            +SVerticalBox::Slot().AutoHeight().Padding(6,3)[SNew(STextBlock).Text(FText::FromString(TEXT("左键绘制 · 右键旋转 · 中键平移 · 滚轮缩放 · Esc 取消当前笔 · Ctrl+Z 撤销 · Ctrl+Y 重做 · Ctrl+S 保存")))]];
    FSlateApplication::Get().AddWindow(Window);

}
