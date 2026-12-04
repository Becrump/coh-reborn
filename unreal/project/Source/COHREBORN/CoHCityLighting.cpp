#include "CoHCityLighting.h"
#include "CoHGameRules.h"
#include "CoHPerformance.h"
#include "CoHStory.h"
#include "CoHWorldGameplay.h"
#include "Math/Float16.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// ---------------------------------------------------------------------------
// ACoHDayNightDirector
// ---------------------------------------------------------------------------

ACoHDayNightDirector::ACoHDayNightDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;
	bReplicates = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

ACoHDayNightDirector* ACoHDayNightDirector::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHDayNightDirector> It(const_cast<UWorld*>(World)); It; ++It) return *It;
	return nullptr;
}

float ACoHDayNightDirector::GetNightFactor(const UObject* WorldContext)
{
	if (!WorldContext) return 0.f;
	if (const UWorld* W = WorldContext->GetWorld())
	{
		if (const ACoHDayNightDirector* D = Get(W))
			return D->NightFactor;
		if (UMaterialParameterCollection* MPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/CoH/Materials/MPC_CoH.MPC_CoH"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			return FMath::Clamp(UKismetMaterialLibrary::GetScalarParameterValue(const_cast<UObject*>(WorldContext), MPC, TEXT("Night")), 0.f, 1.f);
		}
	}
	return 0.f;
}

void ACoHDayNightDirector::DiscoverWorldLights()
{
	UWorld* W = GetWorld();
	if (!W) return;

	NightMPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/CoH/Materials/MPC_CoH.MPC_CoH"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	GlassMPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/GlassUpgrade/MPC_GlassTime.MPC_GlassTime"), nullptr, LOAD_NoWarn | LOAD_Quiet);

	bMapHasLevelSequence = false;
	for (TActorIterator<ALevelSequenceActor> It(W); It; ++It)
	{
		if (It->GetSequence() && It->GetSequence()->GetName().Contains(TEXT("DayNight"), ESearchCase::IgnoreCase))
		{
			bMapHasLevelSequence = true;
			break;
		}
	}

	for (TActorIterator<ADirectionalLight> It(W); It; ++It)
	{
		SunLight = *It;
		if (UDirectionalLightComponent* C = Cast<UDirectionalLightComponent>(It->GetLightComponent()))
		{
			BaseSunIntensity = FMath::Clamp(C->Intensity, 1.5f, 12.f);
			if (C->Mobility != EComponentMobility::Movable)
				C->SetMobility(EComponentMobility::Movable);
		}
		break;
	}
	const bool bIsOneWorldMap = W->GetMapName().Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase);
	for (TActorIterator<ASkyLight> It(W); It; ++It)
	{
		SkyLight = *It;
		if (USkyLightComponent* C = It->GetLightComponent())
		{
			BaseSkyIntensity = FMath::Clamp(C->Intensity, 0.4f, 4.f);
			// On 19-zone L_ParagonCity, RealTimeCapture triggers a 130s mesh-draw-command stall on load
			if (bIsOneWorldMap && C->bRealTimeCapture)
			{
				C->SetRealTimeCapture(false);
				C->RecaptureSky();
			}
		}
		break;
	}
	for (TActorIterator<AExponentialHeightFog> It(W); It; ++It)
	{
		HeightFog = *It;
		break;
	}

	// Standalone imported CoH zones without a DirectionalLight/SkyLight get a clean dynamic UE5 sky rig automatically!
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (!SunLight.IsValid())
	{
		if (ADirectionalLight* NewSun = W->SpawnActor<ADirectionalLight>(FVector(0.f, 0.f, 5000.f), FRotator(-50.f, -35.f, 0.f), SP))
		{
			if (UDirectionalLightComponent* C = Cast<UDirectionalLightComponent>(NewSun->GetLightComponent()))
			{
				C->SetMobility(EComponentMobility::Movable);
				C->SetIntensity(4.5f);
				C->bAtmosphereSunLight = true;
			}
			SunLight = NewSun;
			BaseSunIntensity = 4.5f;
		}
	}
	if (!SkyLight.IsValid())
	{
		if (ASkyLight* NewSky = W->SpawnActor<ASkyLight>(FVector(0.f, 0.f, 5000.f), FRotator::ZeroRotator, SP))
		{
			if (USkyLightComponent* S = NewSky->GetLightComponent())
			{
				S->SetMobility(EComponentMobility::Movable);
				S->bRealTimeCapture = !bIsOneWorldMap;
				S->SetIntensity(1.0f);
			}
			SkyLight = NewSky;
			BaseSkyIntensity = 1.0f;
		}
	}
	bool bHasAtmo = false;
	for (TActorIterator<ASkyAtmosphere> It(W); It; ++It) { bHasAtmo = true; break; }
	if (!bHasAtmo)
	{
		W->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, SP);
	}
	if (!HeightFog.IsValid())
	{
		if (AExponentialHeightFog* NewFog = W->SpawnActor<AExponentialHeightFog>(FVector(0.f, 0.f, 500.f), FRotator::ZeroRotator, SP))
		{
			if (UExponentialHeightFogComponent* F = NewFog->GetComponent())
			{
				F->SetFogDensity(0.008f);
				F->SetFogHeightFalloff(0.25f);
			}
			HeightFog = NewFog;
		}
	}
}

void ACoHDayNightDirector::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { SetActorTickEnabled(false); return; }
	DiscoverWorldLights();
	CurrentHour = StartHour;
	if (!bMapHasLevelSequence)
	{
		ApplyLightingForHour(CurrentHour);
	}
	UE_LOG(LogTemp, Log, TEXT("CoH day/night director active on %s (seq=%d, sun=%s, sky=%s, mpc=%d)"),
		*GetWorld()->GetMapName(), bMapHasLevelSequence ? 1 : 0,
		SunLight.IsValid() ? *SunLight->GetName() : TEXT("none"),
		SkyLight.IsValid() ? *SkyLight->GetName() : TEXT("none"),
		NightMPC ? 1 : 0);
}

void ACoHDayNightDirector::SetForcedHour(float Hour)
{
	if (Hour < 0.f)
	{
		ForcedHour = -1.f;
		return;
	}
	ForcedHour = FMath::Fmod(FMath::Fmod(Hour, 24.f) + 24.f, 24.f);
	CurrentHour = ForcedHour;
	ApplyLightingForHour(CurrentHour);
}

