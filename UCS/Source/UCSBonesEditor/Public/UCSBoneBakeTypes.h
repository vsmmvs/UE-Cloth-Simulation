// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/EngineTypes.h"
#include "UCSBoneBakeTypes.generated.h"

class UAnimBlueprint;
class UAnimSequence;
class USkeletalMesh;

UENUM(BlueprintType, meta=(DisplayName="UCS 烘焙驱动模式"))
enum class EUCSBoneBakeDriveMode : uint8
{
	Auto UMETA(DisplayName="自动识别（优先后处理物理蓝图，否则用 Slot）"),
	PostProcessAnimBP UMETA(DisplayName="后处理物理蓝图（推荐：Input Pose → UCS）"),
	SlotMontage UMETA(DisplayName="主动画蓝图 Slot 注入（如 DefaultSlot）")
};

UENUM(BlueprintType, meta=(DisplayName="UCS 烘焙输出模式"))
enum class EUCSBoneBakeOutputMode : uint8
{
	FullSequenceCopy UMETA(DisplayName="完整动画副本（仅覆写物理骨骼，保留身体与通知）"),
	OverwriteSource UMETA(DisplayName="直接覆写原动画的物理骨骼轨道"),
	PhysicsBonesOnly UMETA(DisplayName="仅物理骨骼轨道（用于分层混合 Layered Blend）")
};

UENUM(BlueprintType, meta=(DisplayName="UCS 虚拟速度坐标系"))
enum class EUCSBoneBakeVelocitySpace : uint8
{
	ComponentLocal UMETA(DisplayName="角色局部空间（X 前后 / Y 左右 / Z 上下）"),
	WorldSpace UMETA(DisplayName="世界空间（XYZ 绝对方向）")
};

