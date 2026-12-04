#include "CoHCivilians.h"
#include "CoHCityLighting.h"
#include "CoHGameRules.h"
#include "CoHLifeManager.h"
#include "CoHPerformance.h"
#include "CoHPowers.h"

#include "Animation/AnimSequenceBase.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/Async.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GroomAsset.h"
#include "GroomComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/Float16.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	constexpr float Ft = 30.48f;
	constexpr float TicksPerSecond = 30.f;      // the original server's speeds are feet per tick
	constexpr float GridCell = 3000.f;
	constexpr float NpcBeaconRadius = 3.f * Ft; // MapSpec NPCBeaconRadius default

	constexpr uint32 CivCarBitsRunning    = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3);
	constexpr uint32 CivCarBitsBrakes     = (1u << 4) | (1u << 5);
	constexpr uint32 CivCarBitsHeadlights = (1u << 8) | (1u << 9);

	float PackCivCarCustomData(float RandomFraction, uint32 LightBits)
	{
		const FFloat16 HalfRand(FMath::Clamp(RandomFraction, 0.f, 0.999f));
		const uint32 Packed = static_cast<uint32>(HalfRand.Encoded) | (LightBits << 16);
		float Out = 0.f;
		FMemory::Memcpy(&Out, &Packed, sizeof(float));
		return Out;
	}

	FIntPoint Cell(const FVector& P) { return FIntPoint(FMath::FloorToInt(P.X / GridCell), FMath::FloorToInt(P.Y / GridCell)); }

	uint64 LinkKey(int32 A, int32 B) { return A < B ? (uint64(A) << 32 | uint32(B)) : (uint64(B) << 32 | uint32(A)); }

	FVector Hermite(const FVector& P0, const FVector& P1, const FVector& M0, const FVector& M1, float T, FVector* OutTangent = nullptr)
	{
		const float T2 = T * T, T3 = T2 * T;
		if (OutTangent)
			*OutTangent = (6 * T2 - 6 * T) * P0 + (3 * T2 - 4 * T + 1) * M0 + (-6 * T2 + 6 * T) * P1 + (3 * T2 - 2 * T) * M1;
		return (2 * T3 - 3 * T2 + 1) * P0 + (T3 - 2 * T2 + T) * M0 + (-2 * T3 + 3 * T2) * P1 + (T3 - T2) * M1;
	}
}

int32 FCoHCivZone::Nearest(const TArray<FVector>& P, const TMap<FIntPoint, TArray<int32>>& Grid, const FVector& At, float MaxDist, TFunctionRef<bool(int32)> Ok) const
{
	const FIntPoint C = Cell(At);
	const int32 R = FMath::CeilToInt(MaxDist / GridCell);
	int32 Best = INDEX_NONE;
	float BestD = MaxDist * MaxDist;
	for (int32 X = C.X - R; X <= C.X + R; ++X)
		for (int32 Y = C.Y - R; Y <= C.Y + R; ++Y)
			if (const TArray<int32>* L = Grid.Find(FIntPoint(X, Y)))
				for (int32 i : *L)
				{
					const float D = FVector::DistSquared(P[i], At);
					if (D < BestD && Ok(i)) { BestD = D; Best = i; }
				}
	return Best;
}

ACoHCivilians::ACoHCivilians()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

ACoHCivilians* ACoHCivilians::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHCivilians> It(const_cast<UWorld*>(World)); It; ++It) return *It;
	return nullptr;
}

void ACoHCivilians::ReportDanger(const UObject* WorldContext, const FVector& Location, float Radius)
{
	if (ACoHCivilians* C = WorldContext ? Get(WorldContext->GetWorld()) : nullptr) C->Scare(Location, Radius);
}

void ACoHCivilians::EnsureHdCatalog()
{
	if (bHdCatalogLoaded) return;
	bHdCatalogLoaded = true;

	struct FMhCivPreset { const TCHAR* Name; bool bFemale; };
	static const FMhCivPreset MhPresets[] = {
		{ TEXT("Ada"), true }, { TEXT("Aera"), true }, { TEXT("Aoi"), true }, { TEXT("Asha"), true },
		{ TEXT("Bo"), false }, { TEXT("Bruce"), false }, { TEXT("Cameron"), false }, { TEXT("Celeste"), true },
		{ TEXT("Dominic"), false }, { TEXT("Etta"), true }, { TEXT("Grace"), true }, { TEXT("Isaiah"), false },
		{ TEXT("Jelena"), true }, { TEXT("Jorge"), false }, { TEXT("Kelvin"), false }, { TEXT("Lani"), true },
		{ TEXT("Lorenzo"), false }, { TEXT("Mateo"), false }, { TEXT("Mikel"), false }, { TEXT("Omari"), false },
		{ TEXT("Orlando"), false }, { TEXT("SookJa"), true }, { TEXT("Sunita"), true }, { TEXT("Trey"), false },
		{ TEXT("Tuya"), true }, { TEXT("Victor"), false }, { TEXT("Vivian"), true }, { TEXT("Walter"), false },
		{ TEXT("Zuri"), true }
	};
	for (const FMhCivPreset& P : MhPresets)
	{
		const FString BodyPath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/MH_Hero_%s/Body/SKM_MH_Hero_%s_BodyMesh.SKM_MH_Hero_%s_BodyMesh"), P.Name, P.Name, P.Name);
		const FString FacePath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/MH_Hero_%s/Face/SKM_MH_Hero_%s_FaceMesh.SKM_MH_Hero_%s_FaceMesh"), P.Name, P.Name, P.Name);
		if (USkeletalMesh* BM = LoadObject<USkeletalMesh>(nullptr, *BodyPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			MhBodies.Add(BM);
			MhFaces.Add(LoadObject<USkeletalMesh>(nullptr, *FacePath, nullptr, LOAD_NoWarn | LOAD_Quiet));
			MhIsFemale.Add(P.bFemale);
		}
	}

	static const TCHAR* FemaleHairNames[5] = {
		TEXT("Hair_M_Layered"), TEXT("Hair_M_BobStraight"), TEXT("Hair_L_Straight"),
		TEXT("Hair_S_LowPonytail"), TEXT("Hair_S_Pixie")
	};
	for (const TCHAR* Name : FemaleHairNames)
	{
		const FString P = FString::Printf(TEXT("/MetaHumanCharacter/Optional/Grooms/GroomAssets/Hair/%s/%s.%s"), Name, Name, Name);
		if (UGroomAsset* G = LoadObject<UGroomAsset>(nullptr, *P, nullptr, LOAD_NoWarn | LOAD_Quiet)) MhFemaleHairs.Add(G);
	}
	static const TCHAR* MaleHairNames[6] = {
		TEXT("Hair_S_Clean"), TEXT("Hair_S_Casual"), TEXT("Hair_S_BuzzCut"),
		TEXT("Hair_S_SlickBack"), TEXT("Hair_S_Messy"), TEXT("Hair_S_AfroFade")
	};
	for (const TCHAR* Name : MaleHairNames)
	{
		const FString P = FString::Printf(TEXT("/MetaHumanCharacter/Optional/Grooms/GroomAssets/Hair/%s/%s.%s"), Name, Name, Name);
		if (UGroomAsset* G = LoadObject<UGroomAsset>(nullptr, *P, nullptr, LOAD_NoWarn | LOAD_Quiet)) MhMaleHairs.Add(G);
	}
	MhHairMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/MetaHumanCharacter/Materials/MI_Hair.MI_Hair"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (USkeletalMesh* ArchFace = LoadObject<USkeletalMesh>(nullptr, TEXT("/MetaHumanCharacter/Face/SKM_Face.SKM_Face"), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		const FReferenceSkeleton& Ref = ArchFace->GetRefSkeleton();
		int32 Cur = Ref.FindBoneIndex(FName(TEXT("head")));
		FTransform HeadCS = FTransform::Identity;
		const TArray<FTransform>& Poses = Ref.GetRefBonePose();
		while (Cur != INDEX_NONE && Poses.IsValidIndex(Cur))
		{
			HeadCS = HeadCS * Poses[Cur];
			Cur = Ref.GetParentIndex(Cur);
		}
		MhHeadRefInv = HeadCS.Inverse();
	}

	MhClothMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHSuit.M_CoHSuit"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	MhWalkAnim = LoadObject<UAnimSequenceBase>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd.MF_Unarmed_Walk_Fwd"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	MhRunAnim  = LoadObject<UAnimSequenceBase>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	MhIdleAnim = LoadObject<UAnimSequenceBase>(nullptr, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"), nullptr, LOAD_NoWarn | LOAD_Quiet);

	// Clean cook-safe CitySampleCars meshes (10 HD sedans, vans, trucks — avoids heavy raw No_Wheel Nanite rigs)
	static const TCHAR* CarPaths[] = {
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle01_Van.SM_CSCar_vehicle01_Van"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle02_Car.SM_CSCar_vehicle02_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle03_Car.SM_CSCar_vehicle03_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle04_Truck.SM_CSCar_vehicle04_Truck"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle05_Car.SM_CSCar_vehicle05_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle06_Car.SM_CSCar_vehicle06_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle07_Car.SM_CSCar_vehicle07_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle09_Van.SM_CSCar_vehicle09_Van"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle12_Car.SM_CSCar_vehicle12_Car"),
		TEXT("/Game/AtlasPark4/CitySampleCars/Meshes/SM_CSCar_vehicle13_Car.SM_CSCar_vehicle13_Car")
	};
	for (const TCHAR* P : CarPaths)
	{
		if (UStaticMesh* SM = LoadObject<UStaticMesh>(nullptr, P, nullptr, LOAD_NoWarn | LOAD_Quiet))
			HdCarMeshes.Add(SM);
	}

	UE_LOG(LogTemp, Log, TEXT("CoH civilians HD catalog: %d MetaHuman presets, %d CitySampleVehicles"),
		MhBodies.Num(), HdCarMeshes.Num());
}

