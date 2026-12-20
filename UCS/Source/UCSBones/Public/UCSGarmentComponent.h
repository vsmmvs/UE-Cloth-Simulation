// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "Curves/CurveFloat.h"
#include "UCSGarmentRig.h"
#include "UCSSurfaceSimulation.h"
#include "UCSGarmentComponent.generated.h"

class USkeletalMeshComponent;
class USkeletalMesh;
class UUCSMeshPrebuild;
class UUCSMeshPreset;
class UUCSGarmentTake;
class UUCSNativeMeshPlayer;
class UUCSMutualCollisionSubsystem;
struct FUCSPendingGarment;

UENUM(BlueprintType, meta=(ScriptName="UCSGarmentState", DisplayName="UCS 装备状态"))
enum class EUCSGarmentState : uint8 { Empty, Building, Active, Failed };

UENUM(BlueprintType, meta=(ScriptName="UCSCullMode", DisplayName="UCS 剔除方式"))
enum class EUCSCullMode : uint8 { Keep UMETA(DisplayName="保持"), Reset UMETA(DisplayName="重置") };

UENUM(BlueprintType, meta=(DisplayName="UCS 互碰撞目标类型"))
enum class EUCSGarmentMutualTargetType : uint8
{
    MeshComponent UMETA(DisplayName="网格布料组件"),
    BoneAnimNode UMETA(DisplayName="骨骼布料节点")
};

USTRUCT(BlueprintType)
struct UCSBONES_API FUCSGarmentMutualTarget
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="目标类型"))
    EUCSGarmentMutualTargetType TargetType = EUCSGarmentMutualTargetType::MeshComponent;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="目标组件名"))
    FName ComponentName;
    UPROPERTY(BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="骨骼节点标识"))
    FGuid BoneNodeId;
};

USTRUCT(BlueprintType)
struct UCSBONES_API FUCSGarmentMutualSettings
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="其他布料"))
    TArray<FUCSGarmentMutualTarget> OtherCloths;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="表面厚度", Units="cm", ClampMin="0.001"))
    float SurfaceThickness = .5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="厚度深度倍率"))
    FRuntimeFloatCurve ThicknessByDepth;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="互碰撞", meta=(DisplayName="布料质量", ClampMin="0", ClampMax="1"))
    float ClothMass = 0.f;
};

USTRUCT(BlueprintType, meta=(ScriptName="UCSGarmentCulling", DisplayName="UCS 可见性与距离剔除"))
struct FUCSGarmentCulling
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="检查可见性")) bool bCheckVisibility = false;
    /** Distance to the closest point of the world bounds in cm. Zero disables distance culling. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="最大模拟距离", ClampMin="0", Units="cm")) float MaxDistance = 0;
    /** Fraction of the distance limit over which deformation fades to animated skinning. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="距离淡出比例", ClampMin="0", ClampMax="1")) float DistanceFadeRatio = 0.2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="剔除方式")) EUCSCullMode Mode = EUCSCullMode::Keep;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="恢复时间", ClampMin="0", Units="s")) float RecoverySeconds = 0.2f;
    /** Conservative shadow policy: continue simulating shadow casters within range even outside the frustum. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS", meta=(DisplayName="保留投影物体")) bool bKeepShadowCasters = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FUCSBuildFinished, UUCSMeshPrebuild*, Garment, int64, RequestId, bool, bSucceeded, const FString&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FUCSSimulationEvent, UUCSMeshPrebuild*, Garment, int64, RequestId, int32, FixedSteps);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FUCSParametersChanged, UUCSMeshPrebuild*, Garment, int64, RequestId);

USTRUCT(BlueprintType, meta=(ScriptName="UCSPlaybackControls", DisplayName="UCS 播放控制"))
struct FUCSPlaybackControls
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="UCS") float TimeScale = 1;
    /** Persistent world-space acceleration in cm/s². */
    UPROPERTY(BlueprintReadOnly, Category="UCS") FVector ExternalAcceleration = FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly, Category="UCS") bool bWritebackPaused = false;
};

