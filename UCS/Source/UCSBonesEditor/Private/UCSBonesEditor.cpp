// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSCollisionAuthoring.h"
#include "Modules/ModuleManager.h"
#include "UCSProxyPaint.h"
#include "ToolMenus.h"

void RegisterUCSSectionMenu();
void RegisterUCSGarmentMutualDetails();
void UnregisterUCSGarmentMutualDetails();
void RegisterUCSBoneMutualDetails();
void UnregisterUCSBoneMutualDetails();

class FUCSBonesEditorModule : public IModuleInterface
{
public:
    void StartupModule() override
    {
        UCSCollisionAuthoring::RegisterCapsuleDetails();
        UCSCollisionAuthoring::RegisterPairTransactions();
        RegisterUCSProxyPaintDetails();
        RegisterUCSBoneMutualDetails();
        RegisterUCSGarmentMutualDetails();
        MenuCallback = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterUCSSectionMenu));
    }
    void ShutdownModule() override
    {
        UToolMenus::UnRegisterStartupCallback(MenuCallback);
        if (UToolMenus::IsToolMenuUIEnabled()) UToolMenus::Get()->UnregisterOwnerByName("UCSSectionAuthoring");
        UCSCollisionAuthoring::UnregisterCapsuleDetails();
        UCSCollisionAuthoring::UnregisterPairTransactions();
        UnregisterUCSProxyPaintDetails();
        UnregisterUCSBoneMutualDetails();
        UnregisterUCSGarmentMutualDetails();
    }
private:
    FDelegateHandle MenuCallback;
};
IMPLEMENT_MODULE(FUCSBonesEditorModule, UCSBonesEditor)
