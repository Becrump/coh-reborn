// Contacts, tasks and missions from the original game (docs/story.md).
//
//   UCoHStory           story_game.json (tools/story/story_game.py): every
//                       contact placed in the city's zones, its dialogue and
//                       the tasks it gives, story arcs, reward tables, mission
//                       doors and visit points
//   ACoHStoryDirector   host: stands contacts and other story NPCs in the
//                       world near players, and runs door missions
//   ACoHStoryNPC        a contact (or delivery target) standing in the world
//   ACoHMissionMarker   a mission door, a mission objective or a visit spot
//   UCoHStoryComponent  on each hero: talk (E), accept, turn in, task
//                       progress; the contact window and mission list on
//                       the player's own PC
//
// The host owns all story state; it lives in the hero record
// (FCoHHeroRecord::Story), so it replicates and saves with the hero.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "CoHGameRules.h"
#include "CoHStory.generated.h"

class ACoHCombatEnemy;
class UCoHHeroProgress;
class SCoHStoryPanel;

/** Clues a step gives or takes ("<name>", looked up in the task's file) and souvenirs it gives. */
struct FCoHStoryClues { TArray<FString> Add, Remove, Souvenirs; bool IsEmpty() const { return !Add.Num() && !Remove.Num() && !Souvenirs.Num(); } };
/** A clue or souvenir: its title and the text the clue window shows. */
struct FCoHClueDef { FString Name, Text; };

/** A mission objective to click (Location: ItemFloor, ItemAgainstWall or Person; where in a mission map it stands). */
struct FCoHStoryObjective
{
	FString Name, Display, Begin, Done, Reward, Location, Placement, Desc;
	int32 Number = 1;
	/** seconds the click takes (the original's InteractDelay) */
	int32 Delay = 0;
	/** appears only once one of these objectives is done */
	TArray<FString> ActivateOn;
	FCoHStoryClues Clues;
};
/** One villain slot of a mission spawn's encounter (Role: foe, hostage or object). */
struct FCoHStoryActor { FString Role, Villain, Group, Rank, Name, SayIdle, SayAlert; int32 Number = 1, MinHeroes = 1, MaxHeroes = 8; };
/** A mission spawn (Kind: fight, rescue, escort, ambush or destroy; docs/missions.md). */
struct FCoHStorySpawn
{
	FString Logical, Placement, Group, Villain, Display, Kind, Objective, ObjectiveText, RewardText, HostageVillain, HostageName;
	int32 Count = 1;
	TArray<FString> Lines, CreateOn, ActivateOn;
	TArray<FCoHStoryActor> Actors;
	FCoHStoryClues Clues;
};

struct FCoHStoryTask
{
	FString Id, Type, Intro, Accept, SendOff, Active, Busy, Title, Begin, Complete, Return;
	FString Reward, CompleteReward, Next, Arc;
	/** SecondaryReward tables for the whole team on completing / turning in; a name that is no
	 *  reward table is a badge token ("SynapseTF") */
	TArray<FString> Secondary, ReturnSecondary;
	/** ForceTaskLevel: its villains are this level (task forces); 0: the hero's */
	int32 ForceLevel = 0;
	bool bAutoNext = false, bLong = false, bRequired = false, bNoReturn = false;
	int32 MinLevel = 1, MaxLevel = 54, ContactPoints = 0;
	// killx
	FString KillGroup, KillZone, KillWhat; int32 KillCount = 0;
	// deliver / visit
	FString DeliverNpc, DeliverContact, VisitLocation;
	// mission
	FString MapSet, MissionGroup, MissionZone, Door, Entry;
	int32 MapLength = 15;
	TArray<FString> CompleteWith, FailWith;
	TArray<FCoHStoryObjective> Objectives;
	/** clues and souvenirs on accepting, completing and turning in */
	FCoHStoryClues BeginClues, CompleteClues, ReturnClues;
	TArray<FCoHStorySpawn> Spawns;
};

/** A task force contact's rules (docs/story.md "Task forces"). */
struct FCoHTaskForceRules
{
	TArray<FString> Names;
	int32 MinSize = 1, LevelAdjust = 0;
	FString Invite, TooLow, TooHigh, NeedLargeTeam, NeedLeader, NeedTeamHere, BadTeamLevel, FirstVisit;
};

