// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "AnimBlueprintExtension.h"
#include "UCSBoneMutualExtension.generated.h"

UCLASS()
class UUCSBoneMutualExtension : public UAnimBlueprintExtension
{
    GENERATED_BODY()
protected:
    virtual void HandlePreProcessAnimationNodes(TArrayView<UAnimGraphNode_Base*> Nodes,
        IAnimBlueprintCompilationContext& Context,IAnimBlueprintGeneratedClassCompiledData& Data) override;
};
