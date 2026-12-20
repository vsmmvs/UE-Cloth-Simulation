// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#include "UCSMeshPrebuild.h"

#if WITH_EDITOR
#include "Engine/SkeletalMesh.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "FbxImporter.h"
#include "MeshDescription.h"
#include "Misc/ScopeExit.h"

// Older imports can retain the control points without their FBX object names.
// Only accept a node when its complete ordered point sequence identifies a unique LOD0 range.
FString ReadUCSFbxParts(USkeletalMesh* Mesh, const FMeshDescription& Description, TArray<FUCSSourceMeshPart>& Parts)
{
    const auto* Data = Mesh->GetAssetImportData();
    const FString File = Data ? Data->GetFirstFilename() : FString();
    if (!FPaths::GetExtension(File).Equals(TEXT("fbx"), ESearchCase::IgnoreCase) || !FPaths::FileExists(File))
        return TEXT("该资产未保存源网格名称。请在导入设置中关联原始 FBX。");
    if (!Data->SourceData.SourceFiles.IsEmpty())
    {
        const auto& Hash = Data->SourceData.SourceFiles[0].FileHash;
        if (Hash.IsValid() && FMD5Hash::HashFile(*File) != Hash)
            return TEXT("原始 FBX 与导入时的文件不一致，请核对来源。");
    }
    FbxManager* Manager = FbxManager::Create();
    if (!Manager) return TEXT("无法初始化 FBX 读取器");
    ON_SCOPE_EXIT { Manager->Destroy(); };
    auto* Settings = FbxIOSettings::Create(Manager, IOSROOT);
    Settings->SetBoolProp(IMP_FBX_EXTRACT_EMBEDDED_DATA, false);
    Settings->SetBoolProp(IMP_FBX_TEXTURE, false);
    Manager->SetIOSettings(Settings);
    auto* Scene = FbxScene::Create(Manager, "UCS");
    auto* Reader = FbxImporter::Create(Manager, "");
    if (!Reader->Initialize(TCHAR_TO_UTF8(*File), -1, Settings) || !Reader->Import(Scene))
        return TEXT("无法读取关联的 FBX");

    const auto* Options = Cast<UFbxSkeletalMeshImportData>(Data);
    if (!Options || Options->bConvertScene)
    {
        const auto Front = Options && Options->bForceFrontXAxis ? FbxAxisSystem::eParityEven :
            static_cast<FbxAxisSystem::EFrontVector>(-FbxAxisSystem::eParityOdd);
        FbxAxisSystem Axis(FbxAxisSystem::eZAxis, Front, FbxAxisSystem::eRightHanded);
        if (Scene->GetGlobalSettings().GetAxisSystem() != Axis)
        {
            FbxRootNodeUtility::RemoveAllFbxRoots(Scene);
            Axis.ConvertScene(Scene);
        }
    }
    if ((!Options || Options->bConvertSceneUnit) && Scene->GetGlobalSettings().GetSystemUnit() != FbxSystemUnit::cm)
        FbxSystemUnit::cm.ConvertScene(Scene);
    Scene->GetAnimationEvaluator()->Reset();
    const auto& Vertices = Description.Vertices();
    const auto Positions = Description.GetVertexPositions();
    for (int32 I = 0; I < Scene->GetNodeCount(); ++I)
    {
        auto* Node = Scene->GetNode(I);
        auto* Geometry = Node->GetMesh();
        if (!Geometry || !Geometry->GetControlPointsCount()) continue;
        const int32 Count = Geometry->GetControlPointsCount();
        FbxAMatrix Transform;
        if (!Options || Options->bTransformVertexToAbsolute)
        {
            FbxAMatrix Pivot(Node->GetGeometricTranslation(FbxNode::eSourcePivot), Node->GetGeometricRotation(FbxNode::eSourcePivot),
                Node->GetGeometricScaling(FbxNode::eSourcePivot));
            Transform = Node->EvaluateGlobalTransform() * Pivot;
        }
        TArray<FVector3f> Points;
        Points.Reserve(Count);
        for (int32 J = 0; J < Count; ++J)
        {
            const auto P = Transform.MultT(Geometry->GetControlPoints()[J]);
            FVector Position(P[0], -P[1], P[2]);
            if (Options)
                Position = Options->ImportRotation.RotateVector(Position * Options->ImportUniformScale) + Options->ImportTranslation;
            Points.Emplace(Position);
        }
        int32 Match = INDEX_NONE;
        for (auto Start : Vertices.GetElementIDs())
        {
            if (int64(Start.GetValue()) + Count > Vertices.GetArraySize() || !Positions[Start].Equals(Points[0], .001f)) continue;
            int32 J = 1;
            for (; J < Count; ++J)
            {
                const FVertexID Id(Start.GetValue() + J);
                if (!Vertices.IsValid(Id) || !Positions[Id].Equals(Points[J], .001f)) break;
            }
            if (J != Count) continue;
            if (Match != INDEX_NONE) { Match = INDEX_NONE; break; }
            Match = Start.GetValue();
        }
        const FName Name(UTF8_TO_TCHAR(Node->GetName()));
        if (Match != INDEX_NONE && !Name.IsNone()) Parts.Add({Name, Match, Count});
    }
    return Parts.IsEmpty() ? TEXT("原始 FBX 网格顶点与当前 LOD0 无法对应，可使用分段选择。") : FString();
}
#endif