struct FCoHStoryContact
{
	FString Id, Name, Profession, Description, Location, Zone, Model;
	FVector Pos = FVector::ZeroVector; float Yaw = 0.f;
	int32 MinLevel = 1, MaxLevel = 54, FriendCP = 10, ConfidantCP = 20, CompleteCP = 30;
	bool bTaskForce = false;
	FCoHTaskForceRules TaskForce;
	TArray<FString> Hello;
	FString FirstVisit, DontKnow, NoTasks, Busy, ComeBack, ToFriend, ToConfidant;
	TArray<FString> Tasks, Arcs;
	/** Stores the contact sells from: "<x>_CL1" / "_CL2" / "_CL3" by relationship, or all. */
	TArray<FString> Stores;
	/** ContactRequires (postfix: "class_peacebringer arch char> eq"); empty: anyone */
	TArray<FString> Requires;
};

/** A story NPC who is not a contact (delivery targets and the like). */
struct FCoHStoryPerson { FString Id, Name, Zone, Model, Line, Store; FVector Pos = FVector::ZeroVector; float Yaw = 0.f; };
struct FCoHStoryDoor { TArray<FString> Lair; FVector Pos = FVector::ZeroVector; float Yaw = 0.f; };
struct FCoHStoryArc { FString Name; int32 MinLevel = 1, MaxLevel = 54; TArray<FString> Episodes; };
struct FCoHStoryReward { int32 XP = 0, Influence = 0; TArray<TPair<float, TArray<FString>>> Drops; };

/** A place inside a mission map (local cm): an encounter (with its villain spots) or an objective spot. */
struct FCoHMapSpot { FVector Pos = FVector::ZeroVector; float Yaw = 0.f; FString Rank, Kind; TArray<FVector> Spots; };
/** An original indoor mission layout (tools/missions/mission_maps.py), imported as /Game/Missions/L_<Id>. */
struct FCoHMissionMap
{
	FString Id, Set; int32 Length = 30;
	FVector Start = FVector::ZeroVector, Exit = FVector::ZeroVector, BoundsMin = FVector::ZeroVector, BoundsMax = FVector::ZeroVector;
	float StartYaw = 0.f;
	TArray<FCoHMapSpot> Encounters;
	/** ItemFloor / ItemAgainstWall / Person -> spots */
	TMap<FString, TArray<FCoHMapSpot>> Objectives;
	FString Level() const { return TEXT("/Game/Missions/L_") + Id; }
};
struct FCoHMapSelection { TArray<FString> Groups; int32 MinLevel = 1, MaxLevel = 50; FString Set; };

UCLASS(Config = Game)
class COHREBORN_API UCoHStory : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	static UCoHStory* Get(const UObject* WorldContext);

	/** <out>/story/story_game.json; default: next to the rules folder. */
	UPROPERTY(Config) FString StoryFile;
	/** <out>/missions/missions.json; default: next to the story folder. */
	UPROPERTY(Config) FString MissionsFile;

	bool IsLoaded() const { return Contacts.Num() > 0; }
	const FCoHStoryContact* Contact(const FString& Id) const { return Contacts.Find(Id); }
	const FCoHStoryTask* Task(const FString& Id) const { return Tasks.Find(Id); }
	const FCoHStoryPerson* Person(const FString& Id) const { return People.Find(Id); }
	const FCoHStoryArc* Arc(const FString& Id) const { return Arcs.Find(Id); }
	/** The task before this one in an arc (empty: first). */
	FString Previous(const FString& TaskId) const { const FString* P = Prev.Find(TaskId); return P ? *P : FString(); }
	/** Reward table at a level (1-based): XP and influence always given. */
	FCoHStoryReward Reward(const FString& Table, int32 Level) const;
	/** Zone id at a world position (one-world map), or empty. */
	FString ZoneAt(const UObject* WorldContext, const FVector& Pos) const;
	/** A mission door for a task: in its zone (or the contact's), matching its door type. */
	bool PickDoor(const FCoHStoryTask& T, const FString& FallbackZone, const FVector& Near, FCoHStoryDoor& Out) const;
	/** A visit-location marker by name, in any zone. */
	bool VisitPoint(const FString& Name, FVector& Out) const;
	/** An imported indoor map for a door mission: its map set (or one its villain group uses at
	 *  this level), the nearest length; null when none is imported (the mission plays at the door). */
	const FCoHMissionMap* PickMap(const FCoHStoryTask& T, int32 Level) const;
	const FCoHMissionMap* Map(const FString& Id) const { return Maps.Find(Id); }

	TMap<FString, FCoHStoryContact> Contacts;
	TMap<FString, FCoHStoryPerson> People;
	TMap<FString, FCoHStoryTask> Tasks;
	TMap<FString, FCoHStoryArc> Arcs;
	TMap<FString, TArray<FCoHStoryDoor>> Doors;
	TMap<FString, TArray<TPair<FString, FVector>>> Visits;
	/** Hospital beds ("gurney" spawn points) by zone: where defeated heroes wake up. */
	TMap<FString, TArray<FVector>> Gurneys;
	/** Zones whose original hospital is gone (Atlas Park was rebuilt): heroes wake at the start point. */
	UPROPERTY(Config) TArray<FString> NoHospitalZones = { TEXT("city_01_01") };
	/** The nearest hospital bed in the zone at From; false: none there (use the start point). */
	bool NearestHospital(const UObject* WorldContext, const FVector& From, FVector& Out) const;
	TMap<FString, TMap<int32, FCoHStoryReward>> Rewards;
	TMap<FString, FCoHMissionMap> Maps;
	/** map set (lower case) -> length -> map ids */
	TMap<FString, TMap<int32, TArray<FString>>> MapSets;
	TArray<FCoHMapSelection> MapSelect;
	/** "<file>#<clue>" (lower case) and souvenir name (lower case) */
	TMap<FString, FCoHClueDef> Clues, Souvenirs;
	/** A clue a task names: the one in the task's own file. Key: "<file>#<clue>". */
	FString ClueKey(const FString& TaskId, const FString& Clue) const;
