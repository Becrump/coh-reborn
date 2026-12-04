#include "CoHWorldGameplay.h"
#include "CoHCombat.h"
#include "CoHEffects.h"
#include "CoHGameRules.h"
#include "CoHHeroCharacter.h"
#include "CoHHeroProgress.h"
#include "CoHNemesis.h"
#include "CoHPowers.h"
#include "CoHStory.h"

#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundBase.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

// ---------------------------------------------------------------------------
// CoHWorldAudio — lightweight safe audio cues using existing CoH FX sound library
// ---------------------------------------------------------------------------

void CoHWorldAudio::PlayCue(const UObject* WorldContext, ECoHAudioCue Cue)
{
	if (!WorldContext) return;
	UWorld* W = WorldContext->GetWorld();
	if (!W || W->GetNetMode() == NM_DedicatedServer) return;
	UCoHFxLibrary* Fx = UCoHFxLibrary::Get(WorldContext);
	if (!Fx) return;

	// Try authentic CoH sound cues from Content/CoH/FX/Sounds via UCoHFxLibrary::Sound
	TArray<const TCHAR*> Candidates;
	switch (Cue)
	{
	case ECoHAudioCue::LevelUp:
		Candidates = { TEXT("levelup"), TEXT("LevelUp"), TEXT("Hero_LevelUp"), TEXT("power_levelup"), TEXT("chime") };
		break;
	case ECoHAudioCue::NemesisSting:
		Candidates = { TEXT("ambush"), TEXT("alarm"), TEXT("villain_alert"), TEXT("horn"), TEXT("thunder") };
		break;
	case ECoHAudioCue::EscapeAlarm:
		Candidates = { TEXT("alarm"), TEXT("whoosh"), TEXT("teleport"), TEXT("smoke") };
		break;
	case ECoHAudioCue::ZoneEnter:
		Candidates = { TEXT("zone"), TEXT("chime"), TEXT("badge"), TEXT("bell") };
		break;
	case ECoHAudioCue::Teleport:
	case ECoHAudioCue::GateWarp:
		Candidates = { TEXT("teleport"), TEXT("Teleport"), TEXT("portal"), TEXT("warp"), TEXT("whoosh") };
		break;
	}
	for (const TCHAR* Name : Candidates)
	{
		if (USoundBase* Snd = Fx->Sound(Name))
		{
			UGameplayStatics::PlaySound2D(W, Snd, 0.75f);
			return;
		}
	}
}

// ---------------------------------------------------------------------------
// Zone Metadata & Map Lookup Helpers
// ---------------------------------------------------------------------------

struct FCoHZoneMeta
{
	const TCHAR* ZoneId;
	const TCHAR* DisplayName;
	const TCHAR* ThreatRange;
	const TCHAR* MapPath;
	const TCHAR* KeyToken;
};

static const FCoHZoneMeta GZoneMetas[] = {
	{ TEXT("city_01_01"), TEXT("ATLAS PARK"), TEXT("Paragon City  |  Threat Level 1-5  |  Hero Starting Zone"), TEXT("/Game/AtlasPark4/AtlasPark_DressingStudy_Nanite"), TEXT("ATLASPARK") },
	{ TEXT("city_01_03"), TEXT("GALAXY CITY"), TEXT("Paragon City  |  Threat Level 1-5  |  Hero Starting Zone"), TEXT("/Game/Zones/GalaxyCity/L_GalaxyCity"), TEXT("GALAXYCITY") },
	{ TEXT("city_01_02"), TEXT("KINGS ROW"), TEXT("Paragon City  |  Threat Level 5-10"), TEXT("/Game/Zones/KingsRow/L_KingsRow"), TEXT("KINGSROW") },
	{ TEXT("hazard_01_01"), TEXT("PEREZ PARK"), TEXT("Hazard Zone  |  Threat Level 7-14"), TEXT("/Game/Zones/PerezPark/L_PerezPark"), TEXT("PEREZPARK") },
	{ TEXT("city_02_01"), TEXT("STEEL CANYON"), TEXT("Paragon City  |  Threat Level 10-20"), TEXT("/Game/Zones/SteelCanyon/L_SteelCanyon"), TEXT("STEELCANYON") },
	{ TEXT("city_02_02"), TEXT("SKYWAY CITY"), TEXT("Paragon City  |  Threat Level 10-20"), TEXT("/Game/Zones/SkywayCity/L_SkywayCity"), TEXT("SKYWAYCITY") },
	{ TEXT("hazard_02_01"), TEXT("BOOMTOWN"), TEXT("Hazard Zone  |  Threat Level 11-19"), TEXT("/Game/Zones/Boomtown/L_Boomtown"), TEXT("BOOMTOWN") },
	{ TEXT("city_02_03"), TEXT("INDEPENDENCE PORT"), TEXT("Paragon City  |  Threat Level 20-30"), TEXT("/Game/Zones/IndependencePort/L_IndependencePort"), TEXT("INDEPENDENCEPORT") },
	{ TEXT("city_03_01"), TEXT("TALOS ISLAND"), TEXT("Paragon City  |  Threat Level 20-30"), TEXT("/Game/Zones/TalosIsland/L_TalosIsland"), TEXT("TALOSISLAND") },
	{ TEXT("hazard_03_01"), TEXT("DARK ASTORIA"), TEXT("Hazard Zone  |  Threat Level 21-29"), TEXT("/Game/Zones/DarkAstoria/L_DarkAstoria"), TEXT("DARKASTORIA") },
	{ TEXT("city_03_02"), TEXT("BRICKSTOWN"), TEXT("Paragon City  |  Threat Level 30-40"), TEXT("/Game/Zones/Brickstown/L_Brickstown"), TEXT("BRICKSTOWN") },
	{ TEXT("city_04_01"), TEXT("FOUNDERS' FALLS"), TEXT("Paragon City  |  Threat Level 30-40"), TEXT("/Game/Zones/FoundersFalls/L_FoundersFalls"), TEXT("FOUNDERSFALLS") },
	{ TEXT("hazard_04_01"), TEXT("CREY'S FOLLY"), TEXT("Hazard Zone  |  Threat Level 32-40"), TEXT("/Game/Zones/CreysFolly/L_CreysFolly"), TEXT("CREYSFOLLY") },
	{ TEXT("city_04_02"), TEXT("PEREGRINE ISLAND"), TEXT("Paragon City  |  Threat Level 40-50"), TEXT("/Game/Zones/PeregrineIsland/L_PeregrineIsland"), TEXT("PEREGRINEISLAND") },
	{ TEXT("city_05_01"), TEXT("CROATOA"), TEXT("Paragon City  |  Threat Level 25-35"), TEXT("/Game/Zones/Croatoa/L_Croatoa"), TEXT("CROATOA") },
	{ TEXT("city_01_04"), TEXT("THE HOLLOWS"), TEXT("Hazard Zone  |  Threat Level 5-15"), TEXT("/Game/Zones/TheHollows/L_TheHollows"), TEXT("HOLLOWS") },
	{ TEXT("city_02_04"), TEXT("FAULTLINE"), TEXT("Paragon City  |  Threat Level 15-25"), TEXT("/Game/Zones/Faultline/L_Faultline"), TEXT("FAULTLINE") },
	{ TEXT("hazard_04_02"), TEXT("EDEN"), TEXT("Trial Zone  |  Threat Level 33-41"), TEXT("/Game/Zones/Eden/L_Eden"), TEXT("EDEN") },
	{ TEXT("hazard_03_02"), TEXT("STRIGA ISLE"), TEXT("Hazard Zone  |  Threat Level 20-30"), TEXT("/Game/Zones/StrigaIsle/L_StrigaIsle"), TEXT("STRIGA") },
	{ TEXT("trial_02_01"), TEXT("TERRA VOLTA"), TEXT("Trial Zone  |  Threat Level 23-39"), TEXT("/Game/Zones/TerraVolta/L_TerraVolta"), TEXT("TERRAVOLTA") }
};

