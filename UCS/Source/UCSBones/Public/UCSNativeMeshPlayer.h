// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UCSMeshMapping.h"
#include "UCSSurfaceSimulation.h"
#include "UCSNativeMeshPlayer.generated.h"

class USkeletalMesh;
class USkeletalMeshComponent;
class USkinnedMeshComponent;
class UUCSLOD0Deformer;
class UAnimSequence;
class UUCSMeshPreset;
class UUCSMeshPrebuild;
class UUCSMutualCollisionSubsystem;
struct FUCSCachedGarment;

UCLASS(Transient, meta=(ScriptName="UCSNativeMeshPlayer", DisplayName="UCS 网格布料播放器"))
class UCSBONES_API UUCSNativeMeshPlayer : public UObject
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool InitializeNative(USkeletalMeshComponent* Component, const FString& InputFile = TEXT(""), const FString& Motion = TEXT(""), const FString& AssetBase = TEXT(""), UUCSMeshPreset* Preset = nullptr);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool InitializePrebuilt(USkeletalMeshComponent* Component, UUCSMeshPrebuild* Asset, UUCSMeshPreset* Preset = nullptr);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool ShowNativeFrame(int32 Number, bool bIsolateSkirt, const FString& CaptureDirectory);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    void ResetNativeClothPose();
    float GetMaxLocalOffset() const { return MaxLocalOffset; }
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool LoadLODMapping(int32 LOD, const FString& File);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    void SetWriteTangents(bool Enabled) { WriteTangents = Enabled ? 1 : 0; }
protected:
    friend class UUCSMeshPrebuild;
    friend class UUCSGarmentComponent;
    friend class UUCSMutualCollisionSubsystem;
    bool InitializePrebuiltRig(USkinnedMeshComponent* Component, UUCSMeshPrebuild* Asset, UUCSMeshPreset* Preset);
    bool AdoptBuild(USkinnedMeshComponent* Component, const TSharedPtr<FUCSCachedGarment>& Entry,
        const UCSMesh::FSkirtSettings& Settings);
    TSharedPtr<FUCSCachedGarment> CachedGarment;
    const TArray<FVector3f>& RestSurface() const;
    const TArray<FVector3f>& RestNormals() const;
    int32 ConsumeGarmentSteps(double DeltaTime);
    void ResetGarment();
    void SuspendGarment();
    void ResumeGarment();
    bool bGarmentSuspended = false;
    FTransform SuspendedTransform;
    float GarmentRenderWeight = 1.f;
    struct FGarmentSampleFrame
    {
        float Yaw = 0.f;
        FVector3f Translation = FVector3f::ZeroVector;
        float StartYaw = 0.f, SampleYaw = 0.f;
        FVector3f StartTranslation = FVector3f::ZeroVector, SampleTranslation = FVector3f::ZeroVector;
        TArray<FTransform3f> StartColliders, InterpolatedColliders;
        TArray<FVector3f> InterpolatedTargets;
    };
    void BeginGarmentSamples(FGarmentSampleFrame& Frame);
    TConstArrayView<FVector3f> SampleGarmentInputs(FGarmentSampleFrame& Frame, int32 Sample, int32 Count,
        TConstArrayView<FTransform3f>& ColliderPoses);
    void StepGarmentSample(FGarmentSampleFrame& Frame, int32 Sample, int32 Count, TConstArrayView<FTransform3f> ColliderPoses);
    UCSMesh::FSurfaceSimulation::FStepFrame BeginGarmentSample(FGarmentSampleFrame& Frame, int32 Sample, int32 Count,
        TConstArrayView<FTransform3f> ColliderPoses);
    void FinishGarmentSample(const UCSMesh::FSurfaceSimulation::FStepFrame& StepFrame, const FGarmentSampleFrame& Frame);
    void StepGarment(int32 Steps, TConstArrayView<FTransform3f> ColliderPoses);
    void BindProxySkin();
    bool SampleProxySkin();
    TArray<FIntPoint> ProxySkinVertices;
    TArray<FVector3f> PreviousSkinPositions, SkinPositions;
    TArray<FQuat4f> SkinRotations;
    TArray<UCSMesh::FProxyPose> GarmentMappingPoses;
    bool PresentGarment(bool bPauseWriteback);
    bool OwnsTarget() const;
    void DetachGarment();
    FTransform GarmentOrigin;
    bool bHadDeformerOverride = false;
    double GarmentRemainder = 0;
    float LastSimYaw = 0;
    FVector3f LastSimTranslation = FVector3f::ZeroVector;
    bool BuildNative(USkeletalMeshComponent* Component, const FString& InputFile, const FString& Motion,
        const FString& AssetBase, UUCSMeshPreset* Preset, TArray<uint8>* Built, TArray<uint8>* RuntimeSource = nullptr,
        const TArray<uint8>* AuthoringInput = nullptr, const TArray<uint8>* BoneInput = nullptr);
    void AttachNativeDeformer();
    struct FLODSample
    {
        int32 Target;
        FIntVector Source;
        FVector3f Weights;
    };
    TMap<int32, TArray<FLODSample>> LODMappings;
    int32 LastMissingLOD = INDEX_NONE;
    UPROPERTY(Transient)
    TObjectPtr<UUCSLOD0Deformer> NativeDeformer;
    int32 WriteTangents = -1;
    float MaxLocalOffset = 0;
    bool OpenMesh(USkeletalMeshComponent* Component, const FString& AssetBase = TEXT(""));
    int32 Sources = 0;
    bool UploadSurface(float Yaw, bool bAllSkirtVertices, bool bIsolateSkirt, bool bAssetAxes,
        const TArray<FVector3f>& Positions, const TArray<FVector3f>& Normals, FVector3f Translation = FVector3f::ZeroVector,
        bool bDriveFixture = true);
    UCSMesh::FSurfaceSimulation Simulation;
    TArray<FVector3f> NativeSurface, NativeNormals;
    TArray<int32> ColliderBones;
    TArray<FTransform3f> LegShapePose;
    TArray<FTransform> RefPose;
    TArray<float> LegWeights;
    TArray<FVector3f> AnimatedBody;
    FQuat4f ThighDelta=FQuat4f::Identity;
    int32 LegFrame=-1;
    FString MotionName;
    FVector InitialRigLocation = FVector::ZeroVector;
    TArray<float> SurfaceSkinWeights;
    UCSMesh::FSurfaceSimulation PartnerSimulation;
    bool bUseSceneUpload = false;
    int32 NativeFrame=0;
    UPROPERTY(Transient)
    TObjectPtr<USkinnedMeshComponent> Rig;
    UPROPERTY(Transient)
    TObjectPtr<USkeletalMesh> SourceMesh;
    TArray<UCSMesh::FBinding> Bindings;
    TArray<int32> SourceIndex;
};

// Source compatibility for callers compiled against the 0.3 headers.
