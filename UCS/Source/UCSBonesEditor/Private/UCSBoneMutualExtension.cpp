// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSBoneMutualExtension.h"
#include "AnimGraphNode_UCSBones.h"
#include "UCSBoneMutualSetup.h"
#include "AnimationGraphSchema.h"
#include "IAnimBlueprintCompilationContext.h"
#include "IAnimBlueprintCopyTermDefaultsContext.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Algo/Reverse.h"

void UAnimGraphNode_UCSBones::GetRequiredExtensions(TArray<TSubclassOf<UAnimBlueprintExtension>>& Extensions) const
{
    Super::GetRequiredExtensions(Extensions);
    Extensions.AddUnique(UUCSBoneMutualExtension::StaticClass());
}

void UAnimGraphNode_UCSBones::OnCopyTermDefaultsToDefaultObject(IAnimBlueprintCopyTermDefaultsContext& Context,
    IAnimBlueprintNodeCopyTermDefaultsContext& NodeContext,IAnimBlueprintGeneratedClassCompiledData& Data)
{
    Super::OnCopyTermDefaultsToDefaultObject(Context,NodeContext,Data);
    auto& Dest=NodeContext.GetDestinationNode<FAnimNode_UCSBones>();
    Dest.CompiledNodeGuid = NodeGuid;
    if (Dest.CompiledMutual && Dest.CompiledMutual->MemberNodeIndices.IsValidIndex(Dest.CompiledMutualGroupIndex))
    {
        // Keep cooked relationships under the generated class, never an editor graph.
        UObject* CompiledClass=NodeContext.GetClassDefaultObject()->GetClass();
        if (Dest.CompiledMutual->GetOuter()!=CompiledClass)
        {
            const FName Name=MakeUniqueObjectName(CompiledClass,UUCSBoneMutualSetup::StaticClass());
            Dest.CompiledMutual->Rename(*Name.ToString(),CompiledClass,REN_DontCreateRedirectors|REN_NonTransactional);
        }
        Dest.CompiledMutual->MemberNodeIndices[Dest.CompiledMutualGroupIndex]=NodeContext.GetNodePropertyIndex();
    }
}

void UUCSBoneMutualExtension::HandlePreProcessAnimationNodes(TArrayView<UAnimGraphNode_Base*> Nodes,
    IAnimBlueprintCompilationContext& Context,IAnimBlueprintGeneratedClassCompiledData&)
{
    TArray<UAnimGraphNode_UCSBones*> Bones;
    TMap<FGuid,UAnimGraphNode_UCSBones*> ById;
    for (auto* N : Nodes)
        if (auto* Bone=Cast<UAnimGraphNode_UCSBones>(N))
        {
            Bone->Node.CompiledNodeGuid = Bone->NodeGuid;
            Bone->Node.CompiledMutual=nullptr; Bone->Node.CompiledMutualGroupIndex=INDEX_NONE;
            Bones.Add(Bone); ById.Add(Bone->NodeGuid,Bone);
        }
    TArray<TPair<UAnimGraphNode_UCSBones*,UAnimGraphNode_UCSBones*>> Links;
    for (auto* Bone : Bones)
    {
        if (!Bone->Node.bEnableMutualCollision) continue;
        for (const auto& Target : Bone->Node.MutualCollision.ClothNodes)
        {
            if (!Target.NodeId.IsValid()) continue; // Cleared picker row.
            auto* Found=ById.FindRef(Target.NodeId);
            if (!Found || Found==Bone)
            {
                Context.GetMessageLog().Error(TEXT("@@ 的互碰撞目标无效，请重新选择另一个 UCS 骨骼布料或骨骼弹簧节点。"),Bone);
                continue;
            }
            Links.Add({Bone,Found});
        }
    }
    const auto* Schema=GetDefault<UAnimationGraphSchema>();
    TSet<UAnimGraphNode_UCSBones*> Done;
    for (auto* Seed : Bones)
    {
        if (Done.Contains(Seed) || !Links.ContainsByPredicate([&](const auto& L){return L.Key==Seed || L.Value==Seed;})) continue;
        TArray<UAnimGraphNode_UCSBones*> Members{Seed};
        for (int32 I=0; I<Members.Num(); ++I)
            for (const auto& Link : Links)
            {
                if (Link.Key==Members[I]) Members.AddUnique(Link.Value);
                if (Link.Value==Members[I]) Members.AddUnique(Link.Key);
            }
        for (auto* Member : Members) Done.Add(Member);
        TArray<UAnimGraphNode_UCSBones*> Ordered;
        for (auto* Last : Members)
        {
            TArray<UAnimGraphNode_UCSBones*> Reverse;
            TSet<UEdGraphNode*> Visited;
            UEdGraphNode* Current=Last;
            while (Current && !Visited.Contains(Current))
            {
                Visited.Add(Current);
                if (auto* Bone=Cast<UAnimGraphNode_UCSBones>(Current); Bone && Members.Contains(Bone)) Reverse.Add(Bone);
                UEdGraphPin* Input=nullptr;
                bool Multiple=false;
                for (auto* Pin : Current->Pins)
                    if (Pin->Direction==EGPD_Input && Schema->IsPosePin(Pin->PinType) && !Pin->LinkedTo.IsEmpty())
                    {
                        if (Input || Pin->LinkedTo.Num()!=1) { Multiple=true; break; }
                        Input=Pin;
                    }
                Current=(!Multiple && Input)?Input->LinkedTo[0]->GetOwningNode():nullptr;
            }
            if (Reverse.Num()==Members.Num()) { Algo::Reverse(Reverse); Ordered=MoveTemp(Reverse); break; }
        }
        bool Valid=Ordered.Num()==Members.Num();
        for (auto* Member : Members)
        {
            auto* Output=Member->FindPin(TEXT("Pose"));
            if (!Output || Output->LinkedTo.Num()!=1) Valid=false;
        }
        if (!Valid)
        {
            Context.GetMessageLog().Error(TEXT("@@ 的互碰撞节点必须位于同一条已连接的姿态链中，不能跨混合分支选择。"),Seed);
            continue;
        }
        auto* Setup=NewObject<UUCSBoneMutualSetup>(const_cast<UBlueprint*>(Context.GetBlueprint()));
        Setup->MemberNodeIndices.Init(INDEX_NONE,Ordered.Num());
        for (int32 I=0; I<Ordered.Num(); ++I)
        {
            Ordered[I]->Node.CompiledMutual=Setup;
            Ordered[I]->Node.CompiledMutualGroupIndex=I;
        }
        for (const auto& Link : Links)
        {
            int32 A=Ordered.IndexOfByKey(Link.Key),B=Ordered.IndexOfByKey(Link.Value);
            if (A==INDEX_NONE || B==INDEX_NONE) continue;
            if (A>B) Swap(A,B);
            Setup->Pairs.AddUnique(FIntPoint(A,B));
        }
    }
}
