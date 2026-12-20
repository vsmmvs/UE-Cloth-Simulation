// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "UObject/Object.h"
#include "UCSBoneMutualSetup.generated.h"

// Immutable compiled relationships. Solver state lives on each anim instance.
UCLASS()
class UCSBONES_API UUCSBoneMutualSetup : public UObject
{
    GENERATED_BODY()
public:
    UPROPERTY()
    TArray<int32> MemberNodeIndices;
    UPROPERTY()
    TArray<FIntPoint> Pairs;
};
