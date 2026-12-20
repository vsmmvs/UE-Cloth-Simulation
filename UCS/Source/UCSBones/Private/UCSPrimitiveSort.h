// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once
#include "Algo/StableSort.h"

// Equal-key order affects reduction and which edges are inspected on alternating frames.
template<class T, class Predicate>
static void SortClothPrimitives(TArrayView<T> Pairs, int Depth, Predicate Less)
{
    const int Last = Pairs.Num() - 1;
    if (Pairs.Num() <= 16 || Depth == 0)
    {
        Algo::StableSort(Pairs, Less);
        return;
    }
    int Mid = Last / 2;
    auto OrderPair = [&](int I, int J) { if (Less(Pairs[J], Pairs[I])) Swap(Pairs[I], Pairs[J]); };
    OrderPair(0, Mid);
    OrderPair(0, Last);
    OrderPair(Mid, Last);
    const T Pivot = Pairs[Mid];
    Swap(Pairs[Mid], Pairs[Last - 1]);
    int Left = 0, Right = Last - 1;
    while (Left < Right)
    {
        do { ++Left; } while (Less(Pairs[Left],Pivot));
        do { --Right; } while (Less(Pivot,Pairs[Right]));
        if (Left < Right) Swap(Pairs[Left], Pairs[Right]);
    }
    Swap(Pairs[Left], Pairs[Last - 1]);
    SortClothPrimitives(Pairs.Left(Left), Depth - 1, Less);
    SortClothPrimitives(Pairs.RightChop(Left + 1), Depth - 1, Less);
}
