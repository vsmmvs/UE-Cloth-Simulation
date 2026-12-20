// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSStaticColliders.h"
#include "AnimNode_UCSBones.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

static void AppendShapes(const UPhysicsAsset* Asset, TArray<FUCSBoneCollider>& Out)
{
    for (const USkeletalBodySetup* Body : Asset->SkeletalBodySetups)
    {
        if (!Body) continue;
        auto Add = [&](FVector Start, FVector Axis, float Radius, float EndRadius, EUCSColliderType Type)
        {
            auto& Shape = Out.AddDefaulted_GetRef();
            Shape.Bone.BoneName = Body->BoneName;
            Shape.Shape = Type;
            Shape.Offset = Start;
            Shape.Axis = Axis;
            Shape.Radius = Radius;
            Shape.EndRadius = EndRadius;
        };
        for (const auto& Sphere : Body->AggGeom.SphereElems)
            Add(Sphere.Center, FVector::ZeroVector, Sphere.Radius, Sphere.Radius, EUCSColliderType::Sphere);
        auto Capsule = [&](const auto& Elem, float BottomRadius, float TopRadius)
        {
            const FVector Axis = Elem.Rotation.RotateVector(FVector::UpVector) * Elem.Length;
            Add(Elem.Center - .5 * Axis, Axis, BottomRadius, TopRadius, EUCSColliderType::Capsule);
        };
        for (const auto& Elem : Body->AggGeom.SphylElems) Capsule(Elem, Elem.Radius, Elem.Radius);
        for (const auto& Elem : Body->AggGeom.TaperedCapsuleElems) Capsule(Elem, Elem.Radius1, Elem.Radius0);
    }
}

void UUCSStaticColliders::ReadShapes(const UPhysicsAsset* Asset, TArray<FUCSBoneCollider>& Out)
{
    Out.Reset();
    if (Asset) AppendShapes(Asset, Out);
}

bool UUCSStaticColliders::ReadAssets(TConstArrayView<TObjectPtr<UPhysicsAsset>> Assets,
    TArray<FUCSBoneCollider>& Out, const UPhysicsAsset* LegacyInput)
{
    Out.Reset();
    TArray<const UPhysicsAsset*, TInlineAllocator<4>> Seen;
    auto ReadOnce = [&](const UPhysicsAsset* Asset)
    {
        if (Asset && !Seen.Contains(Asset))
        {
            Seen.Add(Asset);
            AppendShapes(Asset, Out);
        }
    };
    for (const auto& Asset : Assets) ReadOnce(Asset.Get());
    ReadOnce(LegacyInput);
    return !Seen.IsEmpty();
}