private:
	void LoadMaps(const FString& File);
	TMap<FString, FString> Prev;
};

/** A dialogue page the host sends to one player's contact window. */
USTRUCT(BlueprintType)
struct FCoHDialogPage
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FString Title;
	UPROPERTY(BlueprintReadOnly) FString Body;
	UPROPERTY(BlueprintReadOnly) FString SpeakerKey;
	UPROPERTY(BlueprintReadOnly) FString SpeakerModel;
	/** Buttons: label and the action sent back (accept|<task>|<contact> ...). */
	UPROPERTY(BlueprintReadOnly) TArray<FString> Labels;
	UPROPERTY(BlueprintReadOnly) TArray<FString> Actions;
};

/** A contact or story NPC standing in the world. */
UCLASS()
class COHREBORN_API ACoHStoryNPC : public AActor
{
	GENERATED_BODY()
public:
	ACoHStoryNPC();
	/** Contact id (bContact) or person id. */
	UPROPERTY(ReplicatedUsing = OnRep_Look, BlueprintReadOnly, Category = "CoH|Story") FString Key;
	UPROPERTY(ReplicatedUsing = OnRep_Look, BlueprintReadOnly, Category = "CoH|Story") FString DisplayName;
	UPROPERTY(ReplicatedUsing = OnRep_Look, BlueprintReadOnly, Category = "CoH|Story") FString Model;
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "CoH|Story") bool bContact = true;
	UPROPERTY(VisibleAnywhere, Category = "CoH|Story") TObjectPtr<class USkeletalMeshComponent> Mesh;
	UPROPERTY(VisibleAnywhere, Category = "CoH|Story") TObjectPtr<class UStaticMeshComponent> Stand;
	UPROPERTY(VisibleAnywhere, Category = "CoH|Story") TObjectPtr<class UTextRenderComponent> Label;
	/** Mesh turn for the CoH bodies (as the hero's). */
	UPROPERTY(EditAnywhere, Category = "CoH|Story") float MeshYaw = -90.f;
	void ApplyLook();
	virtual void Tick(float Delta) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** Host: a rescued hostage walks after this hero (null: stands still). */
	void FollowHero(APawn* Hero);
	APawn* Following() const { return Follow.Get(); }
	/** A mission hostage (rescue / escort), not a contact or person to talk to. */
	bool bHostage = false;
private:
	UFUNCTION() void OnRep_Look();
	TWeakObjectPtr<APawn> Follow;
	bool bLookApplied = false;
};

UENUM()
enum class ECoHMarkerKind : uint8 { Door, Objective, Visit, Exit };

