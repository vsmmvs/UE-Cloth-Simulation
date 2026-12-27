// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMeshPrebuild.h"
#include "UCSStaticColliders.h"
#include "AnimNode_UCSBones.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UCSNativeMeshPlayer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "IO/IoHash.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/BufferArchive.h"
#if WITH_EDITOR
#include "Cooker/CookDependencyContext.h"
#include "UCSGarmentBuild.h"
#include "Algo/Compare.h"
#include "Algo/BinarySearch.h"
#include "Serialization/MemoryWriter.h"
#include "DerivedDataCacheInterface.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Misc/DataValidation.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#endif

namespace
{
FString Digest(const TArray<uint8>& Data)
{
    return LexToString(FIoHash::HashBuffer(Data.GetData(), Data.Num()));
}

constexpr TCHAR CookedSignaturePrefix[] = TEXT("c1:");

FString MeshSignature(USkeletalMesh* Mesh, bool bCookedNames = false)
{
    const auto* Data = Mesh ? Mesh->GetResourceForRendering() : nullptr;
    if (!Data || Data->LODRenderData.IsEmpty()) return {};
    const auto& LOD = Data->LODRenderData[0];
    const auto& Positions = LOD.StaticVertexBuffers.PositionVertexBuffer;
    const auto& Vertices = LOD.StaticVertexBuffers.StaticMeshVertexBuffer;
    const auto* Indices = LOD.MultiSizeIndexContainer.GetIndexBuffer();
    int32 Points = Positions.GetNumVertices();
    if (!Points || Vertices.GetNumVertices() != Points || !Positions.GetVertexData() || !Vertices.GetTangentData() ||
        !Vertices.GetTexCoordData() || !Vertices.GetNumTexCoords() || !Indices || !Indices->Num() ||
        Indices->GetResourceDataSize() < int64(Indices->Num()) * LOD.MultiSizeIndexContainer.GetDataTypeSize()) return {};
    FBufferArchive Bytes;
    FString SkeletonPath = GetPathNameSafe(Mesh->GetSkeleton());
    // Cooked FNames can share a display spelling with names from other packages.
    // Keep the legacy spelling for checking source assets before creating a cooked signature.
    if (bCookedNames) SkeletonPath.ToLowerInline();
    int32 BoneCount = Mesh->GetRefSkeleton().GetRawBoneNum();
    Bytes << SkeletonPath << BoneCount;
    for (int32 I = 0; I < BoneCount; ++I)
    {
        FString Name = Mesh->GetRefSkeleton().GetBoneName(I).ToString();
        if (bCookedNames) Name.ToLowerInline();
        int32 Parent = Mesh->GetRefSkeleton().GetParentIndex(I);
        auto BindPose = Mesh->GetRefSkeleton().GetRawRefBonePose()[I];
        Bytes << Name << Parent << BindPose;
    }
    Bytes << Points;
    for (int32 I = 0; I < Points; ++I)
    {
        auto P = Positions.VertexPosition(I);
        auto X = Vertices.VertexTangentX(I);
        auto Z = Vertices.VertexTangentZ(I);
        auto UV = Vertices.GetVertexUV(I, 0);
        Bytes << P << X << Z << UV;
    }
    for (int32 I = 0; I < Indices->Num(); ++I)
    {
        uint32 Index = Indices->Get(I);
        Bytes << Index;
    }
    FString Hash = Digest(Bytes);
    return bCookedNames ? CookedSignaturePrefix + Hash : Hash;
}

#if WITH_EDITOR
const FString Missing = TEXT("absent");

bool DecodeProxy(TArray<uint8>& Bytes, USkeletalMesh* Mesh, FUCSGarmentBuild& Out)
{
    const auto* Data = Mesh ? Mesh->GetResourceForRendering() : nullptr;
    if (!Data || Data->LODRenderData.IsEmpty()) return false;
    const int64 Offset = FUCSGarmentBuild::ReadHeader(Bytes, Out.Settings);
    return Offset >= 0 && Out.Prepare(Bytes, Offset, false, Data->LODRenderData[0].GetNumVertices());
}

FString TopologyHash(TArray<FVector3f>& Rest, TArray<FIntVector>& Faces)
{
    FBufferArchive Bytes;
    Bytes << Rest << Faces;
    return Digest(Bytes);
}

// Prefix the imported paint samples with exact proxy positions. The native builder and
// retained-source rebuild then use the same nearest-sample rule and the same input format.
bool MakePaintInput(TArray<uint8>& Payload, const FUCSGarmentBuild& Base, const TArray<uint8>& Attributes,
    TArray<uint8>& Out)
{
    FMemoryReader Reader(Payload, true);
    TArray<uint8> Input;
    Reader << Input;
    const int32 Imported = Base.Settings.Paint.Num();
    const int64 TailSize = 4LL + Imported * 13LL + 4LL + Base.Settings.Colliders.Num() * 32LL;
    if (Reader.IsError() || Input.Num() < TailSize) return false;
    const int32 Prefix = Input.Num() - TailSize;
    FMemoryWriter Writer(Out, true);
    Writer.Serialize(Input.GetData(), Prefix);
    int32 Count = Imported + Attributes.Num();
    Writer << Count;
    for (int32 I = 0; I < Attributes.Num(); ++I)
    {
        auto P = Base.Simulation.Rest[I];
        uint8 A = Attributes[I];
        Writer << P.X << P.Y << P.Z << A;
    }
    Writer.Serialize(Input.GetData() + Prefix + 4, TailSize - 4);
    return !Writer.IsError();
}

bool LoadBakeRecord(const FString& Key, const FString& Owner, bool bKeepSource, TArray<uint8>& Built, TArray<uint8>& Source)
{
    TArray<uint8> Record;
    if (!GetDerivedDataCacheRef().GetSynchronous(*Key, Record, Owner) || Record.Num() < sizeof(int32)) return false;
    FMemoryReader Reader(Record, true);
    int32 PayloadSize = 0;
    Reader << PayloadSize;
    const int32 Available = Record.Num() - sizeof(int32);
    if (PayloadSize <= 0 || PayloadSize > Available || bKeepSource != (Available > PayloadSize)) return false;
    Built.Reset(PayloadSize);
    Source.Reset(Available - PayloadSize);
    Built.Append(Record.GetData() + sizeof(int32), PayloadSize);
    Source.Append(Record.GetData() + sizeof(int32) + PayloadSize, Available - PayloadSize);
    return true;
}

void StoreBakeRecord(const FString& Key, const FString& Owner, const TArray<uint8>& Built, const TArray<uint8>& Source)
{
    FBufferArchive Output;
    int32 PayloadSize = Built.Num();
    Output << PayloadSize;
    Output.Append(Built);
    Output.Append(Source);
    GetDerivedDataCacheRef().Put(*Key, Output, Owner, true);
}

bool SameIndexedFaces(const UCSMesh::FSurfaceSimulation& A, const UCSMesh::FSurfaceSimulation& B)
{
    if (A.Rest.Num()!=B.Rest.Num() || A.Triangles.Num()!=B.Triangles.Num()) return false;
    if (A.Rest!=B.Rest)
    {
        // A pure permutation can preserve every edge of a symmetric mesh.
        TMap<FVector3f,int32> Positions;
        for (auto P:A.Rest) ++Positions.FindOrAdd(P);
        bool bPermutation=true;
        for (auto P:B.Rest)
        {
            auto* N=Positions.Find(P);
            if (!N || *N==0) { bPermutation=false; break; }
            --*N;
        }
        if (bPermutation) return false;
    }
    auto Canonical=[](FIntVector T)
    {
        if (T.X>T.Y) Swap(T.X,T.Y);
        if (T.Y>T.Z) Swap(T.Y,T.Z);
        if (T.X>T.Y) Swap(T.X,T.Y);
        return T;
    };
    TSet<FIntVector> Faces;
    for (auto T:A.Triangles) Faces.Add(Canonical(T));
    for (auto T:B.Triangles) if (!Faces.Remove(Canonical(T))) return false;
    return Faces.IsEmpty();
}

FString RemapPaint(const UCSMesh::FSurfaceSimulation& Old, const UCSMesh::FSurfaceSimulation& New,
    TMap<int32,uint8>& Edits)
{
    // Categorical channels: sample the nearest old vertex inside its local one-ring radius.
    // Equidistant donors with conflicting authored values leave the destination at the new source default.
    TArray<float> Reach;
    Reach.Init(0,Old.Rest.Num());
    for (const auto& F : Old.Triangles)
        for (int K=0; K<3; ++K)
        {
            int32 A=F[K], B=F[(K+1)%3];
            float D=FVector3f::DistSquared(Old.Rest[A],Old.Rest[B]);
            Reach[A]=FMath::Max(Reach[A],D);
            Reach[B]=FMath::Max(Reach[B],D);
        }
    FBox3f Bounds(ForceInit);
    TArray<int32> Sorted;
    float MaxRadiusSquared=0;
    for (int32 I=0; I<Old.Rest.Num(); ++I)
    {
        Bounds+=Old.Rest[I];
        Sorted.Add(I);
        MaxRadiusSquared=FMath::Max(MaxRadiusSquared,Reach[I]);
    }
    const FVector3f Span=Bounds.GetSize();
    const int Axis=Span.X>=Span.Y && Span.X>=Span.Z ? 0 : (Span.Y>=Span.Z ? 1 : 2);
    const float MaxRadius=FMath::Sqrt(MaxRadiusSquared)+UE_KINDA_SMALL_NUMBER;
    auto Coord=[&](int I){ return Old.Rest[I][Axis]; };
    Sorted.Sort([&](int L,int R){ return Coord(L)<Coord(R); });
    TMap<int32,uint8> Mapped;
    TSet<int32> Used;
    int32 Ambiguous=0;
    for (int32 J=0; J<New.Rest.Num() && !Edits.IsEmpty(); ++J)
    {
        float Best=MAX_flt;
        TArray<int32,TInlineAllocator<4>> Ties;
        const float X=New.Rest[J][Axis];
        const int32 Begin=Algo::LowerBoundBy(Sorted,X-MaxRadius,Coord);
        const int32 End=Algo::UpperBoundBy(Sorted,X+MaxRadius,Coord);
        for (int32 K=Begin; K<End; ++K)
        {
            const int32 I=Sorted[K];
            const float D=FVector3f::DistSquared(New.Rest[J],Old.Rest[I]);
            if (D<Best-UE_KINDA_SMALL_NUMBER) Ties.Reset();
            Best=FMath::Min(Best,D);
            if (D<=Best+UE_KINDA_SMALL_NUMBER) Ties.Add(I);
        }
        Ties.RemoveAll([&](int I){return FVector3f::DistSquared(New.Rest[J],Old.Rest[I])>Best+UE_KINDA_SMALL_NUMBER;});
        if (Ties.IsEmpty()) continue;
        uint8 Op=Edits.FindRef(Ties[0]);
        bool bConflict=false;
        for (int32 I:Ties) bConflict |= Edits.FindRef(I)!=Op;
        if (bConflict) { ++Ambiguous; continue; }
        if (!Op) continue;
        bool bInRange=false;
        for (int32 I:Ties)
            if (Best<=Reach[I]) { Used.Add(I); bInRange=true; }
        if (bInRange) Mapped.Add(J,Op);
    }
    const FString Summary=FString::Printf(TEXT("拓扑变化：%d → %d 点，%d → %d 面。旧绘制 %d 点，覆盖新点 %d，未匹配旧点 %d，冲突新点 %d。未匹配区域采用新来源。"),
        Old.Rest.Num(),New.Rest.Num(),Old.Triangles.Num(),New.Triangles.Num(),Edits.Num(),Mapped.Num(),Edits.Num()-Used.Num(),Ambiguous);
    Edits=MoveTemp(Mapped);
    return Summary;
}

FString FileDigest(const FString& Path)
{
    if (!FPaths::FileExists(Path)) return Missing;
    TArray<uint8> Data;
    return FFileHelper::LoadFileToArray(Data, *Path) ? Digest(Data) : FString();
}

FString CheckSources(const TMap<FString, FString>& Sources)
{
    if (Sources.IsEmpty()) return TEXT("missing source dependency manifest");
    for (const auto& Entry : Sources)
    {
        const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Entry.Key);
        if (FileDigest(Path) != Entry.Value) return TEXT("source dependency changed: ") + Entry.Key;
    }
    return {};
}

