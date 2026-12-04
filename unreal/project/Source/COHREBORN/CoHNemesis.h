// Nemesis & Archvillain System for City of Heroes Reborn.
//
// Core Design (Robert's Rule):
//  1. Normal enemies do NOT randomly "get away" to become rivals.
//     A villain is ONLY flagged/promoted into a Rival/Nemesis when they DEFEAT the player.
//  2. AFTER being flagged as a Rival/Nemesis, when fought again and brought below ~24% HP
//     (on Stages 0..4 outside a Final Showdown), they execute faction-appropriate
//     interruptible Escape Routines (SmokeBombSprint, PortalWarp, JetpackLiftOff, SuperLeapEscape).
//     - Player can interrupt via Hold/Stun/Knockback or defeat them!
//     - If they escape: +1 Stage (up to 5 Supervillain), +2 Grudge, level up, adapt resistance
//       to the hero's last damage type, and persist to Saved/Heroes/<Hero>.rivals.json.
//  3. Stage 4/5 Nemeses open a Crimson Showdown Lair Door in the city that streams an
//     indoor mission map with faction guards and the Archvillain Nemesis boss encounter.
//  4. Persists in the exact JSON schema read by UCoHFrontend::Rivals() & SCoHTerminal's
//     NEMESIS FILE tab.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Widgets/SCompoundWidget.h"
#include "CoHPowers.h"
#include "CoHNemesis.generated.h"

class ACoHCombatEnemy;
class ACoHMissionMap;
class UStaticMeshComponent;
class UTextRenderComponent;
class UPointLightComponent;

UENUM(BlueprintType)
enum class ECoHEscapeMethod : uint8
{
	None = 0,
	SmokeBombSprint,
	PortalWarp,
	JetpackLiftOff,
	SuperLeapEscape
};

struct FCoHRivalHistoryItem
{
	FString Time;
	FString Event;
	FString Hero;
	FString Power;
};

struct FCoHRivalRecord
{
	FString Id;
	FString Name;
	FString Faction;
	FString VillainDef;
	FString Rank = TEXT("Boss");
	FString Status = TEXT("at large"); // "at large", "in Zigursky", "escaped", "defeated forever"
	bool bNemesis = false;
	int32 Level = 5;
	int32 Stage = 0;  // 0=Marked, 1=Rising, 2=Crew Boss, 3=Gang Legend, 4=Breakout, 5=Supervillain
	int32 Grudge = 4; // 0..10
	int32 Arrests = 0;
	FString AdaptedDamage; // e.g. "Fire", "Energy", "Smashing"
	ECoHEscapeMethod EscapeMethod = ECoHEscapeMethod::SmokeBombSprint;
	FString LastZone;
	double BreakoutReadyAt = 0.0;
	TArray<FCoHRivalHistoryItem> History;

	bool IsAtLarge() const
	{
		return Status.Equals(TEXT("at large"), ESearchCase::IgnoreCase)
			|| Status.Equals(TEXT("escaped"), ESearchCase::IgnoreCase);
	}
	bool IsInPrison() const
	{
		return Status.Contains(TEXT("Zigursky"), ESearchCase::IgnoreCase);
	}
	bool IsForeverDefeated() const
	{
		return Status.Contains(TEXT("forever"), ESearchCase::IgnoreCase);
	}
	static FString StageTitle(int32 InStage);
	static FString EscapeMethodLabel(ECoHEscapeMethod Method);
};