/** A glowing marker only its hero sees: a mission door, an objective to click, a place to visit. */
UCLASS()
class COHREBORN_API ACoHMissionMarker : public AActor
{
	GENERATED_BODY()
public:
	ACoHMissionMarker();
	UPROPERTY(ReplicatedUsing = OnRep_Marker) ECoHMarkerKind Kind = ECoHMarkerKind::Door;
	UPROPERTY(ReplicatedUsing = OnRep_Marker) FString Text;
	UPROPERTY(ReplicatedUsing = OnRep_Marker) TObjectPtr<APawn> ForHero;
	/** Host: the task it belongs to and, for objectives, which. */
	FString Task;
	int32 Objective = INDEX_NONE;
	/** an object to destroy (a mission spawn run) standing in as a marker */
	int32 Run = INDEX_NONE;
	/** a click that takes time is under way */
	bool bBusy = false;
	UPROPERTY(VisibleAnywhere) TObjectPtr<class UStaticMeshComponent> Beam;
	UPROPERTY(VisibleAnywhere) TObjectPtr<class UTextRenderComponent> Label;
	virtual void Tick(float Delta) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UFUNCTION() void OnRep_Marker();
};

/** One indoor mission map, streamed in as a level instance at this actor's place on the host and every client. */
UCLASS()
class COHREBORN_API ACoHMissionMap : public AActor
{
	GENERATED_BODY()
public:
	ACoHMissionMap();
	/** Level package (/Game/Missions/L_<id>) and a name unique to this instance. */
	UPROPERTY(ReplicatedUsing = OnRep_Map) FString LevelPath;
	UPROPERTY(ReplicatedUsing = OnRep_Map) FString InstanceName;
	/** Loaded and visible here. */
	bool IsReady() const;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	UFUNCTION() void OnRep_Map();
private:
	UPROPERTY(Transient) TObjectPtr<class ULevelStreamingDynamic> Streaming;
};

/** A team playing a task force (host): its contact's story arc, one episode at a time, held by
 *  one member (Holder: the leader who started it, or the next leader) for the whole team. */
struct FCoHTaskForce
{
	int32 TeamId = 0;
	FString Contact, Name;
	TWeakObjectPtr<class UCoHStoryComponent> Holder;
	/** episodes (first task ids) turned in */
	TArray<FString> Done;
	/** heroes who started it (names, for the log) */
	TArray<FString> Started;
};