void HashPrebuildDependencies(FCbFieldViewIterator Paths, UE::Cook::FCookDependencyContext& Context)
{
    const int32 Versions[] = {UUCSMeshPrebuild::CurrentFormat, UUCSMeshPrebuild::CurrentBuilder, UUCSMeshPrebuild::CurrentRuntimeSource};
    Context.Update(Versions, sizeof(Versions));
    for (; Paths; ++Paths)
    {
        const FString Path(Paths.AsString());
        const FString Hash = FileDigest(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Path));
        if (Hash.IsEmpty()) { Context.LogError(TEXT("Unreadable UCS build source: ") + Path); return; }
        Context.Update(*Hash, Hash.Len() * sizeof(TCHAR));
    }
}
UE_COOK_DEPENDENCY_FUNCTION(UCSMeshPrebuildDependencies, HashPrebuildDependencies);
#endif
}

void UUCSMeshPrebuild::PostLoad()
{
    Super::PostLoad();
    if (SharedColliders)
    {
        StaticColliderAssets.AddUnique(SharedColliders);
        SharedColliders = nullptr;
    }
}

FString UUCSMeshPrebuild::ResolveEquipmentColliders(USkeletalMesh* Mesh, TArray<int32>& Bones, TArray<FUCSGarmentCollider>* Resolved) const
{
    TArray<FUCSGarmentCollider> Shapes;
    TArray<FUCSBoneCollider> Shared;
    if (!UUCSStaticColliders::ReadAssets(StaticColliderAssets, Shared, SharedColliders))
        Shapes = EquipmentColliders;
    else if (!Mesh)
        return TEXT("静态碰撞体缺少目标网格");
    else
    {
        const auto& Skeleton = Mesh->GetRefSkeleton();
        TArray<FName> Paths;
        UUCSGarmentRig::GetBonePaths(Skeleton, Paths);
        for (const auto& C : Shared)
        {
            const int32 Bone = Skeleton.FindRawBoneIndex(C.Bone.BoneName);
            if (!Paths.IsValidIndex(Bone)) return TEXT("静态碰撞体缺少绑定骨骼：") + C.Bone.BoneName.ToString();
            auto& Shape = Shapes.AddDefaulted_GetRef();
            Shape.BonePath = Paths[Bone].ToString();
            Shape.Start = C.Offset;
            Shape.End = C.Offset + C.Axis;
            Shape.StartRadius = C.Radius;
            Shape.EndRadius = C.EndRadius;
        }
    }
    const FString Error = ResolveColliders(Mesh, Shapes, Bones);
    if (Error.IsEmpty() && Resolved) *Resolved = MoveTemp(Shapes);
    return Error;
}

