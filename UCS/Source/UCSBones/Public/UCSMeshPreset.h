// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "UCSMeshNamespace.h"

#include "Engine/DataAsset.h"
#include "UCSMeshPreset.generated.h"

namespace UCSMesh { struct FSkirtSettings; }

USTRUCT(BlueprintType, meta=(ScriptName="UCSDepthKey", DisplayName="UCS 深度曲线关键点"))
struct FUCSDepthKey
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="曲线时间")) float Time = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="数值")) float Value = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="入切线斜率")) float InSlope = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="出切线斜率")) float OutSlope = 0;
    // Preserve authored curve tangent metadata even for unweighted interpolation.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="切线模式")) int32 TangentMode = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="入切线权重")) float InWeight = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="出切线权重")) float OutWeight = 0;
};

USTRUCT(BlueprintType, meta=(ScriptName="UCSDepthParameter", DisplayName="UCS 深度参数"))
struct FUCSDepthParameter
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="数值")) float Value = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="使用深度曲线")) bool bUseCurve = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="曲线", meta=(DisplayName="曲线关键点")) TArray<FUCSDepthKey> Keys;
    bool Sample(float (&Out)[16]) const;
};

UCLASS(BlueprintType, meta=(ScriptName="UCSMeshPreset", DisplayName="UCS 网格布料物理预设"))
class UCSBONES_API UUCSMeshPreset : public UDataAsset
{
    GENERATED_BODY()
public:
    UUCSMeshPreset();
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="物理", meta=(DisplayName="重力", Units="m/s^2")) float Gravity = 5;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="物理", meta=(DisplayName="重力衰减")) float GravityFalloff = 0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="物理", meta=(DisplayName="弯曲刚度")) float BendingStiffness = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="距离刚度")) FUCSDepthParameter DistanceStiffness;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="角度恢复刚度")) FUCSDepthParameter RestorationStiffness;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="限制角度")) FUCSDepthParameter LimitAngle;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="背面止挡距离")) FUCSDepthParameter BackstopDistance;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="阻尼")) FUCSDepthParameter Damping;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="粒子半径")) FUCSDepthParameter Radius;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="深度参数", meta=(DisplayName="最大移动距离")) FUCSDepthParameter MaxDistance;

    bool Apply(UCSMesh::FSkirtSettings& Settings) const;
};

// Source compatibility for callers compiled against the 0.3 headers.