void ACoHDayNightDirector::ApplyLightingForHour(float Hour)
{
	// Compute smooth NightFactor (0 at midday 8:00..16:30, 1 at deep night 20:30..4:30)
	float Night = 0.f;
	if (Hour >= 17.5f && Hour <= 20.5f)
		Night = FMath::SmoothStep(17.5f, 20.5f, Hour);
	else if (Hour > 20.5f || Hour < 4.5f)
		Night = 1.f;
	else if (Hour >= 4.5f && Hour <= 7.5f)
		Night = 1.f - FMath::SmoothStep(4.5f, 7.5f, Hour);
	NightFactor = FMath::Clamp(Night, 0.f, 1.f);

	// Golden hour factor (peaks around 6:30 and 18:30)
	const float DuskPeak = FMath::Max(
		FMath::Clamp(1.f - FMath::Abs(Hour - 18.5f) / 1.8f, 0.f, 1.f),
		FMath::Clamp(1.f - FMath::Abs(Hour - 6.3f) / 1.6f, 0.f, 1.f));

	if (NightMPC)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(this, NightMPC, TEXT("Night"), NightFactor);
	}
	if (GlassMPC)
	{
		// MPC_GlassTime drives M_CoH_WindowGlass day/night 3D parallax interior glow via scalar "Hour"
		UKismetMaterialLibrary::SetScalarParameterValue(this, GlassMPC, TEXT("Hour"), Hour);
	}

	if (SunLight.IsValid())
	{
		if (UDirectionalLightComponent* C = Cast<UDirectionalLightComponent>(SunLight->GetLightComponent()))
		{
			// Sun angle: rises at 6:00, zenith at 12:00 (-72 deg), sets at 18:00; moon rides gently at -42 deg at night
			float Pitch = -55.f;
			float Yaw = -35.f;
			if (NightFactor < 0.75f)
			{
				const float DayFrac = FMath::Clamp((Hour - 6.f) / 12.f, 0.f, 1.f);
				Pitch = -FMath::Lerp(12.f, 72.f, FMath::Sin(DayFrac * PI));
				Yaw = FMath::Lerp(-110.f, 70.f, DayFrac);
			}
			else
			{
				// Cool overhead moonlight so city roofs and alleys stay legible at night
				const float NightFrac = (Hour >= 20.f) ? (Hour - 20.f) / 8.5f : (Hour + 4.f) / 8.5f;
				Pitch = -FMath::Lerp(28.f, 54.f, FMath::Sin(FMath::Clamp(NightFrac, 0.f, 1.f) * PI));
				Yaw = FMath::Lerp(140.f, 230.f, FMath::Clamp(NightFrac, 0.f, 1.f));
			}

			SunLight->SetActorRotation(FRotator(Pitch, Yaw, 0.f));

			const FLinearColor DayColor(1.f, 0.96f, 0.90f);
			const FLinearColor DuskColor(1.f, 0.64f, 0.36f);
			const FLinearColor MoonColor(0.42f, 0.56f, 0.88f);
			FLinearColor LightCol = FMath::Lerp(DayColor, DuskColor, DuskPeak);
			LightCol = FMath::Lerp(LightCol, MoonColor, NightFactor);
			C->SetLightColor(LightCol);

			const float MoonFloor = FMath::Max(0.45f, BaseSunIntensity * 0.16f);
			const float Intensity = FMath::Lerp(BaseSunIntensity, MoonFloor, NightFactor);
			C->SetIntensity(Intensity);
		}
	}

	if (SkyLight.IsValid())
	{
		if (USkyLightComponent* S = SkyLight->GetLightComponent())
		{
			const FLinearColor SkyCol = FMath::Lerp(FLinearColor::White, FLinearColor(0.32f, 0.44f, 0.72f), NightFactor);
			S->SetLightColor(SkyCol);
			S->SetIntensity(FMath::Lerp(BaseSkyIntensity, FMath::Max(0.38f, BaseSkyIntensity * 0.36f), NightFactor));
		}
	}

	if (HeightFog.IsValid())
	{
		if (UExponentialHeightFogComponent* F = HeightFog->GetComponent())
		{
			const FLinearColor DayFog(0.55f, 0.68f, 0.85f);
			const FLinearColor DuskFog(0.68f, 0.44f, 0.32f);
			const FLinearColor NightFog(0.05f, 0.08f, 0.16f);
			FLinearColor Col = FMath::Lerp(DayFog, DuskFog, DuskPeak);
			Col = FMath::Lerp(Col, NightFog, NightFactor);
			F->SetFogInscatteringColor(Col);
			// Enable subtle volumetric fog at dusk/night so vehicle headlights & streetlights cast real emanating shafts
			const bool bWantVolFog = NightFactor > 0.08f;
			if (F->bEnableVolumetricFog != bWantVolFog)
				F->SetVolumetricFog(bWantVolFog);
			if (bWantVolFog)
			{
				F->SetVolumetricFogScatteringDistribution(0.72f);
				F->SetVolumetricFogExtinctionScale(1.1f);
			}
		}
	}
}

void ACoHDayNightDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W) return;

	if (ForcedHour >= 0.f)
	{
		CurrentHour = ForcedHour;
		ApplyLightingForHour(CurrentHour);
		return;
	}

	if (bMapHasLevelSequence)
	{
		// Map drives its own LevelSequence: read NightFactor straight from MPC_CoH so streetlights & headlights stay in lockstep
		if (NightMPC)
			NightFactor = FMath::Clamp(UKismetMaterialLibrary::GetScalarParameterValue(this, NightMPC, TEXT("Night")), 0.f, 1.f);
		return;
	}

	const AGameStateBase* GS = W->GetGameState();
	const double ServerSec = GS ? GS->GetServerWorldTimeSeconds() : W->GetTimeSeconds();
	SimClockOffset += DeltaSeconds * FMath::Max(0.f, TimeScale - 1.f);
	const double EffectiveSec = ServerSec + SimClockOffset;
	const double DaySec = FMath::Max(60.0, (double)DayLengthSeconds);
	CurrentHour = (float)FMath::Fmod((double)StartHour + (EffectiveSec / DaySec) * 24.0, 24.0);
	ApplyLightingForHour(CurrentHour);
}

// ---------------------------------------------------------------------------
// ACoHStreetLightManager — Instanced Streetlight Poles + Pooled Night Spotlights
// ---------------------------------------------------------------------------

ACoHStreetLightManager::ACoHStreetLightManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.2f;
	bReplicates = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	PoleISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("PoleISM"));
	PoleISM->SetupAttachment(Root);
	PoleISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PoleISM->SetCanEverAffectNavigation(false);
	PoleISM->SetCastShadow(false);
	PoleISM->SetCullDistances(0, 32000);

	HeadISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("HeadISM"));
	HeadISM->SetupAttachment(Root);
	HeadISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HeadISM->SetCanEverAffectNavigation(false);
	HeadISM->SetCastShadow(false);
	HeadISM->SetCullDistances(0, 32000);
}

ACoHStreetLightManager* ACoHStreetLightManager::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHStreetLightManager> It(const_cast<UWorld*>(World)); It; ++It) return *It;
	return nullptr;
}

void ACoHStreetLightManager::SetEnabled(bool bInEnabled)
{
	bEnabled = bInEnabled;
	if (PoleISM) PoleISM->SetVisibility(bEnabled);
	if (HeadISM) HeadISM->SetVisibility(bEnabled && !bUsingSingleMeshLamp);
	if (!bEnabled)
	{
		for (USpotLightComponent* S : SpotPool)
			if (S) S->SetVisibility(false);
	}
}