USTRUCT(BlueprintType, meta=(DisplayName="UCS 骨骼布料烘焙设置"))
struct UCSBONESEDITOR_API FUCSBoneBakeSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="基础配置", meta=(DisplayName="待烘焙动画序列列表", ToolTip="要离线烘焙的 AnimSequence 列表（支持直接拖入多个动画；从右键菜单打开时会自动填入当前选中的动画）。"))
	TArray<TSoftObjectPtr<UAnimSequence>> TargetSequences;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="基础配置", meta=(DisplayName="预览骨骼网格", ToolTip="留空时自动从待烘动画、骨架或动画蓝图中推导预览网格。"))
	TSoftObjectPtr<USkeletalMesh> PreviewMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="基础配置", meta=(DisplayName="UCS 物理动画蓝图", ToolTip="包含 UCS 骨骼布料/弹簧节点的动画蓝图。留空时自动尝试读取骨骼网格的 Post Process Anim Blueprint。"))
	TSoftObjectPtr<UAnimBlueprint> PhysicsAnimBlueprint;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="基础配置", meta=(DisplayName="驱动模式", ToolTip="选择如何把待烘的 AnimSequence 送入 UCS 节点上游。独立物理蓝图选后处理模式，主动画蓝图选 Slot 模式。"))
	EUCSBoneBakeDriveMode DriveMode = EUCSBoneBakeDriveMode::Auto;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="基础配置", meta=(DisplayName="注入 Slot 名称", EditCondition="DriveMode != EUCSBoneBakeDriveMode::PostProcessAnimBP", ToolTip="使用主动画蓝图 Slot 注入模式时播放动态 Montage 的插槽名，默认 DefaultSlot。"))
	FName SlotName = TEXT("DefaultSlot");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出设置", meta=(DisplayName="输出模式", ToolTip="决定烘焙结果保存为完整副本、直接覆写原动画，还是仅保留受控物理骨骼轨道。"))
	EUCSBoneBakeOutputMode OutputMode = EUCSBoneBakeOutputMode::FullSequenceCopy;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出设置", meta=(DisplayName="输出名称后缀", EditCondition="OutputMode != EUCSBoneBakeOutputMode::OverwriteSource", ToolTip="新建烘焙动画时追加在原名称后的后缀，例如 _UCSBaked。"))
	FString OutputSuffix = TEXT("_UCSBaked");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出设置", meta=(DisplayName="输出目录", ContentDir, EditCondition="OutputMode != EUCSBoneBakeOutputMode::OverwriteSource", ToolTip="保存新动画的内容目录（如 /Game/Animations/Baked）。留空则输出到原动画同目录。"))
	FDirectoryPath OutputDirectory;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="输出设置", meta=(DisplayName="烘焙后自动保存资产"))
	bool bSaveAssetsAfterBake = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="模拟与采样", meta=(DisplayName="采样帧率（0 = 沿用原动画）", ClampMin="0", ClampMax="240", ToolTip="设为 0 沿用原动画帧率（如 30/60fps），并无损保留所有非物理骨骼原始轨道。"))
	int32 BakeFrameRate = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="模拟与采样", meta=(DisplayName="每帧离线模拟子步数", ClampMin="1", ClampMax="8", ToolTip="每个动画采样帧内评估上游动画姿态的次数（节点内部仍按其模拟频率如 90Hz 固定步长解算）；默认 2 对应 60Hz 实时体验。"))
	int32 SimulationSubstepsPerFrame = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="模拟与采样", meta=(DisplayName="包含骨骼布料节点"))
	bool bBakeBoneCloth = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="模拟与采样", meta=(DisplayName="包含骨骼弹簧节点"))
	bool bBakeBoneSpring = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="循环与预热", meta=(DisplayName="无缝循环动画模式", ToolTip="待烘动画为 Idle / Walk / Run 等循环动作时勾选：会先空跑预热圈数，并在末尾平滑缝合到第 0 帧。"))
	bool bLoopingAnimation = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="循环与预热", meta=(DisplayName="循环预热圈数", ClampMin="0", ClampMax="5", EditCondition="bLoopingAnimation", EditConditionHides, ToolTip="正式采样前先循环播放的圈数，确保第 0 帧时布料已进入自然稳态。"))
	int32 PreRollLoops = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="循环与预热", meta=(DisplayName="循环首尾缝合帧数", ClampMin="0", ClampMax="30", EditCondition="bLoopingAnimation", EditConditionHides, ToolTip="将末尾若干帧的残留误差通过平滑曲线收敛到第 0 帧，消除循环接缝跳变。设为 0 关闭缝合。"))
	int32 LoopSeamBlendFrames = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="循环与预热", meta=(DisplayName="非循环预热时长（秒）", ClampMin="0", ClampMax="5", EditCondition="!bLoopingAnimation", EditConditionHides, ToolTip="正式采样前保持第 0 帧姿势预模拟的时长，让布料先在重力与风力下自然垂落稳定。"))
	float PreRollSeconds = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="虚拟位移与外力", meta=(DisplayName="虚拟移动速度 XYZ (cm/s)", ToolTip="为原地动画（In-Place）注入角色移动惯性，支持三轴任意组合：如前进冲刺 (500,0,0)、跳跃下落 (0,0,-700)、斜向移动 (350,250,0)。"))
	FVector VirtualVelocity = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="虚拟位移与外力", meta=(DisplayName="虚拟速度坐标系", ToolTip="角色局部空间或世界空间方向。"))
	EUCSBoneBakeVelocitySpace VelocitySpace = EUCSBoneBakeVelocitySpace::ComponentLocal;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="虚拟位移与外力", meta=(DisplayName="叠加原动画 RootMotion 位移", ToolTip="若原动画自带根运动（Root Motion），自动提取位移并叠加到离线物理惯性计算中。"))
	bool bUseRootMotionForVelocity = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="虚拟位移与外力", meta=(DisplayName="烘焙附加风力加速度 XYZ (cm/s²)", ToolTip="烘焙期间临时叠加到所有 UCS 节点的风力加速度，不修改原动画蓝图。"))
	FVector ExtraWindAcceleration = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="虚拟位移与外力", meta=(DisplayName="烘焙期间禁用瞬移重置", ToolTip="防止高数值虚拟移动速度在单帧内触发节点的 TeleportDistance 瞬移重置。"))
	bool bDisableTeleportDuringBake = true;
};

USTRUCT(BlueprintType, meta=(DisplayName="UCS 骨骼布料烘焙结果"))
struct UCSBONESEDITOR_API FUCSBoneBakeResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="UCS")
	bool bSuccess = false;

	UPROPERTY(BlueprintReadOnly, Category="UCS")
	TObjectPtr<UAnimSequence> OutputSequence = nullptr;

	UPROPERTY(BlueprintReadOnly, Category="UCS")
	int32 BakedBoneCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="UCS")
	int32 BakedFrameCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="UCS")
	FString Message;
};

UCLASS(BlueprintType, meta=(DisplayName="UCS 骨骼布料烘焙预设"))
class UCSBONESEDITOR_API UUCSBoneBakePreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="烘焙设置", meta=(ShowOnlyInnerProperties))
	FUCSBoneBakeSettings Settings;
};
