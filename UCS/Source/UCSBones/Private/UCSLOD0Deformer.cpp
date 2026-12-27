// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSLOD0Deformer.h"
#include "UCSGarmentRenderer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalRenderPublic.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RayTracingGeometry.h"
#include "Misc/Crc.h"

UMeshDeformerInstance* UUCSLOD0Deformer::CreateInstance(UMeshComponent* Component, UMeshDeformerInstanceSettings*)
{
    auto* Instance = NewObject<UUCSLOD0Instance>(Component);
    Instance->Component = Cast<USkinnedMeshComponent>(Component);
    return Instance;
}

void UUCSLOD0Instance::EnqueueWork(const FEnqueueWorkDesc& Desc)
{
    if (bWritebackPaused || Desc.WorkLoadType != WorkLoad_Update || !Component.IsValid()) return;
    auto* Object = Component->MeshObject;
    if (!Object || !Frame) return;
    if (Frame->bRuntimeGarment)
    {
        UCSQueueGarmentFrame(Desc.Scene, Component->GetPrimitiveSceneId(), Object, Frame, ResourceLifetime);
        return;
    }
    ENQUEUE_RENDER_COMMAND(UCSUploadSkirt)([Object, Data=Frame, Fallback=Desc.FallbackDelegate](FRHICommandListImmediate& RHICmdList)
    {
        const int32 LOD = Object->GetLOD();
        const auto& Mesh = Object->GetSkeletalMeshRenderData();
        if (!Object->IsGPUSkinMesh())
        {
            Fallback.ExecuteIfBound();
            return;
        }
        if (!Data || LOD != Data->LOD ||
            !Mesh.LODRenderData.IsValidIndex(LOD) || Mesh.PendingFirstLODIdx > LOD ||
            Mesh.LODRenderData[LOD].GetNumVertices() != Data->Positions.Num() ||
            Data->Tangents.Num() != 2 * Data->Positions.Num())
        {
            if (Mesh.LODRenderData.IsValidIndex(LOD) && Mesh.PendingFirstLODIdx <= LOD)
                FSkeletalMeshDeformerHelpers::ResetVertexFactoryBufferOverrides(Object, LOD);
            Fallback.ExecuteIfBound();
            return;
        }
        if (Data->Positions.IsEmpty() ||
            FSkeletalMeshDeformerHelpers::GetIndexOfFirstAvailableSection(Object, LOD) == INDEX_NONE)
        {
            Fallback.ExecuteIfBound();
            return;
        }
        FRDGBuilder Graph(RHICmdList);
        FRDGExternalAccessQueue External;
        auto* Position = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryPositionBuffer(Graph, External, Object, LOD, TEXT("UCS.Positions"));
        auto* Tangent = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryTangentBuffer(Graph, External, Object, LOD, TEXT("UCS.Tangents"));
        Graph.QueueBufferUpload(Position, Data->Positions.GetData(), Data->Positions.Num() * sizeof(FVector3f));
        Graph.QueueBufferUpload(Tangent, Data->Tangents.GetData(), Data->Tangents.Num() * sizeof(FPackedRGBA16N));
        TUniquePtr<FRHIGPUBufferReadback> ReadPosition, ReadTangent;
        if (Data->VerifiedUpload)
        {
            ReadPosition = MakeUnique<FRHIGPUBufferReadback>(TEXT("UCSReadPosition"));
            ReadTangent = MakeUnique<FRHIGPUBufferReadback>(TEXT("UCSReadTangent"));
            AddEnqueueCopyPass(Graph, ReadPosition.Get(), Position, Data->Positions.Num() * sizeof(FVector3f));
            AddEnqueueCopyPass(Graph, ReadTangent.Get(), Tangent, Data->Tangents.Num() * sizeof(FPackedRGBA16N));
        }
        TRefCountPtr<FRDGPooledBuffer> VerifiedPosition;
        if (Data->Channels) VerifiedPosition=Graph.ConvertToExternalBuffer(Position);
        External.Submit(Graph);
        FSkeletalMeshDeformerHelpers::UpdateVertexFactoryBufferOverrides(Graph, Object, LOD, false);
        Graph.Execute();
        if (ReadPosition)
        {
            RHICmdList.SubmitAndBlockUntilGPUIdle();
            auto Matches = [](FRHIGPUBufferReadback& Read, const void* Expected, uint32 Bytes)
            {
                if (!Read.IsReady()) return false;
                const void* Actual = Read.Lock(Bytes);
                const bool Equal = Actual && FMemory::Memcmp(Actual, Expected, Bytes) == 0;
                Read.Unlock();
                return Equal;
            };
            *Data->VerifiedUpload = Matches(*ReadPosition, Data->Positions.GetData(), Data->Positions.Num() * sizeof(FVector3f))
                && Matches(*ReadTangent, Data->Tangents.GetData(), Data->Tangents.Num() * sizeof(FPackedRGBA16N));
            if (Data->Channels)
            {
                auto& Proof=*Data->Channels;
                const uint32 Bytes=Data->Positions.Num()*sizeof(FVector3f);
                Proof.CurrentCRC=FCrc::MemCrc32(Data->Positions.GetData(), Bytes);
                const int32 Section=FSkeletalMeshDeformerHelpers::GetIndexOfFirstAvailableSection(Object,LOD);
                const auto* VF=Object->GetStaticSkinVertexFactory(LOD, Section, ESkinVertexFactoryMode::Default);
                if (VF && VF->GetType() && VF->GetType()->GetFName()==FName(TEXT("FLocalVertexFactory")))
                {
                    const auto* Pass=static_cast<const FGPUSkinPassthroughVertexFactory*>(VF);
                    auto* Uniform=Pass->LooseParametersUniformBuffer.GetReference();
                    if (Uniform)
                    for (int I=0; I<Uniform->GetResourceTable().Num(); ++I)
                    {
                        const auto Offset=Uniform->GetLayout().Resources[I].MemberOffset;
                        auto* SRV=static_cast<FRHIShaderResourceView*>(Uniform->GetResourceTable()[I].GetReference());
                        if (!SRV) continue;
                        FRHIBuffer* Buffer=SRV->GetBuffer();
                        if (Offset==STRUCT_OFFSET(FGPUSkinPassThroughFactoryLooseParameters,PositionBuffer))
                            Proof.CurrentBound=Buffer==VerifiedPosition->GetRHI();
                        if (Offset!=STRUCT_OFFSET(FGPUSkinPassThroughFactoryLooseParameters,PreviousPositionBuffer) ||
                            !Buffer || Buffer->GetSize()<Bytes) continue;
                        FRHIGPUBufferReadback Previous(TEXT("UCSPreviousPosition"));
                        Previous.EnqueueCopy(RHICmdList,Buffer,Bytes);
                        RHICmdList.SubmitAndBlockUntilGPUIdle();
                        if (Previous.IsReady())
                        {
                            const void* P=Previous.Lock(Bytes);
                            if (P) { Proof.PreviousCRC=FCrc::MemCrc32(P,Bytes); Proof.HasPrevious=true; }
                            Previous.Unlock();
                        }
                    }
                }
#if RHI_RAYTRACING
                if (const auto* Geometry=Object->GetRayTracingGeometry())
                {
                    Proof.HasBLAS=Geometry->GetRHI()!=nullptr;
                    for (const auto& Segment : Geometry->Initializer.Segments)
                    {
                        ++Proof.RaySegments;
                        if (Segment.VertexBuffer==VerifiedPosition->GetRHI()) ++Proof.MatchingRaySegments;
                    }
                }
#endif
            }
        }
    });
}
