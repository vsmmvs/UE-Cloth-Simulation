// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSCollisionAuthoring.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyTypeCustomization.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
using namespace UCSCollisionAuthoring;

FKShapeElem* GetShape(const IPropertyHandle& Handle)
{
    void* Address = nullptr;
    if (Handle.GetValueData(Address) != FPropertyAccess::Success || !Address) return nullptr;
    const auto* Property = CastField<FStructProperty>(Handle.GetProperty());
    if (!Property) return nullptr;
    if (Property->Struct == FKSphylElem::StaticStruct()) return static_cast<FKSphylElem*>(Address);
    if (Property->Struct == FKTaperedCapsuleElem::StaticStruct()) return static_cast<FKTaperedCapsuleElem*>(Address);
    if (Property->Struct == FKSphereElem::StaticStruct()) return static_cast<FKSphereElem*>(Address);
    return nullptr;
}

// Write to the shape inside a single undo transaction. PhAT's property pre-change
// callback indexes preview bodies, which can be absent even when a shape is selected.
class FShapeNumber
{
public:
    FShapeNumber(TSharedRef<IPropertyHandle> InRoot, TSharedRef<IPropertyHandle> InField, bool bInSize)
        : Root(InRoot), Field(InField), bSize(bInSize)
    {
        TArray<UObject*> Objects;
        Root->GetOuterObjects(Objects);
        if (Objects.Num() == 1) Body = Cast<USkeletalBodySetup>(Objects[0]);
    }

    ~FShapeNumber() { RestorePreview(); }

    TOptional<double> Read() const
    {
        void* Address = GetAddress();
        if (!Address) return {};
        if (CastField<FFloatProperty>(Field->GetProperty())) return *static_cast<float*>(Address);
        return *static_cast<double*>(Address);
    }

    void Begin()
    {
        Start = Read();
        if (!Start.IsSet()) return;
        USkeletalBodySetup* Target = nullptr;
        if (auto* Pair = GetPair(Target)) PairStart.Emplace(*Pair);
    }

    void Preview(double Value)
    {
        if (!Start.IsSet()) return;
        Write(Value);
        ApplyMirror(false);
    }

    void End(double Value)
    {
        if (!Start.IsSet()) return;
        RestorePreview();
        Commit(Value);
    }

    void Commit(double Value)
    {
        if (Start.IsSet() || Field->IsEditConst() || !FMath::IsFinite(Value)) return;
        auto* Setup = Body.Get();
        auto* Asset = Setup ? Cast<UPhysicsAsset>(Setup->GetOuter()) : nullptr;
        const auto Previous = Read();
        if (!Asset || !Previous.IsSet() || Previous.GetValue() == Clamp(Value)) return;

        const FScopedTransaction Transaction(NSLOCTEXT("UCS", "AdjustCollider", "调整 UCS 碰撞体"));
        Setup->Modify();
        Write(Value);
        ApplyMirror(true);
        RefreshPreview(*Asset, false);
    }

private:
    double Clamp(double Value) const { return bSize ? FMath::Max(0., Value) : Value; }

    void* GetAddress() const
    {
        void* Address = nullptr;
        return Body.IsValid() && Field->IsValidHandle() &&
            Field->GetValueData(Address) == FPropertyAccess::Success ? Address : nullptr;
    }

    void Write(double Value)
    {
        void* Address = GetAddress();
        if (!Address || !FMath::IsFinite(Value)) return;
        if (CastField<FFloatProperty>(Field->GetProperty())) *static_cast<float*>(Address) = Clamp(Value);
        else *static_cast<double*>(Address) = Clamp(Value);
    }

    FKShapeElem* GetPair(USkeletalBodySetup*& Target) const
    {
        const auto* Setup = Body.Get();
        const auto* Shape = Setup ? GetShape(*Root) : nullptr;
        return Shape ? FindCounterpart(*Setup, *Shape, Target) : nullptr;
    }

    void ApplyMirror(bool bCommit)
    {
        USkeletalBodySetup* Target = nullptr;
        if (auto* Pair = GetPair(Target))
        {
            FShapeGeometry Geometry(*GetShape(*Root));
            if (!MirrorGeometry(*Body.Get(), *Target, Geometry)) return;
            if (bCommit) Target->Modify();
            Geometry.Apply(*Pair);
        }
    }

    void RestorePreview()
    {
        if (!Start.IsSet()) return;
        Write(Start.GetValue());
        Start.Reset();
        if (PairStart.IsSet())
        {
            USkeletalBodySetup* Target = nullptr;
            if (auto* Pair = GetPair(Target)) PairStart->Apply(*Pair);
            PairStart.Reset();
        }
    }

    TSharedRef<IPropertyHandle> Root;
    TSharedRef<IPropertyHandle> Field;
    TWeakObjectPtr<USkeletalBodySetup> Body;
    TOptional<double> Start;
    TOptional<FShapeGeometry> PairStart;
    bool bSize;
};

