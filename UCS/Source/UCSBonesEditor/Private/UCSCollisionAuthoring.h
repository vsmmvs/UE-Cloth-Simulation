// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class USkeletalMesh;
class USkeletalBodySetup;
class UPhysicsAsset;
struct FKShapeElem;
enum class EUCSAuthorShape { Sphere, Capsule, Tapered };

namespace UCSCollisionAuthoring
{
    UPhysicsAsset* CreateEmpty(USkeletalMesh* Mesh);
    void OpenEmpty(USkeletalMesh* Mesh);
    FText Add(UPhysicsAsset* Asset, USkeletalMesh* Mesh, FName Bone, EUCSAuthorShape Kind, bool Mirror, FName Opposite);
    struct FShapeGeometry
    {
        FTransform Transform;
        double Radius = 0;
        double EndRadius = 0;
        double Length = 0;
        bool bHasRotation = true;

        explicit FShapeGeometry(const FKShapeElem& Shape);
        void Apply(FKShapeElem& Shape) const;
        bool Equals(const FShapeGeometry& Other) const;
    };

    bool IsPairedShape(const FKShapeElem& Shape);
    FKShapeElem* FindCounterpart(const USkeletalBodySetup& Source, const FKShapeElem& Shape, USkeletalBodySetup*& Target);
    bool MirrorGeometry(const USkeletalBodySetup& Source, const USkeletalBodySetup& Target, FShapeGeometry& Geometry);
    void RefreshPreview(UPhysicsAsset& Asset, bool bRebuildPreviewBodies);
    void RegisterPairTransactions();
    void UnregisterPairTransactions();
    void RegisterToolbar();
    void RegisterCapsuleDetails();
    void UnregisterCapsuleDetails();
}