static const FCoHZoneMeta* FindZoneMetaById(const FString& ZoneId)
{
	for (const FCoHZoneMeta& M : GZoneMetas)
		if (ZoneId.Equals(M.ZoneId, ESearchCase::IgnoreCase)) return &M;
	return nullptr;
}

static const FCoHZoneMeta* FindZoneMetaFromMapName(const FString& MapName)
{
	const FString Clean = MapName.ToUpper();
	if (Clean.Contains(TEXT("ATLAS"))) return &GZoneMetas[0];
	for (const FCoHZoneMeta& M : GZoneMetas)
		if (Clean.Contains(M.KeyToken)) return &M;
	return nullptr;
}

static const FCoHZoneMeta* InferDestZoneFromGateKey(const FString& GateKey, const FString& SourceZoneId)
{
	FString Upper = GateKey.ToUpper();
	Upper.ReplaceInline(TEXT("_"), TEXT(""));
	// Match destination token in gate key (excluding source zone itself)
	const FCoHZoneMeta* Best = nullptr;
	int32 BestIdx = -1;
	for (const FCoHZoneMeta& M : GZoneMetas)
	{
		if (SourceZoneId.Equals(M.ZoneId, ESearchCase::IgnoreCase)) continue;
		const int32 Pos = Upper.Find(M.KeyToken, ESearchCase::IgnoreCase);
		// Prefer the rightmost token (e.g. GALAXYCITY_KINGSROW -> KINGSROW)
		if (Pos != INDEX_NONE && Pos > BestIdx)
		{
			BestIdx = Pos;
			Best = &M;
		}
	}
	return Best;
}

static bool GroundStaticPoint(UWorld* W, const FVector& XYHint, float FallbackZ, FVector& OutPoint)
{
	if (!W) { OutPoint = FVector(XYHint.X, XYHint.Y, FallbackZ); return false; }
	FHitResult Hit;
	FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHWorldGround), true);
	if (W->LineTraceSingleByObjectType(Hit,
		FVector(XYHint.X, XYHint.Y, FallbackZ + 8000.f),
		FVector(XYHint.X, XYHint.Y, FallbackZ - 8000.f),
		FCollisionObjectQueryParams(ECC_WorldStatic), Q))
	{
		OutPoint = Hit.ImpactPoint;
		return true;
	}
	OutPoint = FVector(XYHint.X, XYHint.Y, FallbackZ);
	return false;
}

// ---------------------------------------------------------------------------
// ACoHTrainerNPC — Iconic Interactable Paragon City Hero Trainers
// ---------------------------------------------------------------------------

ACoHTrainerNPC::ACoHTrainerNPC()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Pedestal = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Pedestal"));
	Pedestal->SetupAttachment(Root);
	Pedestal->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Pedestal->SetCanEverAffectNavigation(false);
	if (UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		Pedestal->SetStaticMesh(Cyl);
	Pedestal->SetRelativeLocation(FVector(0.f, 0.f, 5.f));
	Pedestal->SetRelativeScale3D(FVector(1.55f, 1.55f, 0.08f));

	Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(Root);
	Mesh->SetRelativeLocation(FVector(0.f, 0.f, 8.f));
	Mesh->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;

	AuraLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("AuraLight"));
	AuraLight->SetupAttachment(Root);
	AuraLight->SetRelativeLocation(FVector(0.f, 0.f, 150.f));
	AuraLight->SetIntensity(4500.f);
	AuraLight->SetAttenuationRadius(520.f);
	AuraLight->SetLightColor(FLinearColor(1.f, 0.84f, 0.32f));
	AuraLight->SetCastShadows(false);

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Root);
	Label->SetRelativeLocation(FVector(0.f, 0.f, 225.f));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextCenter);
	Label->SetWorldSize(22.f);
	Label->SetTextRenderColor(FColor(255, 225, 110));
}

void ACoHTrainerNPC::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACoHTrainerNPC, TrainerName);
	DOREPLIFETIME(ACoHTrainerNPC, Title);
	DOREPLIFETIME(ACoHTrainerNPC, ZoneName);
	DOREPLIFETIME(ACoHTrainerNPC, Greeting);
	DOREPLIFETIME(ACoHTrainerNPC, ModelHint);
}

void ACoHTrainerNPC::OnRep_Trainer()
{
	ApplyVisuals();
}