void ACoHCivilians::ClearAllVisuals()
{
	for (FVis& V : Pool)
	{
		if (Agents.IsValidIndex(V.Agent)) Agents[V.Agent].Vis = INDEX_NONE;
		V.Agent = INDEX_NONE;
		V.Look = INDEX_NONE;
		V.MhPreset = INDEX_NONE;
		V.Playing = nullptr;
		if (V.Comp) { V.Comp->SetVisibility(false); V.Comp->SetComponentTickEnabled(false); }
		if (V.FaceComp) { V.FaceComp->SetVisibility(false); V.FaceComp->SetComponentTickEnabled(false); }
		if (V.HairComp) { V.HairComp->SetVisibility(false); }
	}
	for (FCarVis& CV : CarPool)
	{
		if (Agents.IsValidIndex(CV.Agent)) Agents[CV.Agent].CarVis = INDEX_NONE;
		CV.Agent = INDEX_NONE;
		CV.MeshIdx = INDEX_NONE;
		CV.LastLightBits = 0xFFFFFFFFu;
		if (CV.Comp) CV.Comp->SetVisibility(false);
	}
	for (USpotLightComponent* L : Headlights)
		if (L) L->SetVisibility(false);
}

void ACoHCivilians::SetMetaHumanMode(bool bUseMetaHumans)
{
	if (bUseMetaHumanCrowds == bUseMetaHumans) return;
	bUseMetaHumanCrowds = bUseMetaHumans;
	GConfig->SetBool(TEXT("CoH.CitySettings"), TEXT("UseMetaHumanCrowds"), bUseMetaHumanCrowds, GGameUserSettingsIni);
	GConfig->Flush(false, GGameUserSettingsIni);
	ClearAllVisuals();
	if (bUseMetaHumanCrowds) EnsureHdCatalog();
	UE_LOG(LogTemp, Log, TEXT("CoH civilians: switched crowd/traffic mode -> %s"),
		bUseMetaHumanCrowds ? TEXT("MetaHuman HD + CitySampleVehicles") : TEXT("Original CoH Civilians + CoH Vehicles"));
}

