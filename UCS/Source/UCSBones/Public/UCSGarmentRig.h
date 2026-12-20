// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Components/PoseableMeshComponent.h"
#include "UCSGarmentRig.generated.h"

/** UCS sphere (coincident endpoints) or tapered capsule in the named garment bone's local space. */
USTRUCT(BlueprintType, meta=(ScriptName="UCSGarmentCollider", DisplayName="UCS 服装碰撞体"))
struct UCSBONES_API FUCSGarmentCollider
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="绑定骨骼完整路径")) FString BonePath;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="局部起点")) FVector Start = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="参考终点")) FVector End = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="起点半径", ClampMin="0")) float StartRadius = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="终点半径", ClampMin="0")) float EndRadius = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="骨局部旋转"))
    FRotator LocalRotation = FRotator::ZeroRotator;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="碰撞体", meta=(DisplayName="胶囊长度", Units="cm", ClampMin="-1", ToolTip="-1 沿用参考端点间距。起终点重合时，新胶囊沿骨局部 Z 轴。"))
    float CapsuleLength = -1.f;
    FVector GetLocalEnd() const
    {
        const FVector Axis = End - Start;
        if (CapsuleLength < 0 && LocalRotation.IsZero()) return End;
        const FVector Base = CapsuleLength < 0 ? Axis : Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector) * CapsuleLength;
        return Start + LocalRotation.RotateVector(Base);
    }
};

UCLASS(Transient, meta=(ScriptName="UCSGarmentRig", DisplayName="UCS 服装骨架"))
class UCSBONES_API UUCSGarmentRig : public UPoseableMeshComponent
{
    GENERATED_BODY()
public:
    static void GetBonePaths(const FReferenceSkeleton& Skeleton, TArray<FName>& Paths);
    static FString MatchBones(const FReferenceSkeleton& Character, const FReferenceSkeleton& Garment,
        TArray<int32>& Matched, TMap<FName, int32>& Private);
    FString Bind(USkinnedMeshComponent* Character, USkeletalMesh* GarmentMesh);
    bool UpdatePose(bool bForce = false);
    bool SetPrivateLocal(FName Path, const FTransform& Local);
private:
    TWeakObjectPtr<USkinnedMeshComponent> Driver;
    TWeakObjectPtr<USkeletalMesh> DriverMesh;
    TWeakObjectPtr<USkeletalMesh> BoundMesh;
    TArray<int32> SharedBones;
    TMap<FName, int32> PrivateBones;
    uint64 LastPoseFrame = MAX_uint64;
};

// Source compatibility for callers compiled against the 0.3 headers.