void ACoHStreetLightManager::LoadLampAssets()
{
	NightMPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/CoH/Materials/MPC_CoH.MPC_CoH"), nullptr, LOAD_NoWarn | LOAD_Quiet);

	// Prefer the project's authentic modern streetlight mesh, else modular fixture post + night head
	UStaticMesh* ModernLamp = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/CoH/Props/modern_streetlight/modern_streetlight/StaticMeshes/modern_streetlight.modern_streetlight"),
		nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (ModernLamp)
	{
		bUsingSingleMeshLamp = true;
		PoleISM->SetStaticMesh(ModernLamp);
		HeadISM->SetVisibility(false);
		const FBoxSphereBounds B = ModernLamp->GetBounds();
		LampHeadHeightCm = FMath::Clamp((B.Origin.Z + B.BoxExtent.Z) * 0.92f, 420.f, 820.f);
		return;
	}

	UStaticMesh* PostMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/CoH/Props/Fixtures/SM_FixturePost.SM_FixturePost"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	UStaticMesh* HeadMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/CoH/Props/Fixtures/SM_FixtureHead_Night.SM_FixtureHead_Night"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (PostMesh) PoleISM->SetStaticMesh(PostMesh);
	if (HeadMesh) HeadISM->SetStaticMesh(HeadMesh);
	bUsingSingleMeshLamp = false;
	LampHeadHeightCm = 580.f;
}

