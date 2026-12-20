// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UAnimBlueprint;
class UAnimSequence;

void OpenUCSBoneBakeWindow(const TArray<UAnimSequence*>& SourceSequences, UAnimBlueprint* InitialAnimBP = nullptr);
