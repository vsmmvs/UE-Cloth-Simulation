// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMeshPrebuild.h"

#if WITH_EDITOR
#include "UCSGarmentBuild.h"
#include "Engine/SkeletalMesh.h"
#include "IO/IoHash.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshAttributes.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryWriter.h"

FString ReadUCSFbxParts(USkeletalMesh* Mesh, const FMeshDescription& Description, TArray<FUCSSourceMeshPart>& Parts);

namespace
{
const FSkeletalMeshLODRenderData* GetLOD0(USkeletalMesh* Mesh)
{
    auto* Data = Mesh ? Mesh->GetResourceForRendering() : nullptr;
    return Data && !Data->LODRenderData.IsEmpty() ? &Data->LODRenderData[0] : nullptr;
}

FString BytesDigest(const TArray<uint8>& Bytes)
{
    return LexToString(FIoHash::HashBuffer(Bytes.GetData(), Bytes.Num()));
}
TArray<FUCSClothRegion> SplitRegions(const FPositionVertexBuffer& Positions, const FRawStaticIndexBuffer16or32Interface* Indices,
    int32 BaseIndex, int32 NumTriangles, TArrayView<const int32> ImportVertices = {}, const FUCSSourceMeshPart* Part = nullptr)
{
    TArray<FUCSClothRegion> Regions;
    if (!Indices || !Positions.GetVertexData() ||
        BaseIndex < 0 || int64(BaseIndex) + 3LL * NumTriangles > Indices->Num()) return Regions;

    // Traverse across split UV/normals at the same position, retaining each render vertex for writeback.
    TArray<FIntVector> Faces;
    TMap<FVector3f, TArray<int32>> Incident;
    for (int32 I = 0; I < NumTriangles; ++I)
    {
        FIntVector Face;
        int32 CornersInPart = 0;
        for (int32 K = 0; K < 3; ++K)
        {
            Face[K] = Indices->Get(BaseIndex + I * 3 + K);
            if (uint32(Face[K]) >= Positions.GetNumVertices()) return {};
            if (Part)
            {
                const int32 SourceVertex = ImportVertices[Face[K]];
                if (SourceVertex >= Part->FirstVertex && SourceVertex < int64(Part->FirstVertex) + Part->VertexCount)
                    ++CornersInPart;
            }
        }
        if (Part && CornersInPart == 0) continue;
        if (Part && CornersInPart != 3) return {};
        const auto A = Positions.VertexPosition(Face.X);
        const auto B = Positions.VertexPosition(Face.Y);
        const auto C = Positions.VertexPosition(Face.Z);
        if (FVector3f::CrossProduct(B-A, C-A).SizeSquared() <= UE_SMALL_NUMBER * UE_SMALL_NUMBER) continue;
        int32 FaceId = Faces.Add(Face);
        for (int K=0; K<3; ++K) Incident.FindOrAdd(Positions.VertexPosition(Face[K])).Add(FaceId);
    }
    TBitArray<> Visited(false, Faces.Num());
    for (int32 Seed = 0; Seed < Faces.Num(); ++Seed)
    {
        if (Visited[Seed]) continue;
        auto& Region = Regions.AddDefaulted_GetRef();
        TMap<int32, int32> LocalIndices;
        TArray<int32> Stack{Seed};
        Visited[Seed] = true;
        while (!Stack.IsEmpty())
        {
            auto Face = Faces[Stack.Pop(EAllowShrinking::No)];
            for (int32 K = 0; K < 3; ++K)
            {
                int32 Id = Face[K];
                int32& Local = LocalIndices.FindOrAdd(Id, INDEX_NONE);
                if (Local == INDEX_NONE) Local = Region.RenderVertices.Add(Id);
                Face[K] = Local;
                auto P = Positions.VertexPosition(Id);
                Region.Bounds += P;
                TArray<int32> Neighbors;
                if (Incident.RemoveAndCopyValue(P, Neighbors))
                    for (int32 Other : Neighbors)
                        if (!Visited[Other]) { Visited[Other] = true; Stack.Add(Other); }
            }
            Region.Triangles.Add(Face);
        }
    }
    Regions.StableSort([](const auto& A, const auto& B){ return A.Triangles.Num() > B.Triangles.Num(); });
    return Regions;
}
}