void ACoHCivilians::ApplyMetaHumanLook(FVis& V, int32 Seed)
{
	if (!V.Comp || MhBodies.Num() == 0) return;
	FRandomStream Rng(Seed * 2654435 + 137);
	const int32 PresetIdx = Rng.RandRange(0, MhBodies.Num() - 1);
	const int32 PalIdx = Rng.RandRange(0, 11);
	if (V.bIsMetaHuman && V.MhPreset == PresetIdx && V.PaletteIdx == PalIdx) return;

	USkeletalMesh* BodyMesh = MhBodies[PresetIdx].Get();
	USkeletalMesh* FaceMesh = MhFaces.IsValidIndex(PresetIdx) ? MhFaces[PresetIdx].Get() : nullptr;
	if (!BodyMesh) return;

	V.bIsMetaHuman = true;
	V.MhPreset = PresetIdx;
	V.PaletteIdx = PalIdx;
	V.Look = INDEX_NONE;
	V.Playing = nullptr;

	V.Comp->SetSkeletalMeshAsset(BodyMesh);
	V.Comp->OverrideMinLOD(1);
	V.Comp->bEnableUpdateRateOptimizations = true;
	const float Height = Rng.FRandRange(0.94f, 1.06f);
	const float Build = Rng.FRandRange(0.94f, 1.07f);
	V.Comp->SetRelativeScale3D(FVector(Height * Build, Height * Build, Height));

	static const FLinearColor Palettes[12][3] = {
		{ FLinearColor(0.08f, 0.14f, 0.28f), FLinearColor(0.55f, 0.48f, 0.36f), FLinearColor(0.18f, 0.18f, 0.20f) },
		{ FLinearColor(0.14f, 0.15f, 0.17f), FLinearColor(0.12f, 0.22f, 0.38f), FLinearColor(0.35f, 0.36f, 0.38f) },
		{ FLinearColor(0.38f, 0.08f, 0.12f), FLinearColor(0.10f, 0.10f, 0.12f), FLinearColor(0.65f, 0.58f, 0.48f) },
		{ FLinearColor(0.18f, 0.24f, 0.14f), FLinearColor(0.28f, 0.20f, 0.13f), FLinearColor(0.45f, 0.42f, 0.35f) },
		{ FLinearColor(0.24f, 0.28f, 0.34f), FLinearColor(0.14f, 0.26f, 0.45f), FLinearColor(0.70f, 0.72f, 0.74f) },
		{ FLinearColor(0.76f, 0.73f, 0.66f), FLinearColor(0.09f, 0.16f, 0.30f), FLinearColor(0.32f, 0.22f, 0.14f) },
		{ FLinearColor(0.09f, 0.22f, 0.16f), FLinearColor(0.25f, 0.26f, 0.28f), FLinearColor(0.50f, 0.44f, 0.34f) },
		{ FLinearColor(0.16f, 0.29f, 0.48f), FLinearColor(0.08f, 0.09f, 0.10f), FLinearColor(0.60f, 0.60f, 0.62f) },
		{ FLinearColor(0.56f, 0.44f, 0.28f), FLinearColor(0.15f, 0.16f, 0.18f), FLinearColor(0.78f, 0.76f, 0.70f) },
		{ FLinearColor(0.48f, 0.20f, 0.10f), FLinearColor(0.13f, 0.23f, 0.39f), FLinearColor(0.22f, 0.18f, 0.15f) },
		{ FLinearColor(0.09f, 0.30f, 0.34f), FLinearColor(0.12f, 0.13f, 0.15f), FLinearColor(0.58f, 0.58f, 0.60f) },
		{ FLinearColor(0.26f, 0.14f, 0.28f), FLinearColor(0.24f, 0.25f, 0.27f), FLinearColor(0.68f, 0.66f, 0.68f) }
	};
	static const FLinearColor Skins[6] = {
		FLinearColor(0.84f, 0.64f, 0.52f), FLinearColor(0.76f, 0.54f, 0.41f), FLinearColor(0.66f, 0.46f, 0.34f),
		FLinearColor(0.52f, 0.34f, 0.24f), FLinearColor(0.36f, 0.23f, 0.16f), FLinearColor(0.88f, 0.70f, 0.58f)
	};
	const FLinearColor SkinTone = Skins[Rng.RandRange(0, 5)];
	const FLinearColor SkinMult(
		FMath::Clamp(SkinTone.R / 0.76f, 0.25f, 1.35f),
		FMath::Clamp(SkinTone.G / 0.54f, 0.25f, 1.35f),
		FMath::Clamp(SkinTone.B / 0.41f, 0.25f, 1.35f), 1.f);

	if (MhClothMat)
	{
		const int32 NumMats = BodyMesh->GetMaterials().Num();
		const float BareArms = Rng.FRand() < 0.35f ? 1.f : 0.f;
		for (int32 m = 0; m < NumMats; ++m)
		{
			if (UMaterialInstanceDynamic* Mid = V.Comp->CreateDynamicMaterialInstance(m, MhClothMat))
			{
				Mid->SetVectorParameterValue(TEXT("PrimaryColor"), Palettes[PalIdx][0]);
				Mid->SetVectorParameterValue(TEXT("SecondaryColor"), Palettes[PalIdx][1]);
				Mid->SetVectorParameterValue(TEXT("AccentColor"), Palettes[PalIdx][2]);
				Mid->SetVectorParameterValue(TEXT("SkinColor"), SkinTone);
				Mid->SetScalarParameterValue(TEXT("SuitPattern"), 11.f); // Civilian Streetwear (top + pants + low shoes, no superhero onesie!)
				Mid->SetScalarParameterValue(TEXT("FinishType"), 4.f);   // Matte cotton/jersey fabric
				Mid->SetScalarParameterValue(TEXT("SuitBoots"), 0.f);
				Mid->SetScalarParameterValue(TEXT("SuitGloves"), 0.f);
				Mid->SetScalarParameterValue(TEXT("FrontSign"), 1.f);
				Mid->SetScalarParameterValue(TEXT("NeckZ"), 149.f);
				Mid->SetScalarParameterValue(TEXT("BareArms"), BareArms);
				Mid->SetScalarParameterValue(TEXT("IsSeparateFace"), FaceMesh ? 1.f : 0.f);
				Mid->SetScalarParameterValue(TEXT("Metallic"), 0.0f);
				Mid->SetScalarParameterValue(TEXT("Roughness"), 0.90f);
				Mid->SetScalarParameterValue(TEXT("EmissiveStrength"), 0.f);
			}
		}
	}

	if (FaceMesh)
	{
		if (!V.FaceComp)
		{
			USkeletalMeshComponent* FC = NewObject<USkeletalMeshComponent>(this);
			FC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			FC->SetGenerateOverlapEvents(false);
			FC->bCastDynamicShadow = false;
			FC->bVisibleInRayTracing = false;
			FC->bComponentUseFixedSkelBounds = true;
			FC->OverrideMinLOD(1);
			FC->SetupAttachment(V.Comp);
			FC->RegisterComponent();
			Comps.Add(FC);
			V.FaceComp = FC;
		}
		V.FaceComp->SetSkeletalMeshAsset(FaceMesh);
		V.FaceComp->SetLeaderPoseComponent(V.Comp);
		V.FaceComp->SetVisibility(true);
		V.FaceComp->SetComponentTickEnabled(true);

		const TArray<FSkeletalMaterial>& FaceMats = FaceMesh->GetMaterials();
		for (int32 m = 0; m < FaceMats.Num(); ++m)
		{
			if (FaceMats[m].MaterialInterface && FaceMats[m].MaterialSlotName.ToString().Contains(TEXT("head"), ESearchCase::IgnoreCase))
			{
				if (UMaterialInstanceDynamic* Mid = V.FaceComp->CreateDynamicMaterialInstance(m, FaceMats[m].MaterialInterface))
				{
					FLinearColor Dummy;
					if (Mid->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Basecolor Global Multiply Post-Bake")), Dummy))
						Mid->SetVectorParameterValue(TEXT("Basecolor Global Multiply Post-Bake"), SkinMult);
				}
			}
		}

		const bool bFemale = MhIsFemale.IsValidIndex(PresetIdx) ? MhIsFemale[PresetIdx] : (PresetIdx % 2 == 0);
		const TArray<TObjectPtr<UGroomAsset>>& Hairs = bFemale ? MhFemaleHairs : MhMaleHairs;
		if (Hairs.Num() > 0)
		{
			if (UGroomAsset* HairAsset = Hairs[Rng.RandRange(0, Hairs.Num() - 1)].Get())
			{
				if (!V.HairComp)
				{
					UGroomComponent* GC = NewObject<UGroomComponent>(this);
					GC->bUseCards = false;
					GC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					GC->bCastDynamicShadow = false;
					const FName HeadBone(TEXT("head"));
					if (V.FaceComp->GetBoneIndex(HeadBone) != INDEX_NONE)
					{
						GC->SetupAttachment(V.FaceComp, HeadBone);
						GC->SetRelativeTransform(MhHeadRefInv);
					}
					else
					{
						GC->SetupAttachment(V.FaceComp);
					}
					GC->RegisterComponent();
					Keep.Add(GC);
					V.HairComp = GC;
				}
				V.HairComp->SetGroomAsset(HairAsset);
				V.HairComp->SetVisibility(true);
				if (MhHairMat)
				{
					static const float HairMelanin[6] = { 0.92f, 0.72f, 0.48f, 0.26f, 0.60f, 0.14f };
					static const float HairRedness[6] = { 0.04f, 0.10f, 0.16f, 0.12f, 0.55f, 0.03f };
					const int32 hIdx = Rng.RandRange(0, 5);
					for (int32 s = 0; s < FMath::Max(1, V.HairComp->GetNumMaterials()); ++s)
					{
						if (UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(MhHairMat, V.HairComp))
						{
							Mid->SetScalarParameterValue(TEXT("Hair Melanin"), HairMelanin[hIdx]);
							Mid->SetScalarParameterValue(TEXT("Hair Redness"), HairRedness[hIdx]);
							V.HairComp->SetMaterial(s, Mid);
						}
					}
				}
			}
		}
	}
	else
	{
		if (V.FaceComp) { V.FaceComp->SetVisibility(false); V.FaceComp->SetComponentTickEnabled(false); }
		if (V.HairComp) { V.HairComp->SetVisibility(false); }
	}
}

void ACoHCivilians::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() == NM_DedicatedServer) { SetActorTickEnabled(false); return; }

	// Load saved user preference (defaults to MetaHuman HD crowds + CitySampleVehicles!)
	bool SavedMh = bUseMetaHumanCrowds;
	if (GConfig->GetBool(TEXT("CoH.CitySettings"), TEXT("UseMetaHumanCrowds"), SavedMh, GGameUserSettingsIni))
		bUseMetaHumanCrowds = SavedMh;

	// Resolve zone(s) for either One-World Paragon City OR any standalone CoH zone map!
	const FString MapName = GetWorld()->GetMapName();
	bOneWorld = MapName.Contains(TEXT("ParagonCity"));
	// Only skip ModernZones (Atlas Park) if an ACoHLifeManager actor is ACTUALLY present on this map!
	const bool bHasLifeManager = (bool)TActorIterator<ACoHLifeManager>(GetWorld());

	auto ResolveStandaloneZoneId = [](const FString& Map) -> FString
	{
		struct FMapZone { const TCHAR* Key; const TCHAR* ZoneId; };
		static const FMapZone Table[] = {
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
			{ TEXT("RiktiCrashSite"),   TEXT("trial_05_01") },
			{ TEXT("AtlasPark"),        TEXT("city_01_01") },
		};
		for (const FMapZone& E : Table)
			if (Map.Contains(E.Key, ESearchCase::IgnoreCase)) return E.ZoneId;
		return FString();
	};
	const FString StandaloneZone = bOneWorld ? FString() : ResolveStandaloneZoneId(MapName);

	FString Rules;
	GConfig->GetString(TEXT("/Script/COHREBORN.CoHPowerDatabase"), TEXT("RulesDir"), Rules, GGameIni);
	if (Rules.IsEmpty()) Rules = FPaths::ProjectContentDir() / TEXT("CoH/Data/Rules");
	Folder = FPaths::GetPath(Rules) / TEXT("civilians");
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *(Folder / TEXT("civilians.json"))) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH civilians: no %s (tools/zones/civilians.py)"), *(Folder / TEXT("civilians.json")));
		SetActorTickEnabled(false);
		return;
	}
	const TSharedPtr<FJsonObject>* ZonesObj;
	if (Root->TryGetObjectField(TEXT("zones"), ZonesObj))
	{
		if (bOneWorld)
		{
			for (const auto& KV : (*ZonesObj)->Values)
			{
				const TSharedPtr<FJsonObject> Z = KV.Value->AsObject();
				const TArray<TSharedPtr<FJsonValue>>* Off;
				if (!Z.IsValid() || !Z->TryGetArrayField(TEXT("offset_cm"), Off) || Off->Num() < 2) continue;
				const FString ZKey = FString(KV.Key);
				if (bHasLifeManager && ModernZones.Contains(ZKey)) continue;
				Offsets.Add(ZKey, FVector2D((*Off)[0]->AsNumber(), (*Off)[1]->AsNumber()));
			}
		}
		else if (!StandaloneZone.IsEmpty() && (*ZonesObj)->HasField(StandaloneZone)
			&& !(bHasLifeManager && ModernZones.Contains(StandaloneZone)))
		{
			Offsets.Add(StandaloneZone, FVector2D::ZeroVector);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("CoH civilians: %d zone(s) active on %s (mode=%s, lifeMgr=%d)"),
		Offsets.Num(), *MapName,
		bUseMetaHumanCrowds ? TEXT("MetaHuman+HDVehicles") : TEXT("OriginalCoH"),
		bHasLifeManager ? 1 : 0);
	if (Offsets.Num() == 0) { SetActorTickEnabled(false); return; }
	if (bUseMetaHumanCrowds) EnsureHdCatalog();
}

void ACoHCivilians::EndPlay(const EEndPlayReason::Type Reason)
{
	for (auto& KV : Loading) KV.Value.Wait();
	Loading.Reset();
	Super::EndPlay(Reason);
}

FVector ACoHCivilians::CameraLocation() const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC && PC->PlayerCameraManager) return PC->PlayerCameraManager->GetCameraLocation();
	if (PC && PC->GetPawn()) return PC->GetPawn()->GetActorLocation();
	return FVector(FLT_MAX);
}

