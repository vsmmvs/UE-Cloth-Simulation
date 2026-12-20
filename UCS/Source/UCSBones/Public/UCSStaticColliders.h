// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UCSStaticColliders.generated.h"

class UPhysicsAsset;
struct FUCSBoneCollider;

UCLASS()
class UCSBONES_API UUCSStaticColliders : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** A reusable physics asset can feed multiple cloth nodes. */
    UFUNCTION(BlueprintPure, Category="UCS|碰撞", meta=(DisplayName="UCS 静态碰撞体", BlueprintThreadSafe))
    static UPhysicsAsset* StaticColliders(UPhysicsAsset* Asset) { return Asset; }

    // Returns true if an asset was selected, even if it has no supported primitives.
    static bool ReadAssets(TConstArrayView<TObjectPtr<UPhysicsAsset>> Assets, TArray<FUCSBoneCollider>& Out,
        const UPhysicsAsset* LegacyInput = nullptr);
    static void ReadShapes(const UPhysicsAsset* Asset, TArray<FUCSBoneCollider>& Out);
};
