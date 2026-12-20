// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimNode_UCSJointBones.h"
#include "UCSBonePhysicsPreset.h"
#include "Animation/AnimInstanceProxy.h"

#if WITH_EDITOR
void FAnimNode_UCSJointBones::CollectSimulatedBoneNames(const FBoneContainer& Bones, TSet<FName>& OutBoneNames) const
{
    for (const FGroupRuntime& Group : Runtime)
    {
        Group.GetNode().CollectSimulatedBoneNames(Bones, OutBoneNames);
    }
}
#endif

FString FAnimNode_UCSJointBones::ValidateConfiguration() const
{
    TSet<FName> Names;
    for (const auto& Group : Groups)
    {
        if (Group.Name.IsNone() || Names.Contains(Group.Name)) return TEXT("骨骼布料组需要互不重复的非空组名。");
        if (Group.Roots.IsEmpty()) return FString::Printf(TEXT("组 %s 尚未设置根骨骼。"),*Group.Name.ToString());
        Names.Add(Group.Name);
    }
    for (const auto& Pair : CollisionPairs)
        if (Pair.GroupA==Pair.GroupB || !Names.Contains(Pair.GroupA) || !Names.Contains(Pair.GroupB))
            return TEXT("互碰撞组对必须引用两个有效且不同的组名。");
    return FString();
}

void FAnimNode_UCSJointBones::InitializeContactGeometry(FGroupRuntime& Group)
{
    Group.GetNode().BuildMutualContactTopology(Group.ContactEdges, Group.ContactFixed,
        Group.ContactPaint, Group.ContactDepth);
}

void FAnimNode_UCSJointBones::InitializeBoneReferences(const FBoneContainer& Bones)
{
    Runtime.Reset(); Pairs.Reset(); SharedAnchors.Reset();
    LastError=ValidateConfiguration();
    if (!LastError.IsEmpty()) return;
    TMap<int32,bool> Owners;
    for (int32 GroupIndex=0; GroupIndex<Groups.Num(); ++GroupIndex)
    {
        const auto& Config=Groups[GroupIndex];
        auto& Group=Runtime.AddDefaulted_GetRef();
        Group.ExternalNode=ExternalNodes.IsValidIndex(GroupIndex)?ExternalNodes[GroupIndex]:nullptr;
        auto& Node=Group.GetNode();
        if (!Group.ExternalNode)
        {
            if (Config.PhysicsPreset) Config.PhysicsPreset->Apply(Node);
            Node.Mode=EUCSBoneMode::BoneCloth;
            Node.Roots=Config.Roots;
            Node.FixedBones=Config.FixedBones;
            Node.ExcludedBranches=Config.ExcludedBranches;
            Node.Connection=Config.Connection;
            Node.StaticColliderAssets=Config.StaticColliderAssets;
            Node.Colliders=Config.LegacyColliders;
            Node.Frequency=Frequency; Node.MaxSteps=MaxSteps;
            Node.InitializeBoneReferences(Bones);
        }
        if (Node.Particles.IsEmpty()) LastError=FString::Printf(TEXT("组 %s 未找到可求值的骨骼。"),*Config.Name.ToString());
        for (int32 I=0; I<Node.Particles.Num(); ++I)
        {
            const auto& P=Node.Particles[I];
            const int32 Bone=P.Bone.GetInt();
            const bool Fixed=Node.Mode==EUCSBoneMode::BoneCloth && P.Parent==INDEX_NONE;
            if (const bool* Existing=Owners.Find(Bone))
            {
                if (!Fixed || !*Existing) LastError=TEXT("不同组包含重复的活动骨骼，请调整根骨骼或排除分支。");
                SharedAnchors.Add(Bone);
            }
            Owners.Add(Bone,Fixed);
        }
    }
    for (auto& Group : Runtime) InitializeContactGeometry(Group);
    TSet<FIntPoint> Seen;
    for (const auto& Config : CollisionPairs)
    {
        int32 A=Groups.IndexOfByPredicate([&](const auto& G){return G.Name==Config.GroupA;});
        int32 B=Groups.IndexOfByPredicate([&](const auto& G){return G.Name==Config.GroupB;});
        if (A>B) Swap(A,B);
        const FIntPoint Key(A,B);
        if (Seen.Contains(Key)) continue;
        Seen.Add(Key);
        Pairs.Add(Key);
    }
    ResetDynamics(ETeleportType::ResetPhysics);
}