void ACoHTrainerNPC::ApplyVisuals()
{
	if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (Pedestal)
		{
			if (UMaterialInstanceDynamic* M = Pedestal->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
				M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.95f, 0.76f, 0.18f));
		}
	}

	if (Mesh && !Mesh->GetSkeletalMeshAsset())
	{
		const FString Body = ModelHint.Equals(TEXT("huge"), ESearchCase::IgnoreCase) ? TEXT("huge")
			: (ModelHint.Equals(TEXT("male"), ESearchCase::IgnoreCase) ? TEXT("male") : TEXT("fem"));
		const FString Paths[3] = {
			FString::Printf(TEXT("/Game/CoH/PlayerBodies/%s/SK_%s_Hero.SK_%s_Hero"), *Body, *Body, *Body),
			FString::Printf(TEXT("/Game/CoH/HeroBase/%s/SK_%s_Base.SK_%s_Base"), *Body, *Body, *Body),
			TEXT("/Game/CoH/PlayerBodies/fem/SK_fem_Hero.SK_fem_Hero")
		};
		for (const FString& P : Paths)
		{
			if (USkeletalMesh* SK = LoadObject<USkeletalMesh>(nullptr, *P))
			{
				Mesh->SetSkeletalMeshAsset(SK);
				break;
			}
		}
		// Load authentic CoH preset mesh (e.g. Model_MsLiberty / Model_Positron) or body preset fallback
		if (!Mesh->GetSkeletalMeshAsset())
		{
			if (const UCoHGameRules* R = UCoHGameRules::Get(this))
			{
				FString OutBody;
				const FString PresetName = TEXT("Model_") + TrainerName.Replace(TEXT(" "), TEXT("")).Replace(TEXT("."), TEXT(""));
				USkeletalMesh* SK = R->PresetMesh(PresetName, OutBody);
				if (!SK) SK = R->FindSkeletalMeshIn(R->PresetRoot / Body);
				if (SK) Mesh->SetSkeletalMeshAsset(SK);
			}
		}
	}

	if (Label)
	{
		Label->SetText(FText::FromString(FString::Printf(TEXT("%s\n%s  |  Press E to Train"), *TrainerName, *Title)));
	}
}

void ACoHTrainerNPC::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W || W->GetNetMode() == NM_DedicatedServer) return;
	if (APlayerController* PC = W->GetFirstPlayerController())
	{
		if (PC->PlayerCameraManager && Label)
		{
			FRotator Face = (PC->PlayerCameraManager->GetCameraLocation() - Label->GetComponentLocation()).Rotation();
			Face.Pitch = 0.f; Face.Roll = 0.f;
			Label->SetWorldRotation(Face);
		}
	}
}

// ---------------------------------------------------------------------------
// ACoHTrainerManager
// ---------------------------------------------------------------------------

ACoHTrainerManager::ACoHTrainerManager()
{
	PrimaryActorTick.bCanEverTick = false;
}

ACoHTrainerManager* ACoHTrainerManager::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHTrainerManager> It(World); It; ++It) return *It;
	return nullptr;
}

ACoHTrainerNPC* ACoHTrainerManager::FindNearestTrainer(const UWorld* World, const FVector& Pos, float MaxDistCm)
{
	if (!World) return nullptr;
	ACoHTrainerNPC* Best = nullptr;
	float BestDist = MaxDistCm;
	for (TActorIterator<ACoHTrainerNPC> It(World); It; ++It)
	{
		const float D = FVector::Dist(It->GetActorLocation(), Pos);
		if (D < BestDist) { BestDist = D; Best = *It; }
	}
	return Best;
}

void ACoHTrainerManager::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority()) return;
	UWorld* W = GetWorld();
	const UCoHGameRules* Rules = UCoHGameRules::Get(this);
	if (!W) return;

	struct FTrainerDef
	{
		const TCHAR* ZoneId;
		const TCHAR* Name;
		const TCHAR* Title;
		const TCHAR* Greeting;
		const TCHAR* Model;
		FVector2D LocalOffsetCm; // relative to zone center (or origin on Atlas Park)
		bool bUseOriginForAtlas;
	};
	static const FTrainerDef Trainers[] = {
		{ TEXT("city_01_01"), TEXT("Ms. Liberty"), TEXT("Freedom Phalanx Trainer"), TEXT("Welcome to Atlas Park, hero! Ready to advance your powers?"), TEXT("fem"), FVector2D(0.f, -1800.f), true },
		{ TEXT("city_01_03"), TEXT("Back Alley Brawler"), TEXT("Galaxy City Trainer"), TEXT("Keep your fists up, kid. Let's sharpen your skills!"), TEXT("huge"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_01_02"), TEXT("Blue Steel"), TEXT("Kings Row Trainer"), TEXT("The Skulls never rest in Kings Row. Ready for your next level?"), TEXT("male"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_02_01"), TEXT("Positron"), TEXT("Steel Canyon Trainer"), TEXT("Impressive work out there. Let's calibrate your new abilities."), TEXT("male"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_02_02"), TEXT("Synapse"), TEXT("Skyway City Trainer"), TEXT("Whoa, slow down! Let's get you trained up before you hit the streets."), TEXT("male"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_02_03"), TEXT("Sister Psyche"), TEXT("Independence Port Trainer"), TEXT("Your mind grows stronger every battle. Shall we begin training?"), TEXT("fem"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_03_01"), TEXT("Numina"), TEXT("Talos Island Trainer"), TEXT("The Midnighters watch over Talos. Advance your powers, hero."), TEXT("fem"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_03_02"), TEXT("Manticore"), TEXT("Brickstown Trainer"), TEXT("Zigursky's worst are loose in Brickstown. Stay sharp — train now."), TEXT("male"), FVector2D(0.f, 0.f), false },
		{ TEXT("city_04_01"), TEXT("Swan"), TEXT("Founders' Falls Trainer"), TEXT("Only Paragon's finest reach Founders' Falls. Let's hone your craft."), TEXT("fem"), FVector2D(0.f, 0.f), false }
	};

	const FString MapName = W->GetMapName();
	const bool bIsOneWorld = MapName.Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase);
	const FCoHZoneMeta* StandaloneZone = bIsOneWorld ? nullptr : FindZoneMetaFromMapName(MapName);

	// Reference PlayerStart Z so trainers land cleanly near street level even on standalone zones
	float RefZ = 100.f;
	for (TActorIterator<AActor> It(W); It; ++It)
	{
		if (It->GetClass()->GetName().Contains(TEXT("PlayerStart")))
		{
			RefZ = It->GetActorLocation().Z;
			break;
		}
	}

	int32 Spawned = 0;
	for (const FTrainerDef& T : Trainers)
	{
		if (!bIsOneWorld)
		{
			if (!StandaloneZone || !FString(T.ZoneId).Equals(StandaloneZone->ZoneId, ESearchCase::IgnoreCase))
				continue;
		}

		FVector TargetXY(T.LocalOffsetCm.X, T.LocalOffsetCm.Y, RefZ);
		if (bIsOneWorld && !T.bUseOriginForAtlas && Rules)
		{
			bool bFoundRect = false;
			for (const auto& R : Rules->ZoneRects)
			{
				if (R.Key.Equals(T.ZoneId, ESearchCase::IgnoreCase))
				{
					const FVector2D Center = R.Value.GetCenter();
					TargetXY = FVector(Center.X + T.LocalOffsetCm.X, Center.Y + T.LocalOffsetCm.Y, RefZ);
					bFoundRect = true;
					break;
				}
			}
			if (!bFoundRect) continue;
		}

		FVector Grounded;
		GroundStaticPoint(W, TargetXY, RefZ, Grounded);

		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ACoHTrainerNPC* NPC = W->SpawnActor<ACoHTrainerNPC>(Grounded, FRotator::ZeroRotator, SP))
		{
			NPC->TrainerName = T.Name;
			NPC->Title = T.Title;
			if (const FCoHZoneMeta* ZM = FindZoneMetaById(T.ZoneId)) NPC->ZoneName = ZM->DisplayName;
			NPC->Greeting = T.Greeting;
			NPC->ModelHint = T.Model;
			NPC->ApplyVisuals();
			++Spawned;
		}
	}
	UE_LOG(LogTemp, Log, TEXT("CoH trainers: spawned %d iconic Hero Trainer(s) on %s"), Spawned, *MapName);
}