TSharedPtr<FCoHCivZone> ACoHCivilians::LoadZone(const FString& File, const FString& Id, FVector2D Offset)
{
	FString Text;
	TSharedPtr<FJsonObject> R;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), R) || !R.IsValid()) return nullptr;
	TSharedPtr<FCoHCivZone> Z = MakeShared<FCoHCivZone>();
	Z->Id = Id;
	R->TryGetStringField(TEXT("name"), Z->Name);
	const FVector Shift(Offset.X, Offset.Y, 0.f);
	auto Vec = [&](const TSharedPtr<FJsonValue>& V)
	{
		if (!V.IsValid()) return Shift;
		const TArray<TSharedPtr<FJsonValue>>& A = V->AsArray();
		return A.Num() >= 3 ? FVector(A[0]->AsNumber(), A[1]->AsNumber(), A[2]->AsNumber()) + Shift : Shift;
	};
	auto Arr = [](const TSharedPtr<FJsonObject>& O, const TCHAR* K) -> const TArray<TSharedPtr<FJsonValue>>&
	{
		static const TArray<TSharedPtr<FJsonValue>> Empty;
		const TArray<TSharedPtr<FJsonValue>>* A;
		return O.IsValid() && O->TryGetArrayField(K, A) ? *A : Empty;
	};
	const TSharedPtr<FJsonObject>* O;
	if (R->TryGetObjectField(TEXT("area"), O)) { double M = 600; (*O)->TryGetNumberField(TEXT("max_npc"), M); Z->MaxNpc = M < 0 ? MAX_int32 : (int32)M; }
	TMap<FString, int32> TypeIdx;
	if (R->TryGetObjectField(TEXT("types"), O))
		for (const auto& KV : (*O)->Values)
		{
			const TSharedPtr<FJsonObject> T = KV.Value->AsObject();
			FCoHCivType Ty;
			Ty.Name = FString(KV.Key);
			FString Kind; T->TryGetStringField(TEXT("kind"), Kind);
			Ty.bCar = Kind == TEXT("car");
			for (const auto& C : Arr(T, TEXT("costumes"))) Ty.Costumes.Add(C->AsString());
			double N;
			if (T->TryGetNumberField(TEXT("max"), N)) Ty.Max = N < 0 ? MAX_int32 : (int32)N;
			if (T->TryGetNumberField(TEXT("run"), N)) Ty.Run = (float)N;
			if (T->TryGetNumberField(TEXT("run_var"), N)) Ty.RunVar = (float)N;
			if (T->TryGetNumberField(TEXT("scared"), N)) Ty.Scared = (int32)N;
			if (T->TryGetNumberField(TEXT("typenum"), N)) Ty.TypeNum = (int32)N;
			const FString TypeName = Ty.Name;
			if (Ty.Costumes.Num()) TypeIdx.Add(TypeName, Z->Types.Add(MoveTemp(Ty)));
		}
	TMap<FString, int32> GenIdx;
	if (R->TryGetObjectField(TEXT("generators"), O))
		for (const auto& KV : (*O)->Values)
		{
			const TSharedPtr<FJsonObject> G = KV.Value->AsObject();
			FCoHCivGen Gen;
			double N;
			if (G->TryGetNumberField(TEXT("max"), N)) Gen.Max = (int32)N;
			if (G->TryGetNumberField(TEXT("spawn_max"), N)) Gen.SpawnMax = (int32)N;
			for (const auto& T : Arr(G, TEXT("types"))) if (const int32* I = TypeIdx.Find(T->AsString())) Gen.Types.Add(*I);
			if (Gen.Types.Num()) GenIdx.Add(FString(KV.Key), Z->Gens.Add(MoveTemp(Gen)));
		}
	for (const auto& V : Arr(R, TEXT("spawns")))
	{
		const TSharedPtr<FJsonObject> S = V->AsObject();
		FString G; S->TryGetStringField(TEXT("gen"), G);
		const int32* GI = GenIdx.Find(G);
		if (!GI) continue;
		FCoHCivSpawn Sp;
		Sp.Gen = *GI;
		Sp.P = Vec(S->Values.FindRef(TEXT("p")));
		double Y = 0; S->TryGetNumberField(TEXT("yaw"), Y); Sp.Yaw = (float)Y;
		Z->Bounds += FVector2D(Sp.P);
		Z->Spawns.Add(Sp);
	}
	const TSharedPtr<FJsonObject>* W;
	if (R->TryGetObjectField(TEXT("wire"), W))
	{
		for (const auto& V : Arr(*W, TEXT("p"))) { const FVector P = Vec(V); Z->WireGrid.FindOrAdd(Cell(P)).Add(Z->WireP.Add(P)); Z->Bounds += FVector2D(P); }
		Z->WireNext.SetNum(Z->WireP.Num());
		for (const auto& V : Arr(*W, TEXT("links")))
		{
			const TArray<TSharedPtr<FJsonValue>>& L = V->AsArray();
			if (L.Num() < 2) continue;
			const int32 A = (int32)L[0]->AsNumber(), B = (int32)L[1]->AsNumber();
			if (!Z->WireP.IsValidIndex(A) || !Z->WireP.IsValidIndex(B)) continue;
			Z->WireNext[A].Add(B);
			Z->WireNext[B].Add(A);
		}
	}
	if (R->TryGetObjectField(TEXT("traffic"), W))
	{
		for (const auto& V : Arr(*W, TEXT("p"))) { const FVector P = Vec(V); Z->LaneGrid.FindOrAdd(Cell(P)).Add(Z->LaneP.Add(P)); }
		for (const auto& V : Arr(*W, TEXT("yaw"))) Z->LaneDir.Add(FRotator(0.f, (float)V->AsNumber(), 0.f).Vector());
		for (const auto& V : Arr(*W, TEXT("typenum"))) Z->LaneTypeNum.Add((int32)V->AsNumber());
		for (const auto& V : Arr(*W, TEXT("kill"))) Z->LaneKill.Add((int32)V->AsNumber());
		for (const auto& V : Arr(*W, TEXT("next")))
		{
			TArray<int32>& N = Z->LaneNext.AddDefaulted_GetRef();
			for (const auto& J : V->AsArray()) N.Add((int32)J->AsNumber());
		}
		const int32 N = Z->LaneP.Num();
		Z->LaneDir.SetNum(N); Z->LaneTypeNum.SetNum(N); Z->LaneNext.SetNum(N);
	}
	return Z;
}

void ACoHCivilians::WakeZones(const FVector& Cam)
{
	const UCoHGameRules* GR = UCoHGameRules::Get(this);
	const double Now = GetWorld()->GetTimeSeconds();
	for (const auto& KV : Offsets)
	{
		// Standalone maps are ALWAYS awake; One-World wakes zones within WakeDistance of camera
		bool bNear = !bOneWorld;
		if (!bNear && GR)
			for (const auto& R : GR->ZoneRects)
				if (R.Key == KV.Key) { bNear = R.Value.ExpandBy(WakeDistance).IsInside(FVector2D(Cam)); break; }
		int32* Idx = ZoneIndex.Find(KV.Key);
		if (Idx && Zones[*Idx].Bounds.bIsValid && !bNear)
			bNear = Zones[*Idx].Bounds.ExpandBy(WakeDistance).IsInside(FVector2D(Cam));
		if (!Idx)
		{
			if (!bNear) continue;
			const int32 New = Zones.AddDefaulted();
			Zones[New].Id = KV.Key;
			ZoneIndex.Add(KV.Key, New);
			const FString File = Folder / (KV.Key + TEXT(".json"));
			const FString Id = KV.Key;
			const FVector2D Off = KV.Value;
			Loading.Add(New, Async(EAsyncExecution::Thread, [File, Id, Off]() { return LoadZone(File, Id, Off); }));
			UE_LOG(LogTemp, Log, TEXT("CoH civilians: loading %s"), *KV.Key);
			continue;
		}
		FCoHCivZone& Z = Zones[*Idx];
		if (bNear) Z.QuietSince = Now;
		if (Z.bActive && !bNear && Now - Z.QuietSince > 30.0)
		{
			Z.bActive = false;
			for (FCoHCivAgent& A : Agents) if (A.Zone == *Idx) Remove(A);
			UE_LOG(LogTemp, Log, TEXT("CoH civilians: %s asleep"), *Z.Name);
		}
		else if (!Z.bActive && bNear && !Loading.Contains(*Idx) && Z.Spawns.Num())
		{
			Z.bActive = true;
			Z.QuietSince = Now;
			UE_LOG(LogTemp, Log, TEXT("CoH civilians: %s awake (%d spawn points, %d walk beacons, %d lane arrows)"),
				*Z.Name, Z.Spawns.Num(), Z.WireP.Num(), Z.LaneP.Num());
		}
	}
	for (auto It = Loading.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsReady()) continue;
		TSharedPtr<FCoHCivZone> Got = It.Value().Get();
		const FString Id = Zones[It.Key()].Id;
		if (Got.IsValid())
		{
			for (FCoHCivType& T : Got->Types)
				for (const FString& S : SkipTypes) if (T.Name.Contains(S)) { T.Costumes.Reset(); break; }
			Zones[It.Key()] = MoveTemp(*Got);
			const FCoHCivZone& Z = Zones[It.Key()];
			UE_LOG(LogTemp, Log, TEXT("CoH civilians: loaded %s: %d types, %d generators, %d spawn points, %d walk beacons, %d lane arrows"),
				*Id, Z.Types.Num(), Z.Gens.Num(), Z.Spawns.Num(), Z.WireP.Num(), Z.LaneP.Num());
		}
		else UE_LOG(LogTemp, Warning, TEXT("CoH civilians: could not read %s"), *(Folder / (Id + TEXT(".json"))));
		Zones[It.Key()].Id = Id;
		Zones[It.Key()].QuietSince = Now;
		It.RemoveCurrent();
	}
}