void FAnimNode_UCSJointBones::ResetDynamics(ETeleportType Type)
{
    Pending=0; CompletedSteps=0;
    SimulationContacts.Reset();
    DisplayContacts.Reset();
    ContactInputs.Reset();
    for (auto& Group : Runtime) { Group.GetNode().ResetStandaloneDynamics(); Group.LastRender.Reset(); }
}

void FAnimNode_UCSJointBones::UpdateInternal(const FAnimationUpdateContext& Context)
{
    Pending+=FMath::Max(0.f,Context.GetDeltaTime());
}

void FAnimNode_UCSJointBones::SolveMutualContacts(TArray<FAnimNode_UCSBones::FSimulationFrame>& Frames,FVector Origin,bool bDisplay)
{
    ContactInputs.SetNum(Runtime.Num(),EAllowShrinking::No);
    for (int32 Index=0; Index<Runtime.Num(); ++Index)
    {
        const auto& Config=Groups[Index];
        auto& Group=Runtime[Index];
        auto& Node=Group.GetNode();
        auto& Frame=Frames[Index];
        const int32 Count=Node.Particles.Num();
        Group.ContactPositions.SetNumUninitialized(Count);
        Group.ContactOld.SetNumUninitialized(Count);
        Group.ContactWorldPredicted.SetNumUninitialized(Count);
        Group.ContactFriction.SetNumUninitialized(Count);
        for (int32 Particle=0; Particle<Count; ++Particle)
        {
            const auto& P=Node.Particles[Particle];
            const FVector Current=bDisplay?Frame.Display[Particle]:P.Position;
            const FVector Previous=bDisplay?(Group.LastRender.IsValidIndex(Particle)?Group.LastRender[Particle]:
                Frame.Poses[Particle].GetLocation()):Group.OldPositions[Particle];
            Group.ContactWorldPredicted[Particle]=Current;
            Group.ContactPositions[Particle]=FVector3f(Current-Origin);
            Group.ContactOld[Particle]=FVector3f(Previous-Origin);
            Group.ContactFriction[Particle]=float(P.ContactWeight);
            Group.ContactFixed[Particle]=Node.IsMutualParticleFixed(Particle) || (bDisplay && Frame.DisplayWeight<=0.);
        }
        Group.ContactPredicted=Group.ContactPositions;
        auto& Input=ContactInputs[Index];
        Input.Position=Group.ContactPositions;
        Input.PhysicalPosition=Group.ContactOld;
        Input.Friction=Group.ContactFriction;
        Input.Fixed=Group.ContactFixed;
        Input.PaintAttributes=Group.ContactPaint;
        Input.Depth=Group.ContactDepth;
        Input.ContactEdges=Group.ContactEdges;
        Input.Triangles=Node.Faces;
        Input.bRecoverInitialOverlaps=true;
        Input.bRefreshEdgeParameters=Node.Mode==EUCSBoneMode::BoneSpring;
        Input.ContactRecoveryKey=Index+1;
        Input.SolverPlaneNormal=Frame.bPlanar?FVector3f(Frame.PlaneNormal):FVector3f::ZeroVector;
        for (int32 Sample=0; Sample<16; ++Sample)
            Input.Thickness[Sample]=float(.01*Frame.Scale*FMath::Max(.001f,Config.SurfaceThickness)*
                FMath::Max(0.f,Config.ThicknessByDepth.GetRichCurveConst()->Eval(Sample/15.f,1.f)));
        Input.ClothMass=FMath::Clamp(Config.ClothMass,0.f,1.f);
        const bool bSpring=Node.Mode==EUCSBoneMode::BoneSpring;
        const bool bBody=!(bDisplay?Frame.FrameShapes:Frame.Shapes).IsEmpty();
        const bool bCrossChain=!bDisplay && Node.MaxCrossChainDistance>0 && !Node.Links.IsEmpty();
        if (bSpring || bBody || bCrossChain)
            Input.ProjectStaticSurface=[&Group,&Node,&Frame,bDisplay,bSpring](TArrayView<FVector3f> Points,TBitArray<>& Dirty)
            {
                auto PositionAt=[&](int32 Particle)->FVector&
                {
                    return bDisplay?Frame.Display[Particle]:Node.Particles[Particle].Position;
                };
                bool bHasCorrection=false;
                for (int32 Particle=0; Particle<Points.Num(); ++Particle)
                {
                    const FVector Delta(Points[Particle]-Group.ContactPredicted[Particle]);
                    PositionAt(Particle)=Group.ContactWorldPredicted[Particle]+Delta;
                    bHasCorrection |= !Delta.IsNearlyZero(1.e-8);
                }
                if (!bHasCorrection) return;
                if (bSpring) Node.ReconcileMutualSpring(Frame,bDisplay);
                else
                {
                    if (!bDisplay) Node.LimitCrossChainDistance(Frame.Scale,PositionAt);
                    Node.ProjectRemainingContacts(bDisplay?Frame.FrameShapes:Frame.Shapes,Frame.Scale,Frame.ContactPlaneNormal,
                        [&](int32 Particle)->const FVector& { return PositionAt(Particle); },
                        [&](int32 Particle,const FVector& Delta)
                        {
                            if (bDisplay) Frame.Display[Particle]+=Delta*Frame.DisplayWeight;
                            else
                            {
                                auto& P=Node.Particles[Particle];
                                P.Position+=Delta; P.Previous+=Delta; P.StepStart+=Delta;
                            }
                        },true);
                }
                for (int32 Particle=0; Particle<Points.Num(); ++Particle)
                    if (!Group.ContactFixed[Particle])
                    {
                        const FVector Before=Group.ContactWorldPredicted[Particle]+FVector(Points[Particle]-Group.ContactPredicted[Particle]);
                        const FVector Delta=PositionAt(Particle)-Before;
                        Points[Particle]+=FVector3f(Delta);
                        if (Delta.SquaredLength()>FMath::Square(.01)) Dirty[Particle]=true;
                    }
            };
    }

    auto& Solver=bDisplay?DisplayContacts:SimulationContacts;
    ContactCounts+=Solver.Solve(ContactInputs,Pairs);
    for (int32 Index=0; Index<Runtime.Num(); ++Index)
    {
        ContactInputs[Index].ProjectStaticSurface=UCSMesh::FContactTeamInput::FStaticSurfaceProjection();
        auto& Group=Runtime[Index];
        auto& Node=Group.GetNode();
        auto& Frame=Frames[Index];
        bool bMoved=false;
        for (int32 Particle=0; Particle<Group.ContactPositions.Num(); ++Particle)
        {
            const FVector Delta(Group.ContactPositions[Particle]-Group.ContactPredicted[Particle]);
            const FVector Result=Group.ContactWorldPredicted[Particle]+Delta;
            if (bDisplay) Frame.Display[Particle]=Result;
            else Node.Particles[Particle].Position=Result;
            bMoved |= !Delta.IsNearlyZero(1.e-8);
        }
        if (bMoved && Node.Mode==EUCSBoneMode::BoneSpring) Node.ReconcileMutualSpring(Frame,bDisplay);
    }
}