TArray<FUCSClothRegion> UUCSMeshPrebuild::GetSectionRegions(USkeletalMesh* Mesh, int32 SectionIndex)
{
    const auto* LOD = GetLOD0(Mesh);
    if (!LOD || !LOD->RenderSections.IsValidIndex(SectionIndex)) return {};
    const auto& Section = LOD->RenderSections[SectionIndex];
    return SplitRegions(LOD->StaticVertexBuffers.PositionVertexBuffer, LOD->MultiSizeIndexContainer.GetIndexBuffer(),
        Section.BaseIndex, Section.NumTriangles);
}

FString UUCSMeshPrebuild::GetSourceMeshParts(USkeletalMesh* Mesh, TArray<FUCSSourceMeshPart>& Parts)
{
    Parts.Reset();
    const auto* LOD = GetLOD0(Mesh);
    const auto* Model = Mesh ? Mesh->GetImportedModel() : nullptr;
    const auto* Description = Mesh ? Mesh->GetMeshDescription(0) : nullptr;
    if (!Description || !LOD || !Model || Model->LODModels.IsEmpty() ||
        Model->LODModels[0].MeshToImportVertexMap.Num() != LOD->GetNumVertices())
        return TEXT("该 LOD0 缺少导入网格或来源顶点映射");
    const FSkeletalMeshConstAttributes Attributes(*Description);
    if (Attributes.HasSourceGeometryParts() && Attributes.SourceGeometryParts().Num())
    {
        const auto Names = Attributes.GetSourceGeometryPartNames();
        const auto Ranges = Attributes.GetSourceGeometryPartVertexOffsetAndCounts();
        for (auto Id : Attributes.SourceGeometryParts().GetElementIDs())
        {
            const auto Range = Ranges.Get(Id);
            if (!Names.Get(Id).IsNone() && Range.Num() == 2 && Range[0] >= 0 && Range[1] > 0 &&
                int64(Range[0]) + Range[1] <= Description->Vertices().GetArraySize())
                Parts.Add({Names.Get(Id), Range[0], Range[1]});
        }
    }
    if (Parts.IsEmpty())
    {
        const FString Error = ReadUCSFbxParts(Mesh, *Description, Parts);
        if (!Error.IsEmpty()) return Error;
    }
    Parts.Sort([](const auto& A,const auto& B){ return A.FirstVertex < B.FirstVertex; });
    for (int I=1; I<Parts.Num(); ++I)
        if (int64(Parts[I-1].FirstVertex) + Parts[I-1].VertexCount > Parts[I].FirstVertex)
        {
            Parts.Reset();
            return TEXT("FBX 源网格的顶点范围重叠");
        }
    return Parts.IsEmpty() ? TEXT("LOD0 没有命名的源网格") : FString();
}

FString UUCSMeshPrebuild::CreateFromSourceMesh(USkeletalMesh* Mesh, const FUCSSourceMeshPart& Part)
{
    TArray<FUCSSourceMeshPart> Current;
    FString Error = GetSourceMeshParts(Mesh, Current);
    if (!Error.IsEmpty()) return Error;
    if (!Current.ContainsByPredicate([&](const auto& P){ return P.Name==Part.Name &&
        P.FirstVertex==Part.FirstVertex && P.VertexCount==Part.VertexCount; })) return TEXT("源网格已变化，请重新选择");
    const auto& LOD = *GetLOD0(Mesh);
    const auto* Indices = LOD.MultiSizeIndexContainer.GetIndexBuffer();
    if (!Indices) return TEXT("LOD0 缺少三角形索引");
    const auto& Map = Mesh->GetImportedModel()->LODModels[0].MeshToImportVertexMap;
    const auto Regions = SplitRegions(LOD.StaticVertexBuffers.PositionVertexBuffer, Indices, 0, Indices->Num()/3, Map, &Part);
    if (Regions.IsEmpty()) return TEXT("无法从 LOD0 映射出完整的 FBX 网格三角形");
    Error = CreateFromRegions(Mesh, Regions, INDEX_NONE, INDEX_NONE);
    if (Error.IsEmpty()) NativePartName = Part.Name;
    return Error;
}

FString UUCSMeshPrebuild::CreateFromSection(USkeletalMesh* Mesh, int32 Section, int32 Island)
{
    return CreateFromRegions(Mesh, GetSectionRegions(Mesh, Section), Section, Island);
}