FString UUCSMeshPrebuild::ResolveColliders(USkeletalMesh* Mesh, TConstArrayView<FUCSGarmentCollider> Shapes, TArray<int32>& Bones)
{
    Bones.Reset();
    if (Shapes.IsEmpty()) return {};
    if (!Mesh) return TEXT("Missing mesh for equipment colliders");
    TArray<FName> Paths;
    UUCSGarmentRig::GetBonePaths(Mesh->GetRefSkeleton(), Paths);
    for (const auto& Shape : Shapes)
    {
        const int32 Bone = Paths.IndexOfByKey(FName(*Shape.BonePath));
        if (Bone == INDEX_NONE) return TEXT("Unknown equipment collider bone path: ") + Shape.BonePath;
        if (Shape.Start.ContainsNaN() || Shape.End.ContainsNaN() || Shape.LocalRotation.ContainsNaN() || !FMath::IsFinite(Shape.CapsuleLength) || !FMath::IsFinite(Shape.StartRadius) ||
            !FMath::IsFinite(Shape.EndRadius) || Shape.StartRadius < 0 || Shape.EndRadius < 0 ||
            FMath::Max(Shape.StartRadius, Shape.EndRadius) <= 0) return TEXT("Invalid equipment collider at ") + Shape.BonePath;
        Bones.Add(Bone);
    }
    return {};
}

