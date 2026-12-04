#include "CoHStationLamp.h"
#include "CoHPerformance.h"

#include "Components/SceneComponent.h"
#include "Components/SpotLightComponent.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"

ACoHStationLamp::ACoHStationLamp()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;   // only needed for the night switch
	PrimaryActorTick.TickInterval = 0.25f;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Light = CreateDefaultSubobject<USpotLightComponent>(TEXT("Light"));
	Light->SetupAttachment(Root);
	Light->SetRelativeRotation(FRotator(-90.f, 0.f, 0.f));   // a spot points along X: straight down
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetIntensityUnits(ELightUnits::Candelas);
}

void ACoHStationLamp::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ApplyStatic();
	LastNightFactor = -1.f;
	ApplyNight(1.f);
}

void ACoHStationLamp::BeginPlay()
{
	Super::BeginPlay();
	const bool bNight = bOnlyAtNight && NightCollection;
	SetActorTickEnabled(bNight);
	ApplyStatic();
	LastNightFactor = -1.f;
	ApplyNight(bNight ? 0.f : 1.f);
}

void ACoHStationLamp::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bOnlyAtNight && NightCollection)
	{
		const float NightFactor = FMath::Clamp(UKismetMaterialLibrary::GetScalarParameterValue(this, NightCollection, TEXT("Night")), 0.f, 1.f);
		if (LastNightFactor >= 0.f && FMath::IsNearlyEqual(NightFactor, LastNightFactor, 0.005f))
		{
			return;
		}
		ApplyNight(NightFactor);
	}
}

void ACoHStationLamp::ApplyStatic()
{
	if (!Light)
	{
		return;
	}
	Light->SetLightColor(Color);
	Light->SetInnerConeAngle(FMath::Min(InnerCone, OuterCone - 1.f));
	Light->SetOuterConeAngle(OuterCone);
	Light->SetAttenuationRadius(Radius);
	Light->SetSourceRadius(SourceRadius);
	Light->SetCastShadows(bCastShadows);
	Light->SetVolumetricScatteringIntensity(ShaftStrength);
}

void ACoHStationLamp::ApplyNight(float NightFactor)
{
	if (!Light)
	{
		return;
	}
	LastNightFactor = NightFactor;
	Light->SetIntensity(Intensity * NightFactor);
	const bool bAllowed = (GetWorld() && GetWorld()->IsGameWorld()) ? (UCoHPerformance::LampLevel() > 0) : true;
	const bool bWantVis = (NightFactor > 0.01f) && bAllowed;
	if (Light->IsVisible() != bWantVis)
	{
		Light->SetVisibility(bWantVis);
	}
}