FString UUCSMeshPrebuild::CreateFromRegions(USkeletalMesh* Mesh, const TArray<FUCSClothRegion>& Regions, int32 Section, int32 Island)
{
    if (FormatVersion || IsNativeGarment()) return TEXT("请创建新的服装资产");
    if (Regions.IsEmpty() || (Island != INDEX_NONE && !Regions.IsValidIndex(Island))) return TEXT("LOD0 服装选区无效");
    const auto& Positions = GetLOD0(Mesh)->StaticVertexBuffers.PositionVertexBuffer;
    FUCSClothRegion Selected;
    TArray<uint8> Attributes;
    for (int32 I = 0; I < Regions.Num(); ++I)
    {
        if (Island != INDEX_NONE && Island != I) continue;
        const auto& Part = Regions[I];
        const auto Size = Part.Bounds.GetSize();
        int Axis = Size.Z > Size.GetMax() * .05f ? 2 : (Size.X >= Size.Y ? 0 : 1);
        const float Cut = Part.Bounds.Max[Axis] - .14f * Size[Axis];
        const int32 Offset = Selected.RenderVertices.Num();
        for (int32 Id : Part.RenderVertices)
            Attributes.Add(Positions.VertexPosition(Id)[Axis] >= Cut ? 1 : 2);
        Selected.RenderVertices.Append(Part.RenderVertices);
        for (const auto& Face : Part.Triangles) Selected.Triangles.Add(Face + FIntVector(Offset));
    }
    return BuildFromSurface(Mesh, Selected, Section, Attributes, NativeSimplification);
}

FString UUCSMeshPrebuild::ReadSourceSurface(TArray<FVector3f>& Points, TArray<FIntVector>& Faces,
    TArray<uint8>& Attributes, TArray<FVector3f>& Normals) const
{
    auto* Mesh = TargetMesh.LoadSynchronous();
    const FString Error = CheckTarget(Mesh);
    if (!Error.IsEmpty()) return Error;
    const auto& LOD = *GetLOD0(Mesh);
    Points.Reset();
    Normals.Reset();
    for (int32 Id : NativeVertices)
    {
        if (uint32(Id) >= LOD.GetNumVertices()) return TEXT("源顶点编号失效");
        Points.Add(LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Id));
        Normals.Emplace(LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Id));
    }
    Faces = NativeTriangles;
    Attributes = NativeAttributes;
    return {};
}

FString UUCSMeshPrebuild::PaintNativeProxy(const FString& Revision, const TArray<uint8>& Before,
    const TArray<uint8>& After)
{
    if (!IsNativeGarment() || Revision != PayloadHash) return TEXT("代理已变化，请刷新");
    TArray<FVector3f> Proxy, Source, Normals;
    TArray<FIntVector> Faces;
    TArray<uint8> Current, Original;
    FString Error = ReadProxy(Proxy, Faces, Current);
    if (!Error.IsEmpty()) return Error;
    if (Current != Before || After.Num() != Before.Num() || Proxy.IsEmpty()) return TEXT("绘制与当前代理不匹配");
    Error = ReadSourceSurface(Source, Faces, Original, Normals);
    if (!Error.IsEmpty()) return Error;
    auto Mask = Original;
    // Preserve unrelated channels (e.g. motion limits) in each proxy point's source region.
    for (int32 I = 0; I < Source.Num(); ++I)
    {
        float Best = MAX_flt;
        int32 Owner = 0;
        for (int32 J = 0; J < Proxy.Num(); ++J)
        {
            const float D = FVector3f::DistSquared(Source[I], Proxy[J]);
            if (D < Best) { Best = D; Owner = J; }
        }
        const uint8 Changed = Before[Owner] ^ After[Owner];
        const uint8 Channels = ((Changed & 3) ? 3 : 0) | (Changed & 8);
        Mask[I] = (Original[I] & ~Channels) | (After[Owner] & Channels);
    }
    return PaintSourceSurface(Revision, Original, Mask);
}