FString UUCSMeshPrebuild::GetMeshSignature(USkeletalMesh* Mesh) { return MeshSignature(Mesh); }

FString UUCSMeshPrebuild::CheckCompatibility(USkeletalMesh* Mesh) const
{
    if (FormatVersion != CurrentFormat) return TEXT("unsupported prebuild format version");
    if (BuilderVersion != CurrentBuilder) return TEXT("stale prebuild builder version");
    if (Payload.IsEmpty() || Digest(Payload) != PayloadHash) return TEXT("prebuild payload checksum mismatch");
    return CheckTarget(Mesh);
}

FString UUCSMeshPrebuild::CheckRuntimeSource(USkeletalMesh* Mesh) const
{
    if (RuntimeSource.IsEmpty()) return TEXT("no retained CPU garment source; bake with Keep Runtime Source enabled");
    const FString Error = CheckSourceBytes();
    return Error.IsEmpty() ? CheckTarget(Mesh) : Error;
}

FString UUCSMeshPrebuild::CheckSourceBytes() const
{
    if (RuntimeSource.IsEmpty() && RuntimeSourceVersion == 0 && RuntimeSourceHash.IsEmpty()) return {};
    if (RuntimeSource.IsEmpty() || RuntimeSourceVersion != CurrentRuntimeSource || Digest(RuntimeSource) != RuntimeSourceHash)
        return TEXT("invalid runtime source version or checksum");
    return {};
}

FString UUCSMeshPrebuild::CheckTarget(USkeletalMesh* Mesh) const
{
    if (!Mesh || FSoftObjectPath(Mesh) != TargetMesh.ToSoftObjectPath()) return TEXT("target skeletal mesh mismatch");
    const FString Actual = MeshSignature(Mesh, LODSignature.StartsWith(CookedSignaturePrefix));
    if (Actual.IsEmpty()) return TEXT("LOD0 CPU geometry unavailable");
    if (Actual != LODSignature) return TEXT("LOD0 geometry signature mismatch");
#if WITH_EDITOR
    if (!IsNativeGarment() && (IsRunningCookCommandlet() || !GetPackage()->HasAnyPackageFlags(PKG_Cooked)))
        return CheckSources(SourceHashes);
#endif
    return {};
}

