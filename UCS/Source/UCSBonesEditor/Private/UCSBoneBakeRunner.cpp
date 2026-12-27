// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSBoneBakeLibrary.h"
#include "UCSBoneBakeWindow.h"
#include "AnimGraphNode_Base.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "AnimNode_UCSBones.h"
#include "AnimNode_UCSJointBones.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "ObjectTools.h"
#include "PreviewScene.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace
{
void CollectUpstreamNodes(UEdGraphNode* StartNode, TSet<UEdGraphNode*>& OutVisited)
{
	if (!StartNode || OutVisited.Contains(StartNode))
	{
		return;
	}
	OutVisited.Add(StartNode);
	for (UEdGraphPin* Pin : StartNode->Pins)
	{
		if (!Pin || Pin->Direction != EGPD_Input) continue;
		for (UEdGraphPin* Linked : Pin->LinkedTo)
		{
			if (Linked && Linked->GetOwningNode())
			{
				CollectUpstreamNodes(Linked->GetOwningNode(), OutVisited);
			}
		}
	}
}

UAnimGraphNode_Root* FindAnimGraphRoot(UAnimBlueprint* AnimBP, UEdGraph*& OutGraph)
{
	OutGraph = nullptr;
	if (!AnimBP) return nullptr;
	for (UEdGraph* Graph : AnimBP->FunctionGraphs)
	{
		if (!Graph) continue;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (UAnimGraphNode_Root* Root = Cast<UAnimGraphNode_Root>(Node))
			{
				OutGraph = Graph;
				return Root;
			}
		}
	}
	return nullptr;
}

bool HasConnectedLinkedInputPose(UAnimBlueprint* AnimBP)
{
	UEdGraph* Graph = nullptr;
	UAnimGraphNode_Root* Root = FindAnimGraphRoot(AnimBP, Graph);
	if (!Root) return false;
	TSet<UEdGraphNode*> Upstream;
	CollectUpstreamNodes(Root, Upstream);
	for (UEdGraphNode* Node : Upstream)
	{
		if (Cast<UAnimGraphNode_LinkedInputPose>(Node))
		{
			return true;
		}
	}
	return false;
}

bool HasConnectedSlot(UAnimBlueprint* AnimBP, FName SlotName)
{
	UEdGraph* Graph = nullptr;
	UAnimGraphNode_Root* Root = FindAnimGraphRoot(AnimBP, Graph);
	if (!Root) return false;
	TSet<UEdGraphNode*> Upstream;
	CollectUpstreamNodes(Root, Upstream);
	const FName TargetSlot = SlotName.IsNone() ? FName(TEXT("DefaultSlot")) : SlotName;
	for (UEdGraphNode* Node : Upstream)
	{
		if (UAnimGraphNode_Slot* SlotNode = Cast<UAnimGraphNode_Slot>(Node))
		{
			if (SlotNode->Node.SlotName == TargetSlot)
			{
				return true;
			}
		}
	}
	return false;
}

/**
 * Creates a memory-only transient clone of AnimBP where any hardcoded SequencePlayer feeding
 * the AnimGraph root is replaced by a LinkedInputPose (Input Pose), so PostProcessAnimBP mode
 * always evaluates the requested SourceSequence through all UCS nodes without editing the user's asset.
 */
UAnimBlueprint* BuildTransientPostProcessClone(UAnimBlueprint* SourceAnimBP)
{
	if (!SourceAnimBP) return nullptr;
	// Reinstancing can leave a same-named generated class or CDO in the
	// shared transient package. Give this in-memory compile its own namespace.
	const FString TempName = TEXT("UCSBake_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* TempPackage = CreatePackage(*(TEXT("/Temp/") + TempName));
	TempPackage->SetFlags(RF_Transient);
	UAnimBlueprint* CloneBP = nullptr;
	{
		// Mutual targets refer to NodeGuid. Normal Blueprint duplication
		// regenerates the nodes but leaves those serialized references stale.
		FBlueprintDuplicationScopeFlags PreserveIds(FBlueprintDuplicationScopeFlags::bStaticFlags |
			FBlueprintDuplicationScopeFlags::TheSameNodeGuid);
		CloneBP = DuplicateObject<UAnimBlueprint>(SourceAnimBP, TempPackage, FName(*TempName));
	}
	if (!CloneBP) return nullptr;

	UEdGraph* Graph = nullptr;
	UAnimGraphNode_Root* Root = FindAnimGraphRoot(CloneBP, Graph);
	if (!Root || !Graph) return nullptr;

	TSet<UEdGraphNode*> Upstream;
	CollectUpstreamNodes(Root, Upstream);

	TArray<UAnimGraphNode_SequencePlayer*> SeqPlayers;
	for (UEdGraphNode* Node : Upstream)
	{
		if (UAnimGraphNode_SequencePlayer* SP = Cast<UAnimGraphNode_SequencePlayer>(Node))
		{
			SeqPlayers.Add(SP);
		}
	}
	if (SeqPlayers.IsEmpty())
	{
		return nullptr;
	}

	// Reuse existing LinkedInputPose in graph if present, otherwise create one
	UAnimGraphNode_LinkedInputPose* InputPoseNode = nullptr;
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (UAnimGraphNode_LinkedInputPose* Existing = Cast<UAnimGraphNode_LinkedInputPose>(Node))
		{
			InputPoseNode = Existing;
			break;
		}
	}
	if (!InputPoseNode)
	{
		FGraphNodeCreator<UAnimGraphNode_LinkedInputPose> Creator(*Graph);
		InputPoseNode = Creator.CreateNode(false);
		InputPoseNode->Node.Name = FAnimNode_LinkedInputPose::DefaultInputPoseName;
		Creator.Finalize();
	}

	UEdGraphPin* InputPoseOutPin = nullptr;
	for (UEdGraphPin* Pin : InputPoseNode->Pins)
	{
		if (Pin && Pin->Direction == EGPD_Output)
		{
			InputPoseOutPin = Pin;
			break;
		}
	}
	if (!InputPoseOutPin) return nullptr;

	bool bRewired = false;
	for (UAnimGraphNode_SequencePlayer* SP : SeqPlayers)
	{
		for (UEdGraphPin* Pin : SP->Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Output) continue;
			TArray<UEdGraphPin*> Targets = Pin->LinkedTo;
			for (UEdGraphPin* TargetPin : Targets)
			{
				if (!TargetPin) continue;
				Pin->BreakLinkTo(TargetPin);
				InputPoseOutPin->MakeLinkTo(TargetPin);
				bRewired = true;
			}
		}
	}
	if (!bRewired) return nullptr;

	FKismetEditorUtilities::CompileBlueprint(CloneBP, EBlueprintCompileOptions::SkipGarbageCollection);
	return CloneBP->Status != BS_Error && CloneBP->GeneratedClass ? CloneBP : nullptr;
}