FString UUCSMeshPrebuild::PaintSourceSurface(const FString& Revision, const TArray<uint8>& Before, const TArray<uint8>& After)
{
    if (!IsNativeGarment() || Revision != PayloadHash || Before != NativeAttributes || Before.Num() != After.Num())
        return TEXT("绘制来源已变化，请刷新");
    auto* Mesh = TargetMesh.LoadSynchronous();
    const FString Error = CheckTarget(Mesh);
    if (!Error.IsEmpty()) return Error;
    // A brush stamp and the solver must agree at vertices duplicated across a UV seam.
    const auto& Positions = GetLOD0(Mesh)->StaticVertexBuffers.PositionVertexBuffer;
    if (NativeVertices.Num()!=After.Num()) return TEXT("绘制来源已变化，请刷新");
    for (int32 Id : NativeVertices)
        if (uint32(Id)>=Positions.GetNumVertices()) return TEXT("源顶点编号失效");
    TMap<FVector3f, uint8> Edits;
    for (int I=0; I<After.Num(); ++I)
        if (Before[I] != After[I]) Edits.Add(Positions.VertexPosition(NativeVertices[I]), After[I]);
    if (Edits.IsEmpty()) return {};
    auto Mask = After;
    for (int I=0; I<Mask.Num(); ++I)
        if (const uint8* Value = Edits.Find(Positions.VertexPosition(NativeVertices[I]))) Mask[I] = *Value;
    return BuildFromSurface(Mesh, {NativeVertices, NativeTriangles}, NativeSection, Mask, NativeSimplification);
}

FString UUCSMeshPrebuild::SetSimplification(float Value)
{
    if (!IsNativeGarment() || !FMath::IsFinite(Value) || Value < 0 || Value > 1) return TEXT("简化距离必须在 0 到 1 之间");
    auto* Mesh = TargetMesh.LoadSynchronous();
    const FString Error = CheckTarget(Mesh);
    if (!Error.IsEmpty()) return Error;
    return BuildFromSurface(Mesh, {NativeVertices, NativeTriangles}, NativeSection, NativeAttributes, Value);
}

FString UUCSMeshPrebuild::BuildFromSurface(USkeletalMesh* Mesh, const FUCSClothRegion& Region, int32 Section,
    const TArray<uint8>& Attributes, float Simplification)
{
    const FString Signature = GetMeshSignature(Mesh);
    if (Signature.IsEmpty() || Region.RenderVertices.Num() != Attributes.Num()) return TEXT("缺少有效 LOD0 来源");
    const auto& LOD = *GetLOD0(Mesh);
    FUCSGarmentBuild Build;
    Build.Mapping.Init(INDEX_NONE, LOD.GetNumVertices());
    FBufferArchive Input;
    uint32 Magic = FUCSGarmentBuild::NativeSettingsV1;
    int32 Count = Attributes.Num();
    Input << Magic << Simplification << Count;
    for (int32 I=0; I<Count; ++I)
    {
        int32 Id = Region.RenderVertices[I];
        if (!Build.Mapping.IsValidIndex(Id)) return TEXT("无效的 LOD0 顶点");
        Build.Mapping[Id] = I;
        auto P = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Id);
        Build.Surface.Add(P);
        Build.Normals.Emplace(LOD.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Id));
        uint8 A = Attributes[I];
        Input << P.X << P.Y << P.Z << A;
    }
    Build.Faces = Region.Triangles;
    TArray<uint8> Built, Source;
    FMemoryWriter Writer(Built, true);
    TArray<uint8>& InputBytes = Input;
    Writer << InputBytes;
    if (FUCSGarmentBuild::ReadHeader(Built, Build.Settings) < 0 || !Build.Build() || Build.Simulation.Bindings.IsEmpty())
        return TEXT("无法生成有效代理。请降低简化距离，并确保每个活动的连通区都有固定点和移动点。");
    Writer << Build.Mapping << Build.Surface << Build.Normals;
    if (bKeepRuntimeSource)
    {
        Source = Built;
        FMemoryWriter SourceWriter(Source, true);
        SourceWriter.Seek(Source.Num());
        SourceWriter << Build.Faces << Build.AuthoringMetres << Build.Selection;
    }
    Build.Simulation.SerializeBuiltData(Writer);
    if (Writer.IsError()) return TEXT("代理序列化失败");
    Modify();
    TargetMesh = Mesh;
    FormatVersion = CurrentFormat;
    BuilderVersion = CurrentBuilder;
    LODSignature = Signature;
    NativeSection = Section;
    NativeVertices = Region.RenderVertices;
    NativeTriangles = Region.Triangles;
    NativeAttributes = Attributes;
    NativeSimplification = Simplification;
    PayloadHash = BytesDigest(Built);
    Payload = MoveTemp(Built);
    RuntimeSourceVersion = Source.IsEmpty() ? 0 : CurrentRuntimeSource;
    RuntimeSourceHash = Source.IsEmpty() ? FString() : BytesDigest(Source);
    RuntimeSource = MoveTemp(Source);
    ++InspectionRevision;
    MarkPackageDirty();
    return {};
}
#endif