void ACoHCivilians::Populate(int32 ZoneIdx)
{
	FCoHCivZone& Z = Zones[ZoneIdx];
	const int32 N = Z.Spawns.Num();
	if (!N) return;
	const int32 Start = FMath::RandRange(0, N - 1);
	for (int32 k = 0; k < N; ++k) SpawnOne(ZoneIdx, (Start + k * 7919) % N);
}

bool ACoHCivilians::SpawnOne(int32 ZoneIdx, int32 SpawnIdx)
{
	FCoHCivZone& Z = Zones[ZoneIdx];
	FCoHCivSpawn& S = Z.Spawns[SpawnIdx];
	const FCoHCivGen& G = Z.Gens[S.Gen];
	if (S.Alive >= G.Max || (G.SpawnMax >= 0 && S.Spawned >= G.SpawnMax) || Z.Npcs >= Z.MaxNpc) return false;
	const int32 TI = G.Types[FMath::RandRange(0, G.Types.Num() - 1)];
	FCoHCivType& T = Z.Types[TI];
	if (!T.Costumes.Num() || T.Alive >= T.Max) return false;
	FCoHCivAgent A;
	A.Zone = ZoneIdx; A.Type = TI; A.Spawn = SpawnIdx; A.bCar = T.bCar;
	A.Look = LookFor(T.Costumes[FMath::RandRange(0, T.Costumes.Num() - 1)]);
	A.Pos = S.P;
	A.Yaw = S.Yaw;
	A.Speed = FMath::Max(0.05f, T.Run + T.RunVar * FMath::FRandRange(-1.f, 1.f)) * TicksPerSecond * Ft;
	A.CurSpeed = A.Speed;
	A.LaneOffset = (FMath::RandBool() ? 1.f : -1.f) * FMath::FRandRange(22.f, 82.f);
	A.VariantSeed = FMath::RandRange(1, 100000);
	A.ColorSeed = FMath::FRand();
	if (A.bCar)
	{
		const FVector Fwd = FRotator(0.f, S.Yaw, 0.f).Vector();
		const int32 L = Z.Nearest(Z.LaneP, Z.LaneGrid, S.P, 100.f * Ft, [&](int32 i)
		{
			return (!T.TypeNum || Z.LaneTypeNum[i] == T.TypeNum) && (Z.LaneDir[i] | Fwd) > 0.5f;
		});
		if (L == INDEX_NONE) return false;
		A.To = L;
		A.P0 = S.P; A.P1 = Z.LaneP[L]; A.D0 = Fwd; A.D1 = Z.LaneDir[L];
		A.SegLen = FMath::Max(1.f, FVector::Dist(A.P0, A.P1));
		A.T = 0.f;
	}
	else
	{
		A.Prev = INDEX_NONE;
		A.At = Z.Nearest(Z.WireP, Z.WireGrid, S.P, 150.f * Ft, [&](int32 i) { return Z.WireNext[i].Num() > 0; });
		if (A.At == INDEX_NONE) return false;
		A.Goal = Z.WireP[A.At];
	}
	++S.Alive; ++S.Spawned; ++T.Alive; ++Z.Npcs;
	Agents.Add(A);
	return true;
}

void ACoHCivilians::Remove(FCoHCivAgent& A)
{
	if (A.bDead) return;
	A.bDead = true;
	if (Zones.IsValidIndex(A.Zone))
	{
		FCoHCivZone& Z = Zones[A.Zone];
		if (Z.Spawns.IsValidIndex(A.Spawn)) --Z.Spawns[A.Spawn].Alive;
		if (Z.Types.IsValidIndex(A.Type)) --Z.Types[A.Type].Alive;
		--Z.Npcs;
	}
	if (Pool.IsValidIndex(A.Vis))
	{
		Pool[A.Vis].Agent = INDEX_NONE;
		if (Pool[A.Vis].Comp) Pool[A.Vis].Comp->SetVisibility(false);
		if (Pool[A.Vis].FaceComp) Pool[A.Vis].FaceComp->SetVisibility(false);
	}
	if (CarPool.IsValidIndex(A.CarVis))
	{
		CarPool[A.CarVis].Agent = INDEX_NONE;
		if (CarPool[A.CarVis].Comp) CarPool[A.CarVis].Comp->SetVisibility(false);
	}
	A.Vis = INDEX_NONE;
	A.CarVis = INDEX_NONE;
}

bool ACoHCivilians::NextWire(FCoHCivAgent& A, bool bNear)
{
	FCoHCivZone& Z = Zones[A.Zone];
	const TArray<int32>& Links = Z.WireNext[A.At];
	TArray<int32, TInlineAllocator<16>> Options;
	for (int32 j : Links)
		if (j != A.Prev && !Z.Blocked.Contains(LinkKey(A.At, j))) Options.Add(j);
	if (!Options.Num() && A.Prev != INDEX_NONE && !Z.Blocked.Contains(LinkKey(A.At, A.Prev))) Options.Add(A.Prev);
	while (Options.Num())
	{
		const int32 k = FMath::RandRange(0, Options.Num() - 1);
		const int32 j = Options[k];
		if (bNear)
		{
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHCivilianWire), false, this);
			const FVector Up(0, 0, 120.f);
			if (GetWorld()->LineTraceSingleByChannel(Hit, Z.WireP[A.At] + Up, Z.WireP[j] + Up, ECC_WorldStatic, Q))
			{
				Z.Blocked.Add(LinkKey(A.At, j));
				Options.RemoveAtSwap(k);
				continue;
			}
		}
		A.Prev = A.At;
		A.At = j;
		const FVector SegDir = (Z.WireP[j] - Z.WireP[A.Prev]).GetSafeNormal2D();
		const FVector Right(-SegDir.Y, SegDir.X, 0.f);
		A.Goal = Z.WireP[j] + Right * A.LaneOffset;
		return true;
	}
	return false;
}

void ACoHCivilians::StepPerson(FCoHCivAgent& A, float Dt, double Now, const TArray<FVector>& HeroLocs)
{
	const FCoHCivType& T = Zones[A.Zone].Types[A.Type];
	const bool bScared = Now < A.ScaredUntil;
	if (Now < A.FaceUntil)
	{
		A.Yaw = (A.Danger - A.Pos).Rotation().Yaw;
		return;
	}
	if (A.FaceUntil > 0.0)
	{
		A.FaceUntil = 0.0;
		if (A.Prev != INDEX_NONE) { Swap(A.Prev, A.At); A.Goal = Zones[A.Zone].WireP[A.At]; }
	}
	// Calm pedestrian briefly pauses in awe when a superhero passes right beside them
	if (!bScared && A.Vis != INDEX_NONE)
	{
		if (Now < A.AweUntil)
		{
			if (HeroLocs.Num() > 0)
				A.Yaw = FMath::FInterpTo(A.Yaw, (HeroLocs[0] - A.Pos).Rotation().Yaw, Dt, 5.f);
			return;
		}
		if (Now >= A.NextAweAllowed)
		{
			for (const FVector& H : HeroLocs)
			{
				if (FVector::DistSquared2D(A.Pos, H) < FMath::Square(340.f) && FMath::Abs(A.Pos.Z - H.Z) < 250.f)
				{
					A.NextAweAllowed = Now + FMath::FRandRange(18.0, 35.0);
					if (FMath::FRand() < 0.30f)
					{
						A.AweUntil = Now + FMath::FRandRange(1.4, 2.8);
						return;
					}
					break;
				}
			}
		}
	}

	const bool bRun = bScared && T.Scared != 1;
	float Move = (bRun ? A.Speed : A.Speed / 4.8f) * Dt;
	const bool bNear = A.Vis != INDEX_NONE;
	for (int32 Guard = 0; Move > 0.f && Guard < 4; ++Guard)
	{
		FVector To = A.Goal - A.Pos;
		To.Z = 0.f;
		const float D = To.Size();
		if (D > Move)
		{
			A.Pos += To / D * Move;
			A.Yaw = To.Rotation().Yaw;
			break;
		}
		A.Pos.X = A.Goal.X; A.Pos.Y = A.Goal.Y;
		Move -= D;
		if (!NextWire(A, bNear)) { Remove(A); return; }
	}
	if (!A.bGround) A.Pos.Z = FMath::FInterpTo(A.Pos.Z, A.Goal.Z, Dt, 2.f);
}