// ---------------------------------------------------------------------------
// ACoHZoneGate & ACoHZoneGateManager — Walkable War Wall Zone Gates
// ---------------------------------------------------------------------------

TMap<TWeakObjectPtr<const APawn>, double> ACoHZoneGateManager::HeroGateCooldowns;

ACoHZoneGate::ACoHZoneGate()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.15f;
	bReplicates = true;
	bAlwaysRelevant = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	LeftPillar = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LeftPillar"));
	LeftPillar->SetupAttachment(Root);
	LeftPillar->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	LeftPillar->SetCanEverAffectNavigation(false);
	if (Cube) LeftPillar->SetStaticMesh(Cube);
	LeftPillar->SetRelativeLocation(FVector(0.f, -210.f, 220.f));
	LeftPillar->SetRelativeScale3D(FVector(0.65f, 0.65f, 4.4f));

	RightPillar = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("RightPillar"));
	RightPillar->SetupAttachment(Root);
	RightPillar->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RightPillar->SetCanEverAffectNavigation(false);
	if (Cube) RightPillar->SetStaticMesh(Cube);
	RightPillar->SetRelativeLocation(FVector(0.f, 210.f, 220.f));
	RightPillar->SetRelativeScale3D(FVector(0.65f, 0.65f, 4.4f));

	PortalDisc = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PortalDisc"));
	PortalDisc->SetupAttachment(Root);
	PortalDisc->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PortalDisc->SetCanEverAffectNavigation(false);
	if (Cyl) PortalDisc->SetStaticMesh(Cyl);
	PortalDisc->SetRelativeLocation(FVector(0.f, 0.f, 10.f));
	PortalDisc->SetRelativeScale3D(FVector(3.4f, 3.4f, 0.08f));

	PortalLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("PortalLight"));
	PortalLight->SetupAttachment(Root);
	PortalLight->SetRelativeLocation(FVector(0.f, 0.f, 220.f));
	PortalLight->SetIntensity(9000.f);
	PortalLight->SetAttenuationRadius(900.f);
	PortalLight->SetLightColor(FLinearColor(0.18f, 0.65f, 1.f));
	PortalLight->SetCastShadows(false);

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Root);
	Label->SetRelativeLocation(FVector(0.f, 0.f, 340.f));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextCenter);
	Label->SetWorldSize(32.f);
	Label->SetTextRenderColor(FColor(115, 215, 255));
}

void ACoHZoneGate::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACoHZoneGate, SourceZoneId);
	DOREPLIFETIME(ACoHZoneGate, DestZoneId);
	DOREPLIFETIME(ACoHZoneGate, DestZoneName);
	DOREPLIFETIME(ACoHZoneGate, DestMapPath);
	DOREPLIFETIME(ACoHZoneGate, GateTag);
	DOREPLIFETIME(ACoHZoneGate, DestWorldLocation);
	DOREPLIFETIME(ACoHZoneGate, DestYaw);
	DOREPLIFETIME(ACoHZoneGate, bSeamlessTeleport);
}

void ACoHZoneGate::OnRep_Gate()
{
	RefreshVisuals();
}

void ACoHZoneGate::RefreshVisuals()
{
	if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (LeftPillar)
			if (UMaterialInstanceDynamic* M = LeftPillar->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
				M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.16f, 0.24f, 0.42f));
		if (RightPillar)
			if (UMaterialInstanceDynamic* M = RightPillar->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
				M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.16f, 0.24f, 0.42f));
		if (PortalDisc)
			if (UMaterialInstanceDynamic* M = PortalDisc->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
				M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.16f, 0.72f, 1.f));
	}
	if (Label)
	{
		Label->SetText(FText::FromString(FString::Printf(TEXT("WAR WALL GATE\n-> %s"),
			DestZoneName.IsEmpty() ? TEXT("PARAGON CITY") : *DestZoneName.ToUpper())));
	}
}

void ACoHZoneGate::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W) return;

	if (W->GetNetMode() != NM_DedicatedServer && Label)
	{
		if (APlayerController* PC = W->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				FRotator Face = (PC->PlayerCameraManager->GetCameraLocation() - Label->GetComponentLocation()).Rotation();
				Face.Pitch = 0.f; Face.Roll = 0.f;
				Label->SetWorldRotation(Face);
			}
		}
	}

	if (!HasAuthority()) return;
	const double Now = W->GetTimeSeconds();
	for (FConstPlayerControllerIterator It = W->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		APawn* Hero = PC ? PC->GetPawn() : nullptr;
		if (!Hero) continue;
		if (const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero))
			if (HP->IsDefeated()) continue;

		if (FVector::Dist2D(Hero->GetActorLocation(), GetActorLocation()) > 260.f) continue;
		if (FMath::Abs(Hero->GetActorLocation().Z - GetActorLocation().Z) > 350.f) continue;
		if (!ACoHZoneGateManager::CanUseGate(Hero, Now)) continue;

		ACoHZoneGateManager::MarkGateUsed(Hero, Now);
		CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::GateWarp);

		if (bSeamlessTeleport)
		{
			FVector Land;
			GroundStaticPoint(W, DestWorldLocation, DestWorldLocation.Z, Land);
			Hero->SetActorLocationAndRotation(Land + FVector(0.f, 0.f, 110.f), FRotator(0.f, DestYaw, 0.f),
				false, nullptr, ETeleportType::TeleportPhysics);
			SCoHZoneBanner::AnnounceZone(DestZoneId);
			UE_LOG(LogTemp, Log, TEXT("CoH War Wall Gate: seamlessly warped hero from %s -> %s"), *SourceZoneId, *DestZoneId);
		}
		else if (!DestMapPath.IsEmpty())
		{
			UE_LOG(LogTemp, Log, TEXT("CoH War Wall Gate: travelling to %s (%s)"), *DestZoneName, *DestMapPath);
			W->ServerTravel(DestMapPath + TEXT("?listen"));
			return;
		}
	}
}

