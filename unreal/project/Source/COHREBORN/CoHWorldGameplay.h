// Paragon City World Gameplay Systems:
//  - CoHWorldAudio        : Non-blocking authentic CoH SFX cues (LevelUp, NemesisSting, EscapeAlarm, ZoneEnter, Teleport, GateWarp)
//  - ACoHTrainerNPC       : Iconic interactable Hero Trainers (Ms. Liberty, Back Alley Brawler, Blue Steel, Positron, Synapse, Sister Psyche...)
//  - ACoHTrainerManager   : Auto-places Trainers across L_ParagonCity and matching standalone zones
//  - SCoHTrainerDialog    : Classic Slate Hero Trainer modal (Train Level, Respec Powers, XP/Debt, Nemesis Brief)
//  - ACoHZoneGate         : Glowing Hero Corps War Wall Zone Gate beacon & portal trigger
//  - ACoHZoneGateManager  : Auto-spawns War Wall Zone Gates from Content/CoH/Data/zone_encounters/zone_offsets.json
//  - SCoHZoneBanner       : Classic gold/cobalt Zone Entry Banner when crossing into any Paragon City zone
//  - SCoHDefeatModal      : Classic Defeat / Hospital Modal (Killer + Nemesis alert, Awaken inspiration, Return to Hospital)
//  - SCoHPetBar           : Mastermind Pet Command Bar (Attack/Follow/Stay + Aggressive/Defensive/Passive)
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Widgets/SCompoundWidget.h"
#include "CoHWorldGameplay.generated.h"

class ACoHHeroCharacter;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UPointLightComponent;

enum class ECoHAudioCue : uint8
{
	LevelUp,
	NemesisSting,
	EscapeAlarm,
	ZoneEnter,
	Teleport,
	GateWarp
};

namespace CoHWorldAudio
{
	/** Plays a lightweight 2D/3D CoH audio cue safely (no-op on dedicated servers or missing assets). */
	COHREBORN_API void PlayCue(const UObject* WorldContext, ECoHAudioCue Cue);
}

/** Iconic Paragon City Hero Trainer standing in the world (press E to train or respec). */
UCLASS()
class COHREBORN_API ACoHTrainerNPC : public AActor
{
	GENERATED_BODY()
public:
	ACoHTrainerNPC();

	UPROPERTY(ReplicatedUsing = OnRep_Trainer) FString TrainerName = TEXT("Ms. Liberty");
	UPROPERTY(ReplicatedUsing = OnRep_Trainer) FString Title = TEXT("Hero Trainer");
	UPROPERTY(ReplicatedUsing = OnRep_Trainer) FString ZoneName = TEXT("Atlas Park");
	UPROPERTY(ReplicatedUsing = OnRep_Trainer) FString Greeting = TEXT("Ready to push your powers further, hero?");
	UPROPERTY(ReplicatedUsing = OnRep_Trainer) FString ModelHint = TEXT("fem");

	UPROPERTY(VisibleAnywhere) TObjectPtr<USkeletalMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Pedestal;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UPointLightComponent> AuraLight;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Label;

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UFUNCTION() void OnRep_Trainer();
	void ApplyVisuals();
};

/** Host actor that spawns iconic Hero Trainers on L_ParagonCity and matching standalone zones. */
UCLASS()
class COHREBORN_API ACoHTrainerManager : public AActor
{
	GENERATED_BODY()
public:
	ACoHTrainerManager();
	virtual void BeginPlay() override;
	static ACoHTrainerManager* Get(const UWorld* World);
	/** Finds the nearest trainer within MaxDistCm of Pos, or nullptr. */
	static ACoHTrainerNPC* FindNearestTrainer(const UWorld* World, const FVector& Pos, float MaxDistCm = 420.f);
};

/** Glowing Hero Corps War Wall Zone Gate connecting Paragon City zones seamlessly. */
UCLASS()
class COHREBORN_API ACoHZoneGate : public AActor
{
	GENERATED_BODY()
public:
	ACoHZoneGate();

