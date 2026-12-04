#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/Actor.h"
#include "CoHPowers.h"
#include "CoHCombat.generated.h"

UENUM(BlueprintType)
enum class ECoHPetCommand : uint8 { Follow = 0, Stay = 1, Attack = 2 };
UENUM(BlueprintType)
enum class ECoHPetStance : uint8 { Aggressive = 0, Defensive = 1, Passive = 2 };
class UAnimSequence;
class USkeletalMesh;
class AAIController;
class UCoHPowerComponent;
class UCoHActiveRagdoll;
UENUM(BlueprintType)
enum class ECoHEnemyState : uint8 { Idle, Chase, Attack, Hit, ReturnHome, Dead };
/** What a villain looks like, sent from the host so every player sees the
 *  same model and clips (the host picks them: a random costume, the catalog). */
USTRUCT()
struct FCoHEnemyLook
{
 GENERATED_BODY()
 UPROPERTY() TObjectPtr<USkeletalMesh> Mesh;
 /** Kit villains run the CoH body anim (power moves); others play single clips. */
 UPROPERTY() bool bBodyAnim = false;
 UPROPERTY() float MeshYaw = 180.f;
 UPROPERTY() FVector MeshScale = FVector::OneVector;
 UPROPERTY() TObjectPtr<UAnimSequence> Idle;
 UPROPERTY() TObjectPtr<UAnimSequence> Run;
 UPROPERTY() TObjectPtr<UAnimSequence> Attack;
 UPROPERTY() TObjectPtr<UAnimSequence> Hit;
 UPROPERTY() TObjectPtr<UAnimSequence> Death;
};
/** Runtime combat pawn. Original encounter actors remain editable layout previews. */
UCLASS()
class COHREBORN_API ACoHCombatEnemy : public ACharacter
{
 GENERATED_BODY()
 friend class ACoHEnemySpawner;
public:
 ACoHCombatEnemy();
 void InitializeFromPreview(AActor* Preview, const TMap<FString,FString>& Clips);
 virtual void BeginPlay() override;
 virtual void Tick(float DeltaSeconds) override;
 /** Every PC: the effects the villain always wears (FCoHKitVillain::BodyFx), near the player only. */
 void UpdateBodyFx();
 TArray<TWeakObjectPtr<class ACoHFxRunner>> BodyFxRuns;
 double NextBodyFxCheck = 0;
 virtual float TakeDamage(float Damage, const FDamageEvent& Event, AController* EventInstigator, AActor* Causer) override;
 /** Replicated: each player's PC plays the state's clip itself. */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing=OnRep_State, Category="CoH|Combat") ECoHEnemyState State = ECoHEnemyState::Idle;
 virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") float Health = 100.f;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") float AggroRange = 1500.f;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") float LeashRange = 2400.f;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") float AttackRange = 160.f;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") float AttackDamage = 8.f;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") float AttackCooldown = 1.6f;
 UFUNCTION(BlueprintCallable, Category="CoH|Combat")
 void LaunchRagdoll(FVector LaunchVelocity);
 UFUNCTION(BlueprintCallable, Category="CoH|Combat")
 static bool EnsureRagdollPhysics(USkeletalMesh* BodyMesh);
 bool IsDead() const { return State == ECoHEnemyState::Dead; }
 FVector Home;
 /** Health, defence and powers come from the original critter class tables. */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") TObjectPtr<UCoHPowerComponent> Powers;
 /** Rigid bodies with muscles: flinches, knocks, defeat and get-up (CoHActiveRagdoll.h). */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") TObjectPtr<UCoHActiveRagdoll> Ragdoll;
 /** Set up from the enemy catalog (mesh + idle/run/attack/hit/death clips). */
 void InitializeFromCatalog(const TMap<FString,FString>& Entry, const FString& Faction, const FString& RankClass, int32 InLevel);
 /** Set up from the original enemy kit (kit.json): the villain's model from
  *  /Game/CoH/Enemies/<costume> with a clip per move, its powers' own move
  *  chains and its idle behavior. False: the model is not imported. */
 bool InitializeFromKit(const FString& VillainName, int32 InLevel);
 /** Plays a power's original moves (kit villains); false: none. */
 bool PlayPowerMoves(FName Power);
 /** Plays a looping (or held) clip: through the CoH body anim, else single node. */
 void PlayClip(UAnimSequence* Clip, bool bLoop, float Rate = 1.f);
 class UCoHBodyAnim* BodyAnim() const;
 /** The encounter's idle behavior (AI_InActive, e.g. <<PL_SprayPaint>>): its
  *  moves loop while the villain is idle, and it holds its spot. */
 void SetEncounterIdle(const FString& Behavior);
 /** Pets (the original kEntCreate mods: Fire Imps, Phantasm, Mastermind henchmen, patron
  *  pets, and the invisible pseudo-pets behind Rain of Fire, Ice Slick, Caltrops...).
  *  A pet fights on its owner's side and its damage counts as the owner's. */
 TWeakObjectPtr<AActor> PetOwner;
 FName PetPower;
 bool bPet = false, bStationaryPet = false;
 ECoHPetCommand PetCommand = ECoHPetCommand::Follow;
 ECoHPetStance PetStance = ECoHPetStance::Aggressive;
 TWeakObjectPtr<APawn> PetCommandTarget;
 FVector PetStaySpot = FVector::ZeroVector;
 /** Host: command all active pets owned by Owner. */
 static void CommandPets(const AActor* Owner, ECoHPetCommand Cmd, ECoHPetStance Stance, bool bChangeCmd, bool bChangeStance, AActor* TargetActor = nullptr);

 // --- Nemesis / Archvillain & Interruptible Escape Routines ---
 UPROPERTY(ReplicatedUsing=OnRep_Nemesis, BlueprintReadOnly, Category="CoH|Nemesis") bool bIsRival = false;
 UPROPERTY(ReplicatedUsing=OnRep_Nemesis, BlueprintReadOnly, Category="CoH|Nemesis") bool bIsArchVillain = false;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") bool bInShowdown = false;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") bool bPhase2Triggered = false;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") bool bEscaping = false;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") uint8 EscapeMethodRaw = 0;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") float EscapeProgress = 0.f;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") float EscapeTimeLeft = 0.f;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") int32 RivalStage = 0;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") FString RivalId;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") FString RivalDisplayName;
 UPROPERTY(Replicated, BlueprintReadOnly, Category="CoH|Nemesis") FString AdaptedDamageName;
 FString LastHeroPowerHit;
 ECoHDamage LastHeroDamageType = ECoHDamage::Smashing;
 UFUNCTION() void OnRep_Nemesis();
 void ApplyNemesisVisuals();
 void InterruptEscape(const TCHAR* Reason);
 /** Server: drop a pawn from target/threat immediately (e.g. when a player activates GM invisibility). */
 void DropInvisibleTarget(APawn* Who);
 /** Host: call VillainName (an entity def) at At for Owner; Duration < 9000 s ends it. */
 static ACoHCombatEnemy* SpawnPet(AActor* Owner, FName Power, const FString& VillainName, int32 Level, const FVector& At, float Duration);
 /** Host: send home the pets Owner called with Power (all its pets with None). */
 static void DismissPets(const AActor* Owner, FName Power);
 /** Who gets the credit for damage: a pet's owner, else Causer. */
 static AActor* CreditFor(AActor* Causer);
 /** A pet with no imported model shows a small glowing orb (on every PC). */
 UPROPERTY(ReplicatedUsing=OnRep_PetLook) uint8 PetLook = 0;
 UFUNCTION() void OnRep_PetLook();
 virtual void EndPlay(const EEndPlayReason::Type Reason) override;
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category="CoH|Combat") FString KitModel;
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") FString EncounterIdle;
 /** Use a villain definition from the rules (class, rank, powers). Auto
  *  powers (inherent resistances...) run all the time; click powers are its attacks. */
 void ApplyVillain(const FString& VillainName, int32 InLevel);
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Replicated, Category="CoH|Combat") FString Villain;
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") TArray<FName> Attacks;
 // power system hooks (server)
 void OnHurt(AActor* Causer, float Damage = 0.f);
 /** Taunt: attack this pawn for Seconds whatever else is going on. */
 void Taunt(APawn* Who, float Seconds);
 /** A group mate or someone nearby called for help against Who. */
 void Alert(APawn* Who);
 /** Spawn group (members share aggro when one is attacked). */
 int32 GroupId = INDEX_NONE;
 /** AI config name from the villain definition (aiscript/config). */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") FString AIConfigName;
 /** Idle routine from behavior_aliases: Loiter (stand 10-20 s, stroll
  *  within 40 ft for 2-5 s) or Wander (same timings, lookout stance). */
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") FString IdleBehavior = TEXT("Loiter");
 /** Rank from the villain definition (Minion, Lieutenant, Boss...). */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") FString Rank;
 /** Villain group (Hellions, Skulls...): only the same group answers a call for help. */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") FString Faction;
 /** What the brain is doing, for tests and debugging. */
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") FString Thought;
 void OnDefeated(AActor* Causer);
 void OnMezzed(float Seconds);
 void Aggro(APawn* Who);
 void PlayAttackAnimation();
 /** Wander: the group moves its home around now and then. */
 void SetHome(const FVector& NewHome) { Home = NewHome; }
 /** Morale (for later): would this villain break and scatter against Hero?
  *  Chance from the level gap (5% per level above the villain's +2,
  *  bosses steadier) plus the hero's reputation / notoriety (0..1). Rolls
  *  a random number; the server setting bMorale can turn it off. */
 UFUNCTION(BlueprintCallable, Category="CoH|Combat") bool ShouldScatter(APawn* Hero) const;
 void FinishReaction();
 UFUNCTION(BlueprintPure, Category="CoH|Combat") float ScatterChance(APawn* Hero) const;
 /** Harassment role while the gang holds a civilian: 1 grabs, 2 threatens. */
 int32 HarassRole = 0;
 /** Mesh turn relative to the capsule (preview-placed enemies: 180, rules villains: 90). */
 float MeshYaw = 180.f;
 bool bHarassPosed = false;