void UUCSMeshPrebuild::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
#if WITH_EDITOR
    auto* Context = Ar.GetArchiveState().GetSavePackageSerializeContext();
    if (!Context || !Context->IsHarvestingCookDependencies() || HasAnyFlags(RF_ClassDefaultObject)) return;
    TArray<FString> Paths;
    SourceHashes.GetKeys(Paths);
    Paths.Sort();
    if (!Paths.IsEmpty())
    {
        FCbWriter Writer;
        for (const FString& Path : Paths) Writer.AddString(Path);
        FCbFieldIterator Args = Writer.Save();
        Context->AddCookSaveDependency(UE::Cook::FCookDependency::Function(
            UE_COOK_DEPENDENCY_FUNCTION_CALL(UCSMeshPrebuildDependencies), MoveTemp(Args)));
    }
    if (!TargetMesh.IsNull())
        Context->AddCookSaveDependency(UE::Cook::FCookDependency::TransitiveBuild(TargetMesh.ToSoftObjectPath().GetLongPackageFName()));
#endif
}

#if WITH_EDITOR
bool UUCSMeshPrebuild::Bake(USkeletalMeshComponent* Component, const FString& InputFile, const FString& AssetBase)
{
    if (IsNativeGarment())
        return Component && Component->GetSkeletalMeshAsset() == TargetMesh.LoadSynchronous() &&
            InputFile.IsEmpty() && AssetBase.IsEmpty() && SetSimplification(NativeSimplification).IsEmpty();
    const FString Error = BakeWithPaint(Component, InputFile, AssetBase, ProxyPaint, PaintedTopology);
    if (!Error.IsEmpty()) UE_LOG(LogTemp, Warning, TEXT("UCS bake %s: %s"), *GetName(), *Error);
    return Error.IsEmpty();
}

FString UUCSMeshPrebuild::ReadProxy(TArray<FVector3f>& Points, TArray<FIntVector>& Faces, TArray<uint8>& Attributes,
    FUCSProxyDiagnostics* Diagnostics) const
{
    auto* Mesh = TargetMesh.LoadSynchronous();
    FString Error = CheckCompatibility(Mesh);
    if (!Error.IsEmpty()) return Error;
    FUCSGarmentBuild Build;
    TArray<uint8> Bytes = Payload;
    if (!DecodeProxy(Bytes, Mesh, Build)) return TEXT("Unreadable proxy geometry");
    if (Diagnostics)
    {
        Diagnostics->RestNormals = Build.Simulation.GetRestNormals();
        Diagnostics->InertiaCenter = Build.Simulation.GetRestCenter();
    }
    Points = MoveTemp(Build.Simulation.Rest);
    Faces = MoveTemp(Build.Simulation.Triangles);
    Attributes = MoveTemp(Build.Simulation.PaintAttributes);
    return {};
}

bool UUCSMeshPrebuild::GetSourcePaths(FString& Input, FString& Base) const
{
    Input.Reset();
    Base.Reset();
    auto Full = [](const FString& P){ return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(),P); };
    if (!ImportInputPath.IsEmpty())
    {
        Input = Full(ImportInputPath);
        if (!ImportBasePath.IsEmpty()) Base = Full(ImportBasePath);
    }
    else
    {
        // Migrate manifests from assets baked before explicit entry paths were recorded.
        for (const auto& Pair : SourceHashes)
        {
            if (Pair.Key.EndsWith(TEXT(".selection"))) Base = Full(Pair.Key.LeftChop(10));
            else if (!Pair.Key.EndsWith(TEXT(".map")) && !Pair.Key.EndsWith(TEXT(".source")) && !Pair.Key.EndsWith(TEXT(".bind")) &&
                     !Pair.Key.EndsWith(TEXT(".bindskin")))
                Input = Full(Pair.Key);
        }
    }
    return !Input.IsEmpty();
}

void UUCSMeshPrebuild::CancelRemap()
{
    PendingRemap.Reset();
    ReplacementInput.Reset();
    ReimportMessage.Reset();
}

void UUCSMeshPrebuild::OnTargetReimported(USkeletalMesh* Mesh)
{
    if (!Mesh || FSoftObjectPath(Mesh)!=TargetMesh.ToSoftObjectPath()) return;
    CancelRemap();
    ++InspectionRevision;
    if (IsNativeGarment())
    {
        ReimportMessage = CheckTarget(Mesh).IsEmpty() ? TEXT("目标网格已重新核对") :
            TEXT("LOD0 几何已变化，请重新选择服装分段并创建资产");
        return;
    }
    ReimportMessage=TEXT("目标骨骼网格已重导入。请核对 LOD0 绑定输入，然后重导入服装来源。");
}