/** One garment slot on an actor. A newer request supersedes the current one. */
UCLASS(Blueprintable, ClassGroup=(UCS), meta=(ScriptName="UCSGarmentComponent", BlueprintSpawnableComponent, DisplayName="UCS 网格布料组件", Keywords="UCS Garment"))
class UCSBONES_API UUCSGarmentComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UUCSGarmentComponent();
    UPROPERTY(EditAnywhere, Category="UCS|自动装备", meta=(DisplayName="默认服装"))
    TObjectPtr<UUCSMeshPrebuild> DefaultGarment;
    UPROPERTY(EditAnywhere, Category="UCS|自动装备", meta=(DisplayName="物理预设"))
    TObjectPtr<UUCSMeshPreset> DefaultPreset;
    UPROPERTY(EditAnywhere, Category="UCS|自动装备", meta=(DisplayName="目标网格组件名", ToolTip="只有一个骨骼网格组件时可留空。多个网格时填组件名。"))
    FName TargetComponentName;
#if WITH_EDITOR
    bool IsDiagnosing(const UUCSMeshPrebuild* Asset) const;
    FString DescribeSimulation() const;
#endif
    UFUNCTION(BlueprintCallable, Category="UCS|网格布料")
    bool EquipGarment(USkeletalMeshComponent* Target, UUCSMeshPrebuild* Garment,
        UUCSMeshPreset* Preset = nullptr, bool bForceRebuild = false);
    /** Create a slot-owned garment renderer driven by the character's matching bones. */
    UFUNCTION(BlueprintCallable, Category="UCS|网格布料")
    bool EquipModularGarment(USkinnedMeshComponent* Character, UUCSMeshPrebuild* Garment,
        UUCSMeshPreset* Preset = nullptr, bool bForceRebuild = false);
    UFUNCTION(BlueprintCallable, Category="UCS|网格布料")
    bool SetPrivateBoneLocalTransform(FName FullPath, const FTransform& Transform);
    UFUNCTION(BlueprintPure, Category="UCS|网格布料")
    UUCSGarmentRig* GetModularRig() const { return ModularRig; }
    UFUNCTION(BlueprintPure, Category="UCS|网格布料")
    int32 GetEquipmentColliderCount() const;
    UFUNCTION(BlueprintCallable, Category="UCS|网格布料")
    void UnequipGarment();
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|网格布料")
    EUCSGarmentState State = EUCSGarmentState::Empty;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|网格布料")
    FString LastError;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|网格布料")
    TObjectPtr<UUCSMeshPrebuild> ActiveGarment;
    UPROPERTY(BlueprintAssignable, Category="UCS|事件") FUCSBuildFinished OnBuildFinished;
    UPROPERTY(BlueprintAssignable, Category="UCS|事件") FUCSSimulationEvent OnBeforeSimulation;
    UPROPERTY(BlueprintAssignable, Category="UCS|事件") FUCSSimulationEvent OnAfterSimulation;
    UPROPERTY(BlueprintAssignable, Category="UCS|事件") FUCSParametersChanged OnParametersChanged;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|控制") int64 RequestId = 0;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|控制") FUCSPlaybackControls AppliedControls;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|控制") int64 SimulationSteps = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS|剔除", meta=(DisplayName="可见性与距离剔除")) FUCSGarmentCulling Culling;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|剔除") bool bCulled = false;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|剔除") float RecoveryWeight = 1.f;
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|剔除") float DistanceWeight = 1.f;
    /** Zero uses ordinary per-update writeback. Positive rates up to the 90 Hz solver rate hold samples. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UCS|停格", meta=(DisplayName="显示采样帧率")) FFrameRate PresentationRate = FFrameRate(0,1);
    UPROPERTY(Transient, BlueprintReadOnly, Category="UCS|停格") int64 PresentedSample = -1;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="UCS|碰撞", meta=(DisplayName="启用互碰撞"))
    bool bEnableMutualCollision = false;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="UCS|碰撞",
        meta=(DisplayName="互碰撞设置", EditCondition="bEnableMutualCollision", EditConditionHides))
    FUCSGarmentMutualSettings MutualCollision;
    UFUNCTION(BlueprintCallable, Category="UCS|碰撞", meta=(DisplayName="设置互碰撞启用"))
    void SetMutualCollisionEnabled(bool bEnabled);
    UFUNCTION(BlueprintCallable, Category="UCS|碰撞", meta=(DisplayName="设置互碰撞组件"))
    void SetCollisionPartners(const TArray<FName>& PartnerComponentNames);
    UFUNCTION(BlueprintCallable, Category="UCS|碰撞", meta=(DisplayName="清空互碰撞组件"))
    void ClearCollisionPartners();
    UFUNCTION(BlueprintPure, Category="UCS|碰撞", meta=(DisplayName="获取活跃互碰撞组件"))
    TArray<FName> GetActiveMutualPartnerNames() const;
    UFUNCTION(BlueprintCallable, Category="UCS|碰撞", meta=(DisplayName="设置互碰撞目标"))
    void SetMutualTargets(const TArray<FUCSGarmentMutualTarget>& Targets);
    UFUNCTION(BlueprintPure, Category="UCS|碰撞", meta=(DisplayName="获取活跃互碰撞骨骼节点标识"))
    TArray<FGuid> GetActiveMutualBoneNodeIds() const;
    UFUNCTION(BlueprintCallable, Category="UCS|停格") bool BeginTakeRecording(FFrameRate Rate);
    UFUNCTION(BlueprintCallable, Category="UCS|停格") bool FinishTakeRecording(UUCSGarmentTake* Destination);
    UFUNCTION(BlueprintCallable, Category="UCS|控制") bool SetSimulationTimeScale(float Scale);
    UFUNCTION(BlueprintCallable, Category="UCS|控制") bool SetExternalAcceleration(FVector WorldAcceleration);
    UFUNCTION(BlueprintCallable, Category="UCS|控制") bool SetWritebackPaused(bool bPaused);
    /** Snapshot this preset at the call site. A null preset restores the garment's authored values. */
    UFUNCTION(BlueprintCallable, Category="UCS|控制") bool SetSimulationPreset(UUCSMeshPreset* Preset);
    UFUNCTION(BlueprintCallable, Category="UCS|控制") bool ResetSimulation();
    /** Replace this slot's collider registration; an empty array withdraws it. */
    UFUNCTION(BlueprintCallable, Category="UCS|控制")
    bool SetEquipmentColliders(const TArray<FUCSGarmentCollider>& Shapes, FString& Error);
    /** Normalized authoring distances in [0,1]. Changed values require retained CPU source. */
    UFUNCTION(BlueprintCallable, Category="UCS|控制")
    bool SetBuildDistances(float SimpleDistance, float ShapeDistance, FString& Error);
    UFUNCTION(BlueprintPure, Category="UCS|控制") bool GetBuildDistances(float& SimpleDistance, float& ShapeDistance) const;
    UFUNCTION(BlueprintPure, Category="UCS|控制") int32 GetProxyVertexCount() const;
    UFUNCTION(BlueprintPure, Category="UCS|控制") bool GetProxyWorldPosition(int32 Index, FVector& Position) const;
    UFUNCTION(BlueprintPure, Category="UCS|控制") float GetMaxLocalOffset() const;
    virtual void Activate(bool bReset = false) override;
    virtual void Deactivate() override;
    virtual void SetComponentTickEnabled(bool bEnabled) override;
    virtual void TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