bool ACoHCivilians::NextLane(FCoHCivAgent& A)
{
	FCoHCivZone& Z = Zones[A.Zone];
	if (Z.LaneKill.Contains(A.To) || !Z.LaneNext.IsValidIndex(A.To)) return false;
	const FCoHCivType& T = Z.Types[A.Type];
	TArray<int32, TInlineAllocator<8>> Options;
	for (int32 j : Z.LaneNext[A.To]) if (Z.LaneP.IsValidIndex(j) && (!T.TypeNum || Z.LaneTypeNum[j] == T.TypeNum)) Options.Add(j);
	if (!Options.Num()) return false;
	const int32 Next = Options[FMath::RandRange(0, Options.Num() - 1)];
	A.Prev = A.To;
	A.P0 = Z.LaneP[A.To]; A.D0 = Z.LaneDir[A.To];
	A.To = Next;
	A.P1 = Z.LaneP[Next]; A.D1 = Z.LaneDir[Next];
	A.SegLen = FMath::Max(1.f, FVector::Dist(A.P0, A.P1));
	A.T = 0.f;
	return true;
}

void ACoHCivilians::StepCar(FCoHCivAgent& A, float Dt, const TArray<FVector>& HeroLocs)
{
	float TargetSpeed = A.Speed;
	A.bBraking = false;

	// Only run road collision/braking checks on visible/nearby cars to keep CPU cost near zero!
	if (A.Vis != INDEX_NONE || A.CarVis != INDEX_NONE)
	{
		const FVector Fwd = FRotator(0.f, A.Yaw, 0.f).Vector();
		// 1. Brake for heroes standing in the road ahead (within 10.5 m)
		for (const FVector& H : HeroLocs)
		{
			const FVector Delta = H - A.Pos;
			if (FMath::Abs(Delta.Z) > 220.f) continue;
			const float Ahead = FVector::DotProduct(Delta, Fwd);
			if (Ahead > 120.f && Ahead < 1050.f)
			{
				const float Lateral = FMath::Abs(FVector::DotProduct(Delta, FVector(-Fwd.Y, Fwd.X, 0.f)));
				if (Lateral < 210.f)
				{
					TargetSpeed = 0.f;
					break;
				}
			}
		}
		// 2. Brake for slower/stopped cars ahead in the same lane (within 11.5 m)
		if (TargetSpeed > 0.f)
		{
			for (const FCoHCivAgent& Other : Agents)
			{
				if (&Other == &A || Other.bDead || !Other.bCar) continue;
				const FVector Delta = Other.Pos - A.Pos;
				if (Delta.SizeSquared2D() > FMath::Square(1150.f) || FMath::Abs(Delta.Z) > 240.f) continue;
				const float Ahead = FVector::DotProduct(Delta, Fwd);
				if (Ahead <= 150.f || Ahead >= 1150.f) continue;
				const float Lateral = FMath::Abs(FVector::DotProduct(Delta, FVector(-Fwd.Y, Fwd.X, 0.f)));
				if (Lateral < 220.f)
				{
					const FVector OtherFwd = FRotator(0.f, Other.Yaw, 0.f).Vector();
					if (FVector::DotProduct(Fwd, OtherFwd) > 0.45f)
					{
						if (Ahead < 680.f) TargetSpeed = 0.f;
						else TargetSpeed = FMath::Min(TargetSpeed, Other.CurSpeed * 0.8f);
					}
				}
			}
		}
	}

	const float Accel = TargetSpeed < A.CurSpeed ? 1400.f : 550.f;
	A.CurSpeed = FMath::FInterpConstantTo(A.CurSpeed, TargetSpeed, Dt, Accel);
	A.bBraking = (TargetSpeed < A.CurSpeed - 30.f) || (A.CurSpeed < 45.f);

	float Move = A.CurSpeed * Dt;
	if (Move > 0.01f)
	{
		for (int32 Guard = 0; Guard < 4; ++Guard)
		{
			const float Left = (1.f - A.T) * A.SegLen;
			if (Move < Left) { A.T += Move / A.SegLen; break; }
			Move -= Left;
			if (!NextLane(A)) { Remove(A); return; }
		}
		FVector Tangent;
		const FVector M0 = A.D0 * A.SegLen, M1 = A.D1 * A.SegLen;
		A.Pos = Hermite(A.P0, A.P1, M0, M1, A.T, &Tangent);
		if (!Tangent.IsNearlyZero()) A.Yaw = Tangent.Rotation().Yaw;
	}
}

void ACoHCivilians::Scare(const FVector& Location, float Radius)
{
	const double Now = GetWorld()->GetTimeSeconds();
	for (FCoHCivAgent& A : Agents)
	{
		if (A.bDead || A.bCar || Now < A.ScaredUntil || FVector::DistSquared2D(A.Pos, Location) > Radius * Radius) continue;
		const int32 Type = Zones[A.Zone].Types[A.Type].Scared;
		A.ScaredUntil = Now + (Type == 1 ? 5.0 : 20.0);
		A.FaceUntil = Now + 1.0;
		A.AweUntil = 0.0;
		A.Danger = Location;
	}
}

int32 ACoHCivilians::LookFor(const FString& Costume)
{
	if (const int32* I = LookIndex.Find(Costume)) return *I;
	const int32 I = Looks.AddDefaulted();
	Looks[I].Name = Costume;
	LookIndex.Add(Costume, I);
	return I;
}

ACoHCivilians::FLook* ACoHCivilians::Resolve(int32 Look)
{
	FLook& L = Looks[Look];
	if (L.bTried) return L.Mesh ? &L : nullptr;
	if (LoadsThisTick >= 2) return nullptr;
	++LoadsThisTick;
	L.bTried = true;
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R) return nullptr;
	FString Body, Dir;
	L.Mesh = R->PresetMesh(L.Name, Body);
	if (L.Mesh) Dir = R->PresetRoot / Body / L.Name;
	else
	{
		Dir = TEXT("/Game/CoH/NPCs") / L.Name;
		L.Mesh = R->FindSkeletalMeshIn(Dir);
	}
	if (!L.Mesh) return nullptr;
	L.Idle = R->ClipIn(Dir, TEXT("idle"));
	L.Walk = R->ClipIn(Dir, TEXT("walk"));
	L.Run = R->ClipIn(Dir, TEXT("run"));
	L.Fear = R->ClipIn(Dir, TEXT("fear"));
	L.FearRun = R->ClipIn(Dir, TEXT("fear_run"));
	if (!L.Walk) L.Walk = L.Run ? L.Run : L.Idle;
	if (!L.Run) L.Run = L.Walk;
	if (!L.FearRun) L.FearRun = L.Run;
	if (!L.Fear) L.Fear = L.Idle;
	for (UObject* O : {(UObject*)L.Mesh, (UObject*)L.Idle, (UObject*)L.Walk, (UObject*)L.Run, (UObject*)L.Fear, (UObject*)L.FearRun})
		if (O) Keep.AddUnique(O);
	return &L;
}