void ACoHStreetLightManager::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { SetActorTickEnabled(false); return; }

	LoadLampAssets();

	// Pre-create fixed camera-bubbled pool of dynamic downward spotlights (0 cost during daylight!)
	const int32 PoolCount = FMath::Clamp(MaxActiveSpotLights, 8, 32);
	SpotPool.Reserve(PoolCount);
	for (int32 i = 0; i < PoolCount; ++i)
	{
		USpotLightComponent* S = NewObject<USpotLightComponent>(this);
		S->SetupAttachment(RootComponent);
		S->SetMobility(EComponentMobility::Movable);
		S->SetIntensityUnits(ELightUnits::Candelas);
		S->SetLightColor(FLinearColor(1.f, 0.85f, 0.62f));
		S->SetInnerConeAngle(32.f);
		S->SetOuterConeAngle(68.f);
		S->SetAttenuationRadius(1650.f);
		S->SetSourceRadius(16.f);
		S->SetCastShadows(false);
		S->SetVolumetricScatteringIntensity(0.55f);
		S->SetRelativeRotation(FRotator(-90.f, 0.f, 0.f));
		S->SetVisibility(false);
		S->RegisterComponent();
		SpotPool.Add(S);
	}

	// Discover zones from Content/CoH/Data/civilians/civilians.json
	FString Rules;
	GConfig->GetString(TEXT("/Script/COHREBORN.CoHPowerDatabase"), TEXT("RulesDir"), Rules, GGameIni);
	if (Rules.IsEmpty()) Rules = FPaths::ProjectContentDir() / TEXT("CoH/Data/Rules");
	CiviliansFolder = FPaths::GetPath(Rules) / TEXT("civilians");

	const FString MapName = GetWorld()->GetMapName();
	bOneWorld = MapName.Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase);

	auto ResolveZoneId = [](const FString& Map) -> FString
	{
		struct FMapZ { const TCHAR* Key; const TCHAR* Id; };
		static const FMapZ Table[] = {
			{ TEXT("AtlasPark"),        TEXT("city_01_01") },
			{ TEXT("GalaxyCity"),       TEXT("city_01_03") },
			{ TEXT("KingsRow"),         TEXT("city_01_02") },
			{ TEXT("SteelCanyon"),      TEXT("city_02_01") },
			{ TEXT("SkywayCity"),       TEXT("city_02_02") },
			{ TEXT("TalosIsland"),      TEXT("city_03_01") },
			{ TEXT("IndependencePort"), TEXT("city_03_02") },
			{ TEXT("FoundersFalls"),    TEXT("city_04_01") },
			{ TEXT("Brickstown"),       TEXT("city_04_02") },
			{ TEXT("PeregrineIsland"),  TEXT("city_05_01") },
			{ TEXT("PerezPark"),        TEXT("hazard_01_01") },
			{ TEXT("TheHollows"),       TEXT("hazard_01_02") },
			{ TEXT("Faultline"),        TEXT("city_02_05") },
			{ TEXT("Croatoa"),          TEXT("city_03_03") },
			{ TEXT("Boomtown"),         TEXT("hazard_02_01") },
			{ TEXT("DarkAstoria"),      TEXT("hazard_03_01") },
			{ TEXT("CreysFolly"),       TEXT("hazard_03_02") },
			{ TEXT("Eden"),             TEXT("hazard_04_01") },
			{ TEXT("RiktiCrashSite"),   TEXT("trial_05_01") }
		};
		for (const FMapZ& E : Table)
			if (Map.Contains(E.Key, ESearchCase::IgnoreCase)) return E.Id;
		return FString();
	};

	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (FFileHelper::LoadFileToString(Text, *(CiviliansFolder / TEXT("civilians.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid())
	{
		const TSharedPtr<FJsonObject>* ZonesObj = nullptr;
		if (Root->TryGetObjectField(TEXT("zones"), ZonesObj) && ZonesObj && ZonesObj->IsValid())
		{
			if (bOneWorld)
			{
				for (const auto& KV : (*ZonesObj)->Values)
				{
					const TSharedPtr<FJsonObject> Z = KV.Value->AsObject();
					const TArray<TSharedPtr<FJsonValue>>* Off = nullptr;
					if (!Z.IsValid() || !Z->TryGetArrayField(TEXT("offset_cm"), Off) || !Off || Off->Num() < 2) continue;
					FZoneLamps ZL;
					ZL.Id = FString(KV.Key);
					ZL.OffsetCm = FVector2D((*Off)[0]->AsNumber(), (*Off)[1]->AsNumber());
					ZL.CenterCm = ZL.OffsetCm;
					ZoneEntries.Add(MoveTemp(ZL));
				}
			}
			else
			{
				const FString ZId = ResolveZoneId(MapName);
				if (!ZId.IsEmpty() && (*ZonesObj)->HasField(ZId))
				{
					// Skip AtlasPark HD standalone if it already has authored streetlamps, OR still add light pools if sparse
					FZoneLamps ZL;
					ZL.Id = ZId;
					ZL.OffsetCm = FVector2D::ZeroVector;
					ZL.CenterCm = FVector2D::ZeroVector;
					ZoneEntries.Add(MoveTemp(ZL));
				}
			}
		}
	}

	// Build immediate zone on standalone maps (or starting Atlas Park zone on L_ParagonCity) right away
	if (!bOneWorld && ZoneEntries.Num() == 1)
	{
		BuildZoneStreetLights(ZoneEntries[0]);
	}
	else if (bOneWorld)
	{
		for (FZoneLamps& ZL : ZoneEntries)
			if (ZL.Id.Equals(TEXT("city_01_01"), ESearchCase::IgnoreCase)) { BuildZoneStreetLights(ZL); break; }
	}

	UE_LOG(LogTemp, Log, TEXT("CoH streetlights: initialized on %s (%d zone(s) indexed, %d poles placed, %d pooled night spotlights)"),
		*MapName, ZoneEntries.Num(), AllPosts.Num(), SpotPool.Num());
}

void ACoHStreetLightManager::BuildZoneStreetLights(FZoneLamps& Zone)
{
	if (Zone.bBuilt) return;
	Zone.bBuilt = true;
	UWorld* W = GetWorld();
	if (!W) return;

	const FString File = CiviliansFolder / (Zone.Id + TEXT(".json"));
	FString Text;
	TSharedPtr<FJsonObject> R;
	if (!FFileHelper::LoadFileToString(Text, *File)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), R) || !R.IsValid())
		return;

	const TSharedPtr<FJsonObject>* WireObj = nullptr;
	const TSharedPtr<FJsonObject>* TrafficObj = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* WireP = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LaneP = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LaneYaw = nullptr;
	if (R->TryGetObjectField(TEXT("wire"), WireObj) && WireObj && WireObj->IsValid())
		(*WireObj)->TryGetArrayField(TEXT("p"), WireP);
	if (R->TryGetObjectField(TEXT("traffic"), TrafficObj) && TrafficObj && TrafficObj->IsValid())
	{
		(*TrafficObj)->TryGetArrayField(TEXT("p"), LaneP);
		(*TrafficObj)->TryGetArrayField(TEXT("yaw"), LaneYaw);
	}

	// Prefer sidewalk wire beacons (lamps belong on sidewalks!), fallback to lane points offset sideways
	const FVector Shift(Zone.OffsetCm.X, Zone.OffsetCm.Y, 0.f);
	const float CellSize = FMath::Max(1800.f, PoleSpacingCm);
	TSet<FIntPoint> UsedCells;
	int32 Added = 0;
	const int32 MaxPerZone = 180;

	// If AtlasPark HD already has authored lights, keep poles sparser so we complement without cluttering
	const bool bAtlasHD = !bOneWorld && W->GetMapName().Contains(TEXT("AtlasPark"), ESearchCase::IgnoreCase);
	const float EffectiveSpacing = bAtlasHD ? CellSize * 1.45f : CellSize;

	auto TryPlaceLamp = [&](const FVector& Candidate, float Yaw)
	{
		if (Added >= MaxPerZone) return;
		const FIntPoint Cell(FMath::FloorToInt(Candidate.X / EffectiveSpacing), FMath::FloorToInt(Candidate.Y / EffectiveSpacing));
		if (UsedCells.Contains(Cell)) return;
		UsedCells.Add(Cell);

		// Ground onto static sidewalk/street geometry
		FVector Pos = Candidate;
		FHitResult Hit;
		FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHStreetLampGround), false, this);
		if (W->LineTraceSingleByObjectType(Hit, Candidate + FVector(0, 0, 1200.f), Candidate - FVector(0, 0, 1500.f),
			FCollisionObjectQueryParams(ECC_WorldStatic), Q))
		{
			// Avoid placing on steep walls or rooftops way above the beacon
			if (Hit.ImpactNormal.Z < 0.75f || FMath::Abs(Hit.ImpactPoint.Z - Candidate.Z) > 900.f) return;
			Pos = Hit.ImpactPoint;
		}

		FLampPost LP;
		LP.BasePos = Pos;
		LP.HeadPos = Pos + FVector(0.f, 0.f, LampHeadHeightCm);
		LP.Yaw = Yaw;
		AllPosts.Add(LP);

		const FTransform BaseXform(FRotator(0.f, Yaw, 0.f), Pos, FVector::OneVector);
		if (PoleISM && PoleISM->GetStaticMesh())
			PoleISM->AddInstance(BaseXform, true);
		if (!bUsingSingleMeshLamp && HeadISM && HeadISM->GetStaticMesh())
			HeadISM->AddInstance(FTransform(FRotator(0.f, Yaw, 0.f), LP.HeadPos, FVector::OneVector), true);
		++Added;
	};

	if (WireP && WireP->Num() > 0)
	{
		const int32 Step = FMath::Max(1, WireP->Num() / 360);
		for (int32 i = 0; i < WireP->Num() && Added < MaxPerZone; i += Step)
		{
			const TArray<TSharedPtr<FJsonValue>>* PArr = nullptr;
			if (!(*WireP)[i].IsValid() || !(*WireP)[i]->TryGetArray(PArr) || !PArr || PArr->Num() < 3) continue;
			const FVector P((*PArr)[0]->AsNumber(), (*PArr)[1]->AsNumber(), (*PArr)[2]->AsNumber());
			TryPlaceLamp(P + Shift, FMath::FRandRange(0.f, 360.f));
		}
	}
	else if (LaneP && LaneP->Num() > 0)
	{
		const int32 Step = FMath::Max(1, LaneP->Num() / 240);
		for (int32 i = 0; i < LaneP->Num() && Added < MaxPerZone; i += Step)
		{
			const TArray<TSharedPtr<FJsonValue>>* PArr = nullptr;
			if (!(*LaneP)[i].IsValid() || !(*LaneP)[i]->TryGetArray(PArr) || !PArr || PArr->Num() < 3) continue;
			const float LYaw = (LaneYaw && LaneYaw->IsValidIndex(i)) ? (float)(*LaneYaw)[i]->AsNumber() : 0.f;
			const FVector Dir = FRotator(0.f, LYaw, 0.f).Vector();
			const FVector Side(-Dir.Y, Dir.X, 0.f);
			const FVector P((*PArr)[0]->AsNumber(), (*PArr)[1]->AsNumber(), (*PArr)[2]->AsNumber());
			TryPlaceLamp(P + Shift + Side * 520.f, (-Side).Rotation().Yaw);
		}
	}

	if (Added > 0)
	{
		UE_LOG(LogTemp, Log, TEXT("CoH streetlights: built %d lamp pole(s) for zone %s (total=%d)"),
			Added, *Zone.Id, AllPosts.Num());
	}
}

FVector ACoHStreetLightManager::GetCameraLoc() const
{
	if (const UWorld* W = GetWorld())
	{
		if (const APlayerController* PC = W->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager) return PC->PlayerCameraManager->GetCameraLocation();
			if (PC->GetPawn()) return PC->GetPawn()->GetActorLocation();
		}
	}
	return FVector::ZeroVector;
}

