// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "Modules/ModuleManager.h"

void UCSDrainGarmentBuilds();
void UCSRegisterGarmentRenderer();
void UCSUnregisterGarmentRenderer();

class FUCSRuntimeModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override
	{
		UCSRegisterGarmentRenderer();
	}

	virtual void ShutdownModule() override
	{
		UCSDrainGarmentBuilds();
		UCSUnregisterGarmentRenderer();
	}
};

IMPLEMENT_MODULE(FUCSRuntimeModule, UCSBones)
