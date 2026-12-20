// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSCollisionAuthoring.h"
#include "UCSBoneBakeWindow.h"
#include "UCSProxyPaint.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "ContentBrowserMenuContexts.h"
#include "ObjectTools.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "PersonaToolMenuContext.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/PackageName.h"
#include "SkeletalMeshEditorContextMenuContext.h"
#include "ToolMenus.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
void OpenGarment(USkeletalMesh* Mesh, UUCSMeshPrebuild* Draft, const FString& Suffix, const FString& Error)
{
    if (!Error.IsEmpty())
    {
        FSlateNotificationManager::Get().AddNotification(FNotificationInfo(FText::FromString(Error)));
        return;
    }
    const FString Folder = FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName());
    const FString BasePath = Folder / ObjectTools::SanitizeObjectName(TEXT("PB_") + Mesh->GetName() + TEXT("_") + Suffix);
    FString Path, Name;
    auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
    Tools.CreateUniqueAssetName(BasePath, TEXT(""), Path, Name);
    auto* Asset = DuplicateObject<UUCSMeshPrebuild>(Draft, CreatePackage(*Path), *Name);
    Asset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
    FAssetRegistryModule::AssetCreated(Asset);
    Asset->MarkPackageDirty();
    GEditor->SyncBrowserToObjects(TArray<UObject*>{Asset});
    OpenUCSProxyPainter(Asset);
}

void CreateGarment(TWeakObjectPtr<USkeletalMesh> Target, int32 Section, int32 Region)
{
    auto* Mesh = Target.Get();
    if (!Mesh) return;
    auto* Draft = NewObject<UUCSMeshPrebuild>();
    OpenGarment(Mesh, Draft, FString::Printf(TEXT("S%d"),Section), Draft->CreateFromSection(Mesh,Section,Region));
}

void FillSourceMeshes(UToolMenu* Menu, FAssetData AssetData)
{
    auto& Items = Menu->AddSection("UCSSourceParts");
    auto* Mesh = Cast<USkeletalMesh>(AssetData.GetAsset());
    TArray<FUCSSourceMeshPart> Parts;
    const FString Error = UUCSMeshPrebuild::GetSourceMeshParts(Mesh,Parts);
    if (!Error.IsEmpty())
    {
        Items.AddMenuEntry("Unavailable",FText::FromString(Error), FText(), FSlateIcon(),
            FUIAction(FExecuteAction(),FCanExecuteAction::CreateLambda([]{return false;})));
        return;
    }
    for (const auto& Part : Parts)
    {
        const FName Key(*FString::Printf(TEXT("Part%d"),Part.FirstVertex));
        Items.AddMenuEntry(Key,FText::FromString(FString::Printf(TEXT("%s · %d 个源顶点"),*Part.Name.ToString(),Part.VertexCount)),
            FText(), FSlateIcon(), FToolMenuExecuteAction::CreateLambda([Weak=TWeakObjectPtr<USkeletalMesh>(Mesh),Part](const FToolMenuContext&)
            {
                if (auto* Target = Weak.Get())
                {
                    auto* Draft = NewObject<UUCSMeshPrebuild>();
                    OpenGarment(Target,Draft,Part.Name.ToString(),Draft->CreateFromSourceMesh(Target,Part));
                }
            }));
    }
}

void FillRegions(UToolMenu* Menu, TWeakObjectPtr<USkeletalMesh> Mesh, int32 Section)
{
    auto Regions = UUCSMeshPrebuild::GetSectionRegions(Mesh.Get(), Section);
    auto& Items = Menu->AddSection("Regions");
    auto Add = [&](const FString& Label, int32 Region)
    {
        Items.AddMenuEntry(FName(*FString::Printf(TEXT("Region%d"), Region)), FText::FromString(Label), FText(), FSlateIcon(),
            FToolMenuExecuteAction::CreateLambda([Mesh,Section,Region](const FToolMenuContext&){ CreateGarment(Mesh,Section,Region); }));
    };
    Add(FString::Printf(TEXT("整个分段 %d"), Section), INDEX_NONE);
    if (Regions.Num() > 1)
        for (int32 I = 0; I < Regions.Num(); ++I)
        {
            const auto& Region = Regions[I];
            const auto Center = Region.Bounds.GetCenter();
            Add(FString::Printf(TEXT("连通区 %d · %d 面 · 中心 (%.0f, %.0f, %.0f) cm"),
                I + 1, Region.Triangles.Num(), Center.X, Center.Y, Center.Z), I);
        }
}
}