void ACoHStreetLightManager::UpdateSpotPool(const FVector& CamLoc, float NightFactor)
{
	const bool bAllowLights = bEnabled && NightFactor > 0.03f && UCoHPerformance::LampLevel() > 0;
	if (!bAllowLights || AllPosts.Num() == 0)
	{
		for (USpotLightComponent* S : SpotPool)
			if (S && S->IsVisible()) S->SetVisibility(false);
		return;
	}

	const float MaxDistSq = SpotLightRadiusCm * SpotLightRadiusCm;
	TArray<TPair<float, int32>> Nearest;
	Nearest.Reserve(64);
	for (int32 i = 0; i < AllPosts.Num(); ++i)
	{
		const float DSq = FVector::DistSquared(AllPosts[i].HeadPos, CamLoc);
		if (DSq <= MaxDistSq) Nearest.Add({ DSq, i });
	}
	Nearest.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });

	const int32 ActiveCount = FMath::Min(SpotPool.Num(), Nearest.Num());
	const float Intensity = 9500.f * NightFactor;
	for (int32 s = 0; s < SpotPool.Num(); ++s)
	{
		USpotLightComponent* Spot = SpotPool[s];
		if (!Spot) continue;
		if (s < ActiveCount)
		{
			const FLampPost& Post = AllPosts[Nearest[s].Value];
			Spot->SetWorldLocation(Post.HeadPos - FVector(0.f, 0.f, 18.f));
			Spot->SetIntensity(Intensity);
			if (!Spot->IsVisible()) Spot->SetVisibility(true);
		}
		else if (Spot->IsVisible())
		{
			Spot->SetVisibility(false);
		}
	}
}

void ACoHStreetLightManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bEnabled) return;
	UWorld* W = GetWorld();
	if (!W) return;

	const FVector Cam = GetCameraLoc();
	if (bOneWorld)
	{
		// Lazily build instanced poles for zones as the player approaches them
		for (FZoneLamps& ZL : ZoneEntries)
		{
			if (ZL.bBuilt) continue;
			if (FVector2D::Distance(FVector2D(Cam.X, Cam.Y), ZL.CenterCm) <= ZoneWakeRadiusCm + 120000.f)
			{
				// Build at most 1 zone per tick to avoid any hitch when streaming
				BuildZoneStreetLights(ZL);
				break;
			}
		}
	}

	const float Night = ACoHDayNightDirector::GetNightFactor(this);
	UpdateSpotPool(Cam, Night);
}

// ---------------------------------------------------------------------------
// Console Commands
// ---------------------------------------------------------------------------

static FAutoConsoleCommandWithWorldAndArgs GCoHTimeOfDayCmd(
	TEXT("coh.TimeOfDay"),
	TEXT("Set Paragon City time of day (0..24, e.g. 12 noon, 18.5 sunset, 22 night; -1 resumes live clock)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ACoHDayNightDirector* Dir = ACoHDayNightDirector::Get(World);
		if (!Dir) return;
		if (Args.Num() == 0)
		{
			UE_LOG(LogTemp, Log, TEXT("coh.TimeOfDay: %.2f h (Night=%.2f)"), Dir->CurrentHour, Dir->NightFactor);
			return;
		}
		const float H = FCString::Atof(*Args[0]);
		Dir->SetForcedHour(H);
		UE_LOG(LogTemp, Log, TEXT("coh.TimeOfDay -> %.2f h (Night=%.2f)"), Dir->CurrentHour, Dir->NightFactor);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCoHDaySpeedCmd(
	TEXT("coh.DaySpeed"),
	TEXT("Set Paragon City day/night speed multiplier (1 = normal 20-min cycle, 60 = timelapse)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ACoHDayNightDirector* Dir = ACoHDayNightDirector::Get(World);
		if (!Dir || Args.Num() == 0) return;
		Dir->TimeScale = FMath::Clamp(FCString::Atof(*Args[0]), 0.f, 500.f);
		UE_LOG(LogTemp, Log, TEXT("coh.DaySpeed -> %.1fx"), Dir->TimeScale);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCoHStreetLightsCmd(
	TEXT("coh.StreetLights"),
	TEXT("Toggle zone-wide auto-streetlights (0 = off, 1 = on)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ACoHStreetLightManager* Mgr = ACoHStreetLightManager::Get(World);
		if (!Mgr || Args.Num() == 0) return;
		Mgr->SetEnabled(FCString::Atoi(*Args[0]) != 0);
	}));

// ---------------------------------------------------------------------------
// ACoHZonePropUpgrader — HD Nanite Foliage & Curbside Parked HD Cars (All Zones)
// ---------------------------------------------------------------------------

static float PackParkedCarColor(float Seed)
{
	const FFloat16 HalfRand(FMath::Clamp(Seed, 0.f, 0.999f));
	const uint32 Packed = static_cast<uint32>(HalfRand.Encoded); // LightBits = 0 (parked, lights off)
	float Out = 0.f;
	FMemory::Memcpy(&Out, &Packed, sizeof(float));
	return Out;
}

ACoHZonePropUpgrader::ACoHZonePropUpgrader()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 1.5f;
	bReplicates = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

ACoHZonePropUpgrader* ACoHZonePropUpgrader::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHZonePropUpgrader> It(const_cast<UWorld*>(World)); It; ++It) return *It;
	return nullptr;
}

void ACoHZonePropUpgrader::SetEnabled(bool bInEnabled)
{
	bEnabled = bInEnabled;
	for (UInstancedStaticMeshComponent* ISM : ParkedCarISMs)
		if (ISM) ISM->SetVisibility(bEnabled);
}

void ACoHZonePropUpgrader::LoadAssets()
{
	static const TCHAR* TreePaths[] = {
		TEXT("/Game/Nanite_Plants_Sample_Collection/Geometries/SM_3DGardenPlants_Acer_buergerianum_01_003_Free.SM_3DGardenPlants_Acer_buergerianum_01_003_Free"),
		TEXT("/Game/Nanite_Plants_Sample_Collection/Geometries/SM_3DGardenPlants_Acer_buergerianum_02_002_Free.SM_3DGardenPlants_Acer_buergerianum_02_002_Free"),
		TEXT("/Game/Nanite_Plants_Sample_Collection/Geometries/SM_3DGardenPlants_Free_Sample.SM_3DGardenPlants_Free_Sample")
	};
	for (const TCHAR* P : TreePaths)
		if (UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, P, nullptr, LOAD_NoWarn | LOAD_Quiet))
			HdTreeMeshes.Add(M);

	static const TCHAR* ShrubPaths[] = {
		TEXT("/Game/Nanite_Plants_Sample_Collection/Geometries/SM_Abelia_x_grandiflora_Nanite_Free_Sample.SM_Abelia_x_grandiflora_Nanite_Free_Sample"),
		TEXT("/Game/Nanite_Plants_Sample_Collection/Geometries/SM_Free_Lolium_perenne_3DGardenPlants.SM_Free_Lolium_perenne_3DGardenPlants")
	};
	for (const TCHAR* P : ShrubPaths)
		if (UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, P, nullptr, LOAD_NoWarn | LOAD_Quiet))
			HdShrubMeshes.Add(M);

	HdWaterMat = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Game/CoH/Materials/M_CoH_Water.M_CoH_Water"), nullptr, LOAD_NoWarn | LOAD_Quiet);

	// 6 sleek parked-car CitySampleCars (cook-safe sedans, vans, SUVs)
	static const TCHAR* CarPaths[] = {
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle02_Car.SM_CSCar_vehicle02_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle03_Car.SM_CSCar_vehicle03_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle05_Car.SM_CSCar_vehicle05_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle06_Car.SM_CSCar_vehicle06_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle12_Car.SM_CSCar_vehicle12_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle01_Van.SM_CSCar_vehicle01_Van")
	};
	for (const TCHAR* P : CarPaths)
	{
		if (UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, P, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			HdCarMeshes.Add(M);
			UInstancedStaticMeshComponent* ISM = NewObject<UInstancedStaticMeshComponent>(this);
			ISM->SetupAttachment(RootComponent);
			ISM->SetStaticMesh(M);
			ISM->NumCustomDataFloats = 1;
			ISM->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
			ISM->SetCanEverAffectNavigation(false);
			ISM->SetCastShadow(false);
			ISM->SetCullDistances(0, 26000);
			ISM->RegisterComponent();
			ParkedCarISMs.Add(ISM);
		}
	}
}