bool ConfigureAndCollectUCSNodes(
	UAnimInstance* PhysicsInst,
	const FBoneContainer& BoneContainer,
	const FUCSBoneBakeSettings& Settings,
	TSet<FName>& OutAffectedBones)
{
	if (!PhysicsInst)
	{
		return false;
	}
	const IAnimClassInterface* AnimClass = IAnimClassInterface::GetFromClass(PhysicsInst->GetClass());
	if (!AnimClass)
	{
		return false;
	}

	bool bFoundAnyNode = false;
	for (FStructProperty* Prop : AnimClass->GetAnimNodeProperties())
	{
		if (!Prop || !Prop->Struct) continue;

		if (Prop->Struct == FAnimNode_UCSBones::StaticStruct())
		{
			bFoundAnyNode = true;
			FAnimNode_UCSBones* Node = Prop->ContainerPtrToValuePtr<FAnimNode_UCSBones>(PhysicsInst);
			const bool bIsSpring = (Node->Mode == EUCSBoneMode::BoneSpring);
			const bool bKeep = bIsSpring ? Settings.bBakeBoneSpring : Settings.bBakeBoneCloth;
			if (!bKeep)
			{
				Node->BlendWeight = 0.f;
				Node->bPauseWhenZeroWeight = true;
				continue;
			}

			Node->bPauseWhenZeroWeight = false;
			Node->WindAcceleration += Settings.ExtraWindAcceleration;
			if (Settings.bDisableTeleportDuringBake)
			{
				Node->TeleportDistance = 0.f;
			}
			Node->MaxSteps = FMath::Max(Node->MaxSteps, 8);
			Node->CollectSimulatedBoneNames(BoneContainer, OutAffectedBones);
			Node->ResetDynamics(ETeleportType::ResetPhysics);
		}
		else if (Prop->Struct == FAnimNode_UCSJointBones::StaticStruct())
		{
			bFoundAnyNode = true;
			FAnimNode_UCSJointBones* JointNode = Prop->ContainerPtrToValuePtr<FAnimNode_UCSJointBones>(PhysicsInst);
			JointNode->MaxSteps = FMath::Max(JointNode->MaxSteps, 8);
			if (Settings.bBakeBoneCloth)
			{
				JointNode->CollectSimulatedBoneNames(BoneContainer, OutAffectedBones);
			}
			JointNode->ResetDynamics(ETeleportType::ResetPhysics);
		}
	}
	return bFoundAnyNode;
}

struct FBakedBoneTrack
{
	TArray<FVector> Pos;
	TArray<FQuat> Rot;
	TArray<FVector> Scale;
};