public:
 /** Villain chatter (UCoHGameRules::ChatterLine): the encounter's dialog file, what it says idle when a
  *  hero first comes near and when it spots one ("=text": a line as is). Said over its head and in local chat. */
 FString ChatFile, ChatIdle, ChatAlert;
 void SayLine(const FString& Var, APawn* About = nullptr);
 bool bSaidIdle = false, bSaidAlert = false;
 double NextChatCheck = 0;
 FVector HarassSpot = FVector::ZeroVector;
 /** Fighting, helping or walking home: the spawner leaves it alone. */
 bool IsBusy() const { return Target != nullptr || bReturning; }
 /** Walk somewhere; with no nav mesh on the way (it is only built near
  *  players and groups) head straight there until it can path again. */
 void GoTo(const FVector& Where, float Acceptance);
 void GoToActor(AActor* Who, float Acceptance);
private:
 void SetState(ECoHEnemyState Next);
 /** The clip for a state (server and clients alike). */
 void PlayStateClip(ECoHEnemyState Next);
 UFUNCTION() void OnRep_State();
 /** Host: copy the model and clips just set up into NetLook. */
 void PublishLook();
 UPROPERTY(ReplicatedUsing=OnRep_Look) FCoHEnemyLook NetLook;
 UFUNCTION() void OnRep_Look();
 UFUNCTION(NetMulticast, Reliable) void MulticastRagdoll(FVector_NetQuantize10 LaunchVelocity, bool bDefeated);
 void DoRagdoll(FVector LaunchVelocity, bool bDefeated);
 /** Host: the body has settled; every PC stands it up at Destination facing Yaw. */
 UFUNCTION(NetMulticast, Reliable) void MulticastGetUp(FVector_NetQuantize Destination, float Yaw);
 void FinishGetUp();
 /** The villain's own move clip by name (knockback, knockdown, getup), on any PC. */
 UAnimSequence* ReactionClip(const TCHAR* Move) const;
 void BindPowers();
 FName PickAttack(float Distance, float& OutReach) const;
 bool Think(float Delta, class AAIController* AI);
 APawn* ChooseTarget();
 void Shout(APawn* Who);
 bool UseSupportPower(const TCHAR* Group);
 TMap<TWeakObjectPtr<APawn>, float> Threat;
 TMap<TWeakObjectPtr<APawn>, double> LastEvent;     // event memory: last seen / hurt by
 TMap<TWeakObjectPtr<APawn>, int32> DefeatsSeen;    // a hero who went down since is forgotten
 void Idle(class AAIController* AI, double Now);
 bool Harass(class AAIController* AI, double Now);
 void CallForHelp(APawn* Who, float RadiusFeet);
 double IdleUntil = 0, ProtectUntil = 0;
 bool bIdleWalking = false, bCalledHelp = false, bReturning = false, bHelping = false;
 FName LastAttack;
 TWeakObjectPtr<APawn> TauntedBy;
 double TauntUntil = 0, FleeUntil = 0, NextSupportTime = 0;
 bool bFled = false, bBuffed = false;
 bool bEscapeAttemptedThisFight = false;
 bool bNemesisVisualsApplied = false;
 float EscapeDuration = 5.f, EscapeElapsed = 0.f;
 FVector EscapeOrigin = FVector::ZeroVector;
 int32 EscapeLeapCount = 0;
 double NextEscapeLeapAt = 0.0;
 TWeakObjectPtr<APawn> EscapeHero;
 TWeakObjectPtr<AActor> EscapeVfxActor;
 void TryStartEscape(APawn* Hero);
 bool TickEscape(float Delta, class AAIController* AI);
 void FinishEscapeSuccess();
 bool CanSee(APawn* Pawn) const;
 void LandAttack();
 UPROPERTY(Transient) TObjectPtr<APawn> Target;
