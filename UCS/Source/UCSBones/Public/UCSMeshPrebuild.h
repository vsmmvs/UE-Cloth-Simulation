// Copyright (c) 2026 vsmmvs. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "Engine/SkeletalMesh.h"
#include "UCSGarmentRig.h"
#include "UCSMeshPrebuild.generated.h"

class USkeletalMesh;
class USkeletalMeshComponent;

#if WITH_EDITOR
enum class EUCSReimportResult { Applied, NeedsConfirmation, Failed };
struct FUCSClothRegion
{
    TArray<int32> RenderVertices;
    TArray<FIntVector> Triangles;
    FBox3f Bounds{ForceInit};
};

struct FUCSProxyDiagnostics
{
    TArray<FVector3f> RestNormals;
    FVector3f InertiaCenter = FVector3f::ZeroVector;
};
struct FUCSSourceMeshPart
{
    FName Name;
    int32 FirstVertex;
    int32 VertexCount;
};
#endif

/** Cookable LOD0 proxy, constraints and render binding for one garment. */
UCLASS(BlueprintType, meta=(ScriptName="UCSMeshPrebuild", DisplayName="UCS 网格布料资产"))
class UCSBONES_API UUCSMeshPrebuild : public UDataAsset
{
    GENERATED_BODY()
public:
    // Bump Format for layout changes and Builder for changes to baked semantics.
    static constexpr int32 CurrentFormat = 1;
    static constexpr int32 CurrentBuilder = 1;
    static constexpr int32 CurrentRuntimeSource = 1;
    UPROPERTY(EditAnywhere, Category="Build") bool bKeepRuntimeSource = true;
    // Preserve serialized legacy garments and existing read-only Blueprint access.
    UPROPERTY(BlueprintReadOnly, Category="碰撞", meta=(BlueprintInternalUseOnly="true"))
    TArray<FUCSGarmentCollider> EquipmentColliders;
    UPROPERTY(EditAnywhere, Category="碰撞", meta=(DisplayName="静态碰撞体", ToolTip="添加多份物理资产，同时使用各自绑定骨骼上的球、胶囊和变半径胶囊。空项会跳过，重复资产仅使用一次。"))
    TArray<TObjectPtr<class UPhysicsAsset>> StaticColliderAssets;
    // Keep the original property name and type for serialized assets and existing graph connections.
    UPROPERTY()
    TObjectPtr<UPhysicsAsset> SharedColliders;
    FString ResolveEquipmentColliders(USkeletalMesh* Mesh, TArray<int32>& Bones, TArray<FUCSGarmentCollider>* Resolved = nullptr) const;
    static FString ResolveColliders(USkeletalMesh* Mesh, TConstArrayView<FUCSGarmentCollider> Shapes, TArray<int32>& Bones);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    FString CheckCompatibility(USkeletalMesh* Mesh) const;
    static FString GetMeshSignature(USkeletalMesh* Mesh);
#if WITH_EDITORONLY_DATA
    UPROPERTY(Transient, VisibleAnywhere, Category="Build") bool bLastBakeCacheHit = false;
#endif
    virtual void PostLoad() override;
    virtual void Serialize(FArchive& Ar) override;
#if WITH_EDITOR
    static TArray<FUCSClothRegion> GetSectionRegions(USkeletalMesh* Mesh, int32 Section);
    FString CreateFromSection(USkeletalMesh* Mesh, int32 Section, int32 Region);
    static FString GetSourceMeshParts(USkeletalMesh* Mesh, TArray<FUCSSourceMeshPart>& Parts);
    FString CreateFromSourceMesh(USkeletalMesh* Mesh, const FUCSSourceMeshPart& Part);
    USkeletalMesh* GetPreviewMesh() const { return TargetMesh.Get(); }
    bool IsNativeGarment() const { return NativeSection != INDEX_NONE || !NativePartName.IsNone(); }
    float GetSimplification() const { return NativeSimplification; }
    FString SetSimplification(float Value);
    FString ReadSourceSurface(TArray<FVector3f>& Points, TArray<FIntVector>& Faces, TArray<uint8>& Attributes,
        TArray<FVector3f>& Normals) const;
    FString PaintNativeProxy(const FString& Revision, const TArray<uint8>& Before, const TArray<uint8>& After);
    FString PaintSourceSurface(const FString& Revision, const TArray<uint8>& Before, const TArray<uint8>& After);
    UFUNCTION(BlueprintCallable, Category="UCS|Mesh")
    bool Bake(USkeletalMeshComponent* Component, const FString& InputFile = TEXT(""), const FString& AssetBase = TEXT(""));
    FString ReadProxy(TArray<FVector3f>& Points, TArray<FIntVector>& Faces, TArray<uint8>& Attributes,
        FUCSProxyDiagnostics* Diagnostics = nullptr) const;
    const FString& GetPaintRevision() const { return PayloadHash; }
    // The editor re-import handler and details panel share the same two-stage operation.
    EUCSReimportResult ReimportSources(bool bConfirm = false, bool bUseSourcePaint = false);
    void OnTargetReimported(USkeletalMesh* Mesh);
    uint32 GetInspectionRevision() const { return InspectionRevision; }
    void CancelRemap();
    bool HasPendingRemap() const { return !PendingRemap.IsEmpty(); }
    const FString& GetReimportMessage() const { return ReimportMessage; }
    FString DescribeSources() const;
    bool GetSourcePaths(FString& Input, FString& Base) const;
    void SetReimportInput(const FString& Path) { CancelRemap(); ReplacementInput = Path; }
    FString PaintProxy(const FString& Revision, TConstArrayView<uint8> Before, TConstArrayView<uint8> After);
    virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
    virtual void PreSave(FObjectPreSaveContext SaveContext) override;
#endif

private:
    friend class UUCSNativeMeshPlayer;
    friend class UUCSGarmentComponent;
    friend class UUCSGarmentCache;
#if WITH_EDITOR
    FString CreateFromRegions(USkeletalMesh* Mesh, const TArray<FUCSClothRegion>& Regions, int32 Section, int32 Island);
    FString BuildFromSurface(USkeletalMesh* Mesh, const FUCSClothRegion& Region, int32 Section,
        const TArray<uint8>& Attributes, float Simplification);
    FString BakeWithPaint(USkeletalMeshComponent* Component, const FString& InputFile, const FString& AssetBase,
        TMap<int32, uint8> Edits, const FString& ExpectedTopology, bool bReimport = false, const FString& Confirmed = {},
        bool bUseSourcePaint = false);
    uint32 InspectionRevision = 0;
    FString PendingRemap, ReimportMessage, ReplacementInput;
#endif
    FString CheckTarget(USkeletalMesh* Mesh) const;
    FString CheckSourceBytes() const;
    FString CheckRuntimeSource(USkeletalMesh* Mesh) const;
    UPROPERTY(VisibleAnywhere, Category="Build") int32 FormatVersion = 0;
    UPROPERTY(VisibleAnywhere, Category="Build") int32 BuilderVersion = 0;
    UPROPERTY(VisibleAnywhere, Category="Build") TSoftObjectPtr<USkeletalMesh> TargetMesh;
    UPROPERTY(VisibleAnywhere, Category="Build") FString LODSignature;
    UPROPERTY(VisibleAnywhere, Category="Build") FString PayloadHash;
    UPROPERTY() TArray<uint8> Payload;
    UPROPERTY() int32 RuntimeSourceVersion = 0;
    UPROPERTY() FString RuntimeSourceHash;
    UPROPERTY() TArray<uint8> RuntimeSource;
#if WITH_EDITORONLY_DATA
    UPROPERTY() int32 NativeSection = INDEX_NONE;
    UPROPERTY() FName NativePartName;
    UPROPERTY() float NativeSimplification = .04f;
    UPROPERTY() TArray<int32> NativeVertices;
    UPROPERTY() TArray<FIntVector> NativeTriangles;
    UPROPERTY() TArray<uint8> NativeAttributes;
    // Low two bits replace the vertex type when bit 2 is set. Bit 4 enables the bit 3 motion override.
    UPROPERTY() TMap<int32, uint8> ProxyPaint;
    UPROPERTY() FString PaintedTopology;
    UPROPERTY() FString ImportInputPath;
    UPROPERTY() FString ImportBasePath;
    UPROPERTY(VisibleAnywhere, Category="Sources") TMap<FString, FString> SourceHashes;
#endif
};

// Source compatibility for callers compiled against the 0.3 headers.