void ApplyLoopSeamBlend(FBakedBoneTrack& Track, int32 BlendFrames)
{
	const int32 NumKeys = Track.Pos.Num();
	if (NumKeys < 3 || BlendFrames <= 0)
	{
		return;
	}

	const int32 Last = NumKeys - 1;
	const int32 Count = FMath::Clamp(BlendFrames, 1, NumKeys - 2);

	const FVector PosDelta = Track.Pos[0] - Track.Pos[Last];
	FQuat EndQ = Track.Rot[Last];
	if ((Track.Rot[0] | EndQ) < 0.0)
	{
		EndQ = -EndQ;
	}
	const FQuat RotDelta = (Track.Rot[0] * EndQ.Inverse()).GetNormalized();
	const FVector ScaleDelta = Track.Scale[0] - Track.Scale[Last];

	for (int32 i = 1; i <= Count; ++i)
	{
		const int32 Idx = Last - Count + i;
		const double U = double(i) / double(Count);
		const double W = FMath::SmoothStep(0.0, 1.0, U);
		Track.Pos[Idx] += PosDelta * W;
		const FQuat Adj = FQuat::Slerp(FQuat::Identity, RotDelta, W);
		Track.Rot[Idx] = (Adj * Track.Rot[Idx]).GetNormalized();
		Track.Scale[Idx] += ScaleDelta * W;
		if (Idx > 0 && (Track.Rot[Idx - 1] | Track.Rot[Idx]) < 0.0)
		{
			Track.Rot[Idx] = -Track.Rot[Idx];
		}
	}

	// Exact boundary match for seamless wrap
	Track.Pos[Last] = Track.Pos[0];
	Track.Scale[Last] = Track.Scale[0];
	FQuat WrapQ = Track.Rot[0];
	if ((Track.Rot[Last - 1] | WrapQ) < 0.0)
	{
		WrapQ = -WrapQ;
	}
	Track.Rot[Last] = WrapQ;
}

UAnimSequence* CreateOutputAnimSequence(UAnimSequence* SourceSequence, const FUCSBoneBakeSettings& Settings)
{
	if (Settings.OutputMode == EUCSBoneBakeOutputMode::OverwriteSource)
	{
		return SourceSequence;
	}

	FString DestFolder = Settings.OutputDirectory.Path;
	if (DestFolder.IsEmpty())
	{
		DestFolder = FPackageName::GetLongPackagePath(SourceSequence->GetOutermost()->GetName());
	}
	else if (DestFolder != TEXT("/Game") && !DestFolder.StartsWith(TEXT("/Game/")))
	{
		DestFolder = TEXT("/Game/") + DestFolder.TrimChar(TEXT('/'));
	}

	const FString Suffix = Settings.OutputSuffix.IsEmpty() ? TEXT("_UCSBaked") : Settings.OutputSuffix;
	const FString BaseName = ObjectTools::SanitizeObjectName(SourceSequence->GetName() + Suffix);
	const FString BasePath = DestFolder / BaseName;

	FString UniquePkgPath, UniqueAssetName;
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	AssetTools.CreateUniqueAssetName(BasePath, TEXT(""), UniquePkgPath, UniqueAssetName);

	if (!FPackageName::IsValidLongPackageName(UniquePkgPath)) return nullptr;
	UPackage* Pkg = CreatePackage(*UniquePkgPath);
	if (!Pkg) return nullptr;
	UAnimSequence* NewSeq = DuplicateObject<UAnimSequence>(SourceSequence, Pkg, *UniqueAssetName);
	if (!NewSeq) return nullptr;
	NewSeq->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	return NewSeq;
}
} // namespace

