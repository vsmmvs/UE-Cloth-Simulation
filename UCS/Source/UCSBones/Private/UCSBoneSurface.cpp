// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "AnimNode_UCSBones.h"

namespace
{
FIntPoint Edge(int32 A,int32 B) {return FIntPoint(FMath::Min(A,B),FMath::Max(A,B));}
double HingeAngle(FVector EdgeDirection,FVector A,FVector B)
{
    A.Normalize(); B.Normalize();
    return FMath::Acos(FMath::Clamp(A.Dot(B),-1.,1.))*FMath::Sign(FVector::CrossProduct(A,B).Dot(EdgeDirection));
}
}

void FAnimNode_UCSBones::BuildSurface(TArrayView<const FTransform> RestPose,TArrayView<const int32> RootOrder)
{
    Faces.Reset(); Bends.Reset(); SurfaceUV.Reset(); SolveOrder.Reset();
    TArray<TArray<int32>> Children; Children.SetNum(Particles.Num());
    for (int32 I=0;I<Particles.Num();++I)
        if (Particles[I].HierarchyParent!=INDEX_NONE) Children[Particles[I].HierarchyParent].Add(I);
    TArray<int32> Stack; Stack.Append(RootOrder.GetData(),RootOrder.Num());
    while (Stack.Num())
    {
        const int32 I=Stack.Pop(EAllowShrinking::No);
        SolveOrder.Add(I); Stack.Append(Children[I]);
    }
    if (Links.IsEmpty()) return;
    auto Position=[&](int32 I){return RestPose[Particles[I].Bone.GetInt()].GetLocation();};
    auto Join=[&](int32 A,int32 B)
    {
        if (Particles[A].Parent!=INDEX_NONE || Particles[B].Parent!=INDEX_NONE)
        {
            Particles[A].Neighbors.AddUnique(B); Particles[B].Neighbors.AddUnique(A);
        }
    };
    TArray<int32> Rank; Rank.SetNum(Particles.Num());
    for(int32 I=0;I<SolveOrder.Num();++I) Rank[SolveOrder[I]]=I;
    TSet<FIntPoint> Widths;
    for (const auto& L:Links) {Widths.Add(Edge(L.A,L.B)); Join(L.A,L.B);}
    TArray<FIntVector4> Quads;
    for (const auto& L:Links)
    {
        const int32 A=Particles[L.A].HierarchyParent, B=Particles[L.B].HierarchyParent;
        if (A!=INDEX_NONE && B!=INDEX_NONE && Widths.Contains(Edge(A,B)))
            Quads.Emplace(A,B,L.A,L.B);
    }
    // Two intersecting diagonals describe the same quad. UCS keeps the first edge
    // in its int2 hash table after collecting four candidate triangles per quad.
    const uint32 Mask=FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(1,Quads.Num()*16)))-1;
    auto Bucket=[&](int32 A,int32 B)
    {
        const auto Pair=Edge(Rank[A],Rank[B]);
        return (uint32(Pair.X)*0x83B58237u+uint32(Pair.Y)*0x833E3E29u+0xA9D919BFu)&Mask;
    };
    for(const auto& Q:Quads)
    {
        // A corner at or above 120 degrees cannot seed a triangle in the bone importer.
        auto AcceptCorner=[&](int I,int J,int K) {
            return (Position(J)-Position(I)).GetSafeNormal().Dot((Position(K)-Position(I)).GetSafeNormal())>-.5;
        };
        const int Along=int(AcceptCorner(Q.Y,Q.X,Q.W))+int(AcceptCorner(Q.Z,Q.X,Q.W));
        const int Across=int(AcceptCorner(Q.X,Q.Y,Q.Z))+int(AcceptCorner(Q.W,Q.Y,Q.Z));
        if(Along>Across || (Along==Across && Bucket(Q.X,Q.W)<Bucket(Q.Y,Q.Z)))
        {
            Faces.Emplace(Q.X,Q.Z,Q.W); Faces.Emplace(Q.X,Q.W,Q.Y); Join(Q.X,Q.W);
        }
        else
        {
            Faces.Emplace(Q.X,Q.Z,Q.Y); Faces.Emplace(Q.Z,Q.W,Q.Y); Join(Q.Z,Q.Y);
        }
    }
    // Where one chain terminates, the final strip is a triangle, not a quad.
    for(const auto& L:Links)
    {
        const bool EndsA=Children[L.A].IsEmpty(), EndsB=Children[L.B].IsEmpty();
        if(EndsA==EndsB) continue;
        const int32 Parent=EndsA?L.B:L.A, End=EndsA?L.A:L.B;
        for(int32 C:Children[Parent])
        {
            const FVector Down=(Position(C)-Position(Parent)).GetSafeNormal();
            const FVector Across=(Position(End)-Position(Parent)).GetSafeNormal();
            if(Down.Dot(Across)<=-.5) continue;
            if(EndsA) Faces.Emplace(End,Parent,C); else Faces.Emplace(Parent,C,End);
            Join(C,End);
        }
    }
    TMap<FIntPoint,int32> Opposite;
    TSet<FIntVector4> VolumeSets;
    for (const auto& F:Faces)
    {
        for(int32 K=0;K<3;++K)
        {
            const int32 A=F[K],B=F[(K+1)%3],D=F[(K+2)%3];
            const auto E=Edge(A,B);
            const int32* Previous=Opposite.Find(E);
            if (!Previous) {Opposite.Add(E,D);continue;}
            const int32 C=*Previous;
            const FVector P=Position(A),Q=Position(B),R=Position(C),S=Position(D);
            const FVector Axis=Q-P,N0=FVector::CrossProduct(P-R,Q-R),N1=FVector::CrossProduct(Q-S,P-S);
            if(N0.IsNearlyZero() || N1.IsNearlyZero()) continue;
            const double Angle=HingeAngle(Axis,N0,N1);
            if(FMath::Abs(Angle)<UE_PI*2./3.) Bends.Add({A,B,C,D,Angle,false});
            if(FMath::Abs(Angle)>=UE_HALF_PI && FMath::Abs(Angle)<=FMath::DegreesToRadians(179.))
            {
                TArray<int32,TInlineAllocator<4>> Ids={A,B,C,D}; Ids.Sort();
                const FIntVector4 Key(Ids[0],Ids[1],Ids[2],Ids[3]);
                if(!VolumeSets.Contains(Key))
                {
                    VolumeSets.Add(Key);
                    const double Rest=FVector::CrossProduct(S-R,P-R).Dot(Q-R)/6.;
                    Bends.Add({A,B,C,D,Rest,true});
                }
            }
            if (FMath::Abs(FMath::Cos(Angle))>=.9396926 && FMath::Abs(FVector::Dist(R,S)/Axis.Length()-1.)<=.3)
                Join(C,D);
        }
    }
    FBox Box(ForceInit);
    for (int32 I:SolveOrder) Box+=Position(I);
    for (int32 I=0;I<Particles.Num();++I)
    {
        const FVector V=(Position(I)-Box.GetCenter()).GetSafeNormal();
        const double Offset=.0001234*Rank[I];
        SurfaceUV.Emplace(10.*(.5-.5*V.Z)+Offset,10.*(.5+FMath::Atan2(-V.X,V.Y)/(2.*UE_PI))+Offset);
    }
}