protected:
    virtual void OnRegister() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void OnUnregister() override;
private:
    friend class UUCSMutualCollisionSubsystem;
#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    TWeakObjectPtr<UUCSMeshPrebuild> FailedGarment;
#endif
    bool Fail(FString Reason, bool bBuildFailure = true);
    void ClearGarment();
    void CommitControls();
    void QueueMutualControls();
    void CommitMutualControls();
    void InvalidateMutualContacts();
    bool DeclaresMutualPartner(FName Name) const;
    bool IsMutualSimulationActive() const;
    bool PrepareGarmentTick(float Delta);
    bool UpdateGarmentRigPose();
    void TickIndependent(float Delta);
    void CompleteGarmentTick(int64 FrameRequest, int32 Steps, bool bAdvanced);
    bool PrepareGarmentInputs(TArray<FTransform3f>& Poses);
    void BeginPresentationUpdate();
    bool PresentGarmentSample(int64 Cursor,int64 End,bool& bSubmitted);
    bool FinishPresentationUpdate(bool bSubmitted);
    TArray<TWeakObjectPtr<UUCSGarmentComponent>> MutualLinks;
    TWeakObjectPtr<UUCSMutualCollisionSubsystem> MutualSubsystem;
    TArray<FName> AppliedMutualPartners;
    TArray<FUCSGarmentMutualTarget> AppliedMutualBoneTargets;
    TArray<TWeakObjectPtr<USkeletalMeshComponent>> HybridTickPrerequisites;
    bool bHasHybridBoneLinks = false;
    float AppliedMutualThickness[16]{};
    float AppliedMutualMass = 0.f;
    bool bAppliedMutualEnabled = false;
    bool bMutualControlsDirty = false;
    uint64 LastGarmentTickFrame = MAX_uint64;
    uint64 LastRigPoseFrame = MAX_uint64;

    bool UpdateCulling(float Delta);
    bool bCullReset = false;
    bool CanControl() const { return State == EUCSGarmentState::Active || State == EUCSGarmentState::Building; }
    FUCSPlaybackControls DesiredControls;
    TOptional<UCSMesh::FSkirtSettings> QueuedPreset;
    TOptional<TArray<FUCSGarmentCollider>> QueuedShapes;
    TArray<int32> QueuedBones;
    bool bControlsDirty = false;
    bool bResetQueued = false;
    void RegisterMutualCollision();
    bool CanAttach() const;
    bool StartEquip(USkinnedMeshComponent* Target, UUCSMeshPrebuild* Garment, UUCSMeshPreset* Preset, bool bForceRebuild);
    bool AttachPrepared();
    void ActivateGarment();
    bool Advance(int32 Steps);
    bool AdvancePresentation(int32 Steps, TConstArrayView<FTransform3f> Poses);
    UPROPERTY(Transient) TObjectPtr<UUCSGarmentTake> Recording;
    FTransform CaptureOrigin;
    FFrameRate LastRate = FFrameRate(0,1);
    bool bForcePresentation = false;
    TWeakObjectPtr<USkinnedMeshComponent> TargetRig;
    TWeakObjectPtr<USkinnedMeshComponent> CharacterRig;
    UPROPERTY(Transient) TObjectPtr<UUCSGarmentRig> ModularRig;
    TArray<FUCSGarmentCollider> EquipmentShapes;
    TArray<int32> EquipmentBones;
    FGuid Registration;
    TArray<FGuid> PreviousProviders;
    int32 BaseColliderCount = 0;
    TWeakObjectPtr<USkeletalMesh> ExpectedMesh;
    UPROPERTY(Transient) TObjectPtr<UUCSNativeMeshPlayer> Player;
    UPROPERTY(Transient) TObjectPtr<UUCSMeshPrebuild> RequestedGarment;
    UPROPERTY(Transient) TObjectPtr<UUCSMeshPreset> PendingPreset;
    TSharedPtr<FUCSPendingGarment> Pending;
};

// Source compatibility for callers compiled against the 0.3 headers.
