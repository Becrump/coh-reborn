// Runtime 3D object importer (.glb / .gltf / .obj, plus Editor .fbx) and
// live cloth simulation component for Hero Creator custom gear & cloth items.
#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "UObject/StrongObjectPtr.h"
#include "CoHCustomMeshLoader.generated.h"

class UTexture2D;
class UMaterialInterface;
class ACharacter;

/** Cached normalized CPU mesh + optional decoded basecolor texture. */
struct FCoHCustomMeshData
{
	TArray<FVector> Vertices;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<int32> Triangles;
	FVector BoundsMin = FVector::ZeroVector;
	FVector BoundsMax = FVector::ZeroVector;
	TStrongObjectPtr<UTexture2D> BaseColorTex;
	FLinearColor BaseColorFactor = FLinearColor::White;
	bool bValid = false;
};

/**
 * Runtime procedural mesh component for imported 3D objects (.glb/.gltf/.obj)
 * with optional live Verlet/inertial cloth simulation driven by gravity,
 * hero movement/turning inertia, body collision, and stage/world wind.
 */
UCLASS(Transient)
class COHREBORN_API UCoHRuntimeClothComponent : public UProceduralMeshComponent
{
	GENERATED_BODY()

public:
	UCoHRuntimeClothComponent(const FObjectInitializer& ObjectInitializer);

	/** Populate geometry from cached FCoHCustomMeshData and optionally enable live cloth sim. */
	void InitFromCustomMesh(const TSharedPtr<FCoHCustomMeshData>& InData, bool bInSimulateCloth, float InStiffness = 0.45f, float InPinTopFraction = 0.14f);

	/** Set wind vector in world space (cm/s^2 equivalent acceleration, e.g. from Hero Stage Wind toggle). */
	static void SetStageWind(const FVector& InWindAccel, float InTurbulence = 1.f);
	static FVector GetStageWind(float& OutTurbulence);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	struct FClothEdge
	{
		int32 A = 0;
		int32 B = 0;
		float RestLen = 0.f;
	};

	struct FBodyCapsule
	{
		FVector A = FVector::ZeroVector;
		FVector B = FVector::ZeroVector;
		float Radius = 12.f;
		bool bPushBehindBack = false;
	};

	void BuildClothState();
	void GatherBodyCapsules(TArray<FBodyCapsule>& OutCapsules, FVector& OutBackDir, FVector& OutChestPlanePt) const;
	void ResolveBodyCollisions(FVector& InOutPosW, float PinWeight, const TArray<FBodyCapsule>& Capsules, const FVector& BackDir, const FVector& ChestPlanePt) const;
	void RecomputeSmoothNormals();
	void StepVerletCloth(float Dt);
	void StepProxyCageCloth(float Dt);

	TSharedPtr<FCoHCustomMeshData> SourceData;
	bool bClothEnabled = false;
	bool bUseVerlet = false;
	float Stiffness = 0.45f;
	float PinTopFraction = 0.14f;
	float SimTime = 0.f;

	// World-space Verlet/XPBD state (direct per-vertex for <= 5500 vert cloth capes)
	TArray<FVector> WorldPos;
	TArray<FVector> PrevWorldPos;
	TArray<float> PinWeights; // 1.0 = fully pinned to bone, 0.0 = free cloth
	TArray<FClothEdge> Edges;
	bool bSimInitialized = false;

	// Proxy-cage XPBD cloth sheet (8x10 nodes) driving dense >5500 vert Tripo capes with real physics + full-body collision!
	static constexpr int32 ProxyNX = 8;
	static constexpr int32 ProxyNZ = 10;
	TArray<FVector> ProxyRestLocal;
	TArray<FVector> ProxyWorldPos;
	TArray<FVector> ProxyPrevWorldPos;
	TArray<float> ProxyPinWeights;
	TArray<FClothEdge> ProxyEdges;

	// Smooth hero motion tracking
	FVector PrevCompLoc = FVector::ZeroVector;
	FVector SmoothedVel = FVector::ZeroVector;
	FQuat PrevCompRot = FQuat::Identity;
	float SmoothedYawRate = 0.f;

	// Reusable scratch buffers for UpdateMeshSection
	TArray<FVector> LocalVerts;
	TArray<FVector> LocalNormals;
	TArray<FLinearColor> DummyColors;
	TArray<FProcMeshTangent> DummyTangents;
};

/** Pure-runtime loader + Win64 file picker + local Saved/CustomGear library manager. */
class COHREBORN_API FCoHCustomMeshLoader
{
public:
	/** Directory where user-imported runtime 3D objects live: Saved/CustomGear */
	static FString CustomGearDir();

	/** Opens a native Windows file dialog for .glb / .gltf / .obj / .fbx files. */
	static bool Open3DFileDialog(FString& OutSelectedFile);

	/** Scans Saved/CustomGear and returns custom gear entries as "custom:<filename>". */
	static void ScanCustomGearFiles(TArray<FString>& OutFiles);

	/** Extracts slot name from a custom filename ("head_helmet.glb" -> "head", default "accessory"). */
	static FString SlotForCustomFile(const FString& FileName);

	/** Human-readable button label for a custom filename ("head_iron_helm.glb" -> "IRON HELM [3D]"). */
	static FString PrettyLabelForCustomFile(const FString& FileName);

	/**
	 * Imports a user-selected 3D file into the Hero Creator library:
	 *  - .glb / .gltf / .obj: copied into Saved/CustomGear/<slot>_<name>.<ext> for instant runtime loading.
	 *  - .fbx (Editor only): imported into /Game/CoH/HeroCreator/Gear/SM_Gear_<slot>_<name>.
	 */
	static bool ImportCustomGearFile(
		const FString& SourceFilePath,
		const FString& TargetSlot,
		FString& OutGearId,
		FString& OutCustomFile,
		FString& OutError);

	/** Loads (and caches) a .glb, .gltf, or .obj file from Saved/CustomGear (or absolute path). */
	static TSharedPtr<FCoHCustomMeshData> LoadMesh(const FString& CustomFileOrPath);

	/** Extracts (and caches) LOD0 CPU geometry from a built-in UStaticMesh so built-in capes & hooded capes run live Verlet cloth! */
	static TSharedPtr<FCoHCustomMeshData> ExtractFromStaticMesh(class UStaticMesh* MeshAsset);

	/** Clears cached mesh data (e.g. if a file is overwritten). */
	static void ClearCache();

private:
	static bool ParseGLBOrGLTF(const FString& FullPath, FCoHCustomMeshData& OutData);
	static bool ParseOBJ(const FString& FullPath, FCoHCustomMeshData& OutData);
	static void NormalizeAndFinalize(FCoHCustomMeshData& Data, float TargetExtentCm = 28.f);
	static UTexture2D* DecodeImageBytesToTexture(const uint8* Bytes, int32 NumBytes);
	static UTexture2D* LoadImageFileToTexture(const FString& ImagePath);
};
