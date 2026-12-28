// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSBoneBakeWindow.h"
#include "UCSBoneBakeLibrary.h"
#include "UCSBoneBakeTypes.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IStructureDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Misc/MessageDialog.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
FUCSBoneBakeSettings GLastUCSBoneBakeSettings;
bool GHasLastUCSBoneBakeSettings = false;
}

void OpenUCSBoneBakeWindow(const TArray<UAnimSequence*>& SourceSequences, UAnimBlueprint* InitialAnimBP)
{
	TSharedPtr<FStructOnScope> StructScope = MakeShared<FStructOnScope>(FUCSBoneBakeSettings::StaticStruct());
	FUCSBoneBakeSettings* EditSettings = reinterpret_cast<FUCSBoneBakeSettings*>(StructScope->GetStructMemory());
	if (GHasLastUCSBoneBakeSettings)
	{
		*EditSettings = GLastUCSBoneBakeSettings;
		// Do not carry a destructive output mode or a different character into a new request.
		EditSettings->TargetSequences.Reset();
		EditSettings->PreviewMesh.Reset();
		EditSettings->PhysicsAnimBlueprint.Reset();
		if (EditSettings->OutputMode == EUCSBoneBakeOutputMode::OverwriteSource)
			EditSettings->OutputMode = EUCSBoneBakeOutputMode::FullSequenceCopy;
	}

	if (!SourceSequences.IsEmpty())
	{
		EditSettings->TargetSequences.Reset();
		for (UAnimSequence* Seq : SourceSequences)
		{
			if (Seq)
			{
				EditSettings->TargetSequences.Add(Seq);
			}
		}
	}

	if (InitialAnimBP)
	{
		EditSettings->PhysicsAnimBlueprint = InitialAnimBP;
		if (USkeletalMesh* Mesh = InitialAnimBP->GetPreviewMesh())
		{
			EditSettings->PreviewMesh = Mesh;
		}
		else if (InitialAnimBP->TargetSkeleton)
		{
			if (USkeletalMesh* SkelMesh = InitialAnimBP->TargetSkeleton->GetPreviewMesh(true))
			{
				EditSettings->PreviewMesh = SkelMesh;
			}
		}
	}

	// Auto-populate preview mesh & post-process AnimBP if still empty
	UAnimSequence* FirstSeq = nullptr;
	for (const TSoftObjectPtr<UAnimSequence>& SoftSeq : EditSettings->TargetSequences)
	{
		if ((FirstSeq = SoftSeq.LoadSynchronous()) != nullptr)
		{
			break;
		}
	}

	if (FirstSeq)
	{
		if (EditSettings->PreviewMesh.IsNull())
		{
			USkeletalMesh* Mesh = FirstSeq->GetPreviewMesh();
			if (!Mesh && FirstSeq->GetSkeleton())
			{
				Mesh = FirstSeq->GetSkeleton()->GetPreviewMesh(true);
			}
			if (Mesh)
			{
				EditSettings->PreviewMesh = Mesh;
			}
		}
		if (EditSettings->PhysicsAnimBlueprint.IsNull())
		{
			if (USkeletalMesh* Mesh = EditSettings->PreviewMesh.LoadSynchronous())
			{
				if (UClass* PostClass = Mesh->GetPostProcessAnimBlueprint().Get())
				{
					if (UAnimBlueprint* PostBP = Cast<UAnimBlueprint>(PostClass->ClassGeneratedBy))
					{
						EditSettings->PhysicsAnimBlueprint = PostBP;
					}
				}
			}
		}
	}

	FPropertyEditorModule& PropModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsArgs;
	DetailsArgs.bAllowSearch = true;
	DetailsArgs.bHideSelectionTip = true;
	DetailsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FStructureDetailsViewArgs StructArgs;
	StructArgs.bShowObjects = true;
	StructArgs.bShowAssets = true;
	StructArgs.bShowClasses = true;
	StructArgs.bShowInterfaces = false;

	TSharedPtr<IStructureDetailsView> DetailsView = PropModule.CreateStructureDetailView(
		DetailsArgs, StructArgs, StructScope, FText::FromString(TEXT("UCS 骨骼布料 / 骨骼弹簧烘焙参数")));

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::FromString(TEXT("UCS 骨骼布料 / 骨骼弹簧离线烘焙 (v1.3.8)")))
		.ClientSize(FVector2D(660.f, 780.f))
		.SupportsMinimize(false)
		.SupportsMaximize(true);

	TWeakPtr<SWindow> WeakWindow = Window;

	Window->SetContent(
		SNew(SBorder)
		.Padding(12.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("UCS 骨骼布料 / 骨骼弹簧离线烘焙")))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 10.f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("在下方“待烘焙动画序列列表”中添加一个或多个 AnimSequence，选择包含 UCS 节点的物理动画蓝图，即可离线将受控物理骨骼轨道烘焙回原生 AnimSequence（支持三轴虚拟移动速度 XYZ 与无缝循环缝合）。")))
				.AutoWrapText(true)
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				DetailsView->GetWidget().ToSharedRef()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 12.f, 0.f, 0.f)
			.HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(SButton)
					.Text(FText::FromString(TEXT("取消")))
					.OnClicked_Lambda([WeakWindow]() -> FReply
					{
						if (TSharedPtr<SWindow> Win = WeakWindow.Pin())
						{
							Win->RequestDestroyWindow();
						}
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
					.Text(FText::FromString(TEXT("开始烘焙")))
					.OnClicked_Lambda([WeakWindow, StructScope]() -> FReply
					{
						const FUCSBoneBakeSettings CurrentSettings =
							*reinterpret_cast<const FUCSBoneBakeSettings*>(StructScope->GetStructMemory());
						GLastUCSBoneBakeSettings = CurrentSettings;
						GHasLastUCSBoneBakeSettings = true;

						TArray<UAnimSequence*> Seqs;
						for (const TSoftObjectPtr<UAnimSequence>& SoftSeq : CurrentSettings.TargetSequences)
						{
							if (UAnimSequence* S = SoftSeq.LoadSynchronous())
							{
								Seqs.AddUnique(S);
							}
							else
							{
								FNotificationInfo Warn(FText::FromString(TEXT("动画序列加载失败，请检查列表。未开始烘焙。")));
								FSlateNotificationManager::Get().AddNotification(Warn);
								return FReply::Handled();
							}
						}

						if (Seqs.IsEmpty())
						{
							FNotificationInfo Warn(FText::FromString(TEXT("请先在“待烘焙动画序列列表”中添加至少一个 AnimSequence！")));
							Warn.ExpireDuration = 4.0f;
							FSlateNotificationManager::Get().AddNotification(Warn);
							return FReply::Handled();
						}

						if (CurrentSettings.OutputMode == EUCSBoneBakeOutputMode::OverwriteSource &&
							FMessageDialog::Open(EAppMsgType::YesNo, FText::FromString(FString::Printf(
								TEXT("将覆写 %d 个源动画。更改帧率将重采样全部骨骼轨道。确认继续？"), Seqs.Num()))) != EAppReturnType::Yes)
							return FReply::Handled();
						if (TSharedPtr<SWindow> Win = WeakWindow.Pin())
						{
							Win->RequestDestroyWindow();
						}

						const TArray<FUCSBoneBakeResult> Results =
							UUCSBoneBakeLibrary::BakeAnimSequencesWithUCS(Seqs, CurrentSettings);

						TArray<UObject*> CreatedAssets;
						int32 OkCount = 0;
						FString FirstError;
						for (const FUCSBoneBakeResult& R : Results)
						{
							if (R.bSuccess)
							{
								++OkCount;
								if (R.OutputSequence)
								{
									CreatedAssets.Add(R.OutputSequence);
								}
							}
							else if (FirstError.IsEmpty())
							{
								FirstError = R.Message;
							}
						}

						if (!CreatedAssets.IsEmpty() && GEditor)
						{
							GEditor->SyncBrowserToObjects(CreatedAssets);
						}

						FString Toast;
						if (OkCount == Results.Num() && OkCount > 0)
						{
							Toast = FString::Printf(TEXT("UCS 骨骼布料烘焙完成：成功 %d 个动画。"), OkCount);
						}
						else
						{
							Toast = FString::Printf(TEXT("UCS 骨骼布料烘焙结束：成功 %d / %d。%s"),
								OkCount, Results.Num(), *FirstError);
						}
						FNotificationInfo Info(FText::FromString(Toast));
						Info.ExpireDuration = 5.0f;
						FSlateNotificationManager::Get().AddNotification(Info);
						return FReply::Handled();
					})
				]
			]
		]);

	FSlateApplication::Get().AddWindow(Window);
}