void ACoHCivilians::UpdateCarHeadlights(const FVector& Cam, float NightFactor)
{
	const float LampGlow = FMath::Clamp((NightFactor - 0.15f) / 0.35f, 0.f, 1.f);
	if (Headlights.Num() == 0 && HeadlightCars > 0)
	{
		for (int32 k = 0; k < HeadlightCars * 2; ++k)
		{
			USpotLightComponent* L = NewObject<USpotLightComponent>(this);
			L->SetMobility(EComponentMobility::Movable);
			L->SetIntensityUnits(ELightUnits::Candelas);
			L->SetIntensity(1800.f);
			L->SetLightColor(FLinearColor(1.f, 0.94f, 0.84f));
			L->SetAttenuationRadius(2200.f);
			L->SetInnerConeAngle(24.f);
			L->SetOuterConeAngle(52.f);
			L->SetSourceRadius(12.f);
			L->SetVolumetricScatteringIntensity(0.25f);
			L->SetCastShadows(false);
			L->SetVisibility(false);
			L->SetupAttachment(RootComponent);
			L->RegisterComponent();
			Headlights.Add(L);
		}
	}

	const bool bActive = LampGlow > 0.02f && UCoHPerformance::LampLevel() > 0;
	TArray<TPair<float, int32>> NearCars;
	if (bActive)
	{
		for (int32 i = 0; i < Agents.Num(); ++i)
		{
			const FCoHCivAgent& A = Agents[i];
			if (A.bDead || !A.bCar || (A.Vis == INDEX_NONE && A.CarVis == INDEX_NONE)) continue;
			const float DSq = FVector::DistSquared(A.Pos, Cam);
			if (DSq < FMath::Square(15000.f)) NearCars.Add({ DSq, i });
		}
		NearCars.Sort([](const auto& X, const auto& Y) { return X.Key < Y.Key; });
	}

	for (int32 k = 0; k < Headlights.Num(); ++k)
	{
		const int32 CarRank = k / 2;
		USpotLightComponent* L = Headlights[k];
		if (!L) continue;
		if (CarRank >= NearCars.Num())
		{
			if (L->IsVisible()) L->SetVisibility(false);
			continue;
		}
		const FCoHCivAgent& A = Agents[NearCars[CarRank].Value];
		const FVector Fwd = FRotator(0.f, A.Yaw, 0.f).Vector();
		const FVector Right(-Fwd.Y, Fwd.X, 0.f);
		const float Side = (k % 2 == 0) ? -1.f : 1.f;
		float Nose = 225.f, Width = 72.f, Height = 76.f;
		if (CarPool.IsValidIndex(A.CarVis) && HdCarMeshes.IsValidIndex(CarPool[A.CarVis].MeshIdx) && HdCarMeshes[CarPool[A.CarVis].MeshIdx])
		{
			const FBoxSphereBounds B = HdCarMeshes[CarPool[A.CarVis].MeshIdx]->GetBounds();
			Nose = B.Origin.X + B.BoxExtent.X + 6.f;
			Width = B.BoxExtent.Y * 0.68f;
			Height = (B.Origin.Z - B.BoxExtent.Z) + B.BoxExtent.Z * 2.f * 0.42f;
		}
		const FVector Pos = A.Pos + Fwd * Nose + Right * (Side * Width) + FVector(0.f, 0.f, Height);
		L->SetIntensity(1800.f * LampGlow);
		L->SetVolumetricScatteringIntensity(0.25f * LampGlow);
		L->SetWorldLocationAndRotation(Pos, (Fwd + FVector(0.f, 0.f, -0.07f)).Rotation());
		if (!L->IsVisible()) L->SetVisibility(true);
	}
}

void ACoHCivilians::Draw(const FVector& Cam, float Dt, double Now)
{
	const bool bUseMhPeople = bUseMetaHumanCrowds && MhBodies.Num() > 0;
	const bool bUseHdCars   = bUseMetaHumanCrowds && HdCarMeshes.Num() > 0;
	const float NightFactor = ACoHDayNightDirector::GetNightFactor(this);

	TArray<TPair<float, int32>> People, Cars;
	for (int32 i = 0; i < Agents.Num(); ++i)
	{
		const FCoHCivAgent& A = Agents[i];
		if (A.bDead) continue;
		const float D = FVector::DistSquared(A.Pos, Cam);
		const float Max = A.bCar ? CarDrawDistance : PeopleDrawDistance;
		if (D < Max * Max) (A.bCar ? Cars : People).Add({D, i});
	}
	People.Sort([](const auto& X, const auto& Y) { return X.Key < Y.Key; });
	Cars.Sort([](const auto& X, const auto& Y) { return X.Key < Y.Key; });
	if (People.Num() > MaxDrawnPeople) People.SetNum(MaxDrawnPeople);
	if (Cars.Num() > MaxDrawnCars) Cars.SetNum(MaxDrawnCars);

	TSet<int32> WantSkel, WantHdCar;
	for (const auto& P : People) WantSkel.Add(P.Value);
	for (const auto& C : Cars) (bUseHdCars ? WantHdCar : WantSkel).Add(C.Value);

	// Release skeletal pool slots no longer wanted
	for (FVis& V : Pool)
	{
		if (V.Agent != INDEX_NONE && (!Agents.IsValidIndex(V.Agent) || Agents[V.Agent].bDead || !WantSkel.Contains(V.Agent)))
		{
			if (Agents.IsValidIndex(V.Agent)) Agents[V.Agent].Vis = INDEX_NONE;
			V.Agent = INDEX_NONE;
			if (V.Comp) { V.Comp->SetVisibility(false); V.Comp->SetComponentTickEnabled(false); }
			if (V.FaceComp) { V.FaceComp->SetVisibility(false); V.FaceComp->SetComponentTickEnabled(false); }
			if (V.HairComp) { V.HairComp->SetVisibility(false); }
		}
	}
	// Release HD static-mesh car pool slots no longer wanted
	for (FCarVis& CV : CarPool)
	{
		if (CV.Agent != INDEX_NONE && (!Agents.IsValidIndex(CV.Agent) || Agents[CV.Agent].bDead || !WantHdCar.Contains(CV.Agent)))
		{
			if (Agents.IsValidIndex(CV.Agent)) Agents[CV.Agent].CarVis = INDEX_NONE;
			CV.Agent = INDEX_NONE;
			if (CV.Comp) CV.Comp->SetVisibility(false);
		}
	}

	FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHCivilianGround), false, this);

	// 1. Draw Pedestrians (29 MetaHumans OR Original CoH NPCs) + Classic CoH Cars
	for (int32 i : WantSkel)
	{
		FCoHCivAgent& A = Agents[i];
		const bool bMetaHumanThis = !A.bCar && bUseMhPeople;
		FLook* L = bMetaHumanThis ? nullptr : Resolve(A.Look);
		if (!bMetaHumanThis && !L) continue;

		if (A.Vis == INDEX_NONE)
		{
			int32 Free = Pool.IndexOfByPredicate([](const FVis& V) { return V.Agent == INDEX_NONE; });
			if (Free == INDEX_NONE)
			{
				USkeletalMeshComponent* C = NewObject<USkeletalMeshComponent>(this);
				C->SetupAttachment(RootComponent);
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				C->SetGenerateOverlapEvents(false);
				C->bCastDynamicShadow = false;
				C->bVisibleInRayTracing = false;
				C->bComponentUseFixedSkelBounds = true;
				C->SetAnimationMode(EAnimationMode::AnimationSingleNode);
				C->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
				C->RegisterComponent();
				Comps.Add(C);
				FVis V; V.Comp = C;
				Free = Pool.Add(V);
			}
			FVis& V = Pool[Free];
			V.Agent = i;
			A.Vis = Free;
			if (bMetaHumanThis)
			{
				ApplyMetaHumanLook(V, A.VariantSeed);
			}
			else
			{
				if (V.bIsMetaHuman || V.Look != A.Look)
				{
					V.bIsMetaHuman = false;
					V.MhPreset = INDEX_NONE;
					V.Look = A.Look;
					V.Playing = nullptr;
					V.Comp->SetRelativeScale3D(FVector::OneVector);
					V.Comp->SetSkeletalMeshAsset(L->Mesh);
					if (V.FaceComp) { V.FaceComp->SetVisibility(false); V.FaceComp->SetComponentTickEnabled(false); }
				}
			}
			V.Comp->SetComponentTickEnabled(true);
			V.Comp->SetVisibility(true);
			A.NextGround = 0.f;
		}
		FVis& V = Pool[A.Vis];
		const bool bWantShadow = FVector::DistSquared(A.Pos, Cam) < FMath::Square(3500.f);
		if (V.Comp->CastShadow != bWantShadow) V.Comp->SetCastShadow(bWantShadow);

		A.NextGround -= Dt;
		if (A.NextGround <= 0.f)
		{
			A.NextGround = 0.25f + FMath::FRand() * 0.1f;
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, A.Pos + FVector(0, 0, 250.f), A.Pos - FVector(0, 0, 600.f), ECC_WorldStatic, Q))
			{
				A.GroundZ = Hit.ImpactPoint.Z;
				A.bGround = true;
			}
		}
		if (A.bGround) A.Pos.Z = FMath::FInterpTo(A.Pos.Z, A.GroundZ, Dt, 12.f);
		V.Comp->SetWorldLocationAndRotation(A.Pos, FRotator(0.f, A.Yaw + MeshYaw, 0.f));

		UAnimSequenceBase* Clip = nullptr;
		const bool bScared = Now < A.ScaredUntil;
		const bool bIdleNow = (Now < A.AweUntil) || (Now < A.FaceUntil);
		if (bMetaHumanThis)
		{
			if (bIdleNow) Clip = MhIdleAnim;
			else if (bScared && Zones[A.Zone].Types[A.Type].Scared != 1) Clip = MhRunAnim ? MhRunAnim : MhWalkAnim;
			else Clip = MhWalkAnim;
		}
		else
		{
			if (A.bCar) Clip = L->Walk;
			else if (Now < A.FaceUntil) Clip = Zones[A.Zone].Types[A.Type].Scared == 1 ? L->Idle : L->Fear;
			else if (Now < A.AweUntil) Clip = L->Idle;
			else if (bScared && Zones[A.Zone].Types[A.Type].Scared != 1) Clip = L->FearRun;
			else Clip = L->Walk;
		}
		if (Clip && Clip != V.Playing)
		{
			V.Comp->PlayAnimation(Clip, true);
			V.Comp->SetPosition(FMath::FRand() * Clip->GetPlayLength(), false);
			V.Playing = Clip;
		}
	}

	// 2. Draw HD CitySampleVehicles with custom paint, night headlights, and braking taillights
	for (int32 i : WantHdCar)
	{
		FCoHCivAgent& A = Agents[i];
		const int32 DesiredMeshIdx = A.VariantSeed % HdCarMeshes.Num();
		if (A.CarVis == INDEX_NONE)
		{
			int32 Free = CarPool.IndexOfByPredicate([](const FCarVis& CV) { return CV.Agent == INDEX_NONE; });
			if (Free == INDEX_NONE)
			{
				UStaticMeshComponent* SM = NewObject<UStaticMeshComponent>(this);
				SM->SetupAttachment(RootComponent);
				SM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				SM->SetGenerateOverlapEvents(false);
				SM->SetCanEverAffectNavigation(false);
				SM->bCastDynamicShadow = false;
				SM->RegisterComponent();
				CarComps.Add(SM);
				FCarVis CV; CV.Comp = SM;
				Free = CarPool.Add(CV);
			}
			FCarVis& CV = CarPool[Free];
			CV.Agent = i;
			A.CarVis = Free;
			if (CV.MeshIdx != DesiredMeshIdx)
			{
				CV.MeshIdx = DesiredMeshIdx;
				CV.Comp->SetStaticMesh(HdCarMeshes[DesiredMeshIdx]);
				CV.LastLightBits = 0xFFFFFFFFu;
			}
			CV.Comp->SetVisibility(true);
			A.NextGround = 0.f;
		}
		FCarVis& CV = CarPool[A.CarVis];
		A.NextGround -= Dt;
		if (A.NextGround <= 0.f)
		{
			A.NextGround = 0.2f + FMath::FRand() * 0.08f;
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, A.Pos + FVector(0, 0, 220.f), A.Pos - FVector(0, 0, 500.f), ECC_WorldStatic, Q))
			{
				A.GroundZ = Hit.ImpactPoint.Z;
				A.bGround = true;
			}
		}
		if (A.bGround) A.Pos.Z = FMath::FInterpTo(A.Pos.Z, A.GroundZ, Dt, 14.f);
		CV.Comp->SetWorldLocationAndRotation(A.Pos, FRotator(0.f, A.Yaw, 0.f));

		uint32 LightBits = (NightFactor > 0.18f) ? (CivCarBitsRunning | CivCarBitsHeadlights) : 0u;
		if (A.bBraking) LightBits |= CivCarBitsBrakes;
		if (LightBits != CV.LastLightBits)
		{
			CV.Comp->SetCustomPrimitiveDataFloat(0, PackCivCarCustomData(A.ColorSeed, LightBits));
			CV.LastLightBits = LightBits;
		}
	}

	// 3. Emanating real dual-spotlight headlight beams for the nearest cars at night
	UpdateCarHeadlights(Cam, NightFactor);
}