void FAnimNode_UCSBones::SolveBending(double Step)
{
    if(Bends.IsEmpty() || CrossChainStiffness<=0) return;
    TArray<FVector,TInlineAllocator<64>> Change; Change.Init(FVector::ZeroVector,Particles.Num());
    TArray<int32,TInlineAllocator<64>> Counts; Counts.Init(0,Particles.Num());
    for(const FBend& H:Bends)
    {
        const FVector A=Particles[H.A].Position,B=Particles[H.B].Position,C=Particles[H.C].Position,D=Particles[H.D].Position;
        const FVector E=B-A;
        const double L=E.Length();
        FVector N0=FVector::CrossProduct(A-C,B-C),N1=FVector::CrossProduct(B-D,A-D);
        if (L<UE_SMALL_NUMBER || N0.IsNearlyZero() || N1.IsNearlyZero()) continue;
        double Error=HingeAngle(E,N0,N1)-H.Rest;
        N0/=N0.SizeSquared(); N1/=N1.SizeSquared();
        const int32 Indices[]={H.C,H.D,H.A,H.B};
        FVector G[]={L*N0,L*N1,((C-B).Dot(E)*N0+(D-B).Dot(E)*N1)/L,((A-C).Dot(E)*N0+(A-D).Dot(E)*N1)/L};
        if(H.bVolume)
        {
            Error=H.Rest-FVector::CrossProduct(D-C,A-C).Dot(B-C)/6.;
            G[0]=FVector::CrossProduct(D-A,B-A);
            G[1]=FVector::CrossProduct(A-C,B-C);
            G[2]=FVector::CrossProduct(C-D,B-D);
            G[3]=FVector::CrossProduct(D-C,A-C);
        }
        double Mass[4],Den=0;
        for(int K=0;K<4;++K)
        {
            const auto& P=Particles[Indices[K]];
            Mass[K]=P.Parent==INDEX_NONE?.01:1./(1.+3.*P.ContactWeight+5.*FMath::Square(1.-P.Depth));
            Den+=Mass[K]*G[K].SizeSquared();
        }
        if(Den<UE_SMALL_NUMBER) continue;
        const double Strength=FMath::Min(1.,.5*FMath::Sqrt(Step*90.));
        for(int K=0;K<4;++K)
        {
            if(Particles[Indices[K]].Parent==INDEX_NONE) continue;
            Change[Indices[K]]+=G[K]*(Strength*Error*Mass[K]/Den); ++Counts[Indices[K]];
        }
    }
    for (int32 I=0;I<Particles.Num();++I) if(Counts[I]) Particles[I].Position+=Change[I]/Counts[I];
}
