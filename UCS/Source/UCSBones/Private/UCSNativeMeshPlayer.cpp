// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSNativeMeshPlayer.h"
#include "Algo/BinarySearch.h"
#include "UCSMeshPreset.h"
#include "UCSMeshPrebuild.h"
#include "UCSGarmentBuild.h"
#include "UCSGarmentCache.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Serialization/BufferArchive.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UCSLOD0Deformer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Serialization/MemoryReader.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr int32 Frames = 153;
bool IsContactProfile()
{
    static const bool Enabled = FParse::Param(FCommandLine::Get(), TEXT("UCSContactProfile"));
    return Enabled;
}
FVector3f ToAsset(const FVector3f& V) { return FVector3f(-V.Y, V.X, V.Z); }
void ReadVector(FArchive& Ar, FVector3f& V) { Ar << V.X << V.Y << V.Z; }
}

bool UUCSNativeMeshPlayer::OpenMesh(USkeletalMeshComponent* Component, const FString& AssetBase)
{
    if (!Component || Rig || !Component->GetSkeletalMeshAsset()) return false;
    auto* Mesh = Cast<USkeletalMesh>(Component->GetSkinnedAsset());
    if (!Mesh->GetResourceForRendering() || Mesh->GetResourceForRendering()->LODRenderData.IsEmpty()) return false;
    auto& Lod = Mesh->GetResourceForRendering()->LODRenderData[0];
    auto& Vert = Lod.StaticVertexBuffers;
    if (AssetBase.IsEmpty()) return false;
    TArray<uint8> Map;
    const FString MapPath = AssetBase + TEXT(".map");
    if (!FFileHelper::LoadFileToArray(Map, *MapPath) || Map.Num() < 8) return false;
    FMemoryReader MapReader(Map);
    int32 Total = 0, Count = 0;
    MapReader << Total << Count;
    if (Total != Lod.GetNumVertices() || Count <= 0 || Count > Total || Map.Num() != 8 + 40LL * Count) return false;
    SourceIndex.Init(INDEX_NONE, Total);
    TBitArray<> Used(false, Count);
    for (int32 I = 0; I < Count; ++I)
    {
        int32 Dst, Src;
        FVector3f P, N;
        FVector2f UV;
        MapReader << Dst << Src;
        ReadVector(MapReader, P);
        MapReader << UV.X << UV.Y;
        ReadVector(MapReader, N);
        if (!SourceIndex.IsValidIndex(Dst) || !Used.IsValidIndex(Src) || SourceIndex[Dst] != INDEX_NONE ||
            Vert.PositionVertexBuffer.VertexPosition(Dst) != P || Vert.StaticMeshVertexBuffer.GetVertexUV(Dst, 0) != UV ||
            FVector3f(Vert.StaticMeshVertexBuffer.VertexTangentZ(Dst)) != N) return false;
        Used[Src] = true;
        SourceIndex[Dst] = Src;
    }
    Sources = Used.CountSetBits();
    if (Used.Find(false) != INDEX_NONE && Used.Find(false) != Sources) return false;
    Rig=Component;
    SourceMesh=Mesh;
    return true;
}

bool UUCSNativeMeshPlayer::LoadLODMapping(int32 LOD, const FString& File)
{
    LODMappings.Remove(LOD);
    if (LOD <= 0 || !IsValid(Rig) || Rig->GetSkinnedAsset() != SourceMesh ||
        !SourceMesh->GetResourceForRendering()->LODRenderData.IsValidIndex(LOD) || RestSurface().IsEmpty()) return false;
    const auto& Mesh=SourceMesh->GetResourceForRendering()->LODRenderData[LOD];
    const auto& Vert=Mesh.StaticVertexBuffers;
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes,*File) || Bytes.Num()<20) return false;
    FMemoryReader In(Bytes);
    int32 Magic, Total, Count, NumSource;
    uint32 IndexCRC;
    In << Magic << Total << NumSource << Count << IndexCRC;
    if (Magic!=0x31444f4c || Total!=Mesh.GetNumVertices() || NumSource!=Sources || Count<=0 || Count>Total ||
        Bytes.Num()!=20+60LL*Count) return false;
    const auto* Indices=Mesh.MultiSizeIndexContainer.GetIndexBuffer();
    if (!Indices) return false;
    TArray<uint32> Canonical;
    Canonical.Reserve(Indices->Num());
    for (int I=0; I<Indices->Num(); ++I) Canonical.Add(Indices->Get(I));
    if (FCrc::MemCrc32(Canonical.GetData(),Canonical.Num()*sizeof(uint32))!=IndexCRC) return false;
    TArray<FLODSample> Rows;
    int32 Previous=INDEX_NONE;
    for (int I=0; I<Count; ++I)
    {
        FLODSample Row;
        FVector3f P,N;
        FVector2f UV;
        In << Row.Target << Row.Source.X << Row.Source.Y << Row.Source.Z;
        ReadVector(In,Row.Weights);
        ReadVector(In,P);
        In << UV.X << UV.Y;
        ReadVector(In,N);
        if (Row.Target<=Previous || Row.Target>=Total || Row.Weights.ContainsNaN() || Row.Weights.GetMin()<0 ||
            !FMath::IsNearlyEqual(Row.Weights.X+Row.Weights.Y+Row.Weights.Z,1.f,1.e-4f)) return false;
        for (int K=0; K<3; ++K) if (!RestSurface().IsValidIndex(Row.Source[K])) return false;
        if (Vert.PositionVertexBuffer.VertexPosition(Row.Target)!=P || Vert.StaticMeshVertexBuffer.GetVertexUV(Row.Target,0)!=UV ||
            FVector3f(Vert.StaticMeshVertexBuffer.VertexTangentZ(Row.Target))!=N) return false;
        Previous=Row.Target;
        Rows.Add(Row);
    }
    LODMappings.Add(LOD,MoveTemp(Rows));
    return true;
}