void ACoHZonePropUpgrader::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { SetActorTickEnabled(false); return; }

	const FString MapName = GetWorld()->GetMapName();
	bOneWorld = MapName.Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase);
	// AtlasPark HD already has bespoke hand-placed Nanite trees & parked cars
	bSkipAtlasHD = !bOneWorld && MapName.Contains(TEXT("AtlasPark"), ESearchCase::IgnoreCase);
	if (bSkipAtlasHD)
	{
		SetActorTickEnabled(false);
		return;
	}

	LoadAssets();

	FString Rules;
	GConfig->GetString(TEXT("/Script/COHREBORN.CoHPowerDatabase"), TEXT("RulesDir"), Rules, GGameIni);
	if (Rules.IsEmpty()) Rules = FPaths::ProjectContentDir() / TEXT("CoH/Data/Rules");
	CiviliansFolder = FPaths::GetPath(Rules) / TEXT("civilians");

	auto ResolveZoneId = [](const FString& Map) -> FString
	{
		struct FMapZ { const TCHAR* Key; const TCHAR* Id; };
		static const FMapZ Table[] = {
			{ TEXT("GalaxyCity"),       TEXT("city_01_03") },
			{ TEXT("KingsRow"),         TEXT("city_01_02") },
			{ TEXT("SteelCanyon"),      TEXT("city_02_01") },
			{ TEXT("SkywayCity"),       TEXT("city_02_02") },
			{ TEXT("TalosIsland"),      TEXT("city_03_01") },
			{ TEXT("IndependencePort"), TEXT("city_03_02") },
			{ TEXT("FoundersFalls"),    TEXT("city_04_01") },
			{ TEXT("Brickstown"),       TEXT("city_04_02") },
			{ TEXT("PeregrineIsland"),  TEXT("city_05_01") },
			{ TEXT("PerezPark"),        TEXT("hazard_01_01") },
			{ TEXT("TheHollows"),       TEXT("hazard_01_02") },
			{ TEXT("Faultline"),        TEXT("city_02_05") },
			{ TEXT("Croatoa"),          TEXT("city_03_03") },
			{ TEXT("Boomtown"),         TEXT("hazard_02_01") },
			{ TEXT("DarkAstoria"),      TEXT("hazard_03_01") },
			{ TEXT("CreysFolly"),       TEXT("hazard_03_02") },
			{ TEXT("Eden"),             TEXT("hazard_04_01") },
			{ TEXT("RiktiCrashSite"),   TEXT("trial_05_01") }
		};
		for (const FMapZ& E : Table)
			if (Map.Contains(E.Key, ESearchCase::IgnoreCase)) return E.Id;
		return FString();
	};

	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (FFileHelper::LoadFileToString(Text, *(CiviliansFolder / TEXT("civilians.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid())
	{
		const TSharedPtr<FJsonObject>* ZonesObj = nullptr;
		if (Root->TryGetObjectField(TEXT("zones"), ZonesObj) && ZonesObj && ZonesObj->IsValid())
		{
			if (bOneWorld)
			{
				for (const auto& KV : (*ZonesObj)->Values)
				{
					const FString ZId = FString(KV.Key);
					if (ZId.Equals(TEXT("city_01_01"), ESearchCase::IgnoreCase)) continue; // Atlas Park rebuilt area
					const TSharedPtr<FJsonObject> Z = KV.Value->AsObject();
					const TArray<TSharedPtr<FJsonValue>>* Off = nullptr;
					if (!Z.IsValid() || !Z->TryGetArrayField(TEXT("offset_cm"), Off) || !Off || Off->Num() < 2) continue;
					FZoneParking ZP;
					ZP.Id = ZId;
					ZP.OffsetCm = FVector2D((*Off)[0]->AsNumber(), (*Off)[1]->AsNumber());
					ZoneEntries.Add(MoveTemp(ZP));
				}
			}
			else
			{
				const FString ZId = ResolveZoneId(MapName);
				if (!ZId.IsEmpty() && (*ZonesObj)->HasField(ZId))
				{
					FZoneParking ZP;
					ZP.Id = ZId;
					ZP.OffsetCm = FVector2D::ZeroVector;
					ZoneEntries.Add(MoveTemp(ZP));
				}
			}
		}
	}

	ScanAndUpgradeStreamedProps();
	if (!bOneWorld && ZoneEntries.Num() == 1)
		BuildZoneCurbsideCars(ZoneEntries[0]);

	UE_LOG(LogTemp, Log, TEXT("CoH zone visual upgrader active on %s (HD trees=%d, shrubs=%d, parked cars=%d; upgraded=%d, curbside=%d)"),
		*MapName, HdTreeMeshes.Num(), HdShrubMeshes.Num(), HdCarMeshes.Num(), TotalFoliageUpgraded, TotalParkedCarsPlaced);
}

void ACoHZonePropUpgrader::ScanAndUpgradeStreamedProps()
{
	if (!bEnabled || (HdTreeMeshes.Num() == 0 && HdShrubMeshes.Num() == 0 && HdCarMeshes.Num() == 0)) return;
	UWorld* W = GetWorld();
	if (!W) return;

	int32 NewUpgrades = 0;
	for (TActorIterator<AActor> It(W); It; ++It)
	{
		AActor* A = *It;
		if (!A || A == this || A->IsA<ACoHStreetLightManager>()) continue;
		TInlineComponentArray<UStaticMeshComponent*> Comps;
		A->GetComponents(Comps);
		for (UStaticMeshComponent* SMC : Comps)
		{
			if (!SMC || SMC->IsA<UInstancedStaticMeshComponent>() || UpgradedComps.Contains(SMC)) continue;
			UStaticMesh* SM = SMC->GetStaticMesh();
			if (!SM) continue;
			const FString MName = SM->GetName().ToLower();

			// Open Ocean / Harbor Water Upgrade: swap blurry 2004 oceanbase/newwater/ss_water planes
			// to our animated world-space UE5 water shader (/Game/CoH/Materials/M_CoH_Water)
			if (HdWaterMat && !MName.Contains(TEXT("watercooler")) && !MName.Contains(TEXT("watertower"))
				&& !MName.Contains(TEXT("watergate")) && !MName.Contains(TEXT("waterbottle"))
				&& !MName.Contains(TEXT("freighter")) && !MName.Contains(TEXT("toilet"))
				&& !MName.Contains(TEXT("water_cooler")) && !MName.Contains(TEXT("watertreatment")))
			{
				bool bUpgradedOcean = false;
				const int32 NumMats = SMC->GetNumMaterials();
				for (int32 mi = 0; mi < NumMats; ++mi)
				{
					UMaterialInterface* Mat = SMC->GetMaterial(mi);
					if (!Mat || Mat == HdWaterMat) continue;
					const FString MatN = Mat->GetName().ToLower();
					if (MatN.Contains(TEXT("oceanbase")) || MatN.Contains(TEXT("newwater"))
						|| MatN.Contains(TEXT("ss_water")) || MatN.Contains(TEXT("calmwater_base"))
						|| (MatN.Contains(TEXT("ocean")) && !MatN.Contains(TEXT("freighter"))))
					{
						SMC->SetMaterial(mi, HdWaterMat);
						bUpgradedOcean = true;
					}
				}
				if (bUpgradedOcean)
				{
					UpgradedComps.Add(SMC);
					++NewUpgrades;
					continue;
				}
			}

			// STRICT filter: ONLY match true CoH tree/hedge/bush or junk-car prop meshes — NEVER buildings, roads, or mission doors!
			if (MName.Contains(TEXT("street")) || MName.Contains(TEXT("road")) || MName.Contains(TEXT("bldg"))
				|| MName.Contains(TEXT("door")) || MName.Contains(TEXT("wall")) || MName.Contains(TEXT("rock"))
				|| MName.Contains(TEXT("cattail")) || MName.Contains(TEXT("carpet")) || MName.Contains(TEXT("cargo")))
				continue;

			const bool bIsTreeTrunk =
				MName.Contains(TEXT("treetrunk"))
				|| (MName.Contains(TEXT("tree")) && MName.Contains(TEXT("trunk")));
			const bool bIsTreeLeaves =
				MName.Contains(TEXT("treeleaves"))
				|| MName.Contains(TEXT("coniferlvs"))
				|| (MName.Contains(TEXT("maple")) && MName.Contains(TEXT("leaves")))
				|| (MName.Contains(TEXT("tree")) && (MName.Contains(TEXT("leaves")) || MName.Contains(TEXT("leaf"))
					|| MName.Contains(TEXT("shadow")) || MName.Contains(TEXT("collar")) || MName.Contains(TEXT("canopy"))));
			const bool bIsTreeWhole = MName.Contains(TEXT("_frst_treetop")) || MName.Contains(TEXT("_ss_treetop"))
				|| MName.Contains(TEXT("_palmtree_trunk")) || MName.Contains(TEXT("_brntdead_tree"));
			const bool bIsShrub = MName.Contains(TEXT("_hedgetall")) || MName.Contains(TEXT("_planter_bush"))
				|| MName.Contains(TEXT("bushleaves"));
			const bool bIsParkedCar = MName.Contains(TEXT("junk_car")) || MName.StartsWith(TEXT("car_sedan"))
				|| MName.StartsWith(TEXT("car_suv")) || MName.StartsWith(TEXT("car_van"))
				|| MName.StartsWith(TEXT("car_taxi")) || MName.StartsWith(TEXT("car_truck"));

			if (!bIsTreeTrunk && !bIsTreeLeaves && !bIsTreeWhole && !bIsShrub && !bIsParkedCar) continue;

			UpgradedComps.Add(SMC);
			const uint32 Hash = GetTypeHash(SMC->GetComponentLocation());

			if (bIsTreeLeaves)
			{
				// Hide 2004 billboard/low-poly canopy leaf cards when upgrading trees to full Nanite trees
				SMC->SetVisibility(false, false);
				SMC->SetHiddenInGame(true, false);
				SMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				++NewUpgrades;
				continue;
			}

			// When replacing a tree trunk, also hide any sibling canopy/leaf/top meshes on the same actor
			if (bIsTreeTrunk)
			{
				for (UStaticMeshComponent* Sib : Comps)
				{
					if (!Sib || Sib == SMC || !Sib->GetStaticMesh()) continue;
					const FString SN = Sib->GetStaticMesh()->GetName().ToLower();
					if (SN.Contains(TEXT("leaves")) || SN.Contains(TEXT("leaf")) || SN.Contains(TEXT("canopy"))
						|| SN.Contains(TEXT("shadow")) || SN.Contains(TEXT("collar")) || SN.Contains(TEXT("crown"))
						|| SN.Contains(TEXT("treetop")) || SN.Contains(TEXT("lvs")))
					{
						UpgradedComps.Add(Sib);
						Sib->SetVisibility(false, false);
						Sib->SetHiddenInGame(true, false);
						Sib->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					}
				}
			}

			UStaticMesh* Replacement = nullptr;
			if ((bIsTreeTrunk || bIsTreeWhole) && HdTreeMeshes.Num() > 0)
				Replacement = HdTreeMeshes[Hash % HdTreeMeshes.Num()];
			else if (bIsShrub && HdShrubMeshes.Num() > 0)
				Replacement = HdShrubMeshes[Hash % HdShrubMeshes.Num()];
			else if (bIsParkedCar && HdCarMeshes.Num() > 0)
				Replacement = HdCarMeshes[Hash % HdCarMeshes.Num()];

			if (!Replacement) continue;

			const FBoxSphereBounds OldB = SM->GetBounds();
			const FBoxSphereBounds NewB = Replacement->GetBounds();
			const float OldH = FMath::Max(60.f, OldB.BoxExtent.Z * 2.f);
			const float NewH = FMath::Max(40.f, NewB.BoxExtent.Z * 2.f);
			const float ScaleRatio = bIsParkedCar ? 1.f : FMath::Clamp(OldH / NewH, 0.85f, 2.8f);

			SMC->SetStaticMesh(Replacement);
			SMC->EmptyOverrideMaterials();
			if (!bIsParkedCar)
				SMC->SetWorldScale3D(SMC->GetComponentScale() * ScaleRatio);
			else
				SMC->SetCustomPrimitiveDataFloat(0, PackParkedCarColor(FMath::FRand()));
			++NewUpgrades;
		}
	}

	if (NewUpgrades > 0)
	{
		TotalFoliageUpgraded += NewUpgrades;
		UE_LOG(LogTemp, Log, TEXT("CoH zone visual upgrader: swapped %d CoH foliage/car prop(s) to HD Nanite/CitySample (total=%d)"),
			NewUpgrades, TotalFoliageUpgraded);
	}
}

void ACoHZonePropUpgrader::BuildZoneCurbsideCars(FZoneParking& Zone)
{
	if (Zone.bBuilt || ParkedCarISMs.Num() == 0) return;
	Zone.bBuilt = true;
	UWorld* W = GetWorld();
	if (!W) return;

	const FString File = CiviliansFolder / (Zone.Id + TEXT(".json"));
	FString Text;
	TSharedPtr<FJsonObject> R;
	if (!FFileHelper::LoadFileToString(Text, *File)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), R) || !R.IsValid())
		return;

	const TSharedPtr<FJsonObject>* TrafficObj = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LaneP = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* LaneYaw = nullptr;
	if (!R->TryGetObjectField(TEXT("traffic"), TrafficObj) || !TrafficObj || !TrafficObj->IsValid()) return;
	(*TrafficObj)->TryGetArrayField(TEXT("p"), LaneP);
	(*TrafficObj)->TryGetArrayField(TEXT("yaw"), LaneYaw);
	if (!LaneP || LaneP->Num() == 0) return;

	// Collect mission doors in this zone so parked cars NEVER block any mission door!
	TArray<FVector> MissionDoors;
	if (const UCoHStory* Story = UCoHStory::Get(this))
	{
		if (const TArray<FCoHStoryDoor>* ZoneDoors = Story->Doors.Find(Zone.Id))
			for (const FCoHStoryDoor& D : *ZoneDoors)
				MissionDoors.Add(D.Pos + FVector(Zone.OffsetCm.X, Zone.OffsetCm.Y, 0.f));
	}

	const FVector Shift(Zone.OffsetCm.X, Zone.OffsetCm.Y, 0.f);
	const float CellSpacing = 3200.f;
	TSet<FIntPoint> UsedCells;
	int32 Placed = 0;
	const int32 MaxCarsZone = 75;
	FRandomStream Rng(GetTypeHash(Zone.Id));

	const int32 Step = FMath::Max(1, LaneP->Num() / 220);
	for (int32 i = 0; i < LaneP->Num() && Placed < MaxCarsZone; i += Step)
	{
		if (Rng.FRand() > 0.55f) continue;
		const TArray<TSharedPtr<FJsonValue>>* PArr = nullptr;
		if (!(*LaneP)[i].IsValid() || !(*LaneP)[i]->TryGetArray(PArr) || !PArr || PArr->Num() < 3) continue;
		const float LYaw = (LaneYaw && LaneYaw->IsValidIndex(i)) ? (float)(*LaneYaw)[i]->AsNumber() : 0.f;
		const FVector Fwd = FRotator(0.f, LYaw, 0.f).Vector();
		const FVector Right(-Fwd.Y, Fwd.X, 0.f);
		// Offset cleanly onto the right curb lane (~410 cm right of moving traffic lane)
		const FVector Candidate = FVector((*PArr)[0]->AsNumber(), (*PArr)[1]->AsNumber(), (*PArr)[2]->AsNumber()) + Shift + Right * 410.f;

		const FIntPoint Cell(FMath::FloorToInt(Candidate.X / CellSpacing), FMath::FloorToInt(Candidate.Y / CellSpacing));
		if (UsedCells.Contains(Cell)) continue;

		// Keep >= 7 m clear of every mission door!
		bool bTooCloseToDoor = false;
		for (const FVector& Door : MissionDoors)
		{
			if (FVector::DistSquared2D(Candidate, Door) < FMath::Square(700.f)) { bTooCloseToDoor = true; break; }
		}
		if (bTooCloseToDoor) continue;

		// Ground onto static road surface and verify flat asphalt (not building wall/roof)
		FHitResult Hit;
		FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHParkedCarGround), false, this);
		if (!W->LineTraceSingleByObjectType(Hit, Candidate + FVector(0, 0, 500.f), Candidate - FVector(0, 0, 800.f),
			FCollisionObjectQueryParams(ECC_WorldStatic), Q))
			continue;
		if (Hit.ImpactNormal.Z < 0.88f || FMath::Abs(Hit.ImpactPoint.Z - Candidate.Z) > 350.f) continue;

		UsedCells.Add(Cell);
		const int32 CarKind = Rng.RandRange(0, ParkedCarISMs.Num() - 1);
		const int32 InstIdx = ParkedCarISMs[CarKind]->AddInstance(FTransform(FRotator(0.f, LYaw, 0.f), Hit.ImpactPoint, FVector::OneVector), true);
		ParkedCarISMs[CarKind]->SetCustomDataValue(InstIdx, 0, PackParkedCarColor(Rng.FRand()), false);
		++Placed;
	}
	for (UInstancedStaticMeshComponent* ISM : ParkedCarISMs)
		if (ISM) ISM->MarkRenderStateDirty();

	TotalParkedCarsPlaced += Placed;
	if (Placed > 0)
		UE_LOG(LogTemp, Log, TEXT("CoH zone visual upgrader: placed %d HD curbside parked car(s) in %s (total=%d)"),
			Placed, *Zone.Id, TotalParkedCarsPlaced);
}