void FAnimNode_UCSJointBones::PublishIntersections(const TArray<FAnimNode_UCSBones::FSimulationFrame>& Frames,
    FVector Origin,bool bDisplay)
{
    for (int32 Index=0; Index<Runtime.Num(); ++Index)
    {
        auto& Group=Runtime[Index];
        const auto& Node=Group.GetNode();
        for (int32 Particle=0; Particle<Group.ContactOld.Num(); ++Particle)
        {
            const FVector Current=bDisplay?Frames[Index].Display[Particle]:Node.Particles[Particle].Position;
            Group.ContactOld[Particle]=FVector3f(Current-Origin);
        }
    }
    auto& Solver=bDisplay?DisplayContacts:SimulationContacts;
    ContactCounts.Z+=Solver.FinishIntersections(ContactInputs);
}

void FAnimNode_UCSJointBones::EvaluateSkeletalControl_AnyThread(FComponentSpacePoseContext& Output,TArray<FBoneTransform>& Out)
{
    ContactCounts=FIntVector::ZeroValue;
    const FVector Origin=Output.AnimInstanceProxy->GetComponentTransform().GetLocation();
    const bool Restart=Runtime.ContainsByPredicate([&](const auto& Group)
    {
        const auto& Node=Group.GetNode();
        return Node.bReset || (Node.TeleportDistance>0 && FVector::DistSquared(Node.LastOrigin,Origin)>FMath::Square(Node.TeleportDistance));
    });
    if (Restart)
    {
        const float Delta=Pending;
        ResetDynamics(ETeleportType::ResetPhysics);
        Pending=Delta;
    }
    TArray<FAnimNode_UCSBones::FSimulationFrame> Frames;
    Frames.SetNum(Runtime.Num());
    for (int32 I=0; I<Runtime.Num(); ++I)
    {
        auto& Node=Runtime[I].GetNode();
        Node.Pending=Pending;
        if (ExternalNodes.IsEmpty()) Node.bDrawBones=bDrawBones;
        const int32 OwnFrequency=Node.Frequency, OwnMaxSteps=Node.MaxSteps;
        Node.Frequency=Frequency; Node.MaxSteps=MaxSteps;
        const bool Ready=Node.PrepareSimulationFrame(Output,Frames[I]);
        Node.Frequency=OwnFrequency; Node.MaxSteps=OwnMaxSteps;
        if (!Ready) { Pending=0; return; }
#if WITH_EDITOR
        Runtime[I].AnimatedTargets.Reset();
        for (const auto& Pose : Frames[I].Poses) Runtime[I].AnimatedTargets.Add(Pose.GetLocation());
#endif
    }
    Pending=0;
    const bool Mutual=bEnableMutualCollision && !Pairs.IsEmpty();
    if (!Mutual) { SimulationContacts.Reset(); DisplayContacts.Reset(); }
    if (Mutual && Frames[0].Count) SimulationContacts.BeginUpdate();
    for (int32 Step=0; Step<Frames[0].Count; ++Step)
    {
        for (int32 I=0; I<Runtime.Num(); ++I)
        {
            auto& Group=Runtime[I];
            Group.OldPositions.Reset();
            for (const auto& P : Group.GetNode().Particles) Group.OldPositions.Add(P.Position);
            Group.GetNode().AdvanceSimulationStep(Frames[I]);
        }
        if (Mutual) SolveMutualContacts(Frames,Origin,false);
        for (int32 I=0; I<Runtime.Num(); ++I) Runtime[I].GetNode().FinishSimulationStep(Frames[I]);
        ++CompletedSteps;
    }
    if (Mutual && Frames[0].Count) PublishIntersections(Frames,Origin,false);
    for (int32 I=0; I<Runtime.Num(); ++I)
    {
        auto& Node=Runtime[I].GetNode();
        const float OwnBlend=Node.BlendWeight;
        if (!ExternalNodes.IsEmpty()) Node.BlendWeight*=Node.GetAlpha();
        Node.BuildSimulationDisplay(Frames[I]);
        Node.BlendWeight=OwnBlend;
    }
    if (Mutual)
    {
        DisplayContacts.BeginUpdate();
        SolveMutualContacts(Frames,Origin,true);
        PublishIntersections(Frames,Origin,true);
    }
    for (int32 I=0; I<Runtime.Num(); ++I)
    {
        auto& Group=Runtime[I];
        Group.LastRender.Reset();
        Group.LastRender.Append(Frames[I].Display.GetData(),Frames[I].Display.Num());
#if WITH_EDITOR
        Group.RenderShapes=Frames[I].FrameShapes;
#endif
        Group.GetNode().WriteSimulationPose(Output,Frames[I],Out);
    }
    Out.RemoveAll([&](const FBoneTransform& Bone){return SharedAnchors.Contains(Bone.BoneIndex.GetInt());});
    Out.Sort([](const FBoneTransform& A,const FBoneTransform& B){return A.BoneIndex<B.BoneIndex;});
}