bool UUCSNativeMeshPlayer::UploadSurface(float Yaw,bool bAllSkirtVertices,bool bIsolateSkirt,bool bAssetAxes,
    const TArray<FVector3f>& Positions,const TArray<FVector3f>& Normals, FVector3f Translation, bool bDriveFixture)
{
    const bool bSynchronousCapture = bDriveFixture && !bUseSceneUpload;
    // Root-only reference turn. The component transform drives the animated (fixed) vertices.
    const FQuat4f Turn(FVector3f::UpVector, FMath::DegreesToRadians(Yaw));
    if (bDriveFixture)
    {
        if (!Translation.IsZero() || MotionName == TEXT("move") || MotionName == TEXT("jumpMove") || MotionName == TEXT("anchor"))
            Rig->SetRelativeLocation(InitialRigLocation + FVector(Translation));
        Rig->SetRelativeRotation(FRotator(0, Yaw, 0));
        Rig->UpdateLODStatus();
    }
    const int32 LOD = Rig->GetPredictedLODLevel();
    if (!IsValid(SourceMesh) || !SourceMesh->GetResourceForRendering()) return false;
    auto& AllLODs = SourceMesh->GetResourceForRendering()->LODRenderData;
    const auto* LowerMap = LODMappings.Find(LOD);
    if (!AllLODs.IsValidIndex(LOD) || (LOD > 0 && (!LowerMap || !AnimatedBody.IsEmpty())))
    {
        if (LastMissingLOD != LOD)
        {
            UE_LOG(LogTemp, Warning, TEXT("UCS %s LOD%d has no valid cloth mapping; using animated skinning"), *SourceMesh->GetName(), LOD);
            Rig->SetMeshDeformer(nullptr);
            if (bSynchronousCapture)
            {
                Rig->GetWorld()->SendAllEndOfFrameUpdates();
                FlushRenderingCommands();
            }
        }
        LastMissingLOD = LOD;
        return false;
    }
    if (LastMissingLOD != INDEX_NONE && NativeDeformer)
        Rig->SetMeshDeformer(NativeDeformer);
    LastMissingLOD = INDEX_NONE;
    auto& Lod = AllLODs[LOD];
    auto& Vert = Lod.StaticVertexBuffers;
    const FSkinWeightVertexBuffer* Skin = nullptr;
    TArray<FMatrix44f> BoneMatrices;
    if (!bDriveFixture)
    {
        if (!Rig->GetMeshDeformerInstance() || !Rig->MeshObject) return true;
        Skin = Rig->GetSkinWeightBuffer(LOD);
        if (!Skin || !Skin->GetDataVertexBuffer()->GetWeightData() ||
            (Skin->GetVariableBonesPerVertex() && !Skin->GetLookupVertexBuffer()->GetLookupData())) return false;
        Rig->GetCurrentRefToLocalMatrices(BoneMatrices, LOD);
    }
    auto Frame = MakeShared<FUCSLOD0Frame, ESPMode::ThreadSafe>();
    Frame->LOD = LOD;
    if (bDriveFixture && IsContactProfile())
    {
        Frame->ProfileFrame = GFrameCounter;
        Frame->ProfileParticles = Simulation.Rest.Num() + PartnerSimulation.Rest.Num();
        Frame->ProfileSteps = Simulation.GetCompletedSteps();
    }
    Frame->bRuntimeGarment = !bSynchronousCapture;
    if (FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_VERIFY_GPU_UPLOAD")) == TEXT("1"))
        Frame->VerifiedUpload = MakeShared<bool, ESPMode::ThreadSafe>(false);
    const FString AuditPath=FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_CHANNEL_CSV"));
    if (!AuditPath.IsEmpty() && Frame->VerifiedUpload)
        Frame->Channels=MakeShared<FUCSRenderChannels,ESPMode::ThreadSafe>();
    Frame->Positions.SetNumUninitialized(Lod.GetNumVertices());
    Frame->Tangents.SetNumUninitialized(Lod.GetNumVertices() * 2);
    TBitArray<> Active(false, Sources);
    for (const auto& B : Bindings) Active[B.RenderIndex] = true;
    MaxLocalOffset = 0;
    TArray<int32> BindingBySource;
    if (WriteTangents == 1)
    {
        BindingBySource.Init(INDEX_NONE, Sources);
        for (int J=0; J<Bindings.Num(); ++J) BindingBySource[Bindings[J].RenderIndex]=J;
    }
    auto TangentFor = [&](int S, FVector3f X)
    {
        if (!BindingBySource.IsValidIndex(S) || BindingBySource[S]==INDEX_NONE) return X;
        const auto& Binding=Bindings[BindingBySource[S]];
        FVector3f Blended=FVector3f::ZeroVector;
        for (int J=0; J<Binding.Count; ++J)
        {
            auto& W=Binding.Influences[J];
            const auto& Pose = !bDriveFixture && !GarmentMappingPoses.IsEmpty() ?
                GarmentMappingPoses[W.ProxyIndex] : Simulation.GetProxyPoses()[W.ProxyIndex];
            Blended+=Pose.Rotation.RotateVector(X)*W.Weight;
        }
        return Turn.UnrotateVector(Blended).GetSafeNormal();
    };
    int32 Row = 0, SectionIndex = 0;
    const auto& Mapping = CachedGarment ? CachedGarment->Build->Mapping : SourceIndex;
    if (LOD == 0 && Frame->Positions.Num() != Mapping.Num()) return false;
    for (int32 I = 0; I < Frame->Positions.Num(); ++I)
    {
        int32 S = LOD == 0 ? Mapping[I] : INDEX_NONE;
        auto P = Vert.PositionVertexBuffer.VertexPosition(I);
        const FVector4f BaseZ = Vert.StaticMeshVertexBuffer.VertexTangentZ(I);
        FVector3f Z(BaseZ), X = Vert.StaticMeshVertexBuffer.VertexTangentX(I);
        if(!AnimatedBody.IsEmpty())
        {
            P=AnimatedBody[I];
            Z=FMath::Lerp(Z,ThighDelta.RotateVector(Z),LegWeights[I]).GetSafeNormal();
            X=FMath::Lerp(X,ThighDelta.RotateVector(X),LegWeights[I]).GetSafeNormal();
        }
        if (LowerMap && Row < LowerMap->Num() && (*LowerMap)[Row].Target == I)
        {
            const auto& Entry=(*LowerMap)[Row++];
            FVector3f Delta=FVector3f::ZeroVector, NormalDelta=FVector3f::ZeroVector, Tangent=FVector3f::ZeroVector;
            for (int K=0; K<3; ++K)
            {
                const int Id=Entry.Source[K];
                Delta+=(Turn.UnrotateVector(Positions[Id]-Translation)-RestSurface()[Id])*Entry.Weights[K];
                NormalDelta+=(Turn.UnrotateVector(Normals[Id])-RestNormals()[Id])*Entry.Weights[K];
                if (WriteTangents==1) Tangent+=TangentFor(Id,X)*Entry.Weights[K];
            }
            P+=Delta;
            MaxLocalOffset=FMath::Max(MaxLocalOffset,Delta.Size());
            Z=(Z+NormalDelta).GetSafeNormal();
            if (WriteTangents==1) X=Tangent.GetSafeNormal();
        }
        else if (S != INDEX_NONE && (bAllSkirtVertices || Active[S]))
        {
            P = Turn.UnrotateVector((bAssetAxes ? Positions[S] : ToAsset(Positions[S])) - Translation);
            MaxLocalOffset = FMath::Max(MaxLocalOffset, FVector3f::Dist(P, Vert.PositionVertexBuffer.VertexPosition(I)));
            Z = Turn.UnrotateVector(bAssetAxes ? Normals[S] : ToAsset(Normals[S])).GetSafeNormal();
            if (WriteTangents==1) X=TangentFor(S,X);
            else if (WriteTangents<0) X = FQuat4f::FindBetweenNormals(FVector3f(BaseZ).GetSafeNormal(), Z).RotateVector(X);
        }
        else if (bIsolateSkirt && S == INDEX_NONE) P = FVector3f::ZeroVector;
        if (GarmentRenderWeight < 1.f)
        {
            P = FMath::Lerp(Vert.PositionVertexBuffer.VertexPosition(I), P, GarmentRenderWeight);
            X = FMath::Lerp(FVector3f(Vert.StaticMeshVertexBuffer.VertexTangentX(I)), X, GarmentRenderWeight).GetSafeNormal();
            Z = FMath::Lerp(FVector3f(BaseZ), Z, GarmentRenderWeight).GetSafeNormal();
        }
        if (Skin)
        {
            while (Lod.RenderSections.IsValidIndex(SectionIndex) &&
                uint32(I) >= Lod.RenderSections[SectionIndex].BaseVertexIndex + Lod.RenderSections[SectionIndex].NumVertices)
                ++SectionIndex;
            if (!Lod.RenderSections.IsValidIndex(SectionIndex)) return false;
            const auto& Bones = Lod.RenderSections[SectionIndex].BoneMap;
            uint32 Offset, Count;
            Skin->GetVertexInfluenceOffsetCount(I, Offset, Count);
            FVector3f SkinnedP(0), SkinnedX(0), SkinnedZ(0);
            for (uint32 J = 0; J < Count; ++J)
            {
                const auto* Data = Skin->GetDataVertexBuffer();
                const float Weight = Data->GetBoneWeight(Offset, Count, J) / 65535.f;
                if (Weight == 0) continue;
                const int32 LocalBone = Data->GetBoneIndex(Offset, Count, J);
                if (!Bones.IsValidIndex(LocalBone) || !BoneMatrices.IsValidIndex(Bones[LocalBone])) return false;
                const auto& Matrix = BoneMatrices[Bones[LocalBone]];
                SkinnedP += FVector3f(Matrix.TransformPosition(P)) * Weight;
                SkinnedX += FVector3f(Matrix.TransformVector(X)) * Weight;
                SkinnedZ += FVector3f(Matrix.TransformVector(Z)) * Weight;
            }
            P = SkinnedP;
            X = SkinnedX.GetSafeNormal();
            Z = SkinnedZ.GetSafeNormal();
        }
        Frame->Positions[I] = P;
        Frame->Tangents[2*I] = FPackedRGBA16N(X);
        Frame->Tangents[2*I+1] = FPackedRGBA16N(FVector4f(Z, BaseZ.W));
    }
    MaxLocalOffset *= GarmentRenderWeight;
    if (bSynchronousCapture) Rig->GetWorld()->SendAllEndOfFrameUpdates();
    auto* Instance = Cast<UUCSLOD0Instance>(Rig->GetMeshDeformerInstance());
    if (!Instance || !Rig->MeshObject)
        return false;
    Instance->Frame = Frame;
    Rig->MarkRenderDynamicDataDirty();
    if (!bSynchronousCapture) return true;
    Rig->GetWorld()->SendAllEndOfFrameUpdates();
    // A commandlet can capture many different poses inside one engine tick.
    FlushRenderingCommands();
    Instance->EnqueueWork(UMeshDeformerInstance::FEnqueueWorkDesc{});
    FlushRenderingCommands();
    if (Frame->Channels)
    {
        const auto& C=*Frame->Channels;
        uint32 XCRC=0, ZCRC=0;
        for (int I=0; I<Frame->Positions.Num(); ++I)
        {
            XCRC=FCrc::MemCrc32(&Frame->Tangents[2*I],sizeof(FPackedRGBA16N),XCRC);
            ZCRC=FCrc::MemCrc32(&Frame->Tangents[2*I+1],sizeof(FPackedRGBA16N),ZCRC);
        }
        FString Record=FString::Printf(TEXT("%d,%d,%u,%u,%u,%u,%d,%d,%d,%d,%d,%d\n"),NativeFrame,LOD,C.CurrentCRC,C.PreviousCRC,
            XCRC,ZCRC,C.HasPrevious,C.CurrentBound,C.HasBLAS,C.RaySegments,C.MatchingRaySegments,*Frame->VerifiedUpload);
        if (!FFileHelper::SaveStringToFile(Record,*AuditPath,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
            &IFileManager::Get(),NativeFrame<=1?0:FILEWRITE_Append)) return false;
    }
    return !Frame->VerifiedUpload || *Frame->VerifiedUpload;
}

static bool ReadSkirtSettings(TArray<uint8>& Bytes, UCSMesh::FSkirtSettings& S)
{
    if (Bytes.Num() < sizeof(int32)) return false;
    FMemoryReader Ar(Bytes);
    int32 Magic, Count;
    Ar << Magic;
    if (Magic == FUCSGarmentBuild::NativeSettingsV1)
    {
        Ar << S.Reduction << Count;
        if (Ar.IsError() || !FMath::IsFinite(S.Reduction) || S.Reduction < 0 || S.Reduction > 1 ||
            Count <= 0 || Ar.TotalSize() - Ar.Tell() != int64(Count) * 13) return false;
        S.Gravity = 980.f;
        S.OrientToRenderNormals = true;
        S.Damping = .15f;
        S.Radius = .5f;
        S.WorldInertia = 1.f;
        S.DepthInertia = .5f;
        S.SpeedLimit = 1000.f;
        S.Compression = .1f;
        S.Bending = .25f;
        S.LimitStrength = 1.f;
        S.RestoreAttenuation = .5f;
        S.MeshWriteMode = 1;
        for (int32 I = 0; I < 16; ++I)
        {
            S.Curves[0][I] = .8f;
            S.Curves[1][I] = .3f;
            S.Curves[2][I] = 60.f;
        }
        S.Paint.SetNumUninitialized(Count);
        for (auto& Paint : S.Paint)
        {
            ReadVector(Ar, Paint.Point);
            Ar << Paint.Attribute;
            if (Paint.Point.ContainsNaN() || (Paint.Attribute & ~11) || (Paint.Attribute & 3) == 3) return false;
        }
        return !Ar.IsError();
    }
    const int32 Version = (Magic >> 24) - '0';
    if ((Magic & 0x00ffffff) != 0x00494b53 || Version < 2 || Version > 9) return false;
    Ar << S.Reduction << S.Gravity << S.Damping << S.Radius << S.WorldInertia << S.DepthInertia << S.SpeedLimit
       << S.Compression << S.Bending << S.LimitStrength << S.RestoreAttenuation << S.BackstopStrength << S.Friction
       << S.BackstopRadius;
    if (Version >= 3)
        Ar << S.Centrifugal;
    for (auto& Curve : S.Curves)
        for (float& Value : Curve)
            Ar << Value;
    if (Version >= 4)
    {
        ReadVector(Ar, S.GravityDirection);
        S.GravityDirection.Normalize();
        Ar << S.GravityFalloff << S.StabilizationTime << S.BlendWeight << S.LocalInertia << S.RotationSpeedLimit
           << S.RestorationFalloff << S.NormalAxis << S.CollisionMode << S.UseSpeedLimit << S.UseAngleLimit
           << S.UseRestoration << S.UseMaxDistance;
        S.HasDepthCurves = true;
        for (auto& Values : S.DepthCurves)
            for (float& Value : Values)
                Ar << Value;
    }
    if (Version >= 5)
    {
        Ar << S.Smoothing << S.MovementLimit << S.LocalMovementLimit << S.LocalRotationLimit << S.TeleportMode
           << S.TeleportDistance << S.TeleportRotation << S.AnchorFollow << S.WindInfluence << S.WindFrequency
           << S.WindTurbulence << S.WindBlend << S.WindSync << S.WindDepth << S.MovingWind << S.SelfMode;
        S.MovementLimit *= 100;
        S.LocalMovementLimit *= 100;
        S.TeleportDistance *= 100;
        for (float& Value : S.Thickness) Ar << Value;
        Ar << S.ClothMass;
        if (Version >= 6) Ar << S.SyncMode;
        if (Version >= 7) Ar << S.AnimationPoseRatio;
        if (Version >= 8) Ar << S.ShapeDistance;
        if (Version >= 9)
        {
            Ar << S.MeshWriteMode;
            if (S.MeshWriteMode<0 || S.MeshWriteMode>1) return false;
        }
    }
    Ar << Count;
    if (Ar.IsError() || Count <= 0 || Bytes.Num() < Ar.Tell() + 13LL * Count + 4)
        return false;
    S.Paint.SetNum(Count);
    for (auto& Paint : S.Paint)
    {
        ReadVector(Ar, Paint.Point);
        Ar << Paint.Attribute;
    }
    Ar << Count;
    if (Count < 0 || Count > 32 || Bytes.Num() != Ar.Tell() + 32 * Count)
        return false;
    S.Colliders.SetNum(Count);
    for (auto& Col : S.Colliders)
    {
        ReadVector(Ar, Col.A);
        ReadVector(Ar, Col.B);
        Ar << Col.R0 << Col.R1;
    }
    return !Ar.IsError();
}

int64 FUCSGarmentBuild::ReadHeader(TArray<uint8>& Encoded, UCSMesh::FSkirtSettings& OutSettings)
{
    FMemoryReader Reader(Encoded, true);
    TArray<uint8> Input;
    Reader << Input;
    return !Reader.IsError() && ReadSkirtSettings(Input, OutSettings) ? Reader.Tell() : -1;
}

bool FUCSGarmentBuild::Prepare(TArray<uint8>& Encoded, int64 Offset, bool bSource, int32 RenderVertices)
{
    if (Cancelled.Load()) return false;
    FMemoryReader Reader(Encoded, true);
    Reader.Seek(Offset);
    Reader << Mapping << Surface << Normals;
    if (Reader.IsError() || Surface.IsEmpty() || Normals.Num() != Surface.Num() || Mapping.Num() != RenderVertices)
        return false;
    for (int32 I=0; I<Surface.Num(); ++I)
        if (Surface[I].ContainsNaN() || Normals[I].ContainsNaN()) return false;
    for (int32 Index : Mapping)
        if (Index != INDEX_NONE && !Surface.IsValidIndex(Index)) return false;
    if (bSource)
    {
        Reader << Faces << AuthoringMetres << Selection;
        if (!Reader.AtEnd()) Reader << BindSkin;
        const bool bBuilt = !Reader.IsError() && Reader.AtEnd() && Build();
        Faces.Empty();
        AuthoringMetres.Empty();
        Selection.Empty();
        return bBuilt;
    }
    Simulation.SerializeBuiltData(Reader);
    return !Reader.IsError() && Reader.AtEnd() && Simulation.StartFromBuiltData(Settings, Surface.Num());
}

bool FUCSGarmentBuild::Build()
{
    if (Cancelled.Load() || Normals.Num() != Surface.Num()) return false;
    if (Selection.IsEmpty())
        return Simulation.Build(Surface, Normals, Faces, Settings, AuthoringMetres, &Cancelled, BindSkin);
    TArray<FVector3f> SelectedRest, SelectedNormals;
    SelectedRest.Reserve(Selection.Num());
    SelectedNormals.Reserve(Selection.Num());
    for (int32 Id : Selection)
    {
        if (!Surface.IsValidIndex(Id)) return false;
        SelectedRest.Add(Surface[Id]);
        SelectedNormals.Add(Normals[Id]);
    }
    Settings.UseSourceSurface = true;
    if (!Simulation.Build(SelectedRest, SelectedNormals, Faces, Settings, AuthoringMetres, &Cancelled, BindSkin)) return false;
    for (auto& Binding : Simulation.Bindings) Binding.RenderIndex = Selection[Binding.RenderIndex];
    return true;
}

bool UUCSNativeMeshPlayer::InitializeNative(USkeletalMeshComponent* Component, const FString& InputFile, const FString& Motion, const FString& AssetBase, UUCSMeshPreset* Preset)
{
    if (IsContactProfile()) bUseSceneUpload = true;
    return BuildNative(Component, InputFile, Motion, AssetBase, Preset, nullptr);
}

bool UUCSNativeMeshPlayer::BuildNative(USkeletalMeshComponent* Component, const FString& InputFile, const FString& Motion,
    const FString& AssetBase, UUCSMeshPreset* Preset, TArray<uint8>* Built, TArray<uint8>* RuntimeSource,
    const TArray<uint8>* AuthoringInput, const TArray<uint8>* BoneInput)
{
    if (!OpenMesh(Component, AssetBase))
    {
        UE_LOG(LogTemp, Warning, TEXT("UCS could not bind LOD0 for %s using %s"), *GetNameSafe(Component), *AssetBase);
        return false;
    }
    bool Initialized=false;
    ON_SCOPE_EXIT
    {
        if (!Initialized)
        {
            UE_LOG(LogTemp, Warning, TEXT("UCS cloth inputs do not match %s; using animated skinning"), *SourceMesh->GetName());
            Rig=nullptr;
            SourceMesh=nullptr;
        }
    };
    TArray<uint8> Bytes;
    MotionName = Motion;
    NativeFrame = 0;
    InitialRigLocation = Rig->GetRelativeLocation();
    SurfaceSkinWeights.Reset();
    if (AssetBase.IsEmpty() && InputFile.IsEmpty() && !AuthoringInput) return false;
    const FString Base = AssetBase;
    const FString Path = InputFile.IsEmpty() ? Base + TEXT(".inputs") : InputFile;
    if (AuthoringInput) Bytes = *AuthoringInput;
    else if (!FFileHelper::LoadFileToArray(Bytes, *Path))
        return false;
    FUCSGarmentBuild Geometry;
    auto& S = Geometry.Settings;
    if (!ReadSkirtSettings(Bytes, S)) return false;
    if (Built && S.SyncMode)
    {
        UE_LOG(LogTemp, Warning, TEXT("UCS single-garment prebuild does not include a synchronization partner"));
        return false;
    }
    if (Preset && !Preset->Apply(S))
    {
        UE_LOG(LogTemp, Warning, TEXT("UCS invalid mesh preset %s"), *Preset->GetPathName());
        return false;
    }
    WriteTangents=S.MeshWriteMode;
    if (Motion == TEXT("bone"))
    {
        TArray<uint8> Skin;
        if (BoneInput) Skin = *BoneInput;
        else if (!FFileHelper::LoadFileToArray(Skin,*(FPaths::GetPath(InputFile)/TEXT("bone.inputs")))) return false;
        if (Skin.Num()!=4+32*Sources) return false;
        FMemoryReader Reader(Skin);
        Reader << S.AnimationPoseRatio;
        S.Skin.SetNum(Sources);
        for (auto& Weight : S.Skin)
        {
            for (int K=0;K<4;++K) Reader << Weight.Id[K] << Weight.Weight[K];
            float Sum=0;
            for (int K=0;K<4;++K) if (Weight.Id[K]>0) Sum+=Weight.Weight[K];
            SurfaceSkinWeights.Add(Sum);
        }
    }
    auto& Lod = SourceMesh->GetResourceForRendering()->LODRenderData[0];
    NativeSurface.SetNum(Sources);
    NativeNormals.SetNum(Sources);
    for (int I = 0; I < SourceIndex.Num(); ++I)
        if (SourceIndex[I] != INDEX_NONE)
        {
            NativeSurface[SourceIndex[I]] = Lod.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(I);
            NativeNormals[SourceIndex[I]] = FVector3f(Lod.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(I));
        }
    // FBX import flips 150 quad diagonals on this asset. The original authored
    // triangles define reduction valences; the rendered LOD still uses UE's index buffer.
    TArray<uint8> SourceTopology;
    if (!FFileHelper::LoadFileToArray(SourceTopology,
                                      *(Base + TEXT(".bind"))))
        return false;
    FMemoryReader Source(SourceTopology);
    int32 VertexCount, IndexCount;
    Source << VertexCount << IndexCount;
    if (VertexCount != Sources || IndexCount <= 0 || IndexCount % 3 || Source.TotalSize() != 8 + 32LL * Sources + 4LL * IndexCount)
        return false;
    auto& BuildRest = Geometry.Surface;
    auto& BuildNormals = Geometry.Normals;
    BuildNormals.SetNumUninitialized(Sources);
    BuildRest.SetNumUninitialized(Sources);
    for (int I = 0; I < Sources; ++I)
    {
        FVector3f P;
        ReadVector(Source, P);
        BuildRest[I] = ToAsset(P);
        if (!NativeSurface[I].Equals(BuildRest[I], .01f))
            return false;
        Source.Seek(Source.Tell() + 8);
        FVector3f SourceNormal;
        ReadVector(Source, SourceNormal);
        BuildNormals[I] = ToAsset(SourceNormal).GetSafeNormal();
    }
    auto& Faces = Geometry.Faces;
    for (int I = 0; I < IndexCount; I += 3)
    {
        FIntVector F;
        Source << F.X << F.Y << F.Z;
        Faces.Add(F);
    }
    auto& AuthoringMetres = Geometry.AuthoringMetres;
    const FString RestPath = Base + TEXT(".source");
    if (FPaths::FileExists(RestPath))
    {
        TArray<uint8> RestBytes;
        if (!FFileHelper::LoadFileToArray(RestBytes, *RestPath) || RestBytes.Num() != 12 * Sources + 4 * IndexCount)
            return false;
        FMemoryReader Reader(RestBytes);
        for (int I = 0; I < Sources; ++I)
        {
            FVector3f P;
            ReadVector(Reader, P);
            if (P.ContainsNaN() || !BuildRest[I].Equals(FVector3f(-P.X, P.Z, P.Y) * 100.f, .001f))
                return false;
            AuthoringMetres.Add(P);
        }
        for (auto Face : Faces)
        {
            FIntVector Original;
            Reader << Original.X << Original.Y << Original.Z;
            if (Face != Original) return false;
        }
    }
    if (!AssetBase.IsEmpty())
    {
        // The painted source region can be smaller than its renderer. Keep its original IDs for writeback.
        TArray<uint8> BytesSelected;
        if (!FFileHelper::LoadFileToArray(BytesSelected, *(Base + TEXT(".selection"))) || BytesSelected.Num() < 8) return false;
        FMemoryReader Selection(BytesSelected);
        int32 Count, FaceCount;
        Selection << Count;
        if (Count <= 0 || Count > Sources || BytesSelected.Num() < 8 + 16LL * Count) return false;
        auto& Ids = Geometry.Selection;
        TBitArray<> Used(false, Sources);
        AuthoringMetres.Reset();
        for (int32 I = 0; I < Count; ++I)
        {
            int32 Id;
            FVector3f P;
            Selection << Id;
            ReadVector(Selection, P);
            if (!Used.IsValidIndex(Id) || Used[Id] || P.ContainsNaN()) return false;
            Used[Id] = true;
            Ids.Add(Id);
            AuthoringMetres.Add(P);
        }
        Selection << FaceCount;
        if (FaceCount <= 0 || Selection.TotalSize() != Selection.Tell() + 12LL * FaceCount) return false;
        Faces.SetNumUninitialized(FaceCount);
        for (auto& F : Faces) Selection << F.X << F.Y << F.Z;
    }
    const FString BindPath = Base + TEXT(".bindskin");
    if (FPaths::FileExists(BindPath) && !FFileHelper::LoadFileToArray(Geometry.BindSkin, *BindPath)) return false;
    if (!Geometry.Build()) return false;
    Simulation = MoveTemp(Geometry.Simulation);
    if (RuntimeSource)
    {
        FMemoryWriter Writer(*RuntimeSource, true);
        Writer << Bytes << SourceIndex << BuildRest << BuildNormals << Faces << AuthoringMetres << Geometry.Selection;
        if (!Geometry.BindSkin.IsEmpty()) Writer << Geometry.BindSkin;
        if (Writer.IsError()) return false;
    }
    if (S.SyncMode && !InputFile.IsEmpty())
    {
        const FVector3f PartnerOffset(-2,0,0);
        UCSMesh::FSkirtSettings Other;
        TArray<uint8> PartnerBytes;
        const FString Peer = FPaths::GetPath(InputFile) / TEXT("partner.inputs");
        if (!FFileHelper::LoadFileToArray(PartnerBytes,*Peer) || !ReadSkirtSettings(PartnerBytes,Other) ||
            !PartnerSimulation.Build(BuildRest,BuildNormals,Faces,Other,AuthoringMetres,nullptr,Geometry.BindSkin,PartnerOffset)) return false;
        Simulation.SetStationaryPartner(&PartnerSimulation, PartnerOffset);
    }
    NativeSurface = MoveTemp(BuildRest);
    NativeNormals = MoveTemp(BuildNormals);
    Bindings = Simulation.Bindings;
    if (Built)
    {
        FMemoryWriter Writer(*Built, true);
        Writer << Bytes << SourceIndex << NativeSurface << NativeNormals;
        Simulation.SerializeBuiltData(Writer);
        if (Writer.IsError()) return false;
    }
    else AttachNativeDeformer();
    Initialized=true;
    return true;
}

void UUCSNativeMeshPlayer::AttachNativeDeformer()
{
    GarmentOrigin = Rig->GetComponentTransform();
    // UE exposes the override object but not the distinction between explicit None and inherited.
    static const FBoolProperty* OverrideFlag = FindFProperty<FBoolProperty>(USkinnedMeshComponent::StaticClass(), TEXT("bSetMeshDeformer"));
    bHadDeformerOverride = OverrideFlag && OverrideFlag->GetPropertyValue_InContainer(Rig.Get());
    NativeDeformer = NewObject<UUCSLOD0Deformer>(Rig);
    Rig->SetMeshDeformer(NativeDeformer);
}

const TArray<FVector3f>& UUCSNativeMeshPlayer::RestSurface() const
{
    return CachedGarment ? CachedGarment->Build->Surface : NativeSurface;
}

const TArray<FVector3f>& UUCSNativeMeshPlayer::RestNormals() const
{
    return CachedGarment ? CachedGarment->Build->Normals : NativeNormals;
}

bool UUCSNativeMeshPlayer::AdoptBuild(USkinnedMeshComponent* Component, const TSharedPtr<FUCSCachedGarment>& Entry,
    const UCSMesh::FSkirtSettings& Settings)
{
    const auto& Build = *Entry->Build;
    if (!Build.Succeeded || !IsValid(Component) || Rig) return false;
    auto* Mesh = Cast<USkeletalMesh>(Component->GetSkinnedAsset());
    if (!Mesh || !Mesh->GetResourceForRendering() || Mesh->GetResourceForRendering()->LODRenderData.IsEmpty() ||
        Build.Mapping.Num() != Mesh->GetResourceForRendering()->LODRenderData[0].GetNumVertices()) return false;
    Simulation = Build.Simulation;
    if (!Simulation.StartFromBuiltData(Settings, Build.Surface.Num())) return false;
    Rig = Component;
    SourceMesh = Mesh;
    CachedGarment = Entry;
    Sources = Build.Surface.Num();
    Bindings = Simulation.Bindings;
    BindProxySkin();
    InitialRigLocation = Rig->GetRelativeLocation();
    WriteTangents = Settings.MeshWriteMode;
    AttachNativeDeformer();
    return true;
}

bool UUCSNativeMeshPlayer::OwnsTarget() const
{
    return IsValid(Rig) && Rig->IsRegistered() && SourceMesh == Rig->GetSkinnedAsset() && NativeDeformer &&
        (Rig->GetComponentMeshDeformer() == NativeDeformer || ((bGarmentSuspended || LastMissingLOD != INDEX_NONE) && !Rig->GetComponentMeshDeformer()));
}

void UUCSNativeMeshPlayer::DetachGarment()
{
    if (IsValid(Rig) && NativeDeformer && (Rig->GetComponentMeshDeformer() == NativeDeformer ||
        ((bGarmentSuspended || LastMissingLOD != INDEX_NONE) && !Rig->GetComponentMeshDeformer())))
    {
        if (bHadDeformerOverride) Rig->SetMeshDeformer(nullptr);
        else Rig->UnsetMeshDeformer();
    }
    Rig = nullptr;
    SourceMesh = nullptr;
    NativeDeformer = nullptr;
    CachedGarment.Reset();
}

int32 UUCSNativeMeshPlayer::ConsumeGarmentSteps(double DeltaTime)
{
    constexpr double Interval = 1.0 / 90.0;
    GarmentRemainder += FMath::Clamp(DeltaTime, 0., 8. * Interval);
    int32 Count = 0;
    while (GarmentRemainder >= Interval) { GarmentRemainder -= Interval; ++Count; }
    return Count;
}

void UUCSNativeMeshPlayer::SuspendGarment()
{
    SuspendedTransform = Rig->GetComponentTransform();
    bGarmentSuspended = true;
    if (Rig->GetComponentMeshDeformer() == NativeDeformer) Rig->SetMeshDeformer(nullptr);
    MaxLocalOffset = 0;
}

void UUCSNativeMeshPlayer::ResumeGarment()
{
    GarmentOrigin = GarmentOrigin.GetRelativeTransform(SuspendedTransform) * Rig->GetComponentTransform();
    bGarmentSuspended = false;
    if (LastMissingLOD == INDEX_NONE) Rig->SetMeshDeformer(NativeDeformer);
}

void UUCSNativeMeshPlayer::ResetGarment()
{
    Simulation.Reset();
    SkinPositions.Reset();
    PreviousSkinPositions.Reset();
    GarmentMappingPoses.Reset();
    GarmentOrigin = Rig->GetComponentTransform();
    if (bGarmentSuspended) SuspendedTransform = GarmentOrigin;
    GarmentRemainder = 0;
    LastSimYaw = 0;
    LastSimTranslation = FVector3f::ZeroVector;
    MaxLocalOffset = 0;
}

void UUCSNativeMeshPlayer::BindProxySkin()
{
    // Existing PB assets already map each garment source point to a LOD0 render vertex.
    // Look up the closest mapped skin weights for each reduced proxy once at equip time.
    const auto& LOD = SourceMesh->GetResourceForRendering()->LODRenderData[0];
    const auto& Build = *CachedGarment->Build;
    TArray<FIntPoint> Vertices;
    for (int32 S = 0; S < LOD.RenderSections.Num(); ++S)
    {
        const auto& Section = LOD.RenderSections[S];
        for (uint32 I = Section.BaseVertexIndex; I < Section.BaseVertexIndex + Section.NumVertices; ++I)
            if (Build.Surface.IsValidIndex(Build.Mapping[I])) Vertices.Emplace(I, S);
    }
    ProxySkinVertices.Reset();
    if (Vertices.IsEmpty()) return;
    auto SourcePoint = [&](FIntPoint Id) { return Build.Surface[Build.Mapping[Id.X]]; };
    auto X = [&](FIntPoint Id) { return SourcePoint(Id).X; };
    Vertices.StableSort([&](FIntPoint A, FIntPoint B) { return X(A) < X(B); });
    for (const auto P : Simulation.Rest)
    {
        const int32 Start = Algo::LowerBoundBy(Vertices, P.X, X);
        float Best = MAX_flt;
        int32 Nearest = INDEX_NONE;
        for (const int32 Direction : {-1, 1})
            for (int32 I = Direction < 0 ? Start - 1 : Start; Vertices.IsValidIndex(I); I += Direction)
            {
                const auto D = SourcePoint(Vertices[I]) - P;
                if (D.X * D.X > Best) break;
                if (const float Distance = D.SizeSquared(); Distance < Best)
                {
                    Best = Distance;
                    Nearest = I;
                }
            }
        if (!Vertices.IsValidIndex(Nearest)) { ProxySkinVertices.Reset(); return; }
        ProxySkinVertices.Add(Vertices[Nearest]);
    }
}

bool UUCSNativeMeshPlayer::SampleProxySkin()
{
    const auto* Skin = Rig->GetSkinWeightBuffer(0);
    if (!IsValid(SourceMesh) || !SourceMesh->GetResourceForRendering() ||
        SourceMesh->GetResourceForRendering()->LODRenderData.IsEmpty()) return false;
    if (ProxySkinVertices.IsEmpty() || !Skin || !Skin->GetDataVertexBuffer() || !Skin->GetDataVertexBuffer()->GetWeightData() ||
        (Skin->GetVariableBonesPerVertex() && !Skin->GetLookupVertexBuffer()->GetLookupData())) return false;
    TArray<FMatrix44f> Matrices;
    Rig->GetCurrentRefToLocalMatrices(Matrices, 0);
    const auto& LOD = SourceMesh->GetResourceForRendering()->LODRenderData[0];
    Swap(PreviousSkinPositions, SkinPositions);
    SkinPositions.SetNumUninitialized(ProxySkinVertices.Num());
    SkinRotations.SetNumUninitialized(ProxySkinVertices.Num());
    for (int32 I = 0; I < ProxySkinVertices.Num(); ++I)
    {
        const FIntPoint Source = ProxySkinVertices[I];
        if (!LOD.RenderSections.IsValidIndex(Source.Y) || uint32(Source.X) >= Skin->GetNumVertices()) return false;
        const auto& Section = LOD.RenderSections[Source.Y];
        if (uint32(Source.X) - Section.BaseVertexIndex >= Section.NumVertices) return false;
        const auto& Bones = Section.BoneMap;
        uint32 Offset, Count;
        Skin->GetVertexInfluenceOffsetCount(Source.X, Offset, Count);
        FVector3f P(0);
        FQuat4f Rotation(0, 0, 0, 0);
        for (uint32 J = 0; J < Count; ++J)
        {
            const auto* Data = Skin->GetDataVertexBuffer();
            const float Weight = Data->GetBoneWeight(Offset, Count, J) / 65535.f;
            if (Weight == 0) continue;
            const int32 Bone = Data->GetBoneIndex(Offset, Count, J);
            if (!Bones.IsValidIndex(Bone) || !Matrices.IsValidIndex(Bones[Bone])) return false;
            const auto& Matrix = Matrices[Bones[Bone]];
            P += FVector3f(Matrix.TransformPosition(Simulation.Rest[I])) * Weight;
            const FQuat4f Q = FTransform3f(Matrix).GetRotation();
            Rotation += Q * ((Rotation | Q) < 0 ? -Weight : Weight);
        }
        SkinPositions[I] = P;
        SkinRotations[I] = Rotation.GetNormalized();
    }
    return true;
}

void UUCSNativeMeshPlayer::BeginGarmentSamples(FGarmentSampleFrame& Frame)
{
    if (!SampleProxySkin())
    {
        SkinPositions.Reset();
        PreviousSkinPositions.Reset();
        GarmentMappingPoses.Reset();
    }
    const FTransform Current=Rig->GetComponentTransform();
    Frame.Yaw=(GarmentOrigin.GetRotation().Inverse()*Current.GetRotation()).Rotator().Yaw;
    Frame.Translation=FVector3f(GarmentOrigin.InverseTransformPosition(Current.GetLocation()));
    Frame.StartColliders=Simulation.GetColliderFrame();
    Frame.StartTranslation=LastSimTranslation;
    Frame.StartYaw=LastSimYaw;
    // An actual teleport must reach BeginStepFrame as one jump, not several small movements.
    const auto& S=Simulation.GetSettings();
    const float Residual=1.f-S.AnchorFollow;
    if (!Simulation.GetCompletedSteps() || (S.TeleportMode &&
        ((Frame.Translation-LastSimTranslation).Size()*Residual >= S.TeleportDistance ||
         FMath::Abs(FMath::FindDeltaAngleDegrees(LastSimYaw,Frame.Yaw))*Residual >= S.TeleportRotation)))
    {
        Frame.StartTranslation=Frame.Translation;
        Frame.StartYaw=Frame.Yaw;
    }
}

TConstArrayView<FVector3f> UUCSNativeMeshPlayer::SampleGarmentInputs(FGarmentSampleFrame& Frame,
    int32 Sample,int32 Count,TConstArrayView<FTransform3f>& ColliderPoses)
{
    const float Alpha=float(Sample)/Count;
    Frame.SampleTranslation=Sample==Count ? Frame.Translation : FMath::Lerp(Frame.StartTranslation,Frame.Translation,Alpha);
    Frame.SampleYaw=Sample==Count ? Frame.Yaw : Frame.StartYaw+FMath::FindDeltaAngleDegrees(Frame.StartYaw,Frame.Yaw)*Alpha;
    TConstArrayView<FVector3f> Targets=SkinPositions;
    if (Sample<Count && !PreviousSkinPositions.IsEmpty())
    {
        Frame.InterpolatedTargets.SetNumUninitialized(SkinPositions.Num());
        for (int32 Index=0; Index<SkinPositions.Num(); ++Index)
            Frame.InterpolatedTargets[Index]=FMath::Lerp(PreviousSkinPositions[Index],SkinPositions[Index],Alpha);
        Targets=Frame.InterpolatedTargets;
    }
    if (Sample<Count && Frame.StartColliders.Num()==ColliderPoses.Num())
    {
        Frame.InterpolatedColliders.SetNumUninitialized(ColliderPoses.Num());
        for (int32 Index=0; Index<ColliderPoses.Num(); ++Index)
            Frame.InterpolatedColliders[Index].Blend(Frame.StartColliders[Index],ColliderPoses[Index],Alpha);
        ColliderPoses=Frame.InterpolatedColliders;
    }
    return Targets;
}

UCSMesh::FSurfaceSimulation::FStepFrame UUCSNativeMeshPlayer::BeginGarmentSample(FGarmentSampleFrame& Frame,
    int32 Sample,int32 Count,TConstArrayView<FTransform3f> ColliderPoses)
{
    const auto Targets=SampleGarmentInputs(Frame,Sample,Count,ColliderPoses);
    return Simulation.BeginStepFrame(Frame.SampleYaw,ColliderPoses,Frame.SampleTranslation,0.f,0.f,Targets,true);
}

void UUCSNativeMeshPlayer::FinishGarmentSample(const UCSMesh::FSurfaceSimulation::FStepFrame& StepFrame,
    const FGarmentSampleFrame& Frame)
{
    Simulation.FinalizeDisplayPose(StepFrame);
    LastSimYaw=Frame.SampleYaw;
    LastSimTranslation=Frame.SampleTranslation;
}

void UUCSNativeMeshPlayer::StepGarmentSample(FGarmentSampleFrame& Frame, int32 Sample, int32 Count,
    TConstArrayView<FTransform3f> ColliderPoses)
{
    const auto Targets=SampleGarmentInputs(Frame,Sample,Count,ColliderPoses);
    Simulation.Step(Frame.SampleYaw,nullptr,ColliderPoses,Frame.SampleTranslation,0.f,0.f,Targets,true);
    LastSimYaw=Frame.SampleYaw;
    LastSimTranslation=Frame.SampleTranslation;
}

void UUCSNativeMeshPlayer::StepGarment(int32 Steps, TConstArrayView<FTransform3f> ColliderPoses)
{
    if (Steps<=0) return;
    UCSMesh::FContactUpdateScope ContactUpdate(Simulation);
    FGarmentSampleFrame Frame;
    BeginGarmentSamples(Frame);
    for (int32 I=1; I<=Steps; ++I) StepGarmentSample(Frame,I,Steps,ColliderPoses);
}

bool UUCSNativeMeshPlayer::PresentGarment(bool bPauseWriteback)
{
    if (auto* Instance = Cast<UUCSLOD0Instance>(Rig->GetMeshDeformerInstance()))
        Instance->bWritebackPaused = bPauseWriteback;
    if (bPauseWriteback) return true;
    const FQuat4f Turn(FVector3f::UpVector, FMath::DegreesToRadians(LastSimYaw));
    TArray<FVector3f> Positions = RestSurface(), Normals = RestNormals();
    for (auto& P : Positions) P = Turn.RotateVector(P) + LastSimTranslation;
    for (auto& N : Normals) N = Turn.RotateVector(N);
    if (SkinPositions.IsEmpty())
        Simulation.Map(Positions, Normals);
    else
    {
        // UploadSurface skins the render mesh. Remove the sampled animation from
        // each simulated frame so only its secondary deformation is applied there.
        const auto Poses = Simulation.GetProxyPoses();
        GarmentMappingPoses.SetNumUninitialized(Poses.Num());
        for (int32 I = 0; I < Poses.Num(); ++I)
        {
            const auto InverseSkin = SkinRotations[I].Inverse();
            const auto Delta = Turn.UnrotateVector(Poses[I].Position - LastSimTranslation) - SkinPositions[I];
            GarmentMappingPoses[I].Position = Turn.RotateVector(Simulation.Rest[I] + InverseSkin.RotateVector(Delta)) + LastSimTranslation;
            GarmentMappingPoses[I].Rotation = Turn * InverseSkin * Turn.Inverse() * Poses[I].Rotation;
        }
        UCSMesh::ApplyBindings(Bindings, GarmentMappingPoses, Positions, Normals);
    }
    return UploadSurface(LastSimYaw, false, false, true, Positions, Normals, LastSimTranslation, false);
}
bool UUCSNativeMeshPlayer::InitializePrebuilt(USkeletalMeshComponent* Component, UUCSMeshPrebuild* Asset, UUCSMeshPreset* Preset)
{
    return InitializePrebuiltRig(Component, Asset, Preset);
}

bool UUCSNativeMeshPlayer::InitializePrebuiltRig(USkinnedMeshComponent* Component, UUCSMeshPrebuild* Asset, UUCSMeshPreset* Preset)
{
    if (!Component || Rig || !Asset) return false;
    auto* Mesh = Cast<USkeletalMesh>(Component->GetSkinnedAsset());
    auto* World = Component->GetWorld();
    auto* Cache = World ? World->GetSubsystem<UUCSGarmentCache>() : nullptr;
    TSharedPtr<FUCSCachedGarment> Entry;
    FString Error;
    if (Cache)
        Entry = Cache->Acquire(Asset, Mesh, false, false, Error, false);
    else if ((Error = Asset->CheckCompatibility(Mesh)).IsEmpty())
    {
        Entry = MakeShared<FUCSCachedGarment>();
        const int64 Offset = FUCSGarmentBuild::ReadHeader(Asset->Payload, Entry->BaseSettings);
        Entry->Build->Settings = Entry->BaseSettings;
        Entry->Build->Succeeded = Offset >= 0 && Entry->Build->Prepare(Asset->Payload, Offset, false,
            Mesh->GetResourceForRendering()->LODRenderData[0].GetNumVertices());
    }
    if (!Entry)
    {
        UE_LOG(LogTemp, Warning, TEXT("UCS rejected %s: %s"), *Asset->GetPathName(), *Error);
        return false;
    }
    if (Entry->Task.IsValid()) Entry->Task.Wait();
    auto Settings = Entry->BaseSettings;
    return (!Preset || Preset->Apply(Settings)) && AdoptBuild(Component, Entry, Settings);
}

void UUCSNativeMeshPlayer::ResetNativeClothPose()
{
    Simulation.ResetClothPose();
    NativeFrame=0;
}

bool UUCSNativeMeshPlayer::ShowNativeFrame(int32 Number, bool bIsolateSkirt, const FString& CaptureDirectory)
{
    if (IsValid(Rig) && SourceMesh != Rig->GetSkinnedAsset() && NativeDeformer)
    {
        UE_LOG(LogTemp, Warning, TEXT("UCS skeletal mesh changed on %s; using animated skinning"), *Rig->GetName());
        if (Rig->GetComponentMeshDeformer()==NativeDeformer) Rig->SetMeshDeformer(nullptr);
        NativeDeformer=nullptr;
    }
    if (!IsValid(Rig) || SourceMesh != Rig->GetSkinnedAsset() || Simulation.Rest.IsEmpty() || Number < 1 ||
        Number > Frames)
        return false;
    if (Number < NativeFrame)
    {
        Simulation.Reset();
        NativeFrame = 0;
    }
    auto YawAt = [this](int Frame) {
        if (MotionName == TEXT("bone")) return 0.f;
        float Yaw = 90.f * FMath::Clamp((Frame - 45) / 18.f, 0.f, 1.f);
        if (MotionName == TEXT("jumpRot") && Frame >= 68) Yaw += 130;
        return MotionName == TEXT("reverse") ? Yaw - 180.f * FMath::Clamp((Frame - 68) / 30.f, 0.f, 1.f) : Yaw;
    };
    auto OriginAt = [this](int Frame) {
        float X = 0;
        if (MotionName == TEXT("jumpMove") && Frame >= 68) X = -100;
        if (MotionName == TEXT("move") || MotionName == TEXT("anchor"))
            X = -80.f * FMath::Clamp((Frame-45)/12.f,0.f,1.f) + 120.f * FMath::Clamp((Frame-72)/18.f,0.f,1.f);
        return FVector3f(X,0,0);
    };
    TArray<FVector3f> Stages;
    const bool Trace =
        !CaptureDirectory.IsEmpty() && FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_SKIRT_TRACE")) == TEXT("1");
    bool Advanced = NativeFrame < Number;
    while (NativeFrame < Number)
    {
        ++NativeFrame;
        const float Shift = MotionName == TEXT("bone") ? -12.f*(FMath::Clamp((NativeFrame-45)/18.f,0.f,1.f)-FMath::Clamp((NativeFrame-76)/18.f,0.f,1.f)) : 0.f;
        Simulation.Step(YawAt(NativeFrame), Trace && NativeFrame == Number ? &Stages : nullptr, {}, OriginAt(NativeFrame), MotionName == TEXT("wind") ? 8.f : 0.f, Shift);
    }
    if (Trace && Advanced)
    {
        if (FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_PARAM_CONTACT_TRACE")) == TEXT("1"))
        {
            auto Counts=Simulation.ContactCounts;
            if (Number==1 && FPlatformMisc::GetEnvironmentVariable(TEXT("UCS_INTERSECT_WITNESS")) == TEXT("1"))
            {
                FString Ids;
                const auto& Flags=Simulation.GetIntersectionFlags();
                for (int I=0; I<Simulation.Rest.Num() && I<Flags.Num(); ++I)
                    if (Flags[I]) Ids+=FString::Printf(TEXT("%d\n"),I);
                FFileHelper::SaveStringToFile(Ids,*(CaptureDirectory/TEXT("intersection-ids.txt")));
            }
            FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d,%d,%d,%d\n"),Number,Counts.X,Counts.Y,Counts.Z),
                *(CaptureDirectory/TEXT("contacts.csv")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                &IFileManager::Get(),Number==1 ? 0 : FILEWRITE_Append);
        }
        FBufferArchive TraceData;
        for (auto P : Stages)
            TraceData << P.X << P.Y << P.Z;
        for (auto Pose : Simulation.GetProxyPoses())
            TraceData << Pose.Rotation.X << Pose.Rotation.Y << Pose.Rotation.Z << Pose.Rotation.W;
        if (!FFileHelper::SaveArrayToFile(TraceData, *(CaptureDirectory / FString::Printf(TEXT("%03d.trace"), Number))))
            return false;
        if (Number == 1)
        {
            FBufferArchive Props;
            for (int I = 0; I < Simulation.Rest.Num(); ++I)
            {
                int Parent = Simulation.GetParents()[I];
                float Depth = Simulation.GetDepths()[I];
                Props << Parent << Depth;
            }
            if (!FFileHelper::SaveArrayToFile(Props, *(CaptureDirectory / TEXT("hierarchy.bin"))))
                return false;
        }
    }
    float Yaw = YawAt(Number);
    FQuat4f Turn(FVector3f::UpVector, FMath::DegreesToRadians(Yaw));
    TArray<FVector3f> Positions = RestSurface(), Normals = RestNormals();
    for (auto& P : Positions)
        P = Turn.RotateVector(P) + OriginAt(Number);
    for (auto& N : Normals)
        N = Turn.RotateVector(N);
    if (!SurfaceSkinWeights.IsEmpty())
    {
        float Shift = -12.f*(FMath::Clamp((Number-45)/18.f,0.f,1.f)-FMath::Clamp((Number-76)/18.f,0.f,1.f));
        for (int I=0;I<Positions.Num();++I) Positions[I].X+=Shift*SurfaceSkinWeights[I];
    }
    Simulation.Map(Positions, Normals);
    if (!UploadSurface(Yaw, true, bIsolateSkirt, true, Positions, Normals, OriginAt(Number)))
        return false;
    if (!CaptureDirectory.IsEmpty())
    {
        FBufferArchive Out;
        int32 N = Simulation.Rest.Num(), Edges = Simulation.EdgeCount(), Tris = Simulation.Triangles.Num(),
              Active = Bindings.Num();
        if (Number == 1)
        {
            if (!FFileHelper::SaveArrayToFile(Simulation.PaintAttributes, *(CaptureDirectory / TEXT("paint.bin")))) return false;
            FBufferArchive Topology;
            for (auto Face : Simulation.Triangles)
                Topology << Face.X << Face.Y << Face.Z;
            for (const auto& Binding : Bindings)
            {
                int32 Index = Binding.RenderIndex;
                Topology << Index;
            }
            if (!FFileHelper::SaveArrayToFile(Topology, *(CaptureDirectory / TEXT("topology.bin"))))
                return false;
        }
        Out << Number << Yaw << N << Edges << Tris << Active;
        for (int I = 0; I < N; ++I)
        {
            auto P = Simulation.Position[I], R = Simulation.Rest[I];
            Out << R.X << R.Y << R.Z << P.X << P.Y << P.Z << Simulation.Fixed[I];
        }
        for (int I = 0; I < Sources; ++I)
        {
            auto P = Positions[I], Z = Normals[I];
            Out << P.X << P.Y << P.Z << Z.X << Z.Y << Z.Z;
        }
        if (!FFileHelper::SaveArrayToFile(Out, *(CaptureDirectory / FString::Printf(TEXT("%03d.bin"), Number))))
            return false;
    }
    return true;
}