/** Persistent Nemesis/Rival tracking & comic-book alert state. */
UCLASS()
class COHREBORN_API UCoHNemesisSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	static UCoHNemesisSubsystem* Get(const UObject* WorldContext);

	FString RivalsFileForHero(const FString& HeroName) const;
	bool LoadRivals(const FString& HeroName, TArray<FCoHRivalRecord>& Out);
	bool SaveRivals(const FString& HeroName, const TArray<FCoHRivalRecord>& In);

	/** Highest-priority active (at large / escaped) rival for HeroName, or nullptr. */
	bool GetActiveRival(const FString& HeroName, FCoHRivalRecord& Out);
	/** Highest-priority Stage 4/5 active Nemesis ready for an indoor Showdown lair. */
	bool GetShowdownNemesis(const FString& HeroName, FCoHRivalRecord& Out);
	/** Finds a specific rival by Id for HeroName. */
	bool FindRivalById(const FString& HeroName, const FString& RivalId, FCoHRivalRecord& Out);

	/**
	 * ONLY way a normal villain becomes a flagged Rival/Nemesis: they defeated the hero!
	 * If Killer is already a Rival, promotes them and deepens their grudge.
	 * Returns true and populates OutRecord (+ bOutNewlyFlagged) when a rival was created or promoted.
	 */
	bool RecordHeroDefeatedBy(APawn* Hero, ACoHCombatEnemy* Killer, const FString& LastPowerUsed,
		ECoHDamage LastDamageType, FCoHRivalRecord& OutRecord, bool& bOutNewlyFlagged);

	/** Called ONLY when an already-flagged Rival/Nemesis successfully completes an escape routine. */
	bool RecordRivalEscaped(APawn* Hero, const FString& RivalId, ECoHEscapeMethod Method,
		ECoHDamage LastDamageTaken, const FString& LastPowerUsed, FCoHRivalRecord& OutRecord);

	/** Called when the hero defeats a Rival/Nemesis (street arrest vs final Showdown lair). */
	bool RecordRivalDefeated(APawn* Hero, const FString& RivalId, bool bWasShowdown, FCoHRivalRecord& OutRecord);

	/** Breaks an "in Zigursky" rival out of prison into Stage 4 Breakout Archvillain. */
	bool TriggerZigurskyBreakout(APawn* Hero, FCoHRivalRecord& OutRecord);

	/** Ensures a hero has a test rival (for `coh.NemesisAmbush` / `coh.NemesisShowdown` console commands). */
	bool EnsureRivalForPlaytest(APawn* Hero, int32 MinStage, FCoHRivalRecord& OutRecord);

	/** Shows a dramatic top-of-screen comic-book banner on the local HUD. */
	void PushAlert(const FString& Title, const FString& Body, FLinearColor AccentColor, float DurationSeconds = 6.5f);

	/** Current active alert banner (read by SCoHBossBar). */
	FString AlertTitle;
	FString AlertBody;
	FLinearColor AlertColor = FLinearColor(0.95f, 0.20f, 0.22f, 1.f);
	double AlertExpiresAt = 0.0;

	/** Helpers. */
	static FString HeroNameOf(const APawn* Hero);
	static FString GenerateSupervillainName(const FString& Faction, const FString& BaseName);
	static ECoHEscapeMethod PickEscapeMethodForFaction(const FString& Faction, ECoHEscapeMethod Avoid = ECoHEscapeMethod::None);
	static FString DamageTypeToName(ECoHDamage Type);
	static bool ParseDamageTypeName(const FString& Name, ECoHDamage& Out);
	static FString DamageTypeToAttrib(ECoHDamage Type);
	static FString RankForStage(int32 Stage);

private:
	TMap<FString, TArray<FCoHRivalRecord>> Cache;
};

/** Glowing Crimson Showdown Lair Door (or interior Exit door) for Stage 4/5 Nemeses. */
UCLASS()
class COHREBORN_API ACoHNemesisDoor : public AActor
{
	GENERATED_BODY()
public:
	ACoHNemesisDoor();

	UPROPERTY(ReplicatedUsing = OnRep_Door) FString RivalId;
	UPROPERTY(ReplicatedUsing = OnRep_Door) FString RivalName;
	UPROPERTY(ReplicatedUsing = OnRep_Door) FString Faction;
	UPROPERTY(ReplicatedUsing = OnRep_Door) FString OwnerHeroName;
	UPROPERTY(ReplicatedUsing = OnRep_Door) bool bIsExit = false;

	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Beam;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Ring;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UPointLightComponent> GlowLight;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Label;

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UFUNCTION() void OnRep_Door();
	void RefreshVisuals();
};

/** Host-side director that runs Nemesis street ambushes, Zigursky breakouts, and indoor Showdown lairs. */
UCLASS()
class COHREBORN_API ACoHNemesisDirector : public AActor
{
	GENERATED_BODY()
public:
	ACoHNemesisDirector();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;
	static ACoHNemesisDirector* Get(const UWorld* World);

