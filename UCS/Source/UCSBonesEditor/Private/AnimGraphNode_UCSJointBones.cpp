// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimGraphNode_UCSJointBones.h"
#include "Kismet2/CompilerResultsLog.h"

void UAnimGraphNode_UCSJointBones::ValidateAnimNodeDuringCompilation(USkeleton* Skeleton,FCompilerResultsLog& Log)
{
    Super::ValidateAnimNodeDuringCompilation(Skeleton,Log);
    const FString Error=Node.ValidateConfiguration();
    if (!Error.IsEmpty()) Log.Error(*FString::Printf(TEXT("@@ %s"),*Error),this);
}