ACoHZoneGateManager::ACoHZoneGateManager()
{
	PrimaryActorTick.bCanEverTick = false;
}

ACoHZoneGateManager* ACoHZoneGateManager::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHZoneGateManager> It(World); It; ++It) return *It;
	return nullptr;
}

bool ACoHZoneGateManager::CanUseGate(const APawn* Hero, double Now)
{
	if (!Hero) return false;
	if (const double* ReadyAt = HeroGateCooldowns.Find(Hero))
		return Now >= *ReadyAt;
	return true;
}

void ACoHZoneGateManager::MarkGateUsed(const APawn* Hero, double Now)
{
	if (Hero) HeroGateCooldowns.Add(Hero, Now + 4.5);
}

void ACoHZoneGateManager::BeginPlay()
{
	Super::BeginPlay();
	if (!HasAuthority()) return;
	UWorld* W = GetWorld();
	if (!W) return;

	const FString File = FPaths::ProjectContentDir() / TEXT("CoH/Data/zone_encounters/zone_offsets.json");
	FString Json;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Json, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH zone gates: could not load %s"), *File);
		return;
	}

	const TSharedPtr<FJsonObject>* ZonesObj = nullptr;
	if (!Root->TryGetObjectField(TEXT("zones"), ZonesObj) || !ZonesObj || !ZonesObj->IsValid()) return;

	struct FGateEntry
	{
		FString SourceZoneId;
		FString DestZoneId;
		FString DestName;
		FString DestMap;
		FString GateKey;
		FVector WorldPos;
		FVector LocalPos;
	};
	TArray<FGateEntry> AllGates;
	TMap<FString, FVector> ZoneCenters;

	for (const auto& ZKV : (*ZonesObj)->Values)
	{
		const FString ZoneId = FString(ZKV.Key);
		const TSharedPtr<FJsonObject> ZO = ZKV.Value->AsObject();
		if (!ZO.IsValid()) continue;

		double OffX = 0.0, OffZ = 0.0;
		const TArray<TSharedPtr<FJsonValue>>* OffArr = nullptr;
		if (ZO->TryGetArrayField(TEXT("offset_m"), OffArr) && OffArr && OffArr->Num() >= 2)
		{
			OffX = (*OffArr)[0]->AsNumber() * 100.0;
			OffZ = (*OffArr)[1]->AsNumber() * 100.0;
		}
		const TArray<TSharedPtr<FJsonValue>>* RectArr = nullptr;
		if (ZO->TryGetArrayField(TEXT("world_rect_m"), RectArr) && RectArr && RectArr->Num() == 4)
		{
			const double CX = 0.5 * ((*RectArr)[0]->AsNumber() + (*RectArr)[2]->AsNumber()) * 100.0;
			const double CZ = 0.5 * ((*RectArr)[1]->AsNumber() + (*RectArr)[3]->AsNumber()) * 100.0;
			ZoneCenters.Add(ZoneId, FVector(CX, -CZ, 120.f));
		}

		const TSharedPtr<FJsonObject>* GatesObj = nullptr;
		if (!ZO->TryGetObjectField(TEXT("gates_world_m"), GatesObj) || !GatesObj || !GatesObj->IsValid()) continue;

		for (const auto& GKV : (*GatesObj)->Values)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pt = nullptr;
			if (!GKV.Value->TryGetArray(Pt) || !Pt || Pt->Num() < 2) continue;
			const FString GateKeyStr = FString(GKV.Key);
			const FCoHZoneMeta* Dest = InferDestZoneFromGateKey(GateKeyStr, ZoneId);
			if (!Dest) continue;

			const double GX = (*Pt)[0]->AsNumber() * 100.0;
			const double GZ = (*Pt)[1]->AsNumber() * 100.0;

			FGateEntry E;
			E.SourceZoneId = ZoneId;
			E.DestZoneId = Dest->ZoneId;
			E.DestName = Dest->DisplayName;
			E.DestMap = Dest->MapPath;
			E.GateKey = GateKeyStr;
			E.WorldPos = FVector(GX, -GZ, 120.f);
			E.LocalPos = FVector(GX - OffX, -(GZ - OffZ), 120.f);
			AllGates.Add(MoveTemp(E));
		}
	}

	const FString MapName = W->GetMapName();
	const bool bIsOneWorld = MapName.Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase);
	const FCoHZoneMeta* StandaloneZone = bIsOneWorld ? nullptr : FindZoneMetaFromMapName(MapName);

	int32 Spawned = 0;
	for (const FGateEntry& G : AllGates)
	{
		if (!bIsOneWorld)
		{
			if (!StandaloneZone || !G.SourceZoneId.Equals(StandaloneZone->ZoneId, ESearchCase::IgnoreCase))
				continue;
		}

		FVector SpawnPos = bIsOneWorld ? G.WorldPos : G.LocalPos;
		FVector Grounded;
		GroundStaticPoint(W, SpawnPos, 120.f, Grounded);

		// Find reciprocal gate in destination zone for smooth landing on L_ParagonCity
		FVector DestPos = ZoneCenters.Contains(G.DestZoneId) ? ZoneCenters[G.DestZoneId] : FVector::ZeroVector;
		for (const FGateEntry& Other : AllGates)
		{
			if (Other.SourceZoneId.Equals(G.DestZoneId, ESearchCase::IgnoreCase)
				&& Other.DestZoneId.Equals(G.SourceZoneId, ESearchCase::IgnoreCase))
			{
				// Step 4m inward toward destination zone center so hero doesn't bounce back
				const FVector DestCenter = ZoneCenters.Contains(G.DestZoneId) ? ZoneCenters[G.DestZoneId] : Other.WorldPos;
				const FVector Inward = (DestCenter - Other.WorldPos).GetSafeNormal2D();
				DestPos = Other.WorldPos + Inward * 420.f;
				break;
			}
		}

		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (ACoHZoneGate* Gate = W->SpawnActor<ACoHZoneGate>(Grounded, FRotator::ZeroRotator, SP))
		{
			Gate->SourceZoneId = G.SourceZoneId;
			Gate->DestZoneId = G.DestZoneId;
			Gate->DestZoneName = G.DestName;
			Gate->DestMapPath = G.DestMap;
			Gate->GateTag = G.GateKey;
			Gate->DestWorldLocation = DestPos;
			Gate->DestYaw = (ZoneCenters.Contains(G.DestZoneId) ? (ZoneCenters[G.DestZoneId] - DestPos).GetSafeNormal2D().Rotation().Yaw : 0.f);
			Gate->bSeamlessTeleport = bIsOneWorld;
			Gate->RefreshVisuals();
			++Spawned;
		}
	}
	UE_LOG(LogTemp, Log, TEXT("CoH zone gates: spawned %d War Wall Zone Gate(s) on %s (seamless=%d)"),
		Spawned, *MapName, bIsOneWorld ? 1 : 0);
}

