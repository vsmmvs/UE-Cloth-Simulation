// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Math/Vector2D.h"
#include "Math/Vector.h"

namespace UCSMesh::ContactGeometry
{
using V = FVector3f;

inline FVector2f SegmentParameters(V A, V B, V C, V D,float MinSquared)
{
    V U = B - A, W = D - C, R = A - C;
    float UU = U.SizeSquared(), WW = W.SizeSquared();
    float UW = U | W, UR = U | R, WR = W | R;
    auto Unit = [](float X) { return FMath::Clamp(X,0.f,1.f); };
    if (UU <= MinSquared) return FVector2f(0,WW > MinSquared ? Unit(WR/WW) : 0);
    if (WW <= MinSquared) return FVector2f(Unit(-UR/UU),0);
    float Denom = UU*WW - UW*UW;
    float S = Denom != 0 ? Unit((UW*WR - UR*WW)/Denom) : 0.f;
    float T = (UW*S+WR)/WW;
    if (T < 0) return FVector2f(Unit(-UR/UU),0);
    if (T > 1) return FVector2f(Unit((UW-UR)/UU),1);
    return FVector2f(S,T);
}

inline V TriangleWeights(V P,V A,V B,V C)
{
    const V AB=B-A,AC=C-A;
    if ((AB^AC).SizeSquared()<1.e-12f)
    {
        V Best(1,0,0);float Distance=(P-A).SizeSquared();
        const V Ends[3]={A,B,C};
        for (int K=0; K<3; ++K)
        {
            const int J=(K+1)%3;const V Edge=Ends[J]-Ends[K];
            const float T=FMath::Clamp(((P-Ends[K])|Edge)/FMath::Max(Edge.SizeSquared(),1.e-20f),0.f,1.f);
            const float D=(P-Ends[K]-Edge*T).SizeSquared();
            if (D<Distance) { Distance=D;Best=V::ZeroVector;Best[K]=1-T;Best[J]=T; }
        }
        return Best;
    }
    const V AP=P-A;const float D1=AB|AP,D2=AC|AP;
    if (D1<=0 && D2<=0) return V(1,0,0);
    const V BP=P-B;const float D3=AB|BP,D4=AC|BP;
    if (D3>=0 && D4<=D3) return V(0,1,0);
    const float VC=D1*D4-D3*D2;
    if (VC<=0 && D1>=0 && D3<=0) {const float T=D1/(D1-D3);return V(1-T,T,0);}
    const V CP=P-C;const float D5=AB|CP,D6=AC|CP;
    if (D6>=0 && D5<=D6) return V(0,0,1);
    const float VB=D5*D2-D1*D6;
    if (VB<=0 && D2>=0 && D6<=0) {const float T=D2/(D2-D6);return V(1-T,0,T);}
    const float VA=D3*D6-D5*D4;
    if (VA<=0 && D4-D3>=0 && D5-D6>=0)
    {const float T=(D4-D3)/((D4-D3)+(D5-D6));return V(0,1-T,T);}
    const float Inv=1.f/(VA+VB+VC);const float U=VB*Inv,W=VC*Inv;
    return V(1-U-W,U,W);
}

// Clip the projected line to all three half spaces of the finite face.
// Signed height is affine on this interval, so its minimum is at an end.
inline bool ClipLineFace(V A,V B,V U,V W,V Normal,float& Lo,float& Hi)
{
    const V X=W^Normal,Y=Normal^U;
    const float Area=U|X;
    const float AX=A|X, AY=A|Y, BX=B|X, BY=B|Y;
    auto Clip=[&](float P,float Q)
    {
        if (P<0.f && Q<0.f) return false;
        if (P<0.f) Lo=FMath::Max(Lo,P/(P-Q));
        if (Q<0.f) Hi=FMath::Min(Hi,P/(P-Q));
        return Lo<=Hi;
    };
    return Clip(AX,BX) && Clip(AY,BY) && Clip(Area-AX-AY,Area-BX-BY);
}

inline V WeightedPoint(V Weights, V A, V B, V C)
{
    return A*Weights.X+B*Weights.Y+C*Weights.Z;
}
}