public:
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") TObjectPtr<UAnimSequence> IdleClip;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") TObjectPtr<UAnimSequence> RunClip;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") TObjectPtr<UAnimSequence> AttackClip;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") TObjectPtr<UAnimSequence> HitClip;
 UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="CoH|Combat") TObjectPtr<UAnimSequence> DeathClip;
private:
 void FaceTarget(AActor* Who);
 void FaceMovement();
 void MoveToward(class AAIController* AI, const FVector& Goal, AActor* GoalActor, float Acceptance, double Now);
 void RecoverRagdoll();
 void PetThink(float Delta, AAIController* AI);
 double NextPetScan = 0;
 bool bRagdoll = false;       // on the ground or getting up: the brain waits
 bool bGettingUp = false;
 double RagdollStarted = 0;
 FTimerHandle RagdollTimer, GetUpTimer;
 FTimerHandle AttackTimer, ReactionTimer;
 double NextAttackTime = 0;
 double NextPathTime = 0;
 FVector LastMoveGoal = FVector::ZeroVector;
 TWeakObjectPtr<AActor> LastMoveActor;
 bool bMoveUsedStraightLine = false;
 FVector ProgressCheckPos = FVector::ZeroVector;
 double ProgressCheckTime = 0.0;
 double SideStepUntil = 0.0;
 FVector SideStepGoal = FVector::ZeroVector;
 double BackoffUntil = 0.0;
 double NextBackoffAllowed = 0.0;
 TWeakObjectPtr<UAnimSequence> LastSingleClip;
 bool bLastSingleLoop = false;
};
/** Activates a bounded number of nearby candidates; never runs thousands of combat pawns. */
UCLASS()
class COHREBORN_API ACoHCombatDirector : public AActor
{
 GENERATED_BODY()
public:
 ACoHCombatDirector();
 virtual void BeginPlay() override;
 virtual void Tick(float DeltaSeconds) override;
 virtual void EndPlay(const EEndPlayReason::Type Reason) override;
 UPROPERTY(EditAnywhere, Category="CoH|Combat") float ActivationRadius = 2400.f;
 UPROPERTY(EditAnywhere, Category="CoH|Combat") int32 MaxActiveEnemies = 16;
 UPROPERTY(EditAnywhere, Category="CoH|Combat") FString CatalogRelativePath = TEXT("CoH/Data/enemy_combat.json");
 UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoH|Combat") int32 ActiveCount = 0;
private:
 TMap<FString,TMap<FString,FString>> Catalog;
 TMap<TWeakObjectPtr<AActor>,TWeakObjectPtr<ACoHCombatEnemy>> Active;
 TSet<TWeakObjectPtr<AActor>> Defeated;
};