// ---------------------------------------------------------------------------
// SCoHTrainerDialog — Classic Hero Trainer Modal
// ---------------------------------------------------------------------------

void SCoHTrainerDialog::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	TrainerActor = InArgs._Trainer;
	OnCloseDelegate = InArgs._OnClose;

	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
	const FString TName = TrainerActor.IsValid() ? TrainerActor->TrainerName : TEXT("Ms. Liberty");
	const FString TTitle = TrainerActor.IsValid() ? TrainerActor->Title : TEXT("Hero Trainer");
	const FString TGreet = TrainerActor.IsValid() ? TrainerActor->Greeting : TEXT("Ready to advance your heroic training?");

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SBorder)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.04f, 0.08f, 0.17f, 0.96f))
		.Padding(FMargin(24.f, 20.f))
		[
			SNew(SBox)
			.WidthOverride(500.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
					.ColorAndOpacity(FLinearColor(0.95f, 0.78f, 0.25f, 1.f))
					.Text(FText::FromString(TTitle.ToUpper()))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 2.f, 0.f, 8.f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
					.ColorAndOpacity(FLinearColor::White)
					.Text(FText::FromString(TName))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 14.f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
					.ColorAndOpacity(FLinearColor(0.78f, 0.86f, 0.96f, 1.f))
					.AutoWrapText(true)
					.Text(FText::FromString(TGreet))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 16.f)
				[
					SNew(SBorder)
					.BorderImage(White)
					.BorderBackgroundColor(FLinearColor(0.08f, 0.13f, 0.24f, 1.f))
					.Padding(12.f)
					[
						SAssignNew(StatusText, STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
						.ColorAndOpacity(FLinearColor(0.92f, 0.96f, 1.f, 1.f))
						.AutoWrapText(true)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.OnClicked(this, &SCoHTrainerDialog::OnTrainClicked)
						.ContentPadding(FMargin(12.f, 10.f))
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
							.Justification(ETextJustify::Center)
							.Text(FText::FromString(TEXT("TRAIN TO NEXT LEVEL")))
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNew(SButton)
						.OnClicked(this, &SCoHTrainerDialog::OnRespecClicked)
						.ContentPadding(FMargin(12.f, 10.f))
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
							.Justification(ETextJustify::Center)
							.Text(FText::FromString(TEXT("RESPEC POWERS")))
						]
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.OnClicked(this, &SCoHTrainerDialog::OnPowersClicked)
						.ContentPadding(FMargin(10.f, 8.f))
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
							.Justification(ETextJustify::Center)
							.Text(FText::FromString(TEXT("OPEN POWER BROWSER (P)")))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.OnClicked(this, &SCoHTrainerDialog::OnCloseClicked)
						.ContentPadding(FMargin(18.f, 8.f))
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
							.Text(FText::FromString(TEXT("CLOSE")))
						]
					]
				]
			]
		]
	];

	RefreshStatus();
}

void SCoHTrainerDialog::RefreshStatus()
{
	if (!StatusText.IsValid()) return;
	APlayerController* Controller = PC.Get();
	APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
	UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Hero);
	if (!Prog)
	{
		StatusText->SetText(FText::FromString(TEXT("Hero profile not loaded.")));
		return;
	}

	int32 Into = 0, Span = 1;
	Prog->XPBar(Into, Span);
	const bool bCanLevel = Prog->CanTrain();

	FString NemesisLine = TEXT("Nemesis Intel: No active rivals on file.");
	if (UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(Hero))
	{
		FCoHRivalRecord Active;
		if (Sub->GetActiveRival(UCoHNemesisSubsystem::HeroNameOf(Hero), Active))
		{
			NemesisLine = FString::Printf(TEXT("Nemesis Intel: %s (Stage %d %s, Grudge %d/10) — %s"),
				*Active.Name, Active.Stage, *FCoHRivalRecord::StageTitle(Active.Stage), Active.Grudge, *Active.Status);
		}
	}

	const FString Info = FString::Printf(
		TEXT("Hero: %s  |  Level %d %s\nXP Progress: %d / %d  |  XP Debt: %d  |  Influence: %d\nOpen Power Picks: %d  |  Training Status: %s\n%s"),
		*Prog->Hero.Name,
		Prog->Hero.Level,
		*Prog->Hero.Class,
		Into, Span,
		Prog->Hero.Debt,
		Prog->Hero.Influence,
		Prog->PicksOpen(),
		bCanLevel ? TEXT("READY TO LEVEL UP!") : TEXT("Keep fighting crime to earn XP"),
		*NemesisLine);
	StatusText->SetText(FText::FromString(Info));
}

FReply SCoHTrainerDialog::OnTrainClicked()
{
	if (APlayerController* Controller = PC.Get())
	{
		if (UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Controller->GetPawn()))
		{
			Prog->Train();
			CoHWorldAudio::PlayCue(Controller->GetPawn(), ECoHAudioCue::LevelUp);
			RefreshStatus();
		}
	}
	return FReply::Handled();
}

FReply SCoHTrainerDialog::OnRespecClicked()
{
	if (APlayerController* Controller = PC.Get())
	{
		if (UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Controller->GetPawn()))
		{
			Prog->Respec();
			RefreshStatus();
		}
	}
	return FReply::Handled();
}