/** Host only: keeps story NPCs standing near players and runs door missions. */
UCLASS(Config = Game)
class COHREBORN_API ACoHStoryDirector : public AActor
{
	GENERATED_BODY()
public:
	ACoHStoryDirector();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float Delta) override;
	static ACoHStoryDirector* Get(const UWorld* World);

	/** NPCs stand when a player is this close (cm) and go past LeaveDistance. */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") float StandDistance = 12000.f;
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") float LeaveDistance = 20000.f;
	/** Indoor mission maps load this far above the city (cm), one slot apart along X: high above the
	 *  height fog, which is thickest low down (below the city they were lost in it). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") float MissionHeight = 300000.f;
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") float MissionSlotSpacing = 150000.f;
	/** At most this many encounter groups fill an indoor map besides the mission's own spawns. */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") int32 MaxFillerGroups = 14;

	/** Places a task's mission door for a hero; returns where (zero: none). */
	FVector OpenMission(class UCoHStoryComponent* For, const FString& TaskId);
	/** The hero went in at the door: an imported indoor map loads below the city and the hero
	 *  goes in when it is ready; without one the mission plays out at the door. */
	void EnterMission(class UCoHStoryComponent* For, const FString& TaskId);
	/** The hero used the exit inside: back to the door (the map unloads once the mission is over). */
	void ExitMission(class UCoHStoryComponent* For, const FString& TaskId);
	/** A teammate used the hero's mission door / exit (CoHSocial.h teams). */
	void GuestEnter(class UCoHStoryComponent* OwnerStory, const FString& TaskId, APawn* Guest);
	void GuestExit(class UCoHStoryComponent* OwnerStory, const FString& TaskId, APawn* Guest);
	/** Is the hero inside this task's indoor map? */
	bool IsInside(const class UCoHStoryComponent* For, const FString& TaskId) const
	{
		return Missions.ContainsByPredicate([&](const FMission& M) { return M.Hero.Get() == For && M.Task == TaskId && M.bInside; });
	}
	/** A hero defeated inside an indoor map goes to the hospital: true and the mission's door when it was
	 *  inside one (it is no longer inside). */
	bool LeaveForHospital(APawn* Who, FVector& Door);
	/** Is this place inside an indoor mission map (above the city)? */
	bool IsMissionSpace(const FVector& P) const { return P.Z > MissionHeight * 0.5f; }
	/** The hero clicked an objective (or an object to destroy that stands in as a marker). */
	void UseObjective(class UCoHStoryComponent* For, ACoHMissionMarker* Marker, APawn* By = nullptr);
	/** A hero (owner or teammate) used a hostage: freed once its captors are down, then it follows. */
	void UseHostage(APawn* By, ACoHStoryNPC* Hostage);
	/** Removes a hero's mission (abandoned, finished, or the hero left). */
	void CloseMission(class UCoHStoryComponent* For, const FString& TaskId);
	bool HasMission(const class UCoHStoryComponent* For, const FString& TaskId) const
	{
		return Missions.ContainsByPredicate([&](const FMission& M) { return M.Hero.Get() == For && M.Task == TaskId; });
	}
	ACoHStoryNPC* NPCFor(const FString& Key) const { const TWeakObjectPtr<ACoHStoryNPC>* N = NPCs.Find(Key); return N ? N->Get() : nullptr; }
	/** Where a story NPC stands (spawned, else its data position). */
	bool WhereIs(const FString& Key, FVector& Out) const;

	// ---- task forces (docs/story.md)
	/** The original asks for MinTaskForceSize heroes (4 to 8); a small group of friends can't always
	 *  field that, so a task force asks for at most this many (0: the original's number). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") int32 MaxTaskForceTeam = 2;
	/** Teammates must be this near the contact to start (the original: on the same map). */
	UPROPERTY(EditAnywhere, Config, Category = "CoH|Story") float TaskForceGatherDistance = 50000.f;
	FCoHTaskForce* TaskForceOf(const AActor* Hero);
	const FCoHTaskForce* TaskForceOf(const AActor* Hero) const { return const_cast<ACoHStoryDirector*>(this)->TaskForceOf(Hero); }
	int32 TaskForceSize(const FCoHStoryContact& C) const;
	/** The leader started the contact's task force: the team is locked and shares its arc. */
	void StartTaskForce(class UCoHStoryComponent* Leader, const FString& ContactId);
	/** A hero left (or was kicked from) team OldTeam: it leaves the task force; the task moves on to
	 *  the new leader when it was the holder. */
	void LeftTeam(APawn* Who, int32 OldTeam);
	/** The arc is done or no one is left: the team is a plain team again. */
	void EndTaskForce(int32 TeamId, bool bComplete);