FUCSBoneBakeResult UUCSBoneBakeLibrary::BakeAnimSequenceWithUCS(UAnimSequence* SourceSequence, const FUCSBoneBakeSettings& Settings)
{
	FUCSBoneBakeResult Result;
	if (!SourceSequence)
	{
		Result.Message = TEXT("待烘焙的 AnimSequence 为空。");
		return Result;
	}

	const IAnimationDataModel* SourceModel = SourceSequence->GetDataModel();
	USkeleton* Skeleton = SourceSequence->GetSkeleton();
	if (!SourceModel || !Skeleton)
	{
		Result.Message = TEXT("动画序列缺少有效的 DataModel 或 Skeleton。");
		return Result;
	}

	USkeletalMesh* Mesh = Settings.PreviewMesh.LoadSynchronous();
	if (!Mesh && !Settings.PreviewMesh.IsNull())
	{
		Result.Message = TEXT("指定的预览网格加载失败。");
		return Result;
	}
	if (!Mesh)
	{
		Mesh = SourceSequence->GetPreviewMesh();
	}
	if (!Mesh)
	{
		Mesh = Skeleton->GetPreviewMesh(true);
	}
	if (!Mesh)
	{
		Result.Message = TEXT("未能自动找到预览骨骼网格，请在烘焙设置中手动指定 PreviewMesh。");
		return Result;
	}

	if (!Skeleton->IsCompatibleMesh(Mesh) || !SourceModel->GetFrameRate().IsValid() ||
		SourceModel->GetFrameRate().Numerator <= 0 || !FMath::IsFinite(SourceModel->GetPlayLength()) ||
		Settings.BakeFrameRate < 0 || Settings.BakeFrameRate > 240 || !FMath::IsFinite(Settings.PreRollSeconds) ||
		Settings.PreRollSeconds < 0.f || Settings.PreRollSeconds > 5.f)
	{
		Result.Message = TEXT("动画与预览网格骨架不兼容，或采样、预热参数无效。");
		return Result;
	}
	UAnimBlueprint* AnimBP = Settings.PhysicsAnimBlueprint.LoadSynchronous();
	if (!Settings.PhysicsAnimBlueprint.IsNull() && (!AnimBP || !AnimBP->GeneratedClass))
	{
		Result.Message = TEXT("指定的物理动画蓝图加载失败或未编译。");
		return Result;
	}
	UClass* AnimBPClass = AnimBP ? AnimBP->GeneratedClass.Get() : nullptr;
	if (!AnimBPClass && Mesh->GetPostProcessAnimBlueprint())
	{
		AnimBPClass = Mesh->GetPostProcessAnimBlueprint().Get();
		AnimBP = Cast<UAnimBlueprint>(AnimBPClass->ClassGeneratedBy);
	}
	if (!AnimBPClass)
	{
		Result.Message = TEXT("未指定包含 UCS 节点的物理动画蓝图，且骨骼网格未设置 Post Process Anim Blueprint。");
		return Result;
	}

	bool bUsePostProcess = false;
	bool bUsedAutoRewire = false;
	UAnimBlueprint* TransientCloneBP = nullptr;

	if (Settings.DriveMode == EUCSBoneBakeDriveMode::PostProcessAnimBP)
	{
		bUsePostProcess = true;
		if (AnimBP && !HasConnectedLinkedInputPose(AnimBP))
		{
			TransientCloneBP = BuildTransientPostProcessClone(AnimBP);
			if (TransientCloneBP)
			{
				AnimBPClass = TransientCloneBP->GeneratedClass.Get();
				bUsedAutoRewire = true;
			}
		}
	}
	else if (Settings.DriveMode == EUCSBoneBakeDriveMode::SlotMontage)
	{
		bUsePostProcess = false;
	}
	else
	{
		if (AnimBP && HasConnectedLinkedInputPose(AnimBP))
		{
			bUsePostProcess = true;
		}
		else if (AnimBP && HasConnectedSlot(AnimBP, Settings.SlotName))
		{
			bUsePostProcess = false;
		}
		else if (AnimBP)
		{
			// Artist left a test SequencePlayer connected instead of Input Pose (common during tuning!)
			TransientCloneBP = BuildTransientPostProcessClone(AnimBP);
			if (TransientCloneBP)
			{
				AnimBPClass = TransientCloneBP->GeneratedClass.Get();
				bUsePostProcess = true;
				bUsedAutoRewire = true;
			}
			else
			{
				bUsePostProcess = (Mesh->GetPostProcessAnimBlueprint().Get() == AnimBPClass);
			}
		}
		else
		{
			bUsePostProcess = (Mesh->GetPostProcessAnimBlueprint().Get() == AnimBPClass);
		}
	}

	// Never fall back to baking the graph's preview clip when injection failed.
	if (!AnimBP || (AnimBP->TargetSkeleton && !AnimBP->TargetSkeleton->IsCompatibleMesh(Mesh)) ||
		(bUsePostProcess ? !HasConnectedLinkedInputPose(bUsedAutoRewire ? TransientCloneBP : AnimBP) :
			!HasConnectedSlot(AnimBP, Settings.SlotName)))
	{
		Result.Message = TEXT("无法验证物理蓝图骨架或动画输入，请检查 Input Pose 或指定的 Slot 是否连接。");
		return Result;
	}

	// Build isolated offline preview world & skeletal mesh component
	FPreviewScene PreviewScene(FPreviewScene::ConstructionValues()
		.AllowAudioPlayback(false)
		.ShouldSimulatePhysics(false));

	USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Comp->SetSkeletalMeshAsset(Mesh);
	Comp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Comp->bEnableUpdateRateOptimizations = false;
	Comp->bDisableClothSimulation = true;
	Comp->SetUpdateAnimationInEditor(true);
	PreviewScene.AddComponent(Comp, FTransform::Identity);

	UAnimInstance* PhysicsInst = nullptr;
	UAnimMontage* DynMontage = nullptr;

	if (bUsePostProcess)
	{
		// Must set AnimationData via OverrideAnimationData AND re-apply SetAnimation AFTER InitAnim(true),
		// otherwise InitAnim(true) resets SingleNodeInstance->CurrentAsset to nullptr (freezing body in T-Pose)!
		Comp->SetDisablePostProcessBlueprint(false);
		Comp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Comp->OverrideAnimationData(SourceSequence, /*bIsLooping=*/false, /*bIsPlaying=*/false, /*Position=*/0.f, /*PlayRate=*/0.f);
		Comp->SetOverridePostProcessAnimBP(AnimBPClass, false);
		Comp->InitAnim(true);
		Comp->SetAnimation(SourceSequence);
		Comp->SetPlayRate(0.f);
		Comp->SetPosition(0.f, false);
		PhysicsInst = Comp->GetPostProcessInstance();
	}
	else
	{
		Comp->SetDisablePostProcessBlueprint(true);
		Comp->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		Comp->SetAnimInstanceClass(AnimBPClass);
		Comp->InitAnim(true);
		PhysicsInst = Comp->GetAnimInstance();
		if (PhysicsInst)
		{
			const FName SlotToUse = Settings.SlotName.IsNone() ? FName(TEXT("DefaultSlot")) : Settings.SlotName;
			DynMontage = PhysicsInst->PlaySlotAnimationAsDynamicMontage(
				SourceSequence, SlotToUse, 0.f, 0.f, 1.f, 99999, -1.f, 0.f);
			if (DynMontage)
			{
				PhysicsInst->Montage_SetPlayRate(DynMontage, 0.f);
				PhysicsInst->Montage_SetPosition(DynMontage, 0.f);
			}
		}
	}

	if (!PhysicsInst || (!bUsePostProcess && !DynMontage))
	{
		Result.Message = TEXT("无法初始化预览动画蓝图实例，请检查该动画蓝图是否已正确编译且骨架兼容。");
		PreviewScene.RemoveComponent(Comp);
		return Result;
	}

	// Prime once so CacheBones / InitializeBoneReferences populates UCS particles
	Comp->TickAnimation(0.f, false);
	Comp->RefreshBoneTransforms();

	const FBoneContainer& BoneContainer = PhysicsInst->GetRequiredBones();
	TSet<FName> AffectedBoneSet;
	const bool bHasUCS = ConfigureAndCollectUCSNodes(PhysicsInst, BoneContainer, Settings, AffectedBoneSet);
	if (!bHasUCS || AffectedBoneSet.IsEmpty())
	{
		Result.Message = TEXT("在所选动画蓝图中未找到有效的 UCS 骨骼布料/骨骼弹簧受控骨骼。");
		PreviewScene.RemoveComponent(Comp);
		return Result;
	}

	const double PlayLength = FMath::Max(SourceModel->GetPlayLength(), 1e-4);
	const FFrameRate SourceRate = SourceModel->GetFrameRate();
	const FFrameRate TargetRate = (Settings.BakeFrameRate > 0) ? FFrameRate(Settings.BakeFrameRate, 1) : SourceRate;
	const bool bResampleRate = (Settings.BakeFrameRate > 0 && TargetRate != SourceRate);
	const int32 NumFrames = bResampleRate
		? FMath::Max(1, FMath::RoundToInt(PlayLength * TargetRate.AsDecimal()))
		: FMath::Max(1, SourceModel->GetNumberOfFrames());
	const int32 NumKeys = NumFrames + 1;
	const int32 Substeps = FMath::Clamp(Settings.SimulationSubstepsPerFrame, 1, 8);
	const double FrameDt = PlayLength / double(NumFrames);
	const float SubDt = float(FrameDt / double(Substeps));

	// Resolve world-space virtual movement velocity (cm/s)
	const FVector WorldVelocity = (Settings.VelocitySpace == EUCSBoneBakeVelocitySpace::ComponentLocal)
		? Comp->GetComponentTransform().TransformVectorNoScale(Settings.VirtualVelocity)
		: Settings.VirtualVelocity;

	FVector VirtualOrigin = FVector::ZeroVector;
	auto StepSimulation = [&](double PrevTime, double CurrTime, float Dt)
	{
		VirtualOrigin += WorldVelocity * double(Dt);
		if (Settings.bUseRootMotionForVelocity && SourceSequence->HasRootMotion() && CurrTime > PrevTime)
		{
			const FTransform RMDelta = SourceSequence->ExtractRootMotionFromRange(PrevTime, CurrTime, FAnimExtractContext());
			VirtualOrigin += RMDelta.GetTranslation();
		}
		Comp->SetWorldLocation(VirtualOrigin);

		const float ClampedTime = float(FMath::Clamp(CurrTime, 0.0, PlayLength));
		if (bUsePostProcess)
		{
			Comp->SetPosition(ClampedTime, false);
		}
		else if (DynMontage)
		{
			PhysicsInst->Montage_SetPosition(DynMontage, ClampedTime);
		}
		Comp->TickAnimation(Dt, false);
		Comp->RefreshBoneTransforms();
	};

	// Phase 1: Pre-roll warm-up
	if (Settings.bLoopingAnimation)
	{
		const int32 Loops = FMath::Clamp(Settings.PreRollLoops, 0, 5);
		for (int32 L = 0; L < Loops; ++L)
		{
			for (int32 F = 0; F < NumFrames; ++F)
			{
				const double T0 = double(F) * FrameDt;
				for (int32 S = 1; S <= Substeps; ++S)
				{
					const double PrevT = T0 + double(S - 1) * double(SubDt);
					const double CurrT = (S == Substeps) ? (double(F + 1) * FrameDt) : (T0 + double(S) * double(SubDt));
					StepSimulation(PrevT, CurrT, SubDt);
				}
			}
		}
		// Re-evaluate the start pose without advancing the warmed simulation,
		// virtual translation or extracted root motion. Key 0 need not match the last key.
		StepSimulation(0.0, 0.0, 0.f);
	}
	else if (Settings.PreRollSeconds <= 0.f)
	{
		// The cache prime precedes ConfigureAndCollectUCSNodes' dynamics reset.
		// Seed the reset nodes at key 0, without adding an unrequested substep.
		StepSimulation(0.0, 0.0, 0.f);
	}
	else
	{
		const int32 PreRollSteps = FMath::Max(1, FMath::RoundToInt(FMath::Max(0.f, Settings.PreRollSeconds) / FMath::Max(SubDt, 1e-4f)));
		for (int32 S = 0; S < PreRollSteps; ++S)
		{
			StepSimulation(0.0, 0.0, SubDt);
		}
	}

	// Prepare mesh bone lookup for affected bones
	const FReferenceSkeleton& RefSkel = Mesh->GetRefSkeleton();
	struct FTrackedBone
	{
		FName Name;
		int32 MeshIdx = INDEX_NONE;
		int32 ParentIdx = INDEX_NONE;
	};
	TArray<FTrackedBone> TrackedBones;
	TrackedBones.Reserve(AffectedBoneSet.Num());
	for (const FName& BoneName : AffectedBoneSet)
	{
		const int32 MeshIdx = RefSkel.FindBoneIndex(BoneName);
		if (MeshIdx == INDEX_NONE || Skeleton->GetReferenceSkeleton().FindRawBoneIndex(BoneName) == INDEX_NONE)
		{
			PreviewScene.RemoveComponent(Comp);
			Result.Message = TEXT("受控骨骼无法写入目标骨架：") + BoneName.ToString();
			return Result;
		}
		TrackedBones.Add({ BoneName, MeshIdx, RefSkel.GetParentIndex(MeshIdx) });
	}

	TArray<FBakedBoneTrack> BakedTracks;
	BakedTracks.SetNum(TrackedBones.Num());
	for (FBakedBoneTrack& T : BakedTracks)
	{
		T.Pos.Reserve(NumKeys);
		T.Rot.Reserve(NumKeys);
		T.Scale.Reserve(NumKeys);
	}

	bool bValidPose = true;
	auto CaptureCurrentFrame = [&]()
	{
		const TArray<FTransform>& CS = Comp->GetComponentSpaceTransforms();
		for (int32 B = 0; B < TrackedBones.Num(); ++B)
		{
			const FTrackedBone& TB = TrackedBones[B];
			FTransform LocalTM = FTransform::Identity;
			if (CS.IsValidIndex(TB.MeshIdx))
			{
				if (TB.ParentIdx != INDEX_NONE && CS.IsValidIndex(TB.ParentIdx))
				{
					LocalTM = CS[TB.MeshIdx].GetRelativeTransform(CS[TB.ParentIdx]);
				}
				else
				{
					LocalTM = CS[TB.MeshIdx];
				}
			}
			if (!CS.IsValidIndex(TB.MeshIdx) || (TB.ParentIdx != INDEX_NONE && !CS.IsValidIndex(TB.ParentIdx)) ||
				LocalTM.ContainsNaN() || !LocalTM.IsRotationNormalized())
			{
				bValidPose = false;
				return;
			}
			LocalTM.NormalizeRotation();
			FQuat Q = LocalTM.GetRotation();
			if (!BakedTracks[B].Rot.IsEmpty() && (BakedTracks[B].Rot.Last() | Q) < 0.0)
			{
				Q = -Q;
			}
			BakedTracks[B].Pos.Add(LocalTM.GetLocation());
			BakedTracks[B].Rot.Add(Q);
			BakedTracks[B].Scale.Add(LocalTM.GetScale3D());
		}
	};

	// Phase 2: Deterministic frame sampling (Key 0 .. NumFrames)
	CaptureCurrentFrame();
	for (int32 Key = 1; Key < NumKeys; ++Key)
	{
		const double T0 = double(Key - 1) * FrameDt;
		for (int32 S = 1; S <= Substeps; ++S)
		{
			const double PrevT = T0 + double(S - 1) * double(SubDt);
			const double CurrT = (S == Substeps) ? (double(Key) * FrameDt) : (T0 + double(S) * double(SubDt));
			StepSimulation(PrevT, CurrT, SubDt);
		}
		CaptureCurrentFrame();
	}

	if (!bValidPose || TrackedBones.IsEmpty())
	{
		PreviewScene.RemoveComponent(Comp);
		Result.Message = TEXT("烘焙姿态缺少受控骨骼或包含无效变换，未写入动画。");
		return Result;
	}

	// Phase 3: Optional seamless loop seam blending
	if (Settings.bLoopingAnimation && Settings.LoopSeamBlendFrames > 0)
	{
		for (FBakedBoneTrack& Track : BakedTracks)
		{
			ApplyLoopSeamBlend(Track, Settings.LoopSeamBlendFrames);
		}
	}

	// Clean up preview component before writing assets
	PreviewScene.RemoveComponent(Comp);

	// Phase 4: Resample non-physics tracks if user requested a custom BakeFrameRate
	TMap<FName, FBakedBoneTrack> PreservedBodyTracks;
	if (Settings.OutputMode != EUCSBoneBakeOutputMode::PhysicsBonesOnly && bResampleRate)
	{
		TArray<FName> ExistingNames;
		SourceModel->GetBoneTrackNames(ExistingNames);
		for (const FName& Name : ExistingNames)
		{
			if (AffectedBoneSet.Contains(Name)) continue;
			const int32 SkelBoneIdx = Skeleton->GetReferenceSkeleton().FindBoneIndex(Name);
			if (SkelBoneIdx == INDEX_NONE)
			{
				Result.Message = TEXT("重采样时找不到原始轨道的骨骼，未写入动画：") + Name.ToString();
				return Result;
			}

			FBakedBoneTrack BodyTrack;
			BodyTrack.Pos.Reserve(NumKeys);
			BodyTrack.Rot.Reserve(NumKeys);
			BodyTrack.Scale.Reserve(NumKeys);
			for (int32 K = 0; K < NumKeys; ++K)
			{
				const double T = FMath::Clamp(double(K) * FrameDt, 0.0, PlayLength);
				FTransform TM;
				SourceSequence->GetBoneTransform(TM, FSkeletonPoseBoneIndex(SkelBoneIdx), T, true);
				if (TM.ContainsNaN())
				{
					Result.Message = TEXT("原动画轨道包含无效变换，未写入动画：") + Name.ToString();
					return Result;
				}
				TM.NormalizeRotation();
				FQuat Q = TM.GetRotation();
				if (!BodyTrack.Rot.IsEmpty() && (BodyTrack.Rot.Last() | Q) < 0.0)
				{
					Q = -Q;
				}
				BodyTrack.Pos.Add(TM.GetLocation());
				BodyTrack.Rot.Add(Q);
				BodyTrack.Scale.Add(TM.GetScale3D());
			}
			PreservedBodyTracks.Add(Name, MoveTemp(BodyTrack));
		}
	}

	// Phase 5: Write baked bone tracks via UE 5.8 IAnimationDataController
	UAnimSequence* OutSeq = CreateOutputAnimSequence(SourceSequence, Settings);
	if (!OutSeq)
	{
		Result.Message = TEXT("创建目标 AnimSequence 失败。");
		return Result;
	}

	const bool bOverwrite = OutSeq == SourceSequence;
	const bool bReplaceTracks = bResampleRate || Settings.OutputMode == EUCSBoneBakeOutputMode::PhysicsBonesOnly;
	const bool bWasDirty = OutSeq->GetOutermost()->IsDirty();
	// Snapshot the model before a destructive edit, including tracks unaffected by physics.
	TStrongObjectPtr<UAnimSequence> Backup;
	if (bOverwrite)
	{
		Backup.Reset(DuplicateObject<UAnimSequence>(SourceSequence, GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAnimSequence::StaticClass(), TEXT("UCSBakeBackup"))));
		if (!Backup.IsValid() || !Backup->GetDataModel())
		{
			Result.Message = TEXT("无法备份源动画，未写入。");
			return Result;
		}
		Backup->ClearFlags(RF_Public | RF_Standalone);
		Backup->SetFlags(RF_Transient);
	}
	IAnimationDataController& Controller = OutSeq->GetController();
	Controller.OpenBracket(FText::FromString(TEXT("UCS 骨骼布料烘焙")), bOverwrite);
	if (bReplaceTracks)
	{
		Controller.RemoveAllBoneTracks(bOverwrite);
		Controller.SetFrameRate(TargetRate, bOverwrite);
		Controller.SetNumberOfFrames(FFrameNumber(NumFrames), bOverwrite);
	}
	const IAnimationDataModel* OutModel = OutSeq->GetDataModel();
	bool bWritten = OutModel && OutModel->GetFrameRate() == TargetRate &&
		OutModel->GetNumberOfFrames() == NumFrames && (!bReplaceTracks || OutModel->GetNumBoneTracks() == 0);
	auto WriteTrack = [&](FName Name, const FBakedBoneTrack& Track)
	{
		if (bWritten)
			bWritten = Track.Pos.Num() == NumKeys && Track.Rot.Num() == NumKeys && Track.Scale.Num() == NumKeys &&
				(OutModel->IsValidBoneTrackName(Name) || Controller.AddBoneCurve(Name, bOverwrite)) &&
				Controller.SetBoneTrackKeys(Name, Track.Pos, Track.Rot, Track.Scale, bOverwrite);
	};
	for (const auto& Pair : PreservedBodyTracks) WriteTrack(Pair.Key, Pair.Value);
	for (int32 B = 0; B < TrackedBones.Num(); ++B) WriteTrack(TrackedBones[B].Name, BakedTracks[B]);
	if (bWritten && bReplaceTracks)
		bWritten = OutModel->GetNumBoneTracks() == PreservedBodyTracks.Num() + TrackedBones.Num();
	if (bWritten && bResampleRate) Controller.NotifyPopulated();
	Controller.CloseBracket(bOverwrite);
	auto RestoreSource = [&]()
	{
		// PopulateWithExistingModel only accepts legacy models in the Sequencer controller.
		// Rebuild the original tracks through the same public interface used to write them.
		const IAnimationDataModel* Original = Backup->GetDataModel();
		TArray<FName> Names;
		Original->GetBoneTrackNames(Names);
		Controller.OpenBracket(FText::FromString(TEXT("恢复原动画轨道")), false);
		Controller.RemoveAllBoneTracks(false);
		Controller.SetFrameRate(Original->GetFrameRate(), false);
		Controller.SetNumberOfFrames(FFrameNumber(Original->GetNumberOfFrames()), false);
		bool bOk = true;
		for (FName Name : Names)
		{
			TArray<FTransform> Keys;
			Original->GetBoneTrackTransforms(Name, Keys);
			FBakedBoneTrack Track;
			for (const auto& Key : Keys)
			{
				Track.Pos.Add(Key.GetTranslation());
				Track.Rot.Add(Key.GetRotation());
				Track.Scale.Add(Key.GetScale3D());
			}
			bOk &= Controller.AddBoneCurve(Name, false) &&
				Controller.SetBoneTrackKeys(Name, Track.Pos, Track.Rot, Track.Scale, false);
		}
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		OutSeq->WaitOnExistingCompression();
		const IAnimationDataModel* Restored = OutSeq->GetDataModel();
		bOk &= Restored && Restored->GetFrameRate() == Original->GetFrameRate() &&
			Restored->GetNumberOfFrames() == Original->GetNumberOfFrames() &&
			Restored->GetNumBoneTracks() == Names.Num();
		if (bOk) OutSeq->GetOutermost()->SetDirtyFlag(bWasDirty);
		return bOk;
	};
	if (!bWritten)
	{
		if (bOverwrite)
		{
			if (!RestoreSource())
			{
				Result.Message = TEXT("写入及恢复均失败，请勿保存当前动画，重新加载原文件。");
				return Result;
			}
		}
		else
		{
			OutSeq->ClearFlags(RF_Public | RF_Standalone);
			OutSeq->GetOutermost()->SetDirtyFlag(bWasDirty);
			OutSeq->MarkAsGarbage();
		}
		Result.Message = TEXT("动画轨道写入或校验失败，已中止烘焙。");
		return Result;
	}
	OutSeq->WaitOnExistingCompression();
	if (!bOverwrite) FAssetRegistryModule::AssetCreated(OutSeq);
	OutSeq->MarkPackageDirty();

	if (Settings.bSaveAssetsAfterBake)
	{
		UPackage* Pkg = OutSeq->GetOutermost();
		FString PkgFile;
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (!FPackageName::TryConvertLongPackageNameToFilename(Pkg->GetName(), PkgFile, FPackageName::GetAssetPackageExtension()) ||
			!UPackage::SavePackage(Pkg, OutSeq, *PkgFile, SaveArgs))
		{
			if (bOverwrite)
			{
				if (!RestoreSource())
				{
					Result.Message = TEXT("保存及恢复均失败，请勿继续保存，重新加载原文件。");
					return Result;
				}
			}
			else Result.OutputSequence = OutSeq;
			Result.Message = TEXT("动画保存失败，请检查写入权限和输出路径：") + Pkg->GetName();
			return Result;
		}
	}

	Result.bSuccess = true;
	Result.OutputSequence = OutSeq;
	Result.BakedBoneCount = TrackedBones.Num();
	Result.BakedFrameCount = NumKeys;
	Result.Message = FString::Printf(TEXT("烘焙成功：%s（%d 根物理骨骼，%d 关键帧，模式：%s%s）"),
		*OutSeq->GetName(), TrackedBones.Num(), NumKeys,
		bUsePostProcess ? TEXT("PostProcessAnimBP") : TEXT("SlotMontage"),
		bUsedAutoRewire ? TEXT(" · 已自动替换测试 SequencePlayer 为 InputPose") : TEXT(""));
	return Result;
}