TSharedRef<SWidget> Number(TSharedRef<IPropertyHandle> Root, TSharedRef<IPropertyHandle> Field, bool bSize, const TCHAR* Axis = TEXT(""))
{
    auto State = MakeShared<FShapeNumber>(Root, Field, bSize);
    const FName WidgetTag(*(TEXT("UCS.") + Root->GetProperty()->GetCPPType() + TEXT(".") + Field->GetProperty()->GetName()));
    return SNew(SNumericEntryBox<double>)
        .Tag(WidgetTag)
        .AllowSpin(true)
        .Delta(.1)
        .LinearDeltaSensitivity(1)
        .MinDesiredValueWidth(40)
        .MinValue(bSize ? TOptional<double>(0.) : TOptional<double>())
        // SNumericEntryBox supplies a 0–100 slider even when the hard limits are unset.
        .MinSliderValue(bSize ? TOptional<double>(0.) : TOptional<double>())
        .MaxSliderValue(bSize ? TOptional<double>(100.) : TOptional<double>())
        .Value_Lambda([State] { return State->Read(); })
        .IsEnabled_Lambda([Field] { return Field->IsValidHandle() && !Field->IsEditConst(); })
        .Label()[SNew(STextBlock).Text(FText::FromString(Axis))]
        .OnBeginSliderMovement_Lambda([State] { State->Begin(); })
        .OnValueChanged_Lambda([State](double Value) { State->Preview(Value); })
        .OnEndSliderMovement_Lambda([State](double Value) { State->End(Value); })
        .OnValueCommitted_Lambda([State](double Value, ETextCommit::Type Reason)
        {
            if (Reason != ETextCommit::OnCleared) State->Commit(Value);
        });
}

class FColliderDetails : public IPropertyTypeCustomization
{
public:
    void CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils&) override
    {
        Row.NameContent()[Handle->CreatePropertyNameWidget()];
        if (const auto* Shape = GetShape(*Handle); Shape && IsPairedShape(*Shape))
            Row.ValueContent()[SNew(STextBlock).Text(NSLOCTEXT("UCS", "PairedCollider", "UCS 对称碰撞体"))];
        else if (auto Name = Handle->GetChildHandle("Name"))
            Row.ValueContent()[Name->CreatePropertyValueWidget()];
    }

    void CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Builder, IPropertyTypeCustomizationUtils&) override
    {
        const auto* Shape = GetShape(*Handle);
        const bool bPaired = Shape && IsPairedShape(*Shape);
        uint32 Count = 0;
        Handle->GetNumChildren(Count);
        for (uint32 Index = 0; Index < Count; ++Index)
        {
            auto Field = Handle->GetChildHandle(Index);
            if (!Field || !Field->GetProperty()) continue;
            const FName Key = Field->GetProperty()->GetFName();
            if (Key == "Name" && bPaired) continue;

            const bool bRotation = Key == "Rotation";
            if (Key == "Center" || bRotation)
            {
                auto Axes = SNew(SHorizontalBox);
                const TCHAR* Names[] = {bRotation ? TEXT("Roll") : TEXT("X"), bRotation ? TEXT("Pitch") : TEXT("Y"),
                    bRotation ? TEXT("Yaw") : TEXT("Z")};
                const TCHAR* Labels[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
                for (int32 Axis = 0; Axis < 3; ++Axis)
                {
                    if (auto Component = Field->GetChildHandle(Names[Axis]))
                        Axes->AddSlot().FillWidth(1).Padding(1, 0)[Number(Handle, Component.ToSharedRef(), false, Labels[Axis])];
                }
                Builder.AddProperty(Field.ToSharedRef()).CustomWidget()
                    .NameContent()[Field->CreatePropertyNameWidget()]
                    .ValueContent().MinDesiredWidth(210)[Axes];
            }
            else if (Key == "Radius" || Key == "Radius0" || Key == "Radius1" || Key == "Length")
                Builder.AddProperty(Field.ToSharedRef()).CustomWidget()
                    .NameContent()[Field->CreatePropertyNameWidget()]
                    .ValueContent()[Number(Handle, Field.ToSharedRef(), true)];
            else
                Builder.AddProperty(Field.ToSharedRef());
        }
    }
};

class FColliderBodyOnly : public IPropertyTypeIdentifier
{
    bool IsPropertyTypeCustomized(const IPropertyHandle& Handle) const override
    {
        TArray<UObject*> Outers;
        Handle.GetOuterObjects(Outers);
        return Outers.Num() == 1 && Cast<USkeletalBodySetup>(Outers[0]);
    }
};

TSharedPtr<FColliderBodyOnly> ColliderCustomizationIdentifier;
const FName ShapeTypes[] = {"KSphereElem", "KSphylElem", "KTaperedCapsuleElem"};
}

void UCSCollisionAuthoring::RegisterCapsuleDetails()
{
    auto& Module = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
    ColliderCustomizationIdentifier = MakeShared<FColliderBodyOnly>();
    for (FName Type : ShapeTypes)
        Module.RegisterCustomPropertyTypeLayout(Type, FOnGetPropertyTypeCustomizationInstance::CreateLambda(
            []() -> TSharedRef<IPropertyTypeCustomization> { return MakeShared<FColliderDetails>(); }), ColliderCustomizationIdentifier);
}

void UCSCollisionAuthoring::UnregisterCapsuleDetails()
{
    if (auto* Module = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        for (FName Type : ShapeTypes) Module->UnregisterCustomPropertyTypeLayout(Type, ColliderCustomizationIdentifier);
    ColliderCustomizationIdentifier.Reset();
}