	/** Spawns an immediate Rival/Nemesis ambush near Hero (returns spawned boss or nullptr). */
	ACoHCombatEnemy* SpawnNemesisAmbush(APawn* Hero, const FCoHRivalRecord& Record, float DistanceCm = 1800.f, bool bInShowdown = false);

	/** Places or moves a Crimson Showdown Lair Door near Hero for a Stage 4/5 Nemesis. */
	ACoHNemesisDoor* EnsureShowdownDoor(APawn* Hero, const FCoHRivalRecord& Record, float DistanceCm = 3200.f);

	/** Called when Hero presses E near an ACoHNemesisDoor. Returns true if handled. */
	bool TryInteractDoor(APawn* Hero);

	/** Enters the streamed indoor Nemesis Showdown lair. */
	bool EnterShowdown(APawn* Hero, ACoHNemesisDoor* Door);

	/** Exits an indoor Nemesis Showdown lair back to the city street. */
	bool ExitShowdown(APawn* Hero);

	/** Host helper: configures an ACoHCombatEnemy with Rival/Nemesis stats, adaptive resistance, and crimson aura. */
	void ApplyRivalTuning(ACoHCombatEnemy* Enemy, const FCoHRivalRecord& Record, int32 HeroLevel, bool bInShowdown);

	/** Spawns faction reinforcement guards around an enraged Archvillain/Nemesis (Phase 2). */
	void SpawnPhase2Reinforcements(ACoHCombatEnemy* Boss, APawn* TargetHero, int32 Count = 2);

private:
	struct FShowdownInstance
	{
		FString HeroName;
		FString RivalId;
		FCoHRivalRecord Record;
		TWeakObjectPtr<APawn> Hero;
		TWeakObjectPtr<ACoHNemesisDoor> StreetDoor;
		TWeakObjectPtr<ACoHNemesisDoor> ExitDoor;
		TWeakObjectPtr<ACoHMissionMap> MapActor;
		TWeakObjectPtr<ACoHCombatEnemy> Boss;
		TArray<TWeakObjectPtr<ACoHCombatEnemy>> Guards;
		FVector ReturnLoc = FVector::ZeroVector;
		FVector MapOrigin = FVector::ZeroVector;
		FString MapId;
		bool bLoading = false;
		bool bInside = false;
		double LoadStartedAt = 0.0;
		int32 Slot = 0;
	};

	TMap<FString, double> NextAmbushAt;
	TMap<FString, double> NextBreakoutCheckAt;
	TMap<FString, TWeakObjectPtr<ACoHNemesisDoor>> ActiveDoors;
	TArray<FShowdownInstance> Showdowns;
	int32 NextShowdownSlot = 0;

	bool FindGroundedSpot(const FVector& Near, float MinDist, float MaxDist, FVector& Out) const;
	ACoHCombatEnemy* SpawnFactionVillain(const FString& PreferredDef, const FString& Faction, int32 Level, const FVector& At, const FRotator& Rot) const;
	void TickShowdowns();
	void PopulateShowdown(FShowdownInstance& Inst);
};

/**
 * Top-of-screen comic-book Boss Health Bar + Escape Countdown + Dramatic Nemesis Alert Banner.
 * Mounted once per local viewport alongside the main CoH HUD.
 */
class COHREBORN_API SCoHBossBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHBossBar) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TWeakObjectPtr<APlayerController> PC;
	TWeakObjectPtr<ACoHCombatEnemy> TrackedBoss;
	float DisplayedPct = 1.f;

	TSharedPtr<class SBorder> BossContainer;
	TSharedPtr<class STextBlock> BossTagText;
	TSharedPtr<class STextBlock> BossNameText;
	TSharedPtr<class STextBlock> BossSubText;
	TSharedPtr<class STextBlock> BossHpText;
	TSharedPtr<class SBox> HpFillBox;
	TSharedPtr<class SBorder> EscapeBanner;
	TSharedPtr<class STextBlock> EscapeText;
	TSharedPtr<class SBox> EscapeFillBox;
	TSharedPtr<class SBorder> AlertBanner;
	TSharedPtr<class STextBlock> AlertTitleText;
	TSharedPtr<class STextBlock> AlertBodyText;

	ACoHCombatEnemy* FindRelevantBoss() const;
};