TArray<FUCSBoneBakeResult> UUCSBoneBakeLibrary::BakeAnimSequencesWithUCS(const TArray<UAnimSequence*>& SourceSequences, const FUCSBoneBakeSettings& Settings)
{
	TArray<FUCSBoneBakeResult> Results;
	Results.Reserve(SourceSequences.Num());

	FScopedSlowTask SlowTask(float(FMath::Max(1, SourceSequences.Num())),
		FText::FromString(TEXT("正在离线烘焙 UCS 骨骼布料 / 骨骼弹簧...")));
	SlowTask.MakeDialog(true);

	for (UAnimSequence* Seq : SourceSequences)
	{
		if (SlowTask.ShouldCancel())
		{
			FUCSBoneBakeResult Cancelled;
			Cancelled.bSuccess = false;
			Cancelled.Message = TEXT("用户取消了剩余动画的烘焙。");
			Results.Add(Cancelled);
			break;
		}
		const FString StepMsg = Seq
			? FString::Printf(TEXT("正在烘焙：%s"), *Seq->GetName())
			: TEXT("跳过空动画序列");
		SlowTask.EnterProgressFrame(1.f, FText::FromString(StepMsg));
		Results.Add(BakeAnimSequenceWithUCS(Seq, Settings));
	}

	return Results;
}

void UUCSBoneBakeLibrary::OpenBoneBakeDialog(const TArray<UAnimSequence*>& SourceSequences)
{
	OpenUCSBoneBakeWindow(SourceSequences);
}
