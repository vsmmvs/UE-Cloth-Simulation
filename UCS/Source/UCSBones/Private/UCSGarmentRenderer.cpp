// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSGarmentRenderer.h"
#include "ComputeSystemInterface.h"
#include "ComputeWorkerInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderPublic.h"

namespace
{
struct FGarmentFrameRequest
{
    FSkeletalMeshObject* Expected;
    TSharedPtr<const FUCSLOD0Frame, ESPMode::ThreadSafe> Frame;
    TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Lifetime;
};

// UE updates the scene's primitive proxies and skin vertex factories before this worker runs.
class FGarmentSceneWorker final : public IComputeTaskWorker
{
public:
    TMap<FPrimitiveComponentId, FGarmentFrameRequest> Pending;

    bool HasWork(FName Group) const override
    {
        return Group == ComputeTaskExecutionGroup::EndOfFrameUpdate && !Pending.IsEmpty();
    }

    void SubmitWork(FComputeContext& Context) override
    {
        TMap<FPrimitiveComponentId, FGarmentFrameRequest> Requests;
        Swap(Requests, Pending);
        auto& Graph = Context.GraphBuilder;
        FRDGExternalAccessQueue External;
        uint64 ProfileFrame = 0, ProfileStart = 0, ProfileBytes = 0;
        int32 ProfileActors = 0, ProfileParticles = 0, ProfileSteps = 0;
        for (const auto& Entry : Requests)
        {
            const auto& Request = Entry.Value;
            if (!Request.Lifetime->Load()) continue;
            auto* Object = FSkeletalMeshDeformerHelpers::GetSkeletalMeshObject(const_cast<FSceneInterface*>(Context.Scene), Entry.Key);
            if (!Object || Object != Request.Expected || !Object->IsGPUSkinMesh()) continue;
            const auto Data = Request.Frame;
            const auto& Mesh = Object->GetSkeletalMeshRenderData();
            const int32 LOD = Object->GetLOD();
            if (Data->LOD != LOD || !Mesh.LODRenderData.IsValidIndex(LOD) || Mesh.PendingFirstLODIdx > LOD ||
                Mesh.LODRenderData[LOD].GetNumVertices() != Data->Positions.Num() ||
                Data->Positions.IsEmpty() || Data->Tangents.Num() != 2 * Data->Positions.Num() ||
                FSkeletalMeshDeformerHelpers::GetIndexOfFirstAvailableSection(Object, LOD) == INDEX_NONE) continue;
            if (Data->bHoldSample)
            {
                if (Data->SubmittedObject == Object && Data->SubmittedLifetime.Pin() == Request.Lifetime) continue;
                Data->SubmittedObject = Object;
                Data->SubmittedLifetime = Request.Lifetime;
            }
            if (Data->ProfileFrame)
            {
                if (!ProfileStart) ProfileStart = FPlatformTime::Cycles64();
                ProfileFrame = Data->ProfileFrame;
                ProfileBytes += uint64(Data->Positions.Num())*sizeof(FVector3f) + uint64(Data->Tangents.Num())*sizeof(FPackedRGBA16N);
                ++ProfileActors;
                ProfileParticles += Data->ProfileParticles;
                ProfileSteps = Data->ProfileSteps;
            }
            auto* P = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryPositionBuffer(Graph, External, Object, LOD, TEXT("UCS.GarmentPositions"));
            auto* T = FSkeletalMeshDeformerHelpers::AllocateVertexFactoryTangentBuffer(Graph, External, Object, LOD, TEXT("UCS.GarmentTangents"));
            Graph.QueueBufferUpload(P, MakeArrayView(Data->Positions));
            Graph.QueueBufferUpload(T, MakeArrayView(Data->Tangents));
            FSkeletalMeshDeformerHelpers::UpdateVertexFactoryBufferOverrides(Graph, Object, LOD, false);
            if (Data->VerifiedUpload)
            {
                auto Positions = MakeShared<FRHIGPUBufferReadback>(TEXT("UCSGarmentPositionReadback"));
                auto Tangents = MakeShared<FRHIGPUBufferReadback>(TEXT("UCSGarmentTangentReadback"));
                AddEnqueueCopyPass(Graph, &Positions.Get(), P, Data->Positions.Num() * sizeof(FVector3f));
                AddEnqueueCopyPass(Graph, &Tangents.Get(), T, Data->Tangents.Num() * sizeof(FPackedRGBA16N));
                Graph.AddPostExecuteCallback([Data, Positions, Tangents]()
                {
                    FRHICommandListExecutor::GetImmediateCommandList().SubmitAndBlockUntilGPUIdle();
                    auto Matches = [](FRHIGPUBufferReadback& Read, const auto& Array)
                    {
                        if (!Read.IsReady()) return false;
                        const uint32 Bytes = Array.Num() * sizeof(Array[0]);
                        const void* Actual = Read.Lock(Bytes);
                        const bool Ok = Actual && FMemory::Memcmp(Actual, Array.GetData(), Bytes) == 0;
                        Read.Unlock();
                        return Ok;
                    };
                    *Data->VerifiedUpload = Matches(*Positions, Data->Positions) && Matches(*Tangents, Data->Tangents);
                });
            }
        }
        External.Submit(Graph);
        if (ProfileStart)
            UE_LOG(LogTemp, Display, TEXT("UCS PROFILE UPLOAD %llu %d %d %d %llu %.6f"), ProfileFrame, ProfileActors,
                   ProfileParticles, ProfileSteps, ProfileBytes, FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64()-ProfileStart));
    }
};

class FGarmentRenderSystem final : public IComputeSystem
{
public:
    FCriticalSection Lock;
    TMap<const FSceneInterface*, TSharedPtr<FGarmentSceneWorker, ESPMode::ThreadSafe>> Workers;

    void CreateWorkers(const FSceneInterface* Scene, TArray<IComputeTaskWorker*>& Out) override
    {
        FScopeLock Guard(&Lock);
        Out.Add(Workers.Add(Scene, MakeShared<FGarmentSceneWorker, ESPMode::ThreadSafe>()).Get());
    }
    void DestroyWorkers(const FSceneInterface* Scene, TArray<IComputeTaskWorker*>& Out) override
    {
        FScopeLock Guard(&Lock);
        if (auto* Worker = Workers.Find(Scene)) Out.RemoveSingleSwap(Worker->Get());
        Workers.Remove(Scene);
    }
};
FGarmentRenderSystem System;
}

void UCSRegisterGarmentRenderer() { ComputeSystemInterface::RegisterSystem(&System); }
void UCSUnregisterGarmentRenderer() { ComputeSystemInterface::UnregisterSystem(&System); }

void UCSQueueGarmentFrame(const FSceneInterface* Scene, FPrimitiveComponentId Id, FSkeletalMeshObject* Expected,
    TSharedPtr<const FUCSLOD0Frame, ESPMode::ThreadSafe> Frame, TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Lifetime)
{
    if (!Lifetime || !Lifetime->Load() || !Id.IsValid()) return;
    TSharedPtr<FGarmentSceneWorker, ESPMode::ThreadSafe> Worker;
    {
        FScopeLock RegistryGuard(&System.Lock);
        Worker = System.Workers.FindRef(Scene);
    }
    if (!Worker) return;
    // Preserve frame order relative to the renderer when the game thread runs ahead.
    ENQUEUE_RENDER_COMMAND(UCSQueueGarment)([Worker, Id, Expected, Frame, Lifetime](FRHICommandListImmediate&)
    {
        if (Lifetime->Load()) Worker->Pending.Add(Id, {Expected, Frame, Lifetime});
    });
}
