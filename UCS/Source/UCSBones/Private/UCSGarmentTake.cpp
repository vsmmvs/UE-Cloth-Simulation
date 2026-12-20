// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentTake.h"
#include "UCSLOD0Deformer.h"
#include "UCSMeshPrebuild.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/Compression.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace
{
constexpr int32 BytesPerVertex = sizeof(FVector3f) + 2 * sizeof(FPackedRGBA16N);
}

bool UUCSGarmentTake::Append(const FUCSLOD0Frame& Frame, const FTransform& RelativeMotion)
{
    const int32 Count = Frame.Positions.Num();
    if (Frame.LOD != 0 || Count <= 0 || Count > MAX_int32 / BytesPerVertex ||
        Frame.Tangents.Num() != Count * 2 || (Vertices && Vertices != Count)) return false;
    TArray<uint8> Raw;
    Raw.Append(reinterpret_cast<const uint8*>(Frame.Positions.GetData()), Count * sizeof(FVector3f));
    Raw.Append(reinterpret_cast<const uint8*>(Frame.Tangents.GetData()), Count * 2 * sizeof(FPackedRGBA16N));
    int64 Size = 0;
    if (!FCompression::CompressMemoryBound(NAME_Zlib, Size, Raw.Num()) || Size > MAX_int32) return false;
    FUCSGarmentSample Sample;
    Sample.Compressed.SetNumUninitialized(Size);
    if (!FCompression::CompressMemory(NAME_Zlib, Sample.Compressed.GetData(), Size, Raw.GetData(), int64(Raw.Num()))) return false;
    Sample.Compressed.SetNum(Size);
    Sample.Compressed.Shrink();
    Sample.RelativeMotion = RelativeMotion;
    Samples.Add(MoveTemp(Sample));
    Vertices = Count;
    return true;
}

TSharedPtr<FUCSLOD0Frame, ESPMode::ThreadSafe> UUCSGarmentTake::Decode(int32 Index) const
{
    const auto* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
    if (!Samples.IsValidIndex(Index) || !Render || Render->LODRenderData.IsEmpty() ||
        Render->LODRenderData[0].GetNumVertices() != Vertices || Vertices <= 0 || Vertices > MAX_int32 / BytesPerVertex) return {};
    const auto& Compressed = Samples[Index].Compressed;
    TArray<uint8> Raw;
    Raw.SetNumUninitialized(Vertices * BytesPerVertex);
    if (Compressed.IsEmpty() || !FCompression::UncompressMemory(NAME_Zlib,Raw.GetData(),Raw.Num(),Compressed.GetData(),Compressed.Num())) return {};
    auto Frame = MakeShared<FUCSLOD0Frame, ESPMode::ThreadSafe>();
    Frame->Positions.SetNumUninitialized(Vertices);
    Frame->Tangents.SetNumUninitialized(Vertices * 2);
    const int32 PointBytes = Vertices * sizeof(FVector3f);
    FMemory::Memcpy(Frame->Positions.GetData(), Raw.GetData(), PointBytes);
    FMemory::Memcpy(Frame->Tangents.GetData(), Raw.GetData() + PointBytes, Raw.Num() - PointBytes);
    Frame->bRuntimeGarment = true;
    Frame->bHoldSample = true;
    if (FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_VERIFY_GPU_UPLOAD")) == TEXT("1"))
        Frame->VerifiedUpload = MakeShared<bool, ESPMode::ThreadSafe>(false);
    return Frame;
}

AUCSGarmentTakeActor::AUCSGarmentTakeActor()
{
    PrimaryActorTick.bCanEverTick = true;
    GarmentMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Garment"));
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Origin")));
    GarmentMesh->SetupAttachment(GetRootComponent());
    GarmentMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    GarmentMesh->SetForcedLOD(1);
}

void AUCSGarmentTakeActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    Present();
}

void AUCSGarmentTakeActor::Tick(float Delta)
{
    Super::Tick(Delta);
    Present();
}

void AUCSGarmentTakeActor::SetSampleFrame(double Value)
{
    SampleFrame = FMath::IsFinite(Value) ? Value : 0.;
    Present();
}

void AUCSGarmentTakeActor::Present()
{
    if (IsTemplate() || !GarmentMesh || !GarmentMesh->IsRegistered()) return;
    if (LoadedTake.Get() != Take || (Take && LoadedRevision != Take->Revision) ||
        GarmentMesh->GetSkinnedAsset() != (Take ? Take->Mesh.Get() : nullptr))
    {
        LoadedTake = Take;
        LoadedRevision = Take ? Take->Revision : 0;
        Presented = INDEX_NONE;
        GarmentMesh->SetMeshDeformer(nullptr);
        GarmentMesh->SetSkeletalMeshAsset(Take ? Take->Mesh.Get() : nullptr);
        bCompatible = Take && Take->GetSampleCount() && !Take->MeshSignature.IsEmpty() &&
            UUCSMeshPrebuild::GetMeshSignature(Take->Mesh) == Take->MeshSignature;
        if (!bCompatible) return;
        Deformer = NewObject<UUCSLOD0Deformer>(this);
        GarmentMesh->SetMeshDeformer(Deformer);
    }
    if (!bCompatible || !Take) return;
    const int32 Index = FMath::FloorToInt(FMath::Clamp(SampleFrame, 0., double(Take->GetSampleCount()-1)));
    auto* Instance = Cast<UUCSLOD0Instance>(GarmentMesh->GetMeshDeformerInstance());
    if (!Instance) return;
    const FTransform& Motion = bApplyRecordedMotion ? Take->Samples[Index].RelativeMotion : FTransform::Identity;
    if (!GarmentMesh->GetRelativeTransform().Equals(Motion)) GarmentMesh->SetRelativeTransform(Motion);
    if (Presented == Index && PresentedInstance.Get() == Instance) return;
    auto Frame = Take->Decode(Index);
    if (!Frame) return;
    Instance->Frame = MoveTemp(Frame);
    GarmentMesh->MarkRenderDynamicDataDirty();
    PresentedInstance = Instance;
    Presented = Index;
}
