#include "CoHHeroStage.h"

#include "Camera/CameraComponent.h"
#include "CoHCustomMeshLoader.h"
#include "CoHHeroCharacter.h"
#include "CoHPowers.h"
#include "Components/CapsuleComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WindDirectionalSourceComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	const FVector StageHeroLook(0.f, 0.f, 100.f);   // the camera aims at the hero's chest
	constexpr int32 NumStageSearchlights = 2;

	template <class T>
	T* StageMovable(T* C)
	{
		C->SetMobility(EComponentMobility::Movable);
		return C;
	}

	void StageTint(UStaticMeshComponent* Mesh, const FLinearColor& Col)
	{
		// /Engine/BasicShapes/BasicShapeMaterial has a "Color" parameter
		if (UMaterialInstanceDynamic* M = Mesh->CreateDynamicMaterialInstance(0)) M->SetVectorParameterValue(TEXT("Color"), Col);
	}
}

ACoHHeroStage::ACoHHeroStage()
{
	PrimaryActorTick.bCanEverTick = true;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneMesh(TEXT("/Engine/BasicShapes/Plane.Plane"));

	Root = StageMovable(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	SetRootComponent(Root);

	// dark polished floor, the pedestal (top at the actor's origin) and a holo ring around it
	Floor = StageMovable(CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Floor")));
	Floor->SetupAttachment(Root);
	Floor->SetStaticMesh(PlaneMesh.Object);
	Floor->SetRelativeLocation(FVector(0.f, 0.f, -30.f));
	Floor->SetRelativeScale3D(FVector(80.f, 80.f, 1.f));

	Pedestal = StageMovable(CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Pedestal")));
	Pedestal->SetupAttachment(Root);
	Pedestal->SetStaticMesh(CylinderMesh.Object);
	Pedestal->SetRelativeLocation(FVector(0.f, 0.f, -15.f));
	Pedestal->SetRelativeScale3D(FVector(2.4f, 2.4f, .3f));

	Ring = StageMovable(CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Ring")));
	Ring->SetupAttachment(Root);
	Ring->SetStaticMesh(CylinderMesh.Object);
	Ring->SetRelativeLocation(FVector(0.f, 0.f, -28.f));
	Ring->SetRelativeScale3D(FVector(2.8f, 2.8f, .04f));
	Ring->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	Camera = StageMovable(CreateDefaultSubobject<UCameraComponent>(TEXT("Camera")));
	Camera->SetupAttachment(Root);

	// key: warm, high and to the camera's left; rim: CoH blue from behind; fill: soft blue
	Key = StageMovable(CreateDefaultSubobject<USpotLightComponent>(TEXT("Key")));
	Key->SetupAttachment(Root);
	Key->SetRelativeLocation(FVector(320.f, 260.f, 380.f));
	Key->SetLightColor(FLinearColor(1.f, .9f, .78f));
	Key->SetOuterConeAngle(28.f);
	Key->SetInnerConeAngle(16.f);

	Rim = StageMovable(CreateDefaultSubobject<USpotLightComponent>(TEXT("Rim")));
	Rim->SetupAttachment(Root);
	Rim->SetRelativeLocation(FVector(-300.f, -170.f, 320.f));
	Rim->SetLightColor(FLinearColor(.2f, .6f, 1.f));
	Rim->SetOuterConeAngle(30.f);
	Rim->SetInnerConeAngle(18.f);

	Fill = StageMovable(CreateDefaultSubobject<UPointLightComponent>(TEXT("Fill")));
	Fill->SetupAttachment(Root);
	Fill->SetRelativeLocation(FVector(260.f, -260.f, 120.f));
	Fill->SetLightColor(FLinearColor(.45f, .6f, 1.f));
	Fill->SetAttenuationRadius(900.f);

	// the holo ring's glow on the hero's feet
	Under = StageMovable(CreateDefaultSubobject<UPointLightComponent>(TEXT("Under")));
	Under->SetupAttachment(Root);
	Under->SetRelativeLocation(FVector(110.f, 0.f, 8.f));
	Under->SetLightColor(FLinearColor(.25f, .7f, 1.f));
	Under->SetAttenuationRadius(260.f);
	Under->SetCastShadows(false);

	// two searchlights far behind, sweeping the haze like the HQ's
	for (int32 i = 0; i < NumStageSearchlights; ++i)
	{
		USpotLightComponent* S = StageMovable(CreateDefaultSubobject<USpotLightComponent>(*FString::Printf(TEXT("Searchlight%d"), i)));
		S->SetupAttachment(Root);
		S->SetRelativeLocation(FVector(-1100.f, i == 0 ? 520.f : -640.f, -20.f));
		S->SetLightColor(i == 0 ? FLinearColor(1.f, .85f, .5f) : FLinearColor(.5f, .75f, 1.f));
		S->SetOuterConeAngle(3.5f);
		S->SetInnerConeAngle(1.5f);
		S->SetAttenuationRadius(6000.f);
		S->SetVolumetricScatteringIntensity(6.f);
		S->SetCastShadows(false);
		Searchlights.Add(S);
	}

	Fog = StageMovable(CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("Haze")));
	Fog->SetupAttachment(Root);
	Fog->SetRelativeLocation(FVector(0.f, 0.f, -30.f));
	Fog->SetFogDensity(.02f);
	Fog->SetFogInscatteringColor(FLinearColor(.01f, .02f, .05f));
	Fog->SetVolumetricFog(true);
	Fog->SetVolumetricFogScatteringDistribution(.6f);

	// directional wind source for live Chaos Cloth capes/coats/hair testing on the pedestal
	Wind = StageMovable(CreateDefaultSubobject<UWindDirectionalSourceComponent>(TEXT("StageWind")));
	Wind->SetupAttachment(Root);
	Wind->SetRelativeLocation(FVector(180.f, -120.f, 140.f));
	Wind->SetRelativeRotation(FRotator(0.f, 155.f, 0.f));
	Wind->Strength = 0.f;
	Wind->Speed = 0.f;
	Wind->MinGustAmount = 0.f;
	Wind->MaxGustAmount = 0.f;
}

void ACoHHeroStage::Build()
{
	StageTint(Floor, FLinearColor(.012f, .018f, .03f));
	StageTint(Pedestal, FLinearColor(.05f, .07f, .1f));
	StageTint(Ring, FLinearColor(.2f, .65f, 1.f));

	Key->SetIntensityUnits(ELightUnits::Candelas);   Key->SetIntensity(KeyCandela);
	Rim->SetIntensityUnits(ELightUnits::Candelas);   Rim->SetIntensity(RimCandela);
	Fill->SetIntensityUnits(ELightUnits::Candelas);  Fill->SetIntensity(FillCandela);
	Under->SetIntensityUnits(ELightUnits::Candelas); Under->SetIntensity(FillCandela * .6f);
	for (USpotLightComponent* S : Searchlights) { S->SetIntensityUnits(ELightUnits::Candelas); S->SetIntensity(SearchlightCandela); }

	// point the stage lights at the hero
	const FVector Chest = StageHeroLook;
	Key->SetRelativeRotation((Chest - Key->GetRelativeLocation()).Rotation());
	Rim->SetRelativeRotation((Chest - Rim->GetRelativeLocation()).Rotation());

	// camera in front (+X), looking back at the hero
	const FVector CamAt(CameraDistance, 0.f, 120.f);
	Camera->SetRelativeLocation(CamAt);
	Camera->SetRelativeRotation((StageHeroLook - CamAt).Rotation());
	Camera->SetFieldOfView(CameraFOV);
	FPostProcessSettings& PP = Camera->PostProcessSettings;
	// one fixed exposure: auto exposure would pump in a room this dark
	PP.bOverride_AutoExposureMinBrightness = PP.bOverride_AutoExposureMaxBrightness = true;
	PP.AutoExposureMinBrightness = PP.AutoExposureMaxBrightness = ExposureEV;
	PP.bOverride_VignetteIntensity = true;  PP.VignetteIntensity = .55f;
	PP.bOverride_BloomIntensity = true;     PP.BloomIntensity = 1.2f;
	Camera->PostProcessBlendWeight = 1.f;
}

void ACoHHeroStage::BeginPlay()
{
	Super::BeginPlay();
	Build();
	SetLightingPreset(LightingPreset);
	SetWindPreset(WindPreset);
}

void ACoHHeroStage::ShowHero(const FString& HeroFile)
{
	if (bShownOnce && Shown == HeroFile && StageHero) return;
	bShownOnce = true;
	Shown = HeroFile;
	if (StageHero) { StageHero->Destroy(); StageHero = nullptr; }
	UWorld* World = GetWorld();
	if (!World) return;

	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const float Half = GetDefault<ACoHHeroCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FTransform At(FRotator(0.f, RestYaw + Yaw, 0.f), GetActorLocation() + FVector(0.f, 0.f, Half));
	StageHero = World->SpawnActor<ACoHHeroCharacter>(ACoHHeroCharacter::StaticClass(), At, SP);
	if (!StageHero) return;
	StageHero->ShowcaseHero(HeroFile);
	PowerFaceTime = 0.f;
}

void ACoHHeroStage::Turn(float Degrees)
{
	Yaw = FRotator::NormalizeAxis(Yaw + Degrees);
	PowerFaceTime = 0.f;
}

void ACoHHeroStage::ResetTurn()
{
	Yaw = 0.f;
	PowerFaceTime = 0.f;
}

void ACoHHeroStage::SetCameraFocus(bool bFaceCloseUp)
{
	SetCameraPreset(bFaceCloseUp ? 1 : 0);
}

void ACoHHeroStage::SetCameraPreset(int32 InPreset)
{
	CameraPreset = FMath::Clamp(InPreset, 0, 4);
	CameraZoomOffset = 0.f;
}

void ACoHHeroStage::ZoomCamera(float WheelDelta)
{
	// Wheel up = closer (-dist), wheel down = farther (+dist)
	CameraZoomOffset = FMath::Clamp(CameraZoomOffset - WheelDelta * 36.f, -220.f, 260.f);
}

void ACoHHeroStage::SetLightingPreset(int32 InPreset)
{
	LightingPreset = FMath::Clamp(InPreset, 0, 2);
	if (!Key || !Rim || !Fill || !Under || !Camera) return;
	FPostProcessSettings& PP = Camera->PostProcessSettings;
	if (LightingPreset == 1)
	{
		// Daylight Studio: clean neutral white lighting for accurate skin & texture color matching
		Key->SetLightColor(FLinearColor(1.f, 0.98f, 0.95f));
		Key->SetIntensity(KeyCandela * 1.85f);
		Rim->SetLightColor(FLinearColor(0.88f, 0.94f, 1.f));
		Rim->SetIntensity(RimCandela * 1.15f);
		Fill->SetLightColor(FLinearColor(0.95f, 0.97f, 1.f));
		Fill->SetIntensity(FillCandela * 3.8f);
		Under->SetIntensity(FillCandela * 1.2f);
		if (Fog) Fog->SetFogDensity(0.004f);
		PP.AutoExposureMinBrightness = PP.AutoExposureMaxBrightness = ExposureEV - 0.55f;
	}
	else if (LightingPreset == 2)
	{
		// Dark Glow: dramatic silhouette spotlight to inspect emissive glow & rim edges
		Key->SetLightColor(FLinearColor(0.75f, 0.85f, 1.f));
		Key->SetIntensity(KeyCandela * 0.45f);
		Rim->SetLightColor(FLinearColor(0.25f, 0.72f, 1.f));
		Rim->SetIntensity(RimCandela * 1.8f);
		Fill->SetLightColor(FLinearColor(0.18f, 0.30f, 0.60f));
		Fill->SetIntensity(FillCandela * 0.35f);
		Under->SetIntensity(FillCandela * 1.4f);
		if (Fog) Fog->SetFogDensity(0.025f);
		PP.AutoExposureMinBrightness = PP.AutoExposureMaxBrightness = ExposureEV + 0.35f;
	}
	else
	{
		// HQ Briefing (default)
		Key->SetLightColor(FLinearColor(1.f, .9f, .78f));
		Key->SetIntensity(KeyCandela);
		Rim->SetLightColor(FLinearColor(.2f, .6f, 1.f));
		Rim->SetIntensity(RimCandela);
		Fill->SetLightColor(FLinearColor(.45f, .6f, 1.f));
		Fill->SetIntensity(FillCandela);
		Under->SetIntensity(FillCandela * .6f);
		if (Fog) Fog->SetFogDensity(.02f);
		PP.AutoExposureMinBrightness = PP.AutoExposureMaxBrightness = ExposureEV;
	}
}

void ACoHHeroStage::SetWindPreset(int32 InPreset)
{
	WindPreset = FMath::Clamp(InPreset, 0, 2);
	if (Wind)
	{
		if (WindPreset == 0)
		{
			Wind->Strength = 0.f;
			Wind->Speed = 0.f;
			Wind->MinGustAmount = 0.f;
			Wind->MaxGustAmount = 0.f;
		}
		else if (WindPreset == 1)
		{
			Wind->Strength = 1.6f;
			Wind->Speed = 1.5f;
			Wind->MinGustAmount = 0.4f;
			Wind->MaxGustAmount = 1.2f;
		}
		else
		{
			Wind->Strength = 4.5f;
			Wind->Speed = 3.2f;
			Wind->MinGustAmount = 1.2f;
			Wind->MaxGustAmount = 2.8f;
		}
		Wind->MarkRenderStateDirty();
	}
	// Drive runtime Verlet/wave cloth simulation on imported custom capes/coats/scarves too!
	const FVector WindDir = FVector(-0.85f, 0.45f, 0.12f).GetSafeNormal();
	if (WindPreset == 0)
		UCoHRuntimeClothComponent::SetStageWind(FVector::ZeroVector, 0.f);
	else if (WindPreset == 1)
		UCoHRuntimeClothComponent::SetStageWind(WindDir * 420.f, 0.85f);
	else
		UCoHRuntimeClothComponent::SetStageWind(WindDir * 1150.f, 2.2f);
}

void ACoHHeroStage::PlayPower(FName Power)
{
	if (!StageHero || !StageHero->Powers) return;
	// side-on, facing screen right, so the effect crosses the view instead of the camera
	PowerFaceTime = 5.f;
	StageHero->SetActorRotation(FRotator(0.f, -90.f, 0.f));
	StageHero->Powers->PreviewPower(Power);
}

void ACoHHeroStage::PlayTestAnim(FName AnimKey)
{
	if (!StageHero) return;
	if (AnimKey == TEXT("Reset"))
	{
		ResetPose();
		return;
	}
	PowerFaceTime = 0.f;
	StageHero->PlayShowcaseAnim(AnimKey);
}

void ACoHHeroStage::ResetPose()
{
	ResetTurn();
	if (StageHero) StageHero->ResetShowcasePose();
}

void ACoHHeroStage::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Time += DeltaSeconds;

	// smooth pedestal camera presets (Full / Face / Torso / Legs) + mouse-wheel zoom!
	if (Camera)
	{
		float ScaleZ = 1.f;
		bool bIsHuge = false;
		bool bIsFem = false;
		if (StageHero)
		{
			if (const USkeletalMeshComponent* M = StageHero->GetMesh())
			{
				ScaleZ = FMath::Clamp(M->GetRelativeScale3D().Z, 0.8f, 1.35f);
			}
			bIsHuge = StageHero->CoHBodyType.Equals(TEXT("huge"), ESearchCase::IgnoreCase);
			bIsFem = StageHero->CoHBodyType.Equals(TEXT("fem"), ESearchCase::IgnoreCase);
		}
		float BaseDist = (CameraDistance + (bIsHuge ? 85.f : 0.f)) * FMath::Max(1.f, ScaleZ);
		float LookZ = (bIsHuge ? 112.f : (bIsFem ? 92.f : 102.f)) * ScaleZ;
		float CamZOff = 20.f;
		if (CameraPreset == 1) // Face / Head
		{
			BaseDist = (bIsHuge ? 215.f : (bIsFem ? 165.f : 185.f)) * ScaleZ;
			LookZ = (bIsHuge ? 174.f : (bIsFem ? 150.f : 168.f)) * ScaleZ;
			CamZOff = 6.f;
		}
		else if (CameraPreset == 2) // Torso / Hands / Belt
		{
			BaseDist = (bIsHuge ? 320.f : (bIsFem ? 265.f : 285.f)) * ScaleZ;
			LookZ = (bIsHuge ? 132.f : (bIsFem ? 114.f : 124.f)) * ScaleZ;
			CamZOff = 10.f;
		}
		else if (CameraPreset == 3) // Legs / Boots
		{
			BaseDist = (bIsHuge ? 320.f : (bIsFem ? 275.f : 295.f)) * ScaleZ;
			LookZ = (bIsHuge ? 54.f : (bIsFem ? 46.f : 50.f)) * ScaleZ;
			CamZOff = 12.f;
		}
		else if (CameraPreset == 4) // Back / Cape
		{
			BaseDist = (CameraDistance * 0.88f + (bIsHuge ? 75.f : 0.f)) * FMath::Max(1.f, ScaleZ);
			LookZ = (bIsHuge ? 116.f : (bIsFem ? 96.f : 106.f)) * ScaleZ;
			CamZOff = 16.f;
		}
		const float FinalDist = FMath::Clamp(BaseDist + CameraZoomOffset, 105.f, 920.f);
		const FVector WantLoc((CameraPreset == 4 ? -FinalDist : FinalDist), 0.f, LookZ + CamZOff);
		const FVector LookAt(0.f, 0.f, LookZ);
		const FRotator WantRot = (LookAt - WantLoc).Rotation();
		Camera->SetRelativeLocation(FMath::VInterpTo(Camera->GetRelativeLocation(), WantLoc, DeltaSeconds, 7.f));
		Camera->SetRelativeRotation(FMath::RInterpTo(Camera->GetRelativeRotation(), WantRot, DeltaSeconds, 7.f));
	}

	// searchlights: slow crossing sweeps
	for (int32 i = 0; i < Searchlights.Num(); ++i)
	{
		const float Period = i == 0 ? 11.f : 14.f;
		const float Swing = FMath::Sin((Time + i * 3.f) * UE_TWO_PI / Period);
		Searchlights[i]->SetRelativeRotation(FRotator(62.f + 8.f * FMath::Cos(Time * .3f + i), (i == 0 ? -20.f : 20.f) + Swing * 26.f, 0.f));
	}

	// the hero eases back to the camera after a power, else follows the drag
	if (StageHero)
	{
		if (PowerFaceTime > 0.f) { PowerFaceTime -= DeltaSeconds; return; }
		const FRotator Want(0.f, RestYaw + Yaw, 0.f);
		StageHero->SetActorRotation(FMath::RInterpTo(StageHero->GetActorRotation(), Want, DeltaSeconds, 8.f));
	}
}

void ACoHHeroStage::EndPlay(const EEndPlayReason::Type Reason)
{
	UCoHRuntimeClothComponent::SetStageWind(FVector::ZeroVector, 0.f);
	if (StageHero) { StageHero->Destroy(); StageHero = nullptr; }
	Super::EndPlay(Reason);
}