FReply SCoHTrainerDialog::OnPowersClicked()
{
	if (APlayerController* Controller = PC.Get())
	{
		if (ACoHHeroCharacter* Hero = Cast<ACoHHeroCharacter>(Controller->GetPawn()))
			Hero->TogglePowerBrowser();
	}
	OnCloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

FReply SCoHTrainerDialog::OnCloseClicked()
{
	OnCloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

// ---------------------------------------------------------------------------
// SCoHZoneBanner — Classic Gold & Cobalt Zone Entry Banner
// ---------------------------------------------------------------------------

FString SCoHZoneBanner::PendingZoneAnnounce;

void SCoHZoneBanner::AnnounceZone(const FString& ZoneId)
{
	PendingZoneAnnounce = ZoneId;
}

void SCoHZoneBanner::LookupZoneMeta(const FString& ZoneId, FString& OutDisplay, FString& OutThreat)
{
	if (const FCoHZoneMeta* M = FindZoneMetaById(ZoneId))
	{
		OutDisplay = M->DisplayName;
		OutThreat = M->ThreatRange;
		return;
	}
	OutDisplay = ZoneId.ToUpper();
	OutThreat = TEXT("Paragon City");
}

void SCoHZoneBanner::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::HitTestInvisible);
	PC = InArgs._PlayerController;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Top)
	.Padding(FMargin(0.f, 118.f, 0.f, 0.f))
	[
		SAssignNew(BannerBorder, SBorder)
		.Visibility(EVisibility::Collapsed)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.05f, 0.12f, 0.28f, 0.88f))
		.Padding(FMargin(32.f, 12.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				SAssignNew(ZoneTitleText, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 24))
				.ColorAndOpacity(FLinearColor(1.f, 0.86f, 0.34f, 1.f))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.f, 2.f, 0.f, 0.f)
			[
				SAssignNew(ZoneSubText, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				.ColorAndOpacity(FLinearColor(0.84f, 0.93f, 1.f, 1.f))
			]
		]
	];
}

void SCoHZoneBanner::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const double Now = FPlatformTime::Seconds();

	APlayerController* Controller = PC.Get();
	APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
	UWorld* W = Hero ? Hero->GetWorld() : nullptr;

	if (Hero && W && Now >= NextZoneCheckAt)
	{
		NextZoneCheckAt = Now + 0.6;
		FString CurZone;
		if (!PendingZoneAnnounce.IsEmpty())
		{
			CurZone = PendingZoneAnnounce;
			PendingZoneAnnounce.Empty();
			LastZoneId.Empty(); // Force announcement
		}
		else if (Hero->GetActorLocation().Z > 120000.f)
		{
			CurZone = TEXT("INDOOR_MISSION");
		}
		else if (W->GetMapName().Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase))
		{
			if (const UCoHGameRules* R = UCoHGameRules::Get(Hero))
			{
				const FVector2D P2(Hero->GetActorLocation().X, Hero->GetActorLocation().Y);
				for (const auto& ZR : R->ZoneRects)
				{
					if (ZR.Value.IsInside(P2)) { CurZone = ZR.Key; break; }
				}
			}
		}
		else if (const FCoHZoneMeta* ZM = FindZoneMetaFromMapName(W->GetMapName()))
		{
			CurZone = ZM->ZoneId;
		}

		if (!CurZone.IsEmpty() && CurZone != LastZoneId)
		{
			LastZoneId = CurZone;
			if (CurZone != TEXT("INDOOR_MISSION"))
			{
				FString Title, Sub;
				LookupZoneMeta(CurZone, Title, Sub);
				if (ZoneTitleText.IsValid()) ZoneTitleText->SetText(FText::FromString(Title));
				if (ZoneSubText.IsValid()) ZoneSubText->SetText(FText::FromString(Sub));
				BannerShownAt = Now;
				CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::ZoneEnter);
			}
		}
	}

	if (BannerBorder.IsValid())
	{
		const double Age = Now - BannerShownAt;
		if (Age >= 0.0 && Age < 4.5)
		{
			const float Alpha = (Age < 0.4) ? (float)(Age / 0.4)
				: (Age > 3.5 ? (float)FMath::Clamp((4.5 - Age), 0.0, 1.0) : 1.f);
			BannerBorder->SetVisibility(EVisibility::HitTestInvisible);
			BannerBorder->SetRenderOpacity(Alpha);
		}
		else
		{
			BannerBorder->SetVisibility(EVisibility::Collapsed);
		}
	}
}

// ---------------------------------------------------------------------------
// SCoHDefeatModal — Classic CoH Defeat / Hospital Modal
// ---------------------------------------------------------------------------

void SCoHDefeatModal::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::SelfHitTestInvisible);
	PC = InArgs._PlayerController;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SAssignNew(RootOverlay, SBorder)
		.Visibility(EVisibility::Collapsed)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.08f, 0.03f, 0.05f, 0.94f))
		.Padding(FMargin(28.f, 22.f))
		[
			SNew(SBox)
			.WidthOverride(480.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 24))
					.ColorAndOpacity(FLinearColor(1.f, 0.25f, 0.22f, 1.f))
					.Text(FText::FromString(TEXT("YOU HAVE BEEN DEFEATED")))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.f, 8.f, 0.f, 4.f)
				[
					SAssignNew(KillerText, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
					.ColorAndOpacity(FLinearColor(0.96f, 0.96f, 1.f, 1.f))
					.AutoWrapText(true)
					.Justification(ETextJustify::Center)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.f, 4.f, 0.f, 8.f)
				[
					SAssignNew(NemesisAlertText, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
					.ColorAndOpacity(FLinearColor(1.f, 0.72f, 0.22f, 1.f))
					.AutoWrapText(true)
					.Justification(ETextJustify::Center)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.f, 0.f, 0.f, 16.f)
				[
					SAssignNew(DebtText, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
					.ColorAndOpacity(FLinearColor(0.75f, 0.78f, 0.85f, 1.f))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, 8.f)
				[
					SAssignNew(AwakenButton, SButton)
					.OnClicked(this, &SCoHDefeatModal::OnAwakenClicked)
					.ContentPadding(FMargin(14.f, 10.f))
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
						.Justification(ETextJustify::Center)
						.Text(FText::FromString(TEXT("AWAKEN (USE INSPIRATION)")))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SButton)
					.OnClicked(this, &SCoHDefeatModal::OnHospitalClicked)
					.ContentPadding(FMargin(14.f, 10.f))
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
						.Justification(ETextJustify::Center)
						.Text(FText::FromString(TEXT("RETURN TO HOSPITAL (H)")))
					]
				]
			]
		]
	];
}

int32 SCoHDefeatModal::FindAwakenInspirationSlot() const
{
	APlayerController* Controller = PC.Get();
	UCoHHeroProgress* Prog = Controller ? UCoHHeroProgress::Of(Controller->GetPawn()) : nullptr;
	if (!Prog) return INDEX_NONE;
	for (int32 i = 0; i < Prog->Hero.Inspirations.Num(); ++i)
	{
		float Frac = 0.f;
		if (UCoHPowerComponent::RevivesSelf(Prog->Hero.Inspirations[i], Frac))
			return i;
	}
	return INDEX_NONE;
}

