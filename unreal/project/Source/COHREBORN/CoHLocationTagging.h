// On-Screen Location HUD & Playtest Issue Tagging System for Paragon City.
//
// Features:
//  - SCoHLocationHud   : Compact top-right live HUD bar showing Zone, Map, Coordinates (m & cm),
//                        Compass Heading, Time of Day, and quick [TAG ISSUE (F9)] + [PINS] buttons.
//                        Toggle visibility anytime with F7.
//  - SCoHIssueTagModal : Press F9 to tag an issue at the exact current hero/camera position with
//                        Category chips (Lighting, Collision, Floating/Gap, Traffic/Crowd,
//                        NPC/Enemy, Visual/Texture, Gameplay), custom note, auto-screenshot,
//                        clipboard copy for Discord/chat, and persistent JSON + CSV logging in
//                        Saved/PlaytestReports/map_issues.json & map_issues.csv.
//  - SCoHIssueListModal: Browse all tagged pins on the map, click TELEPORT to jump straight to
//                        the exact spot & camera angle, or mark RESOLVED.
//  - ACoHIssuePin      : Floating color-coded 3D beacon dropped in the world at every tagged spot
//                        so devs & testers can visually spot every reported issue while flying.
//  - Console commands  : `coh.Pin <category> <note>`, `coh.GotoPin <id>`, `coh.ToggleLocHud`
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Widgets/SCompoundWidget.h"
#include "CoHLocationTagging.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;

struct FCoHIssuePinRecord
{
	int32 Id = 0;
	FString Timestamp;
	FString Reporter;
	FString MapName;
	FString ZoneId;
	FString ZoneName;
	FString Category = TEXT("Visual");
	FString Note;
	FVector LocationCm = FVector::ZeroVector;
	FRotator CameraRot = FRotator::ZeroRotator;
	float TimeOfDay = 12.f;
	FString ScreenshotFile;
	bool bResolved = false;
};

/** 3D floating beacon dropped in the world at each tagged playtest issue location. */
UCLASS()
class COHREBORN_API ACoHIssuePin : public AActor
{
	GENERATED_BODY()
public:
	ACoHIssuePin();
	int32 PinId = 0;
	FString Category;
	FString Note;

	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> BeaconMesh;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Label;

	void SetupPin(int32 InId, const FString& InCategory, const FString& InNote);
	virtual void Tick(float DeltaSeconds) override;
};

/** Persistent playtest issue pin store (Saved/PlaytestReports/map_issues.json & .csv). */
UCLASS()
class COHREBORN_API UCoHLocationTagSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	static UCoHLocationTagSubsystem* Get(const UObject* WorldContext);

	FString ReportsDir() const;
	FString JsonPath() const;
	FString CsvPath() const;

	void LoadPins();
	void SavePins();

	/** Creates a new issue pin at PC's current hero/camera position, saves JSON+CSV, copies summary to clipboard, requests screenshot, and spawns a 3D world beacon. */
	FCoHIssuePinRecord AddPin(APlayerController* PC, const FString& Category, const FString& Note, bool bTakeScreenshot = true);

	/** Receives a playtest issue pin relayed from a joined multiplayer client onto the host's central Saved/PlaytestReports log + world beacons. */
	FCoHIssuePinRecord AddRemotePin(UWorld* World, const FString& Reporter, const FString& Category, const FString& Note, const FVector& LocCm, const FRotator& CamRot);

	/** Marks a pin resolved and removes its 3D beacon. */
	bool ResolvePin(int32 PinId, UWorld* World);

	/** Teleports PC's pawn to PinId's exact saved location and camera rotation. */
	bool TeleportToPin(APlayerController* PC, int32 PinId);

	/** Spawns 3D beacons for all unresolved pins belonging to World's current map. */
	void SpawnWorldPinsForMap(UWorld* World);

	const TArray<FCoHIssuePinRecord>& GetPins() const { return Pins; }
	int32 CountUnresolvedForMap(const FString& MapName) const;

	/** Resolves current zone id & display name for a world location (works on L_ParagonCity & standalone maps). */
	static void ResolveZoneAt(const UWorld* World, const FVector& Loc, FString& OutZoneId, FString& OutZoneName);
	static FString CompassFromYaw(float YawDeg);
	static FLinearColor ColorForCategory(const FString& Category);

private:
	TArray<FCoHIssuePinRecord> Pins;
	int32 NextPinId = 1;
	bool bLoaded = false;

	void SpawnBeaconForPin(UWorld* World, const FCoHIssuePinRecord& Rec);
};

/** Compact always-on-screen location & quick-tag bar (toggleable with F7). */
class COHREBORN_API SCoHLocationHud : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHLocationHud) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
		SLATE_EVENT(FSimpleDelegate, OnOpenTagModal)
		SLATE_EVENT(FSimpleDelegate, OnOpenPinList)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	void ToggleVisible();

private:
	TWeakObjectPtr<APlayerController> PC;
	FSimpleDelegate OpenTagDelegate;
	FSimpleDelegate OpenListDelegate;
	bool bVisible = true;
	double NextRefreshAt = 0.0;

	TSharedPtr<class SBorder> RootBorder;
	TSharedPtr<class STextBlock> ZoneText;
	TSharedPtr<class STextBlock> CoordsText;
	TSharedPtr<class STextBlock> PinCountText;
	TSharedPtr<class STextBlock> GmBtnText;
};

/** F9 Issue Tagging Modal (category chips + note + auto-screenshot + clipboard copy). */
class COHREBORN_API SCoHIssueTagModal : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHIssueTagModal) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
		SLATE_EVENT(FSimpleDelegate, OnClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<APlayerController> PC;
	FSimpleDelegate CloseDelegate;
	FString SelectedCategory = TEXT("Visual");
	TSharedPtr<class SEditableTextBox> NoteBox;
	TSharedPtr<class STextBlock> SelectedCatText;
	TSharedPtr<class STextBlock> FeedbackText;

	FReply OnSelectCategory(FString Cat);
	FReply OnSaveClicked();
	FReply OnCancelClicked();
};

/** Saved Issue Pins List Modal (filter for current map, Teleport to pin, Resolve pin). */
class COHREBORN_API SCoHIssueListModal : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCoHIssueListModal) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, PlayerController)
		SLATE_EVENT(FSimpleDelegate, OnClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TWeakObjectPtr<APlayerController> PC;
	FSimpleDelegate CloseDelegate;
	TSharedPtr<class SVerticalBox> ListBox;

	void RebuildList();
	FReply OnTeleportClicked(int32 PinId);
	FReply OnResolveClicked(int32 PinId);
	FReply OnCopyAllClicked();
	FReply OnCloseClicked();
};