void RegisterUCSSectionMenu()
{
    FToolMenuOwnerScoped Owner(TEXT("UCSSectionAuthoring"));
    UCSCollisionAuthoring::RegisterToolbar();
    auto* Browser = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu.SkeletalMesh");
    Browser->FindOrAddSection("GetAssetActions").AddDynamicEntry("UCSFBXMeshes",
        FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
    {
        const auto* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>();
        if (Context && Context->SelectedAssets.Num()==1 && Context->SelectedAssets[0].IsInstanceOf(USkeletalMesh::StaticClass()))
        {
            Section.AddMenuEntry("UCSCreateEmptyPhysics", FText::FromString(TEXT("创建 UCS 碰撞体资产")),
                FText::FromString(TEXT("创建空物理资产，以此骨骼网格为预览。")), FSlateIcon(),
                FUIAction(FExecuteAction::CreateLambda([Data=Context->SelectedAssets[0]]()
                { UCSCollisionAuthoring::OpenEmpty(Cast<USkeletalMesh>(Data.GetAsset())); })));
            Section.AddSubMenu("UCSCreateFromFBX",FText::FromString(TEXT("按 FBX 网格创建 UCS 布料")),
                FText::FromString(TEXT("从 LOD0 的导入对象列表选择整件衣物")),
                FNewToolMenuDelegate::CreateStatic(&FillSourceMeshes,Context->SelectedAssets[0]));
        }
    }));
    // 1. Top LevelEditor "Tools" menu entry (always accessible from anywhere!)
    if (auto* ToolsMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools"))
    {
        FToolMenuSection& UCSSection = ToolsMenu->FindOrAddSection("UCS", FText::FromString(TEXT("UCS 物理工具")));
        UCSSection.AddMenuEntry(
            "UCSOpenBoneBakeWindow",
            FText::FromString(TEXT("UCS：骨骼布料 / 骨骼弹簧烘焙...")),
            FText::FromString(TEXT("打开 UCS 骨骼布料/骨骼弹簧离线烘焙窗口，将物理动态烘焙为原生 AnimSequence。")),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"),
            FUIAction(FExecuteAction::CreateLambda([]()
            {
                OpenUCSBoneBakeWindow({});
            })));
    }

    // 2. AnimBlueprint Editor top toolbar button (auto-fills current AnimBlueprint!)
    if (auto* ABPToolbar = UToolMenus::Get()->ExtendMenu("AssetEditor.AnimationBlueprintEditor.ToolBar"))
    {
        ABPToolbar->FindOrAddSection("Asset").AddDynamicEntry("UCSBakeFromABP",
            FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
        {
            auto* Context = Section.FindContext<UAssetEditorToolkitMenuContext>();
            if (!Context) return;
            UAnimBlueprint* TargetABP = nullptr;
            for (UObject* Obj : Context->GetEditingObjects())
            {
                if ((TargetABP = Cast<UAnimBlueprint>(Obj)) != nullptr) break;
            }
            if (!TargetABP) return;
            TWeakObjectPtr<UAnimBlueprint> WeakABP(TargetABP);
            FToolMenuEntry Entry = FToolMenuEntry::InitToolBarButton(
                "UCSBakeFromABPBtn",
                FUIAction(FExecuteAction::CreateLambda([WeakABP]()
                {
                    OpenUCSBoneBakeWindow({}, WeakABP.Get());
                })),
                FText::FromString(TEXT("UCS 烘焙")),
                FText::FromString(TEXT("使用当前 UCS 物理动画蓝图离线烘焙骨骼布料/骨骼弹簧动画")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"));
            Entry.StyleNameOverride = "CalloutToolbar";
            Section.AddEntry(Entry);
        }));
    }

    // 3. Animation Sequence Editor top toolbar button (auto-fills current AnimSequence!)
    if (auto* AnimToolbar = UToolMenus::Get()->ExtendMenu("AssetEditor.AnimationEditor.ToolBar"))
    {
        AnimToolbar->FindOrAddSection("Asset").AddDynamicEntry("UCSBakeFromAnimEditor",
            FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
        {
            auto* Context = Section.FindContext<UAssetEditorToolkitMenuContext>();
            if (!Context) return;
            UAnimSequence* TargetSeq = nullptr;
            for (UObject* Obj : Context->GetEditingObjects())
            {
                if ((TargetSeq = Cast<UAnimSequence>(Obj)) != nullptr) break;
            }
            if (!TargetSeq) return;
            TWeakObjectPtr<UAnimSequence> WeakSeq(TargetSeq);
            FToolMenuEntry Entry = FToolMenuEntry::InitToolBarButton(
                "UCSBakeFromAnimBtn",
                FUIAction(FExecuteAction::CreateLambda([WeakSeq]()
                {
                    TArray<UAnimSequence*> Seqs;
                    if (UAnimSequence* S = WeakSeq.Get()) Seqs.Add(S);
                    OpenUCSBoneBakeWindow(Seqs);
                })),
                FText::FromString(TEXT("UCS 烘焙")),
                FText::FromString(TEXT("使用 UCS 物理动画蓝图离线烘焙当前打开的动画序列")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"));
            Entry.StyleNameOverride = "CalloutToolbar";
            Section.AddEntry(Entry);
        }));
    }

    // 4. Content Browser right-click on AnimBlueprint
    if (auto* ABPBrowser = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu.AnimBlueprint"))
    {
        ABPBrowser->FindOrAddSection("GetAssetActions").AddDynamicEntry("UCSBakeWithAnimBP",
            FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
        {
            const auto* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>();
            if (!Context || Context->SelectedAssets.Num() != 1) return;
            const FAssetData& Data = Context->SelectedAssets[0];
            if (!Data.IsInstanceOf(UAnimBlueprint::StaticClass())) return;
            Section.AddMenuEntry("UCSBakeWithAnimBPAction",
                FText::FromString(TEXT("UCS：用此物理蓝图烘焙骨骼布料...")),
                FText::FromString(TEXT("打开 UCS 骨骼布料/骨骼弹簧烘焙窗口并自动填入该动画蓝图。")),
                FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"),
                FUIAction(FExecuteAction::CreateLambda([Data]()
                {
                    OpenUCSBoneBakeWindow({}, Cast<UAnimBlueprint>(Data.GetAsset()));
                })));
        }));
    }

    // 5. Content Browser right-click on AnimSequence (single or multi-select)
    auto* AnimBrowser = UToolMenus::Get()->ExtendMenu("ContentBrowser.AssetContextMenu.AnimSequence");
    AnimBrowser->FindOrAddSection("GetAssetActions").AddDynamicEntry("UCSBakeBoneCloth",
        FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
    {
        const auto* Context = Section.FindContext<UContentBrowserAssetContextMenuContext>();
        if (!Context || Context->SelectedAssets.IsEmpty()) return;
        TArray<FAssetData> AnimAssets;
        for (const FAssetData& Data : Context->SelectedAssets)
        {
            if (Data.IsInstanceOf(UAnimSequence::StaticClass()))
            {
                AnimAssets.Add(Data);
            }
        }
        if (AnimAssets.IsEmpty()) return;
        Section.AddMenuEntry("UCSBakeBoneClothAction",
            FText::FromString(TEXT("UCS：烘焙骨骼布料 / 骨骼弹簧...")),
            FText::FromString(TEXT("使用指定的 UCS 物理动画蓝图离线烘焙选中动画的物理骨骼轨道（支持批量、虚拟速度 XYZ 与循环无缝缝合）。")),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.AnimSequence"),
            FUIAction(FExecuteAction::CreateLambda([AnimAssets]()
            {
                TArray<UAnimSequence*> Seqs;
                for (const FAssetData& Data : AnimAssets)
                {
                    if (UAnimSequence* Seq = Cast<UAnimSequence>(Data.GetAsset()))
                    {
                        Seqs.Add(Seq);
                    }
                }
                OpenUCSBoneBakeWindow(Seqs);
            })));
    }));
    auto* Menu = UToolMenus::Get()->ExtendMenu("SkeletalMeshEditor.MeshContextMenu");
    Menu->FindOrAddSection("Clothing").AddDynamicEntry("UCSSectionGarment",
        FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& Section)
    {
        auto* Hit = Section.FindContext<USkeletalMeshEditorContextMenuContext>();
        auto* Editor = Section.FindContext<UPersonaToolMenuContext>();
        if (!Editor) return;
        if (auto* Mesh = Editor->GetMesh())
            Section.AddMenuEntry("UCSCreateEmptyPhysics", FText::FromString(TEXT("创建 UCS 碰撞体资产")),
                FText::FromString(TEXT("从零形体、零约束开始制作。")), FSlateIcon(),
                FUIAction(FExecuteAction::CreateLambda([Weak=TWeakObjectPtr<USkeletalMesh>(Mesh)]()
                { UCSCollisionAuthoring::OpenEmpty(Weak.Get()); })));
        if (!Hit || Hit->LodIndex != 0 || Hit->SectionIndex < 0) return;
        if (auto* Mesh = Editor->GetMesh())
            Section.AddSubMenu("UCSCreateSectionGarment", FText::FromString(TEXT("创建 UCS 网格布料")),
                FText::FromString(TEXT("使用当前 LOD0 分段或其中的连通区创建可装备的服装")),
                FNewToolMenuDelegate::CreateStatic(&FillRegions, TWeakObjectPtr<USkeletalMesh>(Mesh), Hit->SectionIndex));
    }));
}
