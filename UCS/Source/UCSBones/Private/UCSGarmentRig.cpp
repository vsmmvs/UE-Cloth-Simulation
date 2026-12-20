// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentRig.h"
#include "Engine/SkeletalMesh.h"

void UUCSGarmentRig::GetBonePaths(const FReferenceSkeleton& Skeleton, TArray<FName>& Paths)
{
    Paths.Reset(Skeleton.GetRawBoneNum());
    for (int32 I = 0; I < Skeleton.GetRawBoneNum(); ++I)
    {
        const int32 Parent = Skeleton.GetRawParentIndex(I);
        const FString Name = Skeleton.GetBoneName(I).ToString();
        Paths.Emplace(Parent == INDEX_NONE ? Name : Paths[Parent].ToString() / Name);
    }
}

FString UUCSGarmentRig::MatchBones(const FReferenceSkeleton& From, const FReferenceSkeleton& To,
    TArray<int32>& Matched, TMap<FName, int32>& Private)
{
    Matched.Reset();
    Private.Reset();
    TArray<FName> BodyPaths, GarmentPaths;
    GetBonePaths(From, BodyPaths);
    GetBonePaths(To, GarmentPaths);
    if (GarmentPaths.IsEmpty() || BodyPaths.IsEmpty() || GarmentPaths[0] != BodyPaths[0])
        return TEXT("Character and garment have different skeleton roots");
    for (int32 I = 0; I < GarmentPaths.Num(); ++I)
    {
        const int32 Bone = From.FindRawBoneIndex(To.GetBoneName(I));
        if (Bone == INDEX_NONE || BodyPaths[Bone] != GarmentPaths[I])
        {
            Matched.Add(INDEX_NONE);
            Private.Add(GarmentPaths[I], I);
            continue;
        }
        if (!From.GetRawRefBonePose()[Bone].Equals(To.GetRawRefBonePose()[I], 0.001))
            return TEXT("Incompatible local bind pose at ") + GarmentPaths[I].ToString();
        Matched.Add(Bone);
    }
    return {};
}

FString UUCSGarmentRig::Bind(USkinnedMeshComponent* Character, USkeletalMesh* GarmentMesh)
{
    auto* Body = Character ? Cast<USkeletalMesh>(Character->GetSkinnedAsset()) : nullptr;
    if (!Body || !GarmentMesh) return TEXT("Missing character or garment skeletal mesh");
    const FString Error = MatchBones(Body->GetRefSkeleton(), GarmentMesh->GetRefSkeleton(), SharedBones, PrivateBones);
    if (!Error.IsEmpty()) return Error;
    Driver = Character;
    DriverMesh = Body;
    BoundMesh = GarmentMesh;
    SetSkinnedAssetAndUpdate(GarmentMesh);
    return {};
}

bool UUCSGarmentRig::UpdatePose(bool bForce)
{
    auto* Body = Driver.Get();
    if (!Body || !Body->IsRegistered() || !DriverMesh.IsValid() || DriverMesh.Get() != Body->GetSkinnedAsset() ||
        !IsRegistered() || BoundMesh.Get() != GetSkinnedAsset() || BoneSpaceTransforms.Num() < SharedBones.Num()) return false;
    if (!bForce && LastPoseFrame == GFrameCounter) return true;
    const auto& Skeleton = DriverMesh->GetRefSkeleton();
    for (int32 I = 0; I < SharedBones.Num(); ++I)
    {
        const int32 Index = SharedBones[I];
        if (Index == INDEX_NONE) continue;
        const auto Transform = Body->GetBoneTransform(Index, FTransform::Identity);
        const int32 Parent = Skeleton.GetRawParentIndex(Index);
        BoneSpaceTransforms[I] = Parent == INDEX_NONE ? Transform :
            Transform.GetRelativeTransform(Body->GetBoneTransform(Parent, FTransform::Identity));
    }
    RefreshBoneTransforms();
    LastPoseFrame = GFrameCounter;
    return true;
}

bool UUCSGarmentRig::SetPrivateLocal(FName Path, const FTransform& Local)
{
    const int32* Index = PrivateBones.Find(Path);
    if (!Index || !BoneSpaceTransforms.IsValidIndex(*Index) || Local.ContainsNaN() || !Local.IsRotationNormalized()) return false;
    BoneSpaceTransforms[*Index] = Local;
    LastPoseFrame = MAX_uint64;
    return true;
}