void ACoHZonePropUpgrader::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bEnabled) return;
	UWorld* W = GetWorld();
	if (!W) return;

	const double Now = W->GetTimeSeconds();
	if (Now >= NextScanAt)
	{
		NextScanAt = Now + 6.0;
		ScanAndUpgradeStreamedProps();
	}

	if (bOneWorld)
	{
		FVector Cam = FVector::ZeroVector;
		if (APlayerController* PC = W->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager) Cam = PC->PlayerCameraManager->GetCameraLocation();
			else if (PC->GetPawn()) Cam = PC->GetPawn()->GetActorLocation();
		}
		for (FZoneParking& ZP : ZoneEntries)
		{
			if (ZP.bBuilt) continue;
			if (FVector2D::Distance(FVector2D(Cam.X, Cam.Y), ZP.OffsetCm) <= 160000.f)
			{
				BuildZoneCurbsideCars(ZP);
				break;
			}
		}
	}
}

static FAutoConsoleCommandWithWorldAndArgs GCoHZoneUpgradesCmd(
	TEXT("coh.ZoneUpgrades"),
	TEXT("Toggle runtime HD foliage & curbside parked cars upgrader (0 = off, 1 = on)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		ACoHZonePropUpgrader* Up = ACoHZonePropUpgrader::Get(World);
		if (!Up || Args.Num() == 0) return;
		Up->SetEnabled(FCString::Atoi(*Args[0]) != 0);
	}));