EUCSReimportResult UUCSMeshPrebuild::ReimportSources(bool bConfirm, bool bUseSourcePaint)
{
    FString Input, Base;
    const FString Confirmed = bConfirm ? PendingRemap : FString();
    PendingRemap.Reset();
    ReimportMessage.Reset();
    ++InspectionRevision;
    if ((bConfirm || bUseSourcePaint) && Confirmed.IsEmpty())
    {
        ReimportMessage=TEXT("没有有效的映射预览，请先重新检查来源");
        return EUCSReimportResult::Failed;
    }
    if (GetSourcePaths(Input,Base))
    {
        if (!ReplacementInput.IsEmpty())
        {
            Input=FPaths::ConvertRelativePathToFull(ReplacementInput);
            const FString SiblingBase=FPaths::GetBaseFilename(Input,false);
            if (FPaths::FileExists(SiblingBase+TEXT(".selection"))) Base=SiblingBase;
        }
        auto* Component = NewObject<USkeletalMeshComponent>();
        Component->SetSkeletalMeshAsset(TargetMesh.LoadSynchronous());
        FString Error = BakeWithPaint(Component,Input,Base,ProxyPaint,PaintedTopology,true,Confirmed,bUseSourcePaint);
        if (Error.IsEmpty()) { ReplacementInput.Reset(); return EUCSReimportResult::Applied; }
        ReimportMessage = MoveTemp(Error);
    }
    else ReimportMessage = TEXT("缺少重导入的来源清单");
    return HasPendingRemap() ? EUCSReimportResult::NeedsConfirmation : EUCSReimportResult::Failed;
}

FString UUCSMeshPrebuild::DescribeSources() const
{
    TArray<FString> Paths;
    SourceHashes.GetKeys(Paths);
    Paths.Sort();
    for (auto& Path : Paths)
    {
        const FString Actual=FileDigest(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(),Path));
        const FString& Stored=SourceHashes.FindChecked(Path);
        Path+= Actual!=Stored ? TEXT("  [已更改或缺失]") : Stored==Missing ? TEXT("  [可选，未提供]") : TEXT("  [匹配]");
    }
    FString Error = CheckCompatibility(TargetMesh.LoadSynchronous());
    if (Error.IsEmpty()) Error=CheckSourceBytes();
    TArray<int32> Bones;
    if (Error.IsEmpty()) Error=ResolveEquipmentColliders(TargetMesh.Get(),Bones);
    if (IsNativeGarment())
        return FString::Printf(TEXT("%s\n%s · 来源点 %d · 三角形 %d\n%s"),
            Error.IsEmpty() ? TEXT("资产校验通过") : *Error,
            *(NativePartName.IsNone() ? FString::Printf(TEXT("UE LOD0 分段 %d"),NativeSection) : TEXT("FBX 网格 ")+NativePartName.ToString()), NativeVertices.Num(),
            NativeTriangles.Num(), *TargetMesh.ToString());
    return (Error.IsEmpty()?FString(TEXT("资产校验通过\n")):TEXT("资产校验失败：")+Error+TEXT("\n")) +
        FString::Printf(TEXT("目标：%s\n格式 %d · 构建器 %d · 绘制覆盖 %d 点\n来源：\n%s"),
        *TargetMesh.ToString(),FormatVersion,BuilderVersion,ProxyPaint.Num(),*FString::Join(Paths,TEXT("\n")));
}

FString UUCSMeshPrebuild::PaintProxy(const FString& Revision, TConstArrayView<uint8> Before, TConstArrayView<uint8> After)
{
    if (Revision != PayloadHash) return TEXT("Asset changed; refresh the preview and retry");
    TArray<FVector3f> Points;
    TArray<FIntVector> Faces;
    TArray<uint8> Current;
    FString Error = ReadProxy(Points, Faces, Current);
    if (!Error.IsEmpty()) return Error;
    if (!Algo::Compare(Before, Current) || After.Num() != Before.Num()) return TEXT("Stale paint stroke");
    auto Edits = ProxyPaint;
    for (int32 I = 0; I < After.Num(); ++I)
    {
        const uint8 Delta = Before[I] ^ After[I];
        if (!Delta) continue;
        if ((Delta & ~11) || (After[I] & 3) == 3) return TEXT("Invalid paint attribute");
        uint8& Op = Edits.FindOrAdd(I);
        if (Delta & 3) Op = (Op & ~3) | 4 | (After[I] & 3);
        if (Delta & 8) Op = (Op & ~8) | 16 | (After[I] & 8);
    }
    if (Algo::Compare(Before, After)) return {};
    FString Input, Base;
    if (!GetSourcePaths(Input,Base)) return TEXT("Missing paint source manifest");
    auto* Component = NewObject<USkeletalMeshComponent>();
    Component->SetSkeletalMeshAsset(TargetMesh.Get());
    return BakeWithPaint(Component, Input, Base, MoveTemp(Edits), TopologyHash(Points, Faces));
}

