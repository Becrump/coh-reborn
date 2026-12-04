// Universal Day/Night Cycle & Pooled Zone-Wide Auto-Streetlights for Paragon City.
//
//  - ACoHDayNightDirector    : Smooth 24h sun/moon cycle + readable night ambient floor +
//                              MPC_CoH "Night" (0..1) synchronization on ALL 19 zones (even
//                              zones that have no authored DayNight Level Sequence).
//  - ACoHStreetLightManager  : Client-side camera-bubbled streetlight placement across all 19 zones
//                              using each zone's real CoH sidewalk/road graph (civilians/<zone>.json)
//                              with instanced streetlight poles (UInstancedStaticMeshComponent) and
//                              a fixed pool of 22 active night-only downward USpotLightComponents
//                              around the camera (0 ms cost during daylight, warm street pools at night).
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CoHCityLighting.generated.h"

class UInstancedStaticMeshComponent;
class USpotLightComponent;
class UMaterialParameterCollection;
class ADirectionalLight;
class ASkyLight;
class AExponentialHeightFog;
class UStaticMesh;

/** Universal Day/Night cycle & MPC_CoH "Night" driver for every Paragon City zone. */
UCLASS(Config = Game)
class COHREBORN_API ACoHDayNightDirector : public AActor
{
	GENERATED_BODY()
public:
	ACoHDayNightDirector();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	static ACoHDayNightDirector* Get(const UWorld* World);

	/** Full 24-hour cycle length in real seconds (default 1200s = 20 minutes). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Lighting") float DayLengthSeconds = 1200.f;
	/** Starting hour (0..24) when server time = 0 (default 10.5 = crisp late morning). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Lighting") float StartHour = 10.5f;
	/** Manual hour override (-1 = automatic clock; 0..24 = locked hour via coh.TimeOfDay). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CoH|Lighting") float ForcedHour = -1.f;
	/** Time speed multiplier (1.0 = normal, 60.0 = fast timelapse via coh.DaySpeed). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CoH|Lighting") float TimeScale = 1.f;

	/** Current hour (0..24) and night blend factor (0 = full day, 1 = full night). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "CoH|Lighting") float CurrentHour = 10.5f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "CoH|Lighting") float NightFactor = 0.f;

	/** Static helper so streetlights, cars, and lamps can query NightFactor cleanly. */
	static float GetNightFactor(const UObject* WorldContext);
	void SetForcedHour(float Hour);

private:
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> NightMPC;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> GlassMPC;
	TWeakObjectPtr<ADirectionalLight> SunLight;
	TWeakObjectPtr<ASkyLight> SkyLight;
	TWeakObjectPtr<AExponentialHeightFog> HeightFog;
	bool bMapHasLevelSequence = false;
	float BaseSunIntensity = 4.5f;
	float BaseSkyIntensity = 1.0f;
	double SimClockOffset = 0.0;

	void DiscoverWorldLights();
	void ApplyLightingForHour(float Hour);
};

/** Client-side instanced streetlight poles + camera-pooled night spotlights across all 19 zones. */
UCLASS(Config = Game)
class COHREBORN_API ACoHStreetLightManager : public AActor
{
	GENERATED_BODY()
public:
	ACoHStreetLightManager();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	static ACoHStreetLightManager* Get(const UWorld* World);

	UPROPERTY(EditAnywhere, Config, Category = "CoH|StreetLights") bool bEnabled = true;
	/** Minimum spacing between streetlight poles (cm). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|StreetLights") float PoleSpacingCm = 3400.f;
	/** Maximum number of simultaneous dynamic downward spotlights around the camera at night. */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|StreetLights") int32 MaxActiveSpotLights = 22;
	/** Distance from camera to wake a zone's streetlight poles (cm). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|StreetLights") float ZoneWakeRadiusCm = 38000.f;
	/** Max distance from camera for active night spotlights (cm). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|StreetLights") float SpotLightRadiusCm = 11500.f;

	void SetEnabled(bool bInEnabled);

private:
	struct FLampPost
	{
		FVector BasePos = FVector::ZeroVector;
		FVector HeadPos = FVector::ZeroVector;
		float Yaw = 0.f;
	};
	struct FZoneLamps
	{
		FString Id;
		FVector2D OffsetCm = FVector2D::ZeroVector;
		FVector2D CenterCm = FVector2D::ZeroVector;
		bool bBuilt = false;
	};

	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> PoleISM;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> HeadISM;
	UPROPERTY(Transient) TArray<TObjectPtr<USpotLightComponent>> SpotPool;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> NightMPC;

	FString CiviliansFolder;
	bool bOneWorld = false;
	bool bUsingSingleMeshLamp = false;
	float LampHeadHeightCm = 620.f;
	TArray<FZoneLamps> ZoneEntries;
	TArray<FLampPost> AllPosts;
	double NextUpdateAt = 0.0;

	void LoadLampAssets();
	void BuildZoneStreetLights(FZoneLamps& Zone);
	void UpdateSpotPool(const FVector& CamLoc, float NightFactor);
	FVector GetCameraLoc() const;
};

/**
 * Zero-risk runtime visual upgrader for all imported CoH zones (L_ParagonCity & all 30 standalone zones):
 *  - Upgrades low-poly CoH tree/shrub/hedge static meshes to bounds-matched UE5 Nanite foliage.
 *  - Upgrades low-poly CoH parked cars to HD CitySampleVehicles & adds grounded curbside parked cars
 *    along city streets (strictly keeping all mission doors, sidewalks, and travel lanes clear).
 */
UCLASS(Config = Game)
class COHREBORN_API ACoHZonePropUpgrader : public AActor
{
	GENERATED_BODY()
public:
	ACoHZonePropUpgrader();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	static ACoHZonePropUpgrader* Get(const UWorld* World);

	UPROPERTY(EditAnywhere, Config, Category = "CoH|VisualUpgrade") bool bEnabled = true;
	void SetEnabled(bool bInEnabled);

private:
	struct FZoneParking
	{
		FString Id;
		FVector2D OffsetCm = FVector2D::ZeroVector;
		bool bBuilt = false;
	};

	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMesh>> HdTreeMeshes;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMesh>> HdShrubMeshes;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMesh>> HdCarMeshes;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> HdWaterMat;
	UPROPERTY(Transient) TArray<TObjectPtr<UInstancedStaticMeshComponent>> ParkedCarISMs;

	TSet<TWeakObjectPtr<class UStaticMeshComponent>> UpgradedComps;
	TArray<FZoneParking> ZoneEntries;
	FString CiviliansFolder;
	bool bOneWorld = false;
	bool bSkipAtlasHD = false;
	int32 TotalFoliageUpgraded = 0;
	int32 TotalParkedCarsPlaced = 0;
	double NextScanAt = 0.0;

	void LoadAssets();
	void ScanAndUpgradeStreamedProps();
	void BuildZoneCurbsideCars(FZoneParking& Zone);
};