private:
	TArray<FCoHTaskForce> TaskForces;
	void TickTaskForces();
	/** a task force's holder hands its task over to another member */
	void MoveTaskForceTask(FCoHTaskForce& TF, class UCoHStoryComponent* To);
	struct FMission
	{
		FString Task;
		TWeakObjectPtr<class UCoHStoryComponent> Hero;
		FVector Door = FVector::ZeroVector;
		TWeakObjectPtr<ACoHMissionMarker> DoorMarker;
		TArray<TWeakObjectPtr<ACoHCombatEnemy>> Foes;
		TWeakObjectPtr<ACoHCombatEnemy> Boss;
		TArray<TWeakObjectPtr<ACoHMissionMarker>> Objectives;
		int32 ObjectivesLeft = 0;
		bool bEntered = false;
		// indoor map
		TWeakObjectPtr<ACoHMissionMap> Map;
		FString MapId;
		FVector Origin = FVector::ZeroVector;
		int32 Slot = -1;
		bool bLoading = false, bInside = false, bFinished = false;
		double ReadyAt = 0, LoadStarted = 0;
		TWeakObjectPtr<ACoHMissionMarker> ExitMarker;
		/** teammates inside the owner's map */
		TArray<TWeakObjectPtr<APawn>> Guests;
		/** the task's spawns, one run per copy (MissionCount): placed now or when their trigger objective is done */
		struct FRun
		{
			int32 Spawn = INDEX_NONE;
			FVector Center = FVector::ZeroVector;
			TArray<FVector> Spots;
			bool bEndRoom = false, bCreated = false, bDone = false, bRescued = false;
			TArray<TWeakObjectPtr<ACoHCombatEnemy>> Foes;
			TWeakObjectPtr<ACoHStoryNPC> Hostage;
			/** an object to destroy with no model: a marker to smash */
			TWeakObjectPtr<ACoHMissionMarker> Object;
		};
		TArray<FRun> Runs;
		/** objective name (lower case) -> instances still to do; Known: every name this mission can complete */
		TMap<FString, int32> Left;
		TSet<FString> Known, Done;
		/** objectives to click that wait for another objective (ActivateOn): index and place */
		TArray<TPair<int32, FVector>> Waiting;
		/** clicks that take time (InteractDelay): marker, who, when done */
		struct FClick { TWeakObjectPtr<ACoHMissionMarker> Marker; TWeakObjectPtr<APawn> By; double At = 0; };
		TArray<FClick> Clicks;
		/** team size the mission was filled for (the original scales encounters by it) */
		int32 Heroes = 1;
	};
	TArray<FMission> Missions;
	TMap<FString, TWeakObjectPtr<ACoHStoryNPC>> NPCs;
	double NextStream = 0;
	int32 NextGroupId = 900000;
	void Stream();
	bool Ground(const FVector& Near, FVector& Out) const;
	/** where a story NPC stands: the lowest surface at or above its data position */
	bool StandingSpot(const FVector& Pos, FVector& Out) const;
	bool RandomSpot(const FVector& Center, float Radius, FVector& Out) const;
	ACoHMissionMarker* SpawnMarker(ECoHMarkerKind Kind, const FVector& At, APawn* For, const FString& Text, const FString& Task);
	FMission* Find(class UCoHStoryComponent* For, const FString& TaskId);
	void CheckMission(FMission& M);
	void PopulateIndoor(FMission& M);
	void SpawnOutdoor(FMission& M);
	void TeleportHero(FMission& M, bool bIn);
	void PutAtDoor(const FMission& M, APawn* Who) const;
	void FreeMission(FMission& M);
	int32 FreeSlot() const;
	/** villain spawning shared by the door and indoor missions */
	class ACoHCombatEnemy* SpawnFoe(FMission& M, const FString& Villain, const FVector& At, const FString& Display, int32 Level, int32 GroupId);
	void SpawnGroupAt(FMission& M, const FString& Group, const TArray<FVector>& Spots, const FVector& Center, int32 Minions, bool bLt, int32 Level);
	/** mission variety (docs/missions.md): runs of the task's spawns, named objectives, triggers */
	void AddRun(FMission& M, int32 Spawn, const FVector& Center, const TArray<FVector>& Spots, bool bEndRoom);
	void CreateRun(FMission& M, int32 RunIdx);
	void RunDone(FMission& M, int32 RunIdx);
	void ObjectiveDone(FMission& M, const FString& Name);
	bool Triggered(const FMission& M, const TArray<FString>& On) const;
	void PlaceClickable(FMission& M, int32 Objective, const FVector& At, bool bCount = true);
	void FinishClick(FMission& M, ACoHMissionMarker* Marker);
	void TickRuns(FMission& M);
	int32 TeamSize(const FMission& M) const;
};