void SCoHDefeatModal::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	APlayerController* Controller = PC.Get();
	ACoHHeroCharacter* Hero = Controller ? Cast<ACoHHeroCharacter>(Controller->GetPawn()) : nullptr;
	const bool bDown = Hero && Hero->bDowned;

	if (RootOverlay.IsValid())
		RootOverlay->SetVisibility(bDown ? EVisibility::Visible : EVisibility::Collapsed);

	if (bDown)
	{
		if (KillerText.IsValid())
		{
			const FString Who = Hero->LastDefeatedByName.IsEmpty() ? TEXT("Villains of Paragon City") : Hero->LastDefeatedByName;
			KillerText->SetText(FText::FromString(FString::Printf(TEXT("Defeated by %s"), *Who)));
		}
		if (NemesisAlertText.IsValid())
		{
			NemesisAlertText->SetText(FText::FromString(Hero->LastDefeatedNemesisNote));
			NemesisAlertText->SetVisibility(Hero->LastDefeatedNemesisNote.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		}
		if (DebtText.IsValid())
		{
			const int32 Debt = Hero->Progress ? Hero->Progress->Hero.Debt : 0;
			DebtText->SetText(FText::FromString(FString::Printf(TEXT("Current XP Debt: %d  |  Wait for a teammate or return to the nearest Hospital"), Debt)));
		}
		if (AwakenButton.IsValid())
		{
			const bool bHasAwaken = FindAwakenInspirationSlot() != INDEX_NONE;
			AwakenButton->SetVisibility(bHasAwaken ? EVisibility::Visible : EVisibility::Collapsed);
		}
	}
	bWasDowned = bDown;
}

FReply SCoHDefeatModal::OnAwakenClicked()
{
	const int32 Slot = FindAwakenInspirationSlot();
	if (Slot != INDEX_NONE)
	{
		if (APlayerController* Controller = PC.Get())
			if (UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Controller->GetPawn()))
				Prog->UseInspiration(Slot);
	}
	return FReply::Handled();
}

FReply SCoHDefeatModal::OnHospitalClicked()
{
	if (APlayerController* Controller = PC.Get())
		if (ACoHHeroCharacter* Hero = Cast<ACoHHeroCharacter>(Controller->GetPawn()))
			Hero->GoHospital();
	return FReply::Handled();
}

// ---------------------------------------------------------------------------
// SCoHPetBar — Mastermind Pet Command Bar
// ---------------------------------------------------------------------------

void SCoHPetBar::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::SelfHitTestInvisible);
	PC = InArgs._PlayerController;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	auto MakeCmdBtn = [&](const TCHAR* Label, uint8 Cmd, bool bChangeCmd, uint8 Stance, bool bChangeStance)
	{
		return SNew(SButton)
			.OnClicked(this, &SCoHPetBar::SendCommand, Cmd, bChangeCmd, Stance, bChangeStance)
			.ContentPadding(FMargin(8.f, 4.f))
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.Text(FText::FromString(Label))
			];
	};

	ChildSlot
	.HAlign(HAlign_Left)
	.VAlign(VAlign_Bottom)
	.Padding(FMargin(18.f, 0.f, 0.f, 220.f))
	[
		SAssignNew(BarBorder, SBorder)
		.Visibility(EVisibility::Collapsed)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.05f, 0.09f, 0.18f, 0.88f))
		.Padding(FMargin(10.f, 8.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 6.f)
			[
				SAssignNew(PetHeaderText, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.ColorAndOpacity(FLinearColor(0.55f, 0.88f, 1.f, 1.f))
				.Text(FText::FromString(TEXT("PETS")))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[MakeCmdBtn(TEXT("ATTACK"), (uint8)ECoHPetCommand::Attack, true, 0, false)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[MakeCmdBtn(TEXT("FOLLOW"), (uint8)ECoHPetCommand::Follow, true, 0, false)]
				+ SHorizontalBox::Slot().AutoWidth()[MakeCmdBtn(TEXT("STAY"), (uint8)ECoHPetCommand::Stay, true, 0, false)]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[MakeCmdBtn(TEXT("AGGR"), 0, false, (uint8)ECoHPetStance::Aggressive, true)]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[MakeCmdBtn(TEXT("DEF"), 0, false, (uint8)ECoHPetStance::Defensive, true)]
				+ SHorizontalBox::Slot().AutoWidth()[MakeCmdBtn(TEXT("PASS"), 0, false, (uint8)ECoHPetStance::Passive, true)]
			]
		]
	];
}

FReply SCoHPetBar::SendCommand(uint8 Cmd, bool bChangeCmd, uint8 Stance, bool bChangeStance)
{
	if (bChangeCmd) ActiveCmd = Cmd;
	if (bChangeStance) ActiveStance = Stance;
	if (APlayerController* Controller = PC.Get())
	{
		if (ACoHHeroCharacter* Hero = Cast<ACoHHeroCharacter>(Controller->GetPawn()))
		{
			AActor* Target = Hero->Powers ? Hero->Powers->GetTargetActor() : nullptr;
			Hero->ServerCommandPets(Cmd, Stance, bChangeCmd, bChangeStance, Target);
		}
	}
	return FReply::Handled();
}

void SCoHPetBar::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const double Now = FPlatformTime::Seconds();
	if (Now < NextScanAt) return;
	NextScanAt = Now + 0.5;

	APlayerController* Controller = PC.Get();
	APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
	UWorld* W = Hero ? Hero->GetWorld() : nullptr;
	if (!Hero || !W)
	{
		if (BarBorder.IsValid()) BarBorder->SetVisibility(EVisibility::Collapsed);
		return;
	}

	int32 Count = 0;
	float HpSum = 0.f, MaxSum = 0.f;
	for (TActorIterator<ACoHCombatEnemy> It(W); It; ++It)
	{
		if (It->bPet && !It->bStationaryPet && It->PetOwner.Get() == Hero && !It->IsDead())
		{
			++Count;
			if (It->Powers)
			{
				HpSum += It->Powers->Health;
				MaxSum += FMath::Max(1.f, It->Powers->MaxHealth);
			}
		}
	}

	if (BarBorder.IsValid())
		BarBorder->SetVisibility(Count > 0 ? EVisibility::Visible : EVisibility::Collapsed);

	if (Count > 0 && PetHeaderText.IsValid())
	{
		const int32 Pct = MaxSum > 0.f ? FMath::RoundToInt((HpSum / MaxSum) * 100.f) : 100;
		const TCHAR* StanceStr = ActiveStance == 1 ? TEXT("DEF") : (ActiveStance == 2 ? TEXT("PASS") : TEXT("AGGR"));
		PetHeaderText->SetText(FText::FromString(FString::Printf(TEXT("PETS: %d  |  HP %d%%  |  %s"), Count, Pct, StanceStr)));
	}
}
