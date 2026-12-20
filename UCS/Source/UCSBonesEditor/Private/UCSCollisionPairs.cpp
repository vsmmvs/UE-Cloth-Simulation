// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSCollisionAuthoring.h"

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CoreDelegates.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

namespace UCSCollisionAuthoring
{
FShapeGeometry::FShapeGeometry(const FKShapeElem& Shape) : Transform(Shape.GetTransform())
{
    switch (Shape.GetShapeType())
    {
        case EAggCollisionShape::Sphere:
            Radius = static_cast<const FKSphereElem&>(Shape).Radius;
            bHasRotation = false;
            break;
        case EAggCollisionShape::Sphyl:
        {
            const auto& Capsule = static_cast<const FKSphylElem&>(Shape);
            Radius = Capsule.Radius;
            Length = Capsule.Length;
            break;
        }
        case EAggCollisionShape::TaperedCapsule:
        {
            const auto& Capsule = static_cast<const FKTaperedCapsuleElem&>(Shape);
            Radius = Capsule.Radius0;
            EndRadius = Capsule.Radius1;
            Length = Capsule.Length;
            break;
        }
    }
}

void FShapeGeometry::Apply(FKShapeElem& Shape) const
{
    switch (Shape.GetShapeType())
    {
        case EAggCollisionShape::Sphere:
        {
            auto& Sphere = static_cast<FKSphereElem&>(Shape);
            Sphere.SetTransform(Transform);
            Sphere.Radius = Radius;
            break;
        }
        case EAggCollisionShape::Sphyl:
        {
            auto& Capsule = static_cast<FKSphylElem&>(Shape);
            Capsule.SetTransform(Transform);
            Capsule.Radius = Radius;
            Capsule.Length = Length;
            break;
        }
        case EAggCollisionShape::TaperedCapsule:
        {
            auto& Capsule = static_cast<FKTaperedCapsuleElem&>(Shape);
            Capsule.SetTransform(Transform);
            Capsule.Radius0 = Radius;
            Capsule.Radius1 = EndRadius;
            Capsule.Length = Length;
            break;
        }
    }
}

bool FShapeGeometry::Equals(const FShapeGeometry& Other) const
{
    return Transform.Equals(Other.Transform, UE_KINDA_SMALL_NUMBER)
        && FMath::IsNearlyEqual(Radius, Other.Radius, UE_KINDA_SMALL_NUMBER)
        && FMath::IsNearlyEqual(EndRadius, Other.EndRadius, UE_KINDA_SMALL_NUMBER)
        && FMath::IsNearlyEqual(Length, Other.Length, UE_KINDA_SMALL_NUMBER);
}

bool IsPairedShape(const FKShapeElem& Shape)
{
    const auto Type = Shape.GetShapeType();
    if (Type != EAggCollisionShape::Sphere && Type != EAggCollisionShape::Sphyl && Type != EAggCollisionShape::TaperedCapsule)
        return false;
    const FString Name = Shape.GetName().ToString();
    FGuid Id;
    return Name.StartsWith(TEXT("UCS_Pair_")) && FGuid::ParseExact(Name.RightChop(9), EGuidFormats::Digits, Id);
}

FKShapeElem* FindCounterpart(const USkeletalBodySetup& Source, const FKShapeElem& Shape, USkeletalBodySetup*& Target)
{
    Target = nullptr;
    const auto* Asset = Cast<UPhysicsAsset>(Source.GetOuter());
    if (!Asset || !IsPairedShape(Shape)) return nullptr;
    FKShapeElem* Match = nullptr;
    USkeletalBodySetup* MatchBody = nullptr;
    const auto Type = Shape.GetShapeType();
    for (USkeletalBodySetup* Body : Asset->SkeletalBodySetups)
    {
        if (!Body) continue;
        const int32 Count = Body->AggGeom.GetElementCount(Type);
        for (int32 Index=0; Index<Count; ++Index)
        {
            auto* Candidate = Body->AggGeom.GetElement(Type, Index);
            if (Candidate == &Shape || Candidate->GetName() != Shape.GetName()) continue;
            // A copied primitive with the same identifier makes the pair ambiguous.
            if (Match || Body == &Source) return nullptr;
            Match = Candidate;
            MatchBody = Body;
        }
    }
    Target = MatchBody;
    return Match;
}

bool MirrorGeometry(const USkeletalBodySetup& Source, const USkeletalBodySetup& Target, FShapeGeometry& Geometry)
{
    const auto* Asset = Cast<UPhysicsAsset>(Source.GetOuter());
    const auto* Mesh = Asset ? Asset->GetPreviewMesh() : nullptr;
    if (!Mesh) return false;
    const auto& Ref = Mesh->GetRefSkeleton();
    const int32 SourceIndex = Ref.FindBoneIndex(Source.BoneName);
    const int32 TargetIndex = Ref.FindBoneIndex(Target.BoneName);
    if (SourceIndex == INDEX_NONE || TargetIndex == INDEX_NONE) return false;
    const FTransform SourceBone = Ref.GetBoneAbsoluteTransform(SourceIndex);
    const FTransform TargetBone = Ref.GetBoneAbsoluteTransform(TargetIndex);
    const FVector Normal = (SourceBone.GetLocation() - TargetBone.GetLocation()).GetSafeNormal();
    if (Normal.IsZero() || SourceBone.GetMinimumAxisScale() <= UE_SMALL_NUMBER ||
        TargetBone.GetMinimumAxisScale() <= UE_SMALL_NUMBER) return false;
    const auto Reflect = [&](FVector Local)
    {
        return TargetBone.InverseTransformVector(SourceBone.TransformVector(Local).MirrorByVector(Normal));
    };
    const FQuat Orientation = Geometry.Transform.GetRotation();
    const FVector ReflectedZ = Reflect(Orientation.GetAxisZ());
    const FVector ReflectedX = Reflect(-Orientation.GetAxisX());
    Geometry.Transform = FTransform(Geometry.bHasRotation ? FRotationMatrix::MakeFromZX(ReflectedZ, ReflectedX).ToQuat() : FQuat::Identity,
        Reflect(Geometry.Transform.GetLocation()));
    Geometry.Length *= ReflectedZ.Size();
    const double RadiusScale = SourceBone.GetMaximumAxisScale() / TargetBone.GetMaximumAxisScale();
    Geometry.Radius *= RadiusScale;
    Geometry.EndRadius *= RadiusScale;
    return true;
}

namespace
{
struct FPairSnapshot
{
    TWeakObjectPtr<USkeletalBodySetup> Body;
    FName ShapeName;
    EAggCollisionShape::Type Type;
    FShapeGeometry Before;
};

TArray<FPairSnapshot> Snapshots;
TSet<TWeakObjectPtr<USkeletalBodySetup>> CapturedBodies;
TWeakObjectPtr<UTransBuffer> Transactions;
FDelegateHandle OpenEditorHandle;
FDelegateHandle ModificationHandle;
FDelegateHandle TransactionHandle;
bool bApplyingPairs = false;

FKShapeElem* FindShape(const FPairSnapshot& Snapshot)
{
    auto* Body = Snapshot.Body.Get();
    if (!Body) return nullptr;
    const int32 Count = Body->AggGeom.GetElementCount(Snapshot.Type);
    for (int32 Index=0; Index<Count; ++Index)
    {
        auto* Shape = Body->AggGeom.GetElement(Snapshot.Type, Index);
        if (Shape->GetName() == Snapshot.ShapeName) return Shape;
    }
    return nullptr;
}

void CaptureGeometry(UObject* Object)
{
    auto* Body = Cast<USkeletalBodySetup>(Object);
    if (!Body || bApplyingPairs || !Transactions.IsValid() || !Transactions->IsActive() ||
        CapturedBodies.Contains(Body)) return;
    CapturedBodies.Add(Body);
    for (int32 Index=0; Index<Body->AggGeom.GetElementCount(); ++Index)
    {
        const auto* Shape = Body->AggGeom.GetElement(Index);
        if (Shape && IsPairedShape(*Shape))
            Snapshots.Add({Body, Shape->GetName(), Shape->GetShapeType(), FShapeGeometry(*Shape)});
    }
}

void SyncTransaction(const FTransactionContext&, ETransactionStateEventType State)
{
    if (State == ETransactionStateEventType::PreTransactionFinalized)
    {
        TGuardValue Applying(bApplyingPairs, true);
        TSet<UPhysicsAsset*> ChangedAssets;
        TSet<FKShapeElem*> Synchronized;
        for (const auto& Snapshot : Snapshots)
        {
            auto* Shape = FindShape(Snapshot);
            if (!Shape || Synchronized.Contains(Shape)) continue;
            FShapeGeometry Geometry(*Shape);
            if (Geometry.Equals(Snapshot.Before)) continue;
            auto* Body = Snapshot.Body.Get();
            USkeletalBodySetup* Target = nullptr;
            auto* Pair = FindCounterpart(*Body, *Shape, Target);
            if (!Pair || !MirrorGeometry(*Body, *Target, Geometry)) continue;
            Synchronized.Add(Pair);
            if (Geometry.Equals(FShapeGeometry(*Pair))) continue;
            Target->Modify();
            Geometry.Apply(*Pair);
            ChangedAssets.Add(CastChecked<UPhysicsAsset>(Body->GetOuter()));
        }
        for (auto* Asset : ChangedAssets) RefreshPreview(*Asset, false);
    }
    else if (State != ETransactionStateEventType::TransactionStarted && State != ETransactionStateEventType::TransactionCanceled)
    {
        return;
    }
    Snapshots.Reset();
    CapturedBodies.Reset();
}

void BindTransactions()
{
    auto* Buffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
    if (!Buffer || Transactions.Get() == Buffer) return;
    Transactions = Buffer;
    TransactionHandle = Buffer->OnTransactionStateChanged().AddStatic(&SyncTransaction);
}
}

void RegisterPairTransactions()
{
    ModificationHandle = FCoreUObjectDelegates::OnObjectModified.AddStatic(&CaptureGeometry);
    OpenEditorHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&BindTransactions);
    BindTransactions();
}

void UnregisterPairTransactions()
{
    FCoreDelegates::GetOnPostEngineInit().Remove(OpenEditorHandle);
    FCoreUObjectDelegates::OnObjectModified.Remove(ModificationHandle);
    if (auto* Buffer = Transactions.Get()) Buffer->OnTransactionStateChanged().Remove(TransactionHandle);
    Snapshots.Reset();
    CapturedBodies.Reset();
}
}