void ACoHCivilians::Tick(float Dt)
{
	Super::Tick(Dt);
	if (!bEnabled || Offsets.Num() == 0) return;
	Dt = FMath::Min(Dt, 0.1f);
	LoadsThisTick = 0;
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Cam = CameraLocation();
	if (Cam.X == FLT_MAX) return;
	WakeZones(Cam);
	if (Now >= NextStatus)
	{
		NextStatus = Now + 60.0;
		FString InZone = TEXT("none");
		if (const UCoHGameRules* GR = UCoHGameRules::Get(this))
			for (const auto& R : GR->ZoneRects) if (R.Value.IsInside(FVector2D(Cam))) { InZone = R.Key; break; }
		UE_LOG(LogTemp, Log, TEXT("CoH civilians: camera %s in zone %s, %d zones loaded, %d loading; %s"),
			*Cam.ToCompactString(), *InZone, Zones.Num(), Loading.Num(), *Command(FString()));
	}
	if (Now >= NextSpawn)
	{
		NextSpawn = Now + 1.0;
		for (int32 z = 0; z < Zones.Num(); ++z) if (Zones[z].bActive) Populate(z);
	}

	TArray<FVector> HeroLocs;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		if (It->Get() && It->Get()->GetPawn())
		{
			APawn* P = It->Get()->GetPawn();
			if (const UCoHPowerComponent* PC = UCoHPowerComponent::Of(P))
				if (PC->bUntouchable) continue; // GM Mode: invisible to civilians & traffic too!
			HeroLocs.Add(P->GetActorLocation());
		}

	for (FCoHCivAgent& A : Agents)
	{
		if (A.bDead) continue;
		if (A.bCar) StepCar(A, Dt, HeroLocs);
		else StepPerson(A, Dt, Now, HeroLocs);
	}
	Draw(Cam, Dt, Now);

	if (Agents.Num() > 64 && Agents.ContainsByPredicate([](const FCoHCivAgent& A) { return A.bDead; }))
	{
		TArray<FCoHCivAgent> Alive;
		Alive.Reserve(Agents.Num());
		for (FCoHCivAgent& A : Agents)
		{
			if (A.bDead) continue;
			if (Pool.IsValidIndex(A.Vis)) Pool[A.Vis].Agent = Alive.Num();
			if (CarPool.IsValidIndex(A.CarVis)) CarPool[A.CarVis].Agent = Alive.Num();
			Alive.Add(A);
		}
		Agents = MoveTemp(Alive);
	}
}

FString ACoHCivilians::Command(const FString& Arg)
{
	if (Arg.Equals(TEXT("off"), ESearchCase::IgnoreCase))
	{
		bEnabled = false;
		for (FCoHCivAgent& A : Agents) Remove(A);
		Agents.Reset();
		for (FCoHCivZone& Z : Zones) Z.bActive = false;
		ClearAllVisuals();
		return TEXT("Civilians & traffic off.");
	}
	if (Arg.Equals(TEXT("on"), ESearchCase::IgnoreCase)) { bEnabled = true; return TEXT("Civilians & traffic on."); }
	if (Arg.Equals(TEXT("metahuman"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("hd"), ESearchCase::IgnoreCase))
	{
		SetMetaHumanMode(true);
		return TEXT("Crowd/Traffic mode: MetaHuman HD (29 presets) + CitySampleVehicles.");
	}
	if (Arg.Equals(TEXT("classic"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("coh"), ESearchCase::IgnoreCase))
	{
		SetMetaHumanMode(false);
		return TEXT("Crowd/Traffic mode: Original CoH Civilians + CoH Vehicles.");
	}
	int32 People = 0, Cars = 0, Drawn = 0;
	for (const FCoHCivAgent& A : Agents)
		if (!A.bDead) { (A.bCar ? Cars : People)++; if (A.Vis != INDEX_NONE || A.CarVis != INDEX_NONE) ++Drawn; }
	FString Awake;
	for (const FCoHCivZone& Z : Zones) if (Z.bActive) Awake += (Awake.IsEmpty() ? TEXT("") : TEXT(", ")) + Z.Name;
	return FString::Printf(TEXT("Civilians %s (%s): %d people and %d vehicles (%d drawn) in %s."),
		bEnabled ? TEXT("on") : TEXT("off"),
		bUseMetaHumanCrowds ? TEXT("MetaHuman HD") : TEXT("Original CoH"),
		People, Cars, Drawn, Awake.IsEmpty() ? TEXT("no zone yet") : *Awake);
}

static FAutoConsoleCommandWithWorldAndArgs GCoHCrowdModeCmd(
	TEXT("coh.CrowdMode"),
	TEXT("Switch pedestrians & traffic between 'metahuman' (29 MetaHumans + CitySampleVehicles) and 'classic' (Original CoH)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() == 0) return;
		const bool bMh = Args[0].Equals(TEXT("metahuman"), ESearchCase::IgnoreCase) || Args[0].Equals(TEXT("hd"), ESearchCase::IgnoreCase);
		if (ACoHCivilians* Civ = ACoHCivilians::Get(World))
			Civ->SetMetaHumanMode(bMh);
		for (TActorIterator<ACoHLifeManager> It(World); It; ++It)
			It->bUseMetaHumanCrowds = bMh;
		UE_LOG(LogTemp, Log, TEXT("coh.CrowdMode -> %s"), bMh ? TEXT("metahuman") : TEXT("classic"));
	}));