	UPROPERTY(ReplicatedUsing = OnRep_Gate) FString SourceZoneId;
	UPROPERTY(ReplicatedUsing = OnRep_Gate) FString DestZoneId;
	UPROPERTY(ReplicatedUsing = OnRep_Gate) FString DestZoneName;
	UPROPERTY(ReplicatedUsing = OnRep_Gate) FString DestMapPath;
	UPROPERTY(ReplicatedUsing = OnRep_Gate) FString GateTag;
	UPROPERTY(Replicated) FVector DestWorldLocation = FVector::ZeroVector;
	UPROPERTY(Replicated) float DestYaw = 0.f;
	UPROPERTY(Replicated) bool bSeamlessTeleport = true;

	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> LeftPillar;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> RightPillar;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> PortalDisc;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UPointLightComponent> PortalLight;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Label;

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UFUNCTION() void OnRep_Gate();
	void RefreshVisuals();

private:
	double LastCheckAt = 0.0;
};

/** Host actor that reads Content/CoH/Data/zone_encounters/zone_offsets.json and spawns War Wall Zone Gates. */
UCLASS()
class COHREBORN_API ACoHZoneGateManager : public AActor
{
	GENERATED_BODY()
public:
	ACoHZoneGateManager();
	virtual void BeginPlay() override;
	static ACoHZoneGateManager* Get(const UWorld* World);
	static bool CanUseGate(const APawn* Hero, double Now);
	static void MarkGateUsed(const APawn* Hero, double Now);

private:
	static TMap<TWeakObjectPtr<const APawn>, double> HeroGateCooldowns;
};

/** Slate Trainer Modal opened by pressing E near any ACoHTrainerNPC. */
class COHREBORN_API SCoHTrainerDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHTrainerDialog) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
		SLATE_ARGUMENT(TWeakObjectPtr<ACoHTrainerNPC>, Trainer)
		SLATE_EVENT(FSimpleDelegate, OnClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<APlayerController> PC;
	TWeakObjectPtr<ACoHTrainerNPC> TrainerActor;
	FSimpleDelegate OnCloseDelegate;
	TSharedPtr<class STextBlock> StatusText;

	FReply OnTrainClicked();
	FReply OnRespecClicked();
	FReply OnPowersClicked();
	FReply OnCloseClicked();
	void RefreshStatus();
};

/** Classic Paragon City Zone Entry Banner (auto-detects zone crossings on L_ParagonCity & standalone maps). */
class COHREBORN_API SCoHZoneBanner : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHZoneBanner) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Forces the banner to display a specific zone right away (e.g. right after War Wall Gate warp). */
	static void AnnounceZone(const FString& ZoneId);

private:
	TWeakObjectPtr<APlayerController> PC;
	FString LastZoneId;
	double BannerShownAt = -100.0;
	double NextZoneCheckAt = 0.0;
	TSharedPtr<class SBorder> BannerBorder;
	TSharedPtr<class STextBlock> ZoneTitleText;
	TSharedPtr<class STextBlock> ZoneSubText;

	static FString PendingZoneAnnounce;
	static void LookupZoneMeta(const FString& ZoneId, FString& OutDisplay, FString& OutThreat);
};

/** Classic CoH Defeat / Hospital Modal (shows Killer, Nemesis Flag Alert, XP Debt, Awaken & Return to Hospital). */
class COHREBORN_API SCoHDefeatModal : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHDefeatModal) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TWeakObjectPtr<APlayerController> PC;
	bool bWasDowned = false;
	TSharedPtr<class SBorder> RootOverlay;
	TSharedPtr<class STextBlock> KillerText;
	TSharedPtr<class STextBlock> NemesisAlertText;
	TSharedPtr<class STextBlock> DebtText;
	TSharedPtr<class SButton> AwakenButton;

	int32 FindAwakenInspirationSlot() const;
	FReply OnAwakenClicked();
	FReply OnHospitalClicked();
};

/** Compact Mastermind Pet Command Bar (auto-shows whenever hero owns active mobile pets). */
class COHREBORN_API SCoHPetBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHPetBar) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TWeakObjectPtr<APlayerController> PC;
	uint8 ActiveCmd = 0;
	uint8 ActiveStance = 0;
	double NextScanAt = 0.0;
	TSharedPtr<class SBorder> BarBorder;
	TSharedPtr<class STextBlock> PetHeaderText;

	FReply SendCommand(uint8 Cmd, bool bChangeCmd, uint8 Stance, bool bChangeStance);
};
