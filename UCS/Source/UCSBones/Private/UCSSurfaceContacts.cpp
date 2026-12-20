// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSSurfaceSimulation.h"

namespace UCSMesh
{
FContactTeamInput FSurfaceSimulation::MakeContactTeamInput(FTransform3f LocalToSolver,bool bIncludeStaticSurface)
{
    FContactTeamInput Input;
    Input.Position=Position;
    Input.PhysicalPosition=PhysicalPosition;
    Input.Fixed=Fixed;
    Input.PaintAttributes=PaintAttributes;
    Input.Depth=Depth;
    Input.Friction=Friction;
    Input.ContactEdges=ContactEdges;
    Input.Triangles=Triangles;
    FMemory::Memcpy(Input.Thickness,Settings.Thickness,sizeof(Input.Thickness));
    Input.ClothMass=Settings.ClothMass;
    Input.bRecoverInitialOverlaps=bRecoverInitialOverlaps;
    Input.bRefreshEdgeParameters=bRefreshEdgeParameters;
    Input.ContactRecoveryKey=ContactRecoveryKey;
    Input.LocalToSolver=LocalToSolver;
    if (bIncludeStaticSurface && !SubstepColliders.IsEmpty())
    {
        ContactLocalToSolver=LocalToSolver;
        if (!PrimaryColliderDirty.IsEmpty()) Input.PreProjectedDirty=&PrimaryColliderDirty;
        Input.ProjectStaticSurface=[this](TArrayView<FVector3f> Points,TBitArray<>& Dirty)
        {
            if (ContactLocalToSolver.Equals(FTransform3f::Identity,0.f))
            {
                RecordColliderSurfaceContacts(2,Points);
                ProjectColliderSurfaceContacts(Points,Dirty);
                return;
            }
            StaticLocalPositions.SetNumUninitialized(Points.Num());
            for (int32 Index=0; Index<Points.Num(); ++Index)
                StaticLocalPositions[Index]=ContactLocalToSolver.InverseTransformPosition(Points[Index]);
            RecordColliderSurfaceContacts(2,StaticLocalPositions);
            ProjectColliderSurfaceContacts(StaticLocalPositions,Dirty);
            for (int32 Index=0; Index<Points.Num(); ++Index)
            {
                const FVector3f Delta=StaticLocalPositions[Index]-StaticProjectionStart[Index];
                if (Delta!=FVector3f::ZeroVector) Points[Index]+=ContactLocalToSolver.TransformVector(Delta);
            }
        };
    }
    return Input;
}

void FSurfaceSimulation::SolveClothContacts(FSurfaceSimulation* Other,bool bIncludeStaticSurface)
{
    if (!Other)
    {
        auto Input=MakeContactTeamInput(FTransform3f::Identity,bIncludeStaticSurface);
        ContactCounts=SelfContacts.Solve(MakeArrayView(&Input,1),{},true);
        return;
    }
    FContactTeamInput Inputs[]={MakeContactTeamInput(FTransform3f::Identity,bIncludeStaticSurface),
        Other->MakeContactTeamInput(FTransform3f::Identity,bIncludeStaticSurface)};
    if (Steps==1)
    {
        Inputs[0].ResetMetres=ContactResetMetres;
        Inputs[1].ResetMetres=Other->ContactResetMetres;
    }
    const FIntPoint Pair(0,1);
    ContactCounts=MutualContacts.Solve(Inputs,MakeArrayView(&Pair,1),false,true);
}
} // namespace UCSMesh