/** Keeps wandering groups of original-faction villains around the players:
 *  picks reachable spots on the nav mesh in a ring around a player, spawns
 *  3-5 of one faction there (minions, a lieutenant, sometimes a boss) at
 *  levels near the player's, lets the group drift around, and removes
 *  groups that are defeated or left far behind. */
UCLASS(Config = Game)
class COHREBORN_API ACoHEnemySpawner : public AActor
{
 GENERATED_BODY()
public:
 ACoHEnemySpawner();
 virtual void BeginPlay() override;
 virtual void Tick(float DeltaSeconds) override;
 virtual void EndPlay(const EEndPlayReason::Type Reason) override;
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") int32 MaxGroups = 16;
 /** Server setting: wandering villain gangs on or off (DefaultGame.ini). */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") bool bWanderingGangs = true;
 /** Server setting: idle gangs grab and threaten a passing civilian. */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") bool bCivilianHarassment = true;
 /** Server setting: villains may break and scatter (ShouldScatter). */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") bool bMorale = true;
 static bool bMoraleOn;
 /** Groups kept alive per player online (capped by MaxGroups: 16 is enough for about 7 players). */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") int32 GroupsPerPlayer = 3;
 /** No spawning or wandering destinations inside these circles: X, Y and radius (Z), cm. Default: City Hall plaza. */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") TArray<FVector> NoSpawnZones = { FVector(3900.f, 20100.f, 7500.f) };
 static TArray<FVector> NoSpawn;
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") float MinDistance = 3500.f;
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") float MaxDistance = 11000.f;
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") float DespawnDistance = 22000.f;
 /** Factions to use (folders of the catalog) and their weights. */
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") TMap<FString,float> Factions;
 /** Levels relative to the nearest player's. */
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") int32 LevelBelow = 2;
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") int32 LevelAbove = 1;
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") FString CatalogRelativePath = TEXT("CoH/Data/enemies.cohdata");
 UPROPERTY(VisibleAnywhere, Category="CoH|Spawning") int32 AliveGroups = 0;
 /** Tests: spawn one named villain (e.g. Hellions_Brawl_Thug) at a level, Distance cm in front of Near. */
 UFUNCTION(BlueprintCallable, Category="CoH|Spawning") ACoHCombatEnemy* SpawnVillainNear(const FString& VillainName, int32 Level, APawn* Near, float Distance = 1200.f);
 /** Tests: stop spawning groups (and clear the ones alive). */
 UFUNCTION(BlueprintCallable, Category="CoH|Spawning") void SetSpawning(bool bOn);
 /** Tests: spawn one group of a faction at a level, Distance cm from Near. */
 UFUNCTION(BlueprintCallable, Category="CoH|Spawning") bool SpawnTestGroup(APawn* Near, const FString& Faction, int32 Level, float Distance = 2000.f, const FString& Kind = TEXT(""));
 /** Server setting: groups as the original zone filled them (encounters.json:
  *  spawn definitions, team sizes, villain rolls, idle behaviors). Faithful
  *  mode, on by default; bWanderingGangs makes these groups wander too. */
 UPROPERTY(EditAnywhere, Config, Category="CoH|Spawning") bool bOriginalEncounters = true;
 /** Spawns one original encounter of a group (and kind: spraypaint, patrol...) at a level. */
 UFUNCTION(BlueprintCallable, Category="CoH|Spawning") bool SpawnEncounter(APawn* Near, const FString& Group, const FString& Kind, int32 Level, float Distance = 2000.f);
 /** One villain from the kit (falls back to the old catalog meshes). */
 ACoHCombatEnemy* SpawnKitVillain(const FString& VillainName, int32 Level, const FVector& At, const FRotator& Rot);
 UPROPERTY(EditAnywhere, Category="CoH|Spawning") bool bSpawning = true;
private:
 struct FGroup
 {
  FString Faction; FVector Center; TArray<TWeakObjectPtr<ACoHCombatEnemy>> Members; double NextWander = 0;
  int32 Id = 0;
  int32 Victim = INDEX_NONE;    // civilian held (life manager index)
  double HarassUntil = 0, NextHarass = 0;
  bool bHolding = false;
  bool bEncounter = false;       // an original encounter: holds its spots unless gangs wander
 };
 TArray<FGroup> Groups;
 TMap<FString,TArray<TMap<FString,FString>>> Catalog;
 double NextSpawn = 0;
 int32 NextGroupId = 1;
 bool SpawnGroup(APawn* Near, const FString& ForceFaction = FString(), int32 ForceLevel = 0, float ForceDistance = 0.f);
 void TickHarassment(double Now);
 const TMap<FString,FString>& BodyFor(const struct FCoHVillainDef* V,int32 Level,const TArray<TMap<FString,FString>>& Members) const;
};