/** On each hero: talks to contacts, carries tasks; the contact window on the player's PC. */
UCLASS(ClassGroup = CoH, meta = (BlueprintSpawnableComponent))
class COHREBORN_API UCoHStoryComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UCoHStoryComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	void EnsureLocalUI();
	virtual void TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* ThisTick) override;
	static UCoHStoryComponent* Of(const AActor* A);

	/** E: talk to the contact, use the door or objective in front of the hero. */
	UFUNCTION(BlueprintCallable, Category = "CoH|Story") void Interact();
	UFUNCTION(Server, Reliable) void ServerInteract();
	/** A click on a contact, person, hostage or this hero's marker: use that one (if close enough). */
	void InteractWith(AActor* Target);
	UFUNCTION(Server, Reliable) void ServerInteractWith(AActor* Target);
	/** A button of the contact window. */
	UFUNCTION(Server, Reliable) void ServerChoose(const FString& Action);
	UFUNCTION(Client, Reliable) void ClientShowPage(const FCoHDialogPage& Page);
	/** The contact window closed on the player's PC. */
	void ClosePage();

	/** Host: a villain the hero helped defeat (defeat-X tasks). */
	static void OnVillainDefeated(AActor* Hero, AActor* Villain);
	/** Host: a task part is done (mission cleared, item delivered, place visited). */
	void CompleteTask(const FString& TaskId, const FString& Message);
	/** Host: tasks of the hero (the record's story). */
	FCoHStoryProgress* Story() const;
	UCoHHeroProgress* Progress() const;
	FString HeroName() const;
	int32 HeroLevel() const;
	/** {HeroName}, {Level}... filled in; leftover {VARS} lose their braces. */
	FString Fill(const FString& Text, const FCoHStoryContact* C = nullptr) const;
	/** Console: coh.Story.Give <task id> (tests), coh.Story.Contact <id> (talk from anywhere). */
	void TalkTo(const FString& ContactId);
	/** Host: talk to / use one story actor (contact, person, hostage, marker). */
	void UseStoryActor(AActor* Target);
	void Accept(const FString& TaskId, const FString& ContactId, bool bFromChain = false);
	/** Host: clues and souvenirs a task step gives or takes (shown as a line; /clues lists them). */
	void GiveClues(const FString& TaskId, const FCoHStoryClues& C);
	/** "Clues: ..." / "Souvenirs: ..." for /clues and /souvenirs. */
	FString DescribeClues(bool bSouvenirs) const;
	/** The level a task's villains are: its ForceTaskLevel, else the hero's. */
	int32 MissionLevel(const FString& TaskId) const;
	/** Host: the reward tables (and badge tokens) of a task step for this hero. */
	void GiveReward(const FString& Table);
	void GiveSecondary(const TArray<FString>& Tables);
	/** The task force line of the mission list (replicated; empty: not on one). */
	UPROPERTY(Replicated) FString TaskForceLine;
	UPROPERTY(Replicated) FVector TaskForceWaypoint = FVector::ZeroVector;
	/** The nav windows on the player's PC (CoHNavWindows.h): "contacts", "missions", "clues",
	 *  "souvenirs", "badges"; the open one again closes it. */
	void ToggleNavWindow(const FString& Tab);
	void ToggleCompass();
	/** The waypoint the player set in the contacts or missions window (this PC only; zero: none). */
	FVector NavWaypoint = FVector::ZeroVector;
	FString NavWaypointName;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Render target updated when a contact dialogue opens to display their 3D bust portrait. */
	class UTextureRenderTarget2D* CaptureSpeakerPortrait(const FString& SpeakerKey, const FString& SpeakerModel);

private:
	void Show(const FCoHDialogPage& Page);
	void TalkToPerson(const FString& PersonId);
	/** The contact's dialog page, with a Store button when the contact sells. */
	void ShowContact(FCoHDialogPage& Page, const FCoHStoryContact& C);
	void OpenContactStore(const FString& ContactId);
	void ShowTask(const FString& TaskId, const FString& ContactId);
	void TurnIn(const FString& TaskId);
	void Abandon(const FString& TaskId);
	void Save();
	void Refresh(FCoHTaskState& S) const;
	FCoHContactState& ContactState(const FString& Id);
	TArray<FString> Offers(const FCoHStoryContact& C) const;
	/** task forces: the contact window of a task force contact */
	void TalkToTaskForce(const FCoHStoryContact& C);
	/** why this hero's team can't start the contact's task force (the contact's line); empty: it can */
	FString TaskForceRefusal(const FCoHStoryContact& C) const;
	/** the task force's next episode (empty: all done) */
	FString TaskForceNext(const FCoHTaskForce& TF, const FCoHStoryContact& C) const;
	/** rewards and clues of a task force step for every member but the holder */
	void ShareWithTaskForce(const FString& ContactId, const FString& TaskId, const FString& Table, const FCoHStoryClues& Clues, const TCHAR* Line);
	/** on a task force, not its holder: a delivery of the task force's task to this contact or person */
	bool TaskForceDelivery(const FString& Key, FString& Line);
	/** everyone on the hero's team (itself alone when not teamed) */
	TArray<UCoHStoryComponent*> Team() const;
	bool Available(const FCoHStoryTask& T) const;
	void Say(const FString& Text, FLinearColor Colour = FLinearColor(1.f, 0.9f, 0.5f)) const;
	UPROPERTY(Transient) TObjectPtr<class UTextureRenderTarget2D> PortraitRT;
	FString LastContact;
	double NextVisitCheck = 0;
	// the player's own PC
	TSharedPtr<SCoHStoryPanel> Panel;
	TSharedPtr<class SWidget> PanelHost;
	TSharedPtr<class SCoHNavPanel> Nav;
	TSharedPtr<class SWidget> NavHost;
};