FString UUCSMeshPrebuild::BakeWithPaint(USkeletalMeshComponent* Component, const FString& InputFile, const FString& AssetBase,
    TMap<int32, uint8> Edits, const FString& ExpectedTopology, bool bReimport, const FString& Confirmed, bool bUseSourcePaint)
{
    USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
    const FString Signature = MeshSignature(Mesh);
    if (Signature.IsEmpty()) return TEXT("LOD0 CPU geometry unavailable");
    if (AssetBase.IsEmpty()) return TEXT("缺少布料资产基础路径");
    const FString Base = AssetBase;
    const FString OptionalRest = Base + TEXT(".source");
    const FString OptionalSkin = Base + TEXT(".bindskin");
    TArray<FString> Files = {InputFile.IsEmpty() ? Base + TEXT(".inputs") : InputFile, Base + TEXT(".bind"),
        Base + TEXT(".map"), OptionalRest, Base + TEXT(".selection"), OptionalSkin};
    FBufferArchive KeyBytes;
    int32 Format = CurrentFormat, BuilderVersionKey = CurrentBuilder, SourceVersion = CurrentRuntimeSource;
    bool bDefault = AssetBase.IsEmpty();
    FString MeshKey = Signature;
    KeyBytes << Format << BuilderVersionKey << SourceVersion << bDefault << bKeepRuntimeSource << MeshKey;
    TMap<FString, FString> Expected;
    for (const FString& File : Files)
    {
        FString Path = FPaths::ConvertRelativePathToFull(File);
        FString Hash = FileDigest(Path);
        KeyBytes << Hash;
        if (Hash.IsEmpty() || (Hash == Missing && File != OptionalRest && File != OptionalSkin)) return TEXT("Missing build source: ") + Path;
        FPaths::MakePathRelativeTo(Path, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
        Expected.Add(Path, Hash);
    }
    TArray<uint8> Built, Source;
    const FString Key = TEXT("UCSGarment_1_") + Digest(KeyBytes);
    bool bHit = LoadBakeRecord(Key, GetPathName(), bKeepRuntimeSource, Built, Source);
    if (!bHit)
    {
        auto* Builder = NewObject<UUCSNativeMeshPlayer>();
        if (!Builder->BuildNative(Component, InputFile, {}, AssetBase, nullptr, &Built, bKeepRuntimeSource ? &Source : nullptr))
            return TEXT("无法构建来源：请核对输入格式、LOD0 顶点映射及绑定几何。输入：")+Files[0]+TEXT("；绑定：")+Files[1]+TEXT("；映射：")+Files[2];
    }
    if (!CheckSources(Expected).IsEmpty() || Signature != MeshSignature(Mesh)) return TEXT("Build dependencies changed");
    if (!bHit) StoreBakeRecord(Key, GetPathName(), Built, Source);
    FString Topology, ProductKey = Key;
    if (bReimport || !Edits.IsEmpty())
    {
        FUCSGarmentBuild BaseBuild;
        if (!DecodeProxy(Built, Mesh, BaseBuild)) return TEXT("Unreadable base proxy");
        auto& Sim = BaseBuild.Simulation;
        Topology = TopologyHash(Sim.Rest, Sim.Triangles);
        if (bReimport)
        {
            if (Payload.IsEmpty() || FormatVersion!=CurrentFormat || Digest(Payload)!=PayloadHash)
                return TEXT("无法读取旧代理以安全重导入");
            // The old target may have a different LOD0 vertex count after a mesh re-import.
            FUCSGarmentBuild Old;
            const int64 Offset=FUCSGarmentBuild::ReadHeader(Payload,Old.Settings);
            if (Offset<0) return TEXT("旧代理头无效");
            FMemoryReader Reader(Payload,true);
            Reader.Seek(Offset);
            int32 OldRenderCount=0;
            Reader << OldRenderCount;
            if (Reader.IsError() || OldRenderCount<=0 || !Old.Prepare(Payload,Offset,false,OldRenderCount))
                return TEXT("旧代理数据无效");
            if (!Edits.IsEmpty() && ExpectedTopology!=TopologyHash(Old.Simulation.Rest,Old.Simulation.Triangles))
                return TEXT("旧绘制与旧代理不匹配");
            if (!SameIndexedFaces(Old.Simulation,Sim))
            {
                ReimportMessage=RemapPaint(Old.Simulation,Sim,Edits);
                const FString Ticket=PayloadHash+Key+Topology;
                if (Confirmed!=Ticket)
                {
                    PendingRemap=Ticket;
                    return ReimportMessage+TEXT(" 可接受映射、采用来源绘制或取消。");
                }
                // Keep the review actionable if the transferred anchors cannot produce a valid solver.
                PendingRemap=Ticket;
                if (bUseSourcePaint)
                {
                    Edits.Reset();
                    ReimportMessage=TEXT("拓扑已变化；已明确选择采用新来源的全部绘制。");
                }
            }
            else
            {
                if (!Confirmed.IsEmpty()) return TEXT("来源已更新，请重新检查");
                ReimportMessage=FString::Printf(TEXT("同拓扑：%d 个点按原索引保留，%d 个绘制覆盖。"),Sim.Rest.Num(),Edits.Num());
            }
        }
        else if (Topology != ExpectedTopology) return TEXT("Proxy topology changed; paint needs remapping");
        auto Attributes = Sim.PaintAttributes;
        for (auto It = Edits.CreateIterator(); It; ++It)
        {
            if (!Attributes.IsValidIndex(It.Key())) return TEXT("Paint vertex outside proxy");
            uint8& A = Attributes[It.Key()];
            uint8& Op = It.Value();
            if (!bReimport)
            {
                const uint8 Changed=Op^ProxyPaint.FindRef(It.Key());
                if ((Changed & 7) && (A & 3) == (Op & 3)) Op &= ~7;
                if ((Changed & 24) && (A & 8) == (Op & 8)) Op &= ~24;
            }
            if (Op & 4) A = (A & ~3) | (Op & 3);
            if (Op & 16) A = (A & ~8) | (Op & 8);
            if (!Op) It.RemoveCurrent();
        }
        if (!Edits.IsEmpty())
        {
            ProductKey += TEXT("_Paint1_") + Digest(Attributes);
            bHit = LoadBakeRecord(ProductKey, GetPathName(), bKeepRuntimeSource, Built, Source);
            if (!bHit)
            {
                TArray<uint8> Input;
                if (!MakePaintInput(Built, BaseBuild, Attributes, Input)) return TEXT("Unreadable source paint table");
                Built.Reset();
                Source.Reset();
                auto* Builder = NewObject<UUCSNativeMeshPlayer>();
                if (!Builder->BuildNative(Component, InputFile, {}, AssetBase, nullptr, &Built,
                        bKeepRuntimeSource ? &Source : nullptr, &Input) || Builder->Simulation.PaintAttributes != Attributes)
                    return TEXT("Stroke cannot build this proxy; check anchors and coincident vertices");
            }
        }
    }
    if ((bReimport || !Edits.IsEmpty()) && (!CheckSources(Expected).IsEmpty() || Signature != MeshSignature(Mesh)))
        return TEXT("Build dependencies changed");
    if (!bHit && !Edits.IsEmpty()) StoreBakeRecord(ProductKey, GetPathName(), Built, Source);
    UE_LOG(LogTemp, Display, TEXT("UCS garment bake DDC %s %s"), bHit ? TEXT("hit") : TEXT("miss"), *ProductKey);
    Modify();
    PendingRemap.Reset();
    ProxyPaint = MoveTemp(Edits);
    PaintedTopology = ProxyPaint.IsEmpty() ? FString() : Topology;
    bLastBakeCacheHit = bHit;
    FormatVersion = CurrentFormat;
    BuilderVersion = CurrentBuilder;
    TargetMesh = Mesh;
    LODSignature = Signature;
    auto Relative = [](const FString& File)
    {
        FString Path = FPaths::ConvertRelativePathToFull(File);
        FPaths::MakePathRelativeTo(Path,*FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
        return Path;
    };
    ImportInputPath = Relative(Files[0]);
    ImportBasePath = AssetBase.IsEmpty() ? FString() : Relative(AssetBase);
    SourceHashes = MoveTemp(Expected);
    PayloadHash = Digest(Built);
    Payload = MoveTemp(Built);
    RuntimeSourceVersion = Source.IsEmpty() ? 0 : CurrentRuntimeSource;
    RuntimeSourceHash = Source.IsEmpty() ? FString() : Digest(Source);
    RuntimeSource = MoveTemp(Source);
    MarkPackageDirty();
    return {};
}

EDataValidationResult UUCSMeshPrebuild::IsDataValid(FDataValidationContext& Context) const
{
    const EDataValidationResult ParentResult = Super::IsDataValid(Context);
    FString Error = CheckCompatibility(TargetMesh.LoadSynchronous());
    if (Error.IsEmpty()) Error = CheckSourceBytes();
    TArray<int32> Bones;
    if (Error.IsEmpty()) Error = ResolveEquipmentColliders(TargetMesh.Get(), Bones);
    if (Error.IsEmpty() && ParentResult != EDataValidationResult::Invalid) return EDataValidationResult::Valid;
    if (!Error.IsEmpty()) Context.AddError(FText::FromString(Error));
    return EDataValidationResult::Invalid;
}

void UUCSMeshPrebuild::PreSave(FObjectPreSaveContext SaveContext)
{
    Super::PreSave(SaveContext);
    if (SaveContext.IsCooking() && !HasAnyFlags(RF_ClassDefaultObject))
    {
        FString Error = CheckCompatibility(TargetMesh.LoadSynchronous());
        if (Error.IsEmpty()) Error = CheckSourceBytes();
        TArray<int32> Bones;
        if (Error.IsEmpty()) Error = ResolveEquipmentColliders(TargetMesh.Get(), Bones);
        if (!Error.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("UCS cannot cook %s: %s"), *GetPathName(), *Error);
        }
        else if (!LODSignature.StartsWith(CookedSignaturePrefix))
            LODSignature = MeshSignature(TargetMesh.Get(), true);
    }
}
#endif
