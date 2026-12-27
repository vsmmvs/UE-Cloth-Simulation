// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimNode_UCSJointBones.h"
#include "UCSBonePhysicsPreset.h"
#include "UCSContactGeometry.h"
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
    // A pair of nested surfaces may have much less room than the authored
    // sum of radii, especially near pinned waistbands. Use the reference
    // skeleton, never the first animation sample (which may be intersecting).
    // Do not transfer a tight clearance to unrelated partners of a third layer.
    for (auto& Group : Runtime) Group.BindClearance.SetNum(Runtime.Num());
    for (FIntPoint Pair : Pairs)
    {
        FGroupRuntime& A=Runtime[Pair.X];
        FGroupRuntime& B=Runtime[Pair.Y];
        if (A.GetNode().Mode!=EUCSBoneMode::BoneCloth || B.GetNode().Mode!=EUCSBoneMode::BoneCloth ||
            A.GetNode().Faces.IsEmpty() || B.GetNode().Faces.IsEmpty()) continue;
        using namespace UCSMesh::ContactGeometry;
        auto Limits=[&](FGroupRuntime& G)->TArray<float>&
        {
            return G.BindClearance[&G==&A?Pair.Y:Pair.X];
        };
        auto Rest=[&](FGroupRuntime& G)
        {
            const auto& Node=G.GetNode();
            Limits(G).Init(TNumericLimits<float>::Max(),Node.Particles.Num()+G.ContactEdges.Num()+Node.Faces.Num());
            TArray<FVector3f> Result;
            for (const auto& P : Node.Particles)
            {
                FTransform T=Bones.GetRefPoseTransform(P.Bone);
                for (auto Parent=Bones.GetParentBoneIndex(P.Bone); Parent.IsValid(); Parent=Bones.GetParentBoneIndex(Parent))
                    T*=Bones.GetRefPoseTransform(Parent);
                Result.Add(FVector3f(T.GetLocation()));
            }
            return Result;
        };
        const auto X=Rest(A), Y=Rest(B);
        auto Record=[](float& Left,float& Right,float Gap)
        {
            // Keep a small positive target at exact coincidences.
            Gap=FMath::Max(.1f,Gap);
            Left=FMath::Min(Left,Gap);
            Right=FMath::Min(Right,Gap);
        };
        auto Points=[&](FGroupRuntime& G,FGroupRuntime& H,const auto& P,const auto& Q)
        {
            const auto& Faces=H.GetNode().Faces;
            for (int32 I=0; I<P.Num(); ++I)
                for (int32 J=0; J<Faces.Num(); ++J)
                {
                    const auto F=Faces[J];
                    const auto W=TriangleWeights(P[I],Q[F.X],Q[F.Y],Q[F.Z]);
                    Record(Limits(G)[I],Limits(H)[Q.Num()+H.ContactEdges.Num()+J],
                        (P[I]-WeightedPoint(W,Q[F.X],Q[F.Y],Q[F.Z])).Size());
                }
        };
        Points(A,B,X,Y); Points(B,A,Y,X);
        for (int32 I=0; I<A.ContactEdges.Num(); ++I)
            for (int32 J=0; J<B.ContactEdges.Num(); ++J)
            {
                const auto E=A.ContactEdges[I], F=B.ContactEdges[J];
                const auto ST=SegmentParameters(X[E.X],X[E.Y],Y[F.X],Y[F.Y],1.e-4f);
                Record(Limits(A)[X.Num()+I],Limits(B)[Y.Num()+J],
                    (FMath::Lerp(X[E.X],X[E.Y],ST.X)-FMath::Lerp(Y[F.X],Y[F.Y],ST.Y)).Size());
            }
        // The skinned hem commonly extends beyond the last sampled joint.
        // Leave room for the requested radius to separate the free end by
        // a fraction of a local segment. Use each chain's own length:
        // a shorter chain may never reach a global normalized depth of 1.
        auto AllowHem=[&](FGroupRuntime& G,const auto& Positions)
        {
            const auto& N=G.GetNode();
            TArray<float> Length,Extra;
            Length.Init(0.f,N.Particles.Num());
            Extra.Init(0.f,N.Particles.Num());
            for (const auto& P : N.Particles)
                Length[P.Root]=FMath::Max(Length[P.Root],P.Depth);
            for (int32 I=0; I<N.Particles.Num(); ++I)
            {
                const auto& P=N.Particles[I];
                if (P.Parent==INDEX_NONE || Length[P.Root]<=UE_SMALL_NUMBER) continue;
                const float U=P.Depth/Length[P.Root];
                const float Segment=(Positions[I]-Positions[P.Parent]).Size();
                // Half a segment is the sampling radius at the free end.
                // This is an upper bound; never add to the authored target.
                Extra[I]=.5f*Segment*U*U*U;
            }
            int32 Slot=0;
            for (float Value : Extra) Limits(G)[Slot++]+=Value;
            for (auto E : G.ContactEdges)
                Limits(G)[Slot++]+=.5f*(Extra[E.X]+Extra[E.Y]);
            for (auto F : N.Faces)
                Limits(G)[Slot++]+=(Extra[F.X]+Extra[F.Y]+Extra[F.Z])/3.f;
        };
        AllowHem(A,X); AllowHem(B,Y);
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
        Input.BindClearanceCm=Group.BindClearance;
        Input.BindScale=float(Frame.Scale);
        Input.bBoneClothSurface=Node.Mode==EUCSBoneMode::BoneCloth;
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
        Frame.ProjectionRegions.Reset();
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
                            if (bDisplay) Frame.Display[Particle]+=Delta;
                            else
                            {
                                auto& P=Node.Particles[Particle];
                                // This is a trial iterate. Reconstruct history once from
                                // the final net motion after both projections.
                                P.Position+=Delta;
                            }
                        },&Frame.ProjectionRegions);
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
            if (bDisplay)
                Frame.Display[Particle]=Node.Mode==EUCSBoneMode::BoneSpring ? Result :
                    Group.ContactWorldPredicted[Particle]+Delta*Frame.DisplayWeight;
            else
            {
                auto& P=Node.Particles[Particle];
                P.Position=Result;
                if (Node.Mode==EUCSBoneMode::BoneCloth && !Delta.IsNearlyZero(1.e-8))
                {
                    // Cancel at most the incoming normal travel. Preserve tangential
                    // inertia and keep depenetration out of display extrapolation.
                    const FVector Travel=Group.ContactWorldPredicted[Particle]-P.Previous;
                    const double Absorbed=FMath::Clamp(-Travel.Dot(Delta)/Delta.SquaredLength(),0.,1.);
                    P.Previous+=Delta*(1.-Absorbed);
                    P.StepStart+=Delta;
                }
            }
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
