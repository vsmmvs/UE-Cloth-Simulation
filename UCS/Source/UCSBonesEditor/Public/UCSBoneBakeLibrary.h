// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UCSBoneBakeTypes.h"
#include "UCSBoneBakeLibrary.generated.h"

class UAnimSequence;

UCLASS(meta=(DisplayName="UCS 骨骼布料烘焙工具库"))
class UCSBONESEDITOR_API UUCSBoneBakeLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** 使用 UCS 骨骼布料/骨骼弹簧离线烘焙单个动画序列。 */
	UFUNCTION(BlueprintCallable, Category="UCS|烘焙", meta=(DisplayName="烘焙单个骨骼布料动画"))
	static FUCSBoneBakeResult BakeAnimSequenceWithUCS(UAnimSequence* SourceSequence, const FUCSBoneBakeSettings& Settings);

	/** 批量离线烘焙多个动画序列（支持编辑器进度条与中途取消）。 */
	UFUNCTION(BlueprintCallable, Category="UCS|烘焙", meta=(DisplayName="批量烘焙骨骼布料动画"))
	static TArray<FUCSBoneBakeResult> BakeAnimSequencesWithUCS(const TArray<UAnimSequence*>& SourceSequences, const FUCSBoneBakeSettings& Settings);

	/** 打开中文可视化烘焙设置面板（可用于右键菜单或编辑器脚本调用）。 */
	UFUNCTION(BlueprintCallable, Category="UCS|烘焙", meta=(DisplayName="打开 UCS 骨骼布料烘焙窗口"))
	static void OpenBoneBakeDialog(const TArray<UAnimSequence*>& SourceSequences);
};
