#include "CoHLocationTagging.h"
#include "CoHCityLighting.h"
#include "CoHGameRules.h"
#include "CoHHeroCharacter.h"
#include "CoHHeroProgress.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

// ---------------------------------------------------------------------------
// ACoHIssuePin — Floating 3D Flag/Beacon at Tagged Locations
// ---------------------------------------------------------------------------

ACoHIssuePin::ACoHIssuePin()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.05f;
	bReplicates = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	BeaconMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BeaconMesh"));
	BeaconMesh->SetupAttachment(Root);
	BeaconMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BeaconMesh->SetCanEverAffectNavigation(false);
	BeaconMesh->SetCastShadow(false);
	if (UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		BeaconMesh->SetStaticMesh(Cyl);
	BeaconMesh->SetRelativeLocation(FVector(0.f, 0.f, 180.f));
	BeaconMesh->SetRelativeScale3D(FVector(0.28f, 0.28f, 3.6f));

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Root);
	Label->SetRelativeLocation(FVector(0.f, 0.f, 385.f));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextCenter);
	Label->SetWorldSize(24.f);
}

void ACoHIssuePin::SetupPin(int32 InId, const FString& InCategory, const FString& InNote)
{
	PinId = InId;
	Category = InCategory;
	Note = InNote;
	const FLinearColor Col = UCoHLocationTagSubsystem::ColorForCategory(InCategory);
	if (BeaconMesh)
	{
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
			if (UMaterialInstanceDynamic* M = BeaconMesh->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
				M->SetVectorParameterValue(TEXT("Color"), Col);
	}
	if (Label)
	{
		Label->SetTextRenderColor(Col.ToFColor(true));
		const FString ShortNote = InNote.Len() > 42 ? (InNote.Left(39) + TEXT("...")) : InNote;
		Label->SetText(FText::FromString(FString::Printf(TEXT("PIN #%d [%s]\n%s"),
			InId, *InCategory.ToUpper(), ShortNote.IsEmpty() ? TEXT("(no note)") : *ShortNote)));
	}
}

void ACoHIssuePin::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W || !Label) return;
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

// ---------------------------------------------------------------------------
// UCoHLocationTagSubsystem
// ---------------------------------------------------------------------------

void UCoHLocationTagSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadPins();
}

UCoHLocationTagSubsystem* UCoHLocationTagSubsystem::Get(const UObject* WorldContext)
{
	if (!WorldContext) return nullptr;
	if (UWorld* W = WorldContext->GetWorld())
		if (UGameInstance* GI = W->GetGameInstance())
			return GI->GetSubsystem<UCoHLocationTagSubsystem>();
	return nullptr;
}

FString UCoHLocationTagSubsystem::ReportsDir() const
{
	const FString Dir = FPaths::ProjectSavedDir() / TEXT("PlaytestReports");
	IFileManager::Get().MakeDirectory(*Dir, true);
	return Dir;
}

FString UCoHLocationTagSubsystem::JsonPath() const { return ReportsDir() / TEXT("map_issues.json"); }
FString UCoHLocationTagSubsystem::CsvPath() const { return ReportsDir() / TEXT("map_issues.csv"); }

FLinearColor UCoHLocationTagSubsystem::ColorForCategory(const FString& Category)
{
	if (Category.Contains(TEXT("Light"), ESearchCase::IgnoreCase)) return FLinearColor(1.f, 0.85f, 0.18f, 1.f);
	if (Category.Contains(TEXT("Coll"), ESearchCase::IgnoreCase)) return FLinearColor(1.f, 0.25f, 0.22f, 1.f);
	if (Category.Contains(TEXT("Float"), ESearchCase::IgnoreCase) || Category.Contains(TEXT("Gap"), ESearchCase::IgnoreCase)) return FLinearColor(1.f, 0.50f, 0.12f, 1.f);
	if (Category.Contains(TEXT("Traffic"), ESearchCase::IgnoreCase) || Category.Contains(TEXT("Crowd"), ESearchCase::IgnoreCase)) return FLinearColor(0.25f, 0.85f, 1.f, 1.f);
	if (Category.Contains(TEXT("NPC"), ESearchCase::IgnoreCase) || Category.Contains(TEXT("Enemy"), ESearchCase::IgnoreCase)) return FLinearColor(0.88f, 0.30f, 1.f, 1.f);
	if (Category.Contains(TEXT("Game"), ESearchCase::IgnoreCase)) return FLinearColor(0.25f, 0.95f, 0.45f, 1.f);
	return FLinearColor(0.95f, 0.45f, 0.20f, 1.f);
}

FString UCoHLocationTagSubsystem::CompassFromYaw(float YawDeg)
{
	float A = FMath::Fmod(YawDeg, 360.f);
	if (A < 0.f) A += 360.f;
	static const TCHAR* Dirs[8] = { TEXT("E"), TEXT("SE"), TEXT("S"), TEXT("SW"), TEXT("W"), TEXT("NW"), TEXT("N"), TEXT("NE") };
	const int32 Idx = FMath::FloorToInt((A + 22.5f) / 45.f) % 8;
	return Dirs[Idx];
}

void UCoHLocationTagSubsystem::ResolveZoneAt(const UWorld* World, const FVector& Loc, FString& OutZoneId, FString& OutZoneName)
{
	OutZoneId = TEXT("unknown");
	OutZoneName = TEXT("Paragon City");
	if (!World) return;

	struct FZoneLabel { const TCHAR* Id; const TCHAR* Key; const TCHAR* Name; };
	static const FZoneLabel Labels[] = {
		{ TEXT("city_01_01"), TEXT("AtlasPark"),        TEXT("Atlas Park") },
		{ TEXT("city_01_03"), TEXT("GalaxyCity"),       TEXT("Galaxy City") },
		{ TEXT("city_01_02"), TEXT("KingsRow"),         TEXT("Kings Row") },
		{ TEXT("hazard_01_01"), TEXT("PerezPark"),      TEXT("Perez Park") },
		{ TEXT("hazard_01_02"), TEXT("TheHollows"),     TEXT("The Hollows") },
		{ TEXT("city_02_01"), TEXT("SteelCanyon"),      TEXT("Steel Canyon") },
		{ TEXT("city_02_02"), TEXT("SkywayCity"),       TEXT("Skyway City") },
		{ TEXT("city_02_05"), TEXT("Faultline"),        TEXT("Faultline") },
		{ TEXT("hazard_02_01"), TEXT("Boomtown"),       TEXT("Boomtown") },
		{ TEXT("city_03_01"), TEXT("TalosIsland"),      TEXT("Talos Island") },
		{ TEXT("city_03_02"), TEXT("IndependencePort"), TEXT("Independence Port") },
		{ TEXT("city_03_03"), TEXT("Croatoa"),          TEXT("Croatoa") },
		{ TEXT("hazard_03_01"), TEXT("DarkAstoria"),    TEXT("Dark Astoria") },
		{ TEXT("hazard_03_02"), TEXT("CreysFolly"),     TEXT("Crey's Folly") },
		{ TEXT("city_04_01"), TEXT("FoundersFalls"),    TEXT("Founders' Falls") },
		{ TEXT("city_04_02"), TEXT("Brickstown"),       TEXT("Brickstown") },
		{ TEXT("hazard_04_01"), TEXT("Eden"),           TEXT("Eden") },
		{ TEXT("city_05_01"), TEXT("PeregrineIsland"),  TEXT("Peregrine Island") },
		{ TEXT("trial_05_01"), TEXT("RiktiCrashSite"),  TEXT("Rikti Crash Site") }
	};

	const FString MapName = World->GetMapName();
	if (Loc.Z > 120000.f)
	{
		OutZoneId = TEXT("indoor_mission");
		OutZoneName = TEXT("Indoor Mission Lair");
		return;
	}
	if (MapName.Contains(TEXT("ParagonCity"), ESearchCase::IgnoreCase))
	{
		if (const UCoHGameRules* R = UCoHGameRules::Get(World))
		{
			const FVector2D P2(Loc.X, Loc.Y);
			for (const auto& ZR : R->ZoneRects)
			{
				if (ZR.Value.IsInside(P2))
				{
					OutZoneId = ZR.Key;
					OutZoneName = ZR.Key;
					for (const FZoneLabel& L : Labels)
						if (ZR.Key.Equals(L.Id, ESearchCase::IgnoreCase)) { OutZoneName = L.Name; break; }
					return;
				}
			}
		}
		OutZoneId = TEXT("paragon_gap");
		OutZoneName = TEXT("Paragon City (Transit / Open Air)");
		return;
	}
	for (const FZoneLabel& L : Labels)
	{
		if (MapName.Contains(L.Key, ESearchCase::IgnoreCase))
		{
			OutZoneId = L.Id;
			OutZoneName = L.Name;
			return;
		}
	}
	OutZoneId = MapName;
	OutZoneName = MapName;
}

void UCoHLocationTagSubsystem::LoadPins()
{
	if (bLoaded) return;
	bLoaded = true;
	Pins.Reset();
	NextPinId = 1;

	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *JsonPath())) return;
	TSharedPtr<FJsonValue> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid() || Root->Type != EJson::Array)
		return;

	for (const TSharedPtr<FJsonValue>& V : Root->AsArray())
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		if (!V || !V->TryGetObject(Obj) || !Obj || !Obj->IsValid()) continue;
		const FJsonObject& O = **Obj;
		FCoHIssuePinRecord P;
		O.TryGetNumberField(TEXT("id"), P.Id);
		O.TryGetStringField(TEXT("timestamp"), P.Timestamp);
		O.TryGetStringField(TEXT("reporter"), P.Reporter);
		O.TryGetStringField(TEXT("map"), P.MapName);
		O.TryGetStringField(TEXT("zoneId"), P.ZoneId);
		O.TryGetStringField(TEXT("zoneName"), P.ZoneName);
		O.TryGetStringField(TEXT("category"), P.Category);
		O.TryGetStringField(TEXT("note"), P.Note);
		O.TryGetStringField(TEXT("screenshot"), P.ScreenshotFile);
		O.TryGetBoolField(TEXT("resolved"), P.bResolved);
		double H = 12.0; if (O.TryGetNumberField(TEXT("timeOfDay"), H)) P.TimeOfDay = (float)H;

		const TArray<TSharedPtr<FJsonValue>>* LocArr = nullptr;
		if (O.TryGetArrayField(TEXT("loc_cm"), LocArr) && LocArr && LocArr->Num() >= 3)
			P.LocationCm = FVector((*LocArr)[0]->AsNumber(), (*LocArr)[1]->AsNumber(), (*LocArr)[2]->AsNumber());
		const TArray<TSharedPtr<FJsonValue>>* RotArr = nullptr;
		if (O.TryGetArrayField(TEXT("cam_rot"), RotArr) && RotArr && RotArr->Num() >= 3)
			P.CameraRot = FRotator((*RotArr)[0]->AsNumber(), (*RotArr)[1]->AsNumber(), (*RotArr)[2]->AsNumber());

		NextPinId = FMath::Max(NextPinId, P.Id + 1);
		Pins.Add(MoveTemp(P));
	}
	UE_LOG(LogTemp, Log, TEXT("CoH playtest pins: loaded %d saved issue pin(s) from %s"), Pins.Num(), *JsonPath());
}

void UCoHLocationTagSubsystem::SavePins()
{
	TArray<TSharedPtr<FJsonValue>> Arr;
	FString Csv = TEXT("id,timestamp,reporter,map,zone_id,zone_name,category,x_m,y_m,z_m,x_cm,y_cm,z_cm,yaw,time_of_day,resolved,screenshot,note\n");

	auto EscapeCsv = [](FString S) -> FString
	{
		S.ReplaceInline(TEXT("\""), TEXT("\"\""));
		S.ReplaceInline(TEXT("\r"), TEXT(" "));
		S.ReplaceInline(TEXT("\n"), TEXT(" "));
		return TEXT("\"") + S + TEXT("\"");
	};

	for (const FCoHIssuePinRecord& P : Pins)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("id"), P.Id);
		O->SetStringField(TEXT("timestamp"), P.Timestamp);
		O->SetStringField(TEXT("reporter"), P.Reporter);
		O->SetStringField(TEXT("map"), P.MapName);
		O->SetStringField(TEXT("zoneId"), P.ZoneId);
		O->SetStringField(TEXT("zoneName"), P.ZoneName);
		O->SetStringField(TEXT("category"), P.Category);
		O->SetStringField(TEXT("note"), P.Note);
		O->SetStringField(TEXT("screenshot"), P.ScreenshotFile);
		O->SetBoolField(TEXT("resolved"), P.bResolved);
		O->SetNumberField(TEXT("timeOfDay"), P.TimeOfDay);
		TArray<TSharedPtr<FJsonValue>> LocV = {
			MakeShared<FJsonValueNumber>(P.LocationCm.X),
			MakeShared<FJsonValueNumber>(P.LocationCm.Y),
			MakeShared<FJsonValueNumber>(P.LocationCm.Z)
		};
		O->SetArrayField(TEXT("loc_cm"), LocV);
		TArray<TSharedPtr<FJsonValue>> RotV = {
			MakeShared<FJsonValueNumber>(P.CameraRot.Pitch),
			MakeShared<FJsonValueNumber>(P.CameraRot.Yaw),
			MakeShared<FJsonValueNumber>(P.CameraRot.Roll)
		};
		O->SetArrayField(TEXT("cam_rot"), RotV);
		Arr.Add(MakeShared<FJsonValueObject>(O));

		Csv += FString::Printf(TEXT("%d,%s,%s,%s,%s,%s,%s,%.2f,%.2f,%.2f,%.0f,%.0f,%.0f,%.1f,%.2f,%d,%s,%s\n"),
			P.Id, *EscapeCsv(P.Timestamp), *EscapeCsv(P.Reporter), *EscapeCsv(P.MapName),
			*EscapeCsv(P.ZoneId), *EscapeCsv(P.ZoneName), *EscapeCsv(P.Category),
			P.LocationCm.X / 100.0, P.LocationCm.Y / 100.0, P.LocationCm.Z / 100.0,
			P.LocationCm.X, P.LocationCm.Y, P.LocationCm.Z,
			P.CameraRot.Yaw, P.TimeOfDay, P.bResolved ? 1 : 0,
			*EscapeCsv(P.ScreenshotFile), *EscapeCsv(P.Note));
	}

	FString OutJson;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	FJsonSerializer::Serialize(Arr, Writer);
	FFileHelper::SaveStringToFile(OutJson, *JsonPath());
	FFileHelper::SaveStringToFile(Csv, *CsvPath());
}

void UCoHLocationTagSubsystem::SpawnBeaconForPin(UWorld* World, const FCoHIssuePinRecord& Rec)
{
	if (!World || Rec.bResolved) return;
	for (TActorIterator<ACoHIssuePin> It(World); It; ++It)
		if (It->PinId == Rec.Id) return;

	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ACoHIssuePin* Pin = World->SpawnActor<ACoHIssuePin>(Rec.LocationCm, FRotator::ZeroRotator, SP))
	{
		Pin->SetupPin(Rec.Id, Rec.Category, Rec.Note);
	}
}

void UCoHLocationTagSubsystem::SpawnWorldPinsForMap(UWorld* World)
{
	if (!World) return;
	LoadPins();
	const FString MapName = World->GetMapName();
	int32 Count = 0;
	for (const FCoHIssuePinRecord& P : Pins)
	{
		if (!P.bResolved && P.MapName.Equals(MapName, ESearchCase::IgnoreCase))
		{
			SpawnBeaconForPin(World, P);
			++Count;
		}
	}
	if (Count > 0)
		UE_LOG(LogTemp, Log, TEXT("CoH playtest pins: restored %d unresolved world pin(s) on %s"), Count, *MapName);
}

FCoHIssuePinRecord UCoHLocationTagSubsystem::AddPin(APlayerController* PC, const FString& Category, const FString& Note, bool bTakeScreenshot)
{
	LoadPins();
	FCoHIssuePinRecord Rec;
	Rec.Id = NextPinId++;
	Rec.Timestamp = FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M:%S"));
	Rec.Category = Category.IsEmpty() ? TEXT("Visual") : Category;
	Rec.Note = Note.TrimStartAndEnd();

	UWorld* W = PC ? PC->GetWorld() : nullptr;
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (W) Rec.MapName = W->GetMapName();
	if (Pawn)
	{
		Rec.LocationCm = Pawn->GetActorLocation();
		if (const UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Pawn))
			Rec.Reporter = Prog->Hero.Name;
	}
	if (Rec.Reporter.IsEmpty()) Rec.Reporter = FPlatformProcess::UserName();
	if (PC && PC->PlayerCameraManager) Rec.CameraRot = PC->PlayerCameraManager->GetCameraRotation();
	else if (Pawn) Rec.CameraRot = Pawn->GetActorRotation();

	ResolveZoneAt(W, Rec.LocationCm, Rec.ZoneId, Rec.ZoneName);
	if (const ACoHDayNightDirector* DN = ACoHDayNightDirector::Get(W))
		Rec.TimeOfDay = DN->CurrentHour;

	if (bTakeScreenshot && W && W->GetNetMode() != NM_DedicatedServer)
	{
		const FString ShotsDir = ReportsDir() / TEXT("shots");
		IFileManager::Get().MakeDirectory(*ShotsDir, true);
		const FString ShotPath = ShotsDir / FString::Printf(TEXT("pin_%03d_%s.png"), Rec.Id, *Rec.ZoneId);
		Rec.ScreenshotFile = ShotPath;
		FScreenshotRequest::RequestScreenshot(ShotPath, false, false);
	}

	Pins.Add(Rec);
	SavePins();
	// Delay spawning the 3D vertical beacon by 0.25s when capturing a screenshot so the pole never blocks the photo!
	if (bTakeScreenshot && W && W->GetNetMode() != NM_DedicatedServer)
	{
		TWeakObjectPtr<UCoHLocationTagSubsystem> WeakSelf(this);
		TWeakObjectPtr<UWorld> WeakWorld(W);
		FTimerHandle PinTimer;
		W->GetTimerManager().SetTimer(PinTimer, [WeakSelf, WeakWorld, Rec]()
		{
			if (WeakSelf.IsValid() && WeakWorld.IsValid())
				WeakSelf->SpawnBeaconForPin(WeakWorld.Get(), Rec);
		}, 0.25f, false);
	}
	else
	{
		SpawnBeaconForPin(W, Rec);
	}

	// If this player is a joined client, also relay the pin to the hosting server so ALL testers'
	// reports automatically collect in the host's Saved/PlaytestReports/ and drop beacons in the host's world!
	if (W && W->GetNetMode() == NM_Client)
	{
		if (ACoHHeroCharacter* Hero = Cast<ACoHHeroCharacter>(Pawn))
		{
			Hero->ServerReportIssuePin(Rec.Reporter, Rec.Category, Rec.Note, Rec.LocationCm, Rec.CameraRot);
		}
	}

	// Copy clean Unreal X,Y,Z + Discord/chat-ready report line straight to clipboard!
	const FString ClipLine = FString::Printf(
		TEXT("[PIN #%d | %s] %s (%s) | X=%.0f Y=%.0f Z=%.0f | Yaw=%.0f (%s) | Time=%02d:%02d | By=%s | %s"),
		Rec.Id, *Rec.Category.ToUpper(), *Rec.ZoneName, *Rec.MapName,
		Rec.LocationCm.X, Rec.LocationCm.Y, Rec.LocationCm.Z,
		Rec.CameraRot.Yaw, *CompassFromYaw(Rec.CameraRot.Yaw),
		FMath::FloorToInt(Rec.TimeOfDay), FMath::FloorToInt(FMath::Frac(Rec.TimeOfDay) * 60.f),
		*Rec.Reporter,
		Rec.Note.IsEmpty() ? TEXT("(no note)") : *Rec.Note);
	FPlatformApplicationMisc::ClipboardCopy(*ClipLine);

	UE_LOG(LogTemp, Log, TEXT("CoH playtest pin SAVED: %s"), *ClipLine);
	return Rec;
}

FCoHIssuePinRecord UCoHLocationTagSubsystem::AddRemotePin(UWorld* World, const FString& Reporter, const FString& Category, const FString& Note, const FVector& LocCm, const FRotator& CamRot)
{
	LoadPins();
	FCoHIssuePinRecord Rec;
	Rec.Id = NextPinId++;
	Rec.Timestamp = FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M:%S"));
	Rec.Reporter = Reporter.IsEmpty() ? TEXT("ClientTester") : Reporter.Left(48);
	Rec.Category = Category.IsEmpty() ? TEXT("Visual") : Category.Left(32);
	Rec.Note = Note.TrimStartAndEnd().Left(320);
	Rec.LocationCm = LocCm;
	Rec.CameraRot = CamRot;
	if (World) Rec.MapName = World->GetMapName();

	ResolveZoneAt(World, Rec.LocationCm, Rec.ZoneId, Rec.ZoneName);
	if (const ACoHDayNightDirector* DN = ACoHDayNightDirector::Get(World))
		Rec.TimeOfDay = DN->CurrentHour;

	Pins.Add(Rec);
	SavePins();
	SpawnBeaconForPin(World, Rec);

	const FString Msg = FString::Printf(
		TEXT("[CLIENT PIN #%d by %s | %s] %s (X=%.0f Y=%.0f Z=%.0f): %s  [Shift+F9 -> GO TO]"),
		Rec.Id, *Rec.Reporter, *Rec.Category.ToUpper(), *Rec.ZoneName,
		Rec.LocationCm.X, Rec.LocationCm.Y, Rec.LocationCm.Z,
		Rec.Note.IsEmpty() ? TEXT("(no note)") : *Rec.Note);
	if (GEngine)
		GEngine->AddOnScreenDebugMessage(7205 + (Rec.Id % 8), 8.f, FColor(120, 240, 255), Msg);

	UE_LOG(LogTemp, Log, TEXT("CoH playtest REMOTE pin SAVED on host: %s"), *Msg);
	return Rec;
}

bool UCoHLocationTagSubsystem::ResolvePin(int32 PinId, UWorld* World)
{
	LoadPins();
	for (FCoHIssuePinRecord& P : Pins)
	{
		if (P.Id == PinId)
		{
			P.bResolved = true;
			SavePins();
			if (World)
			{
				for (TActorIterator<ACoHIssuePin> It(World); It; ++It)
					if (It->PinId == PinId) { It->Destroy(); break; }
			}
			return true;
		}
	}
	return false;
}

bool UCoHLocationTagSubsystem::TeleportToPin(APlayerController* PC, int32 PinId)
{
	LoadPins();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn) return false;
	for (const FCoHIssuePinRecord& P : Pins)
	{
		if (P.Id == PinId)
		{
			Pawn->SetActorLocation(P.LocationCm + FVector(0.f, 0.f, 20.f), false, nullptr, ETeleportType::TeleportPhysics);
			PC->SetControlRotation(P.CameraRot);
			UE_LOG(LogTemp, Log, TEXT("CoH playtest pin: teleported to PIN #%d (%s)"), PinId, *P.ZoneName);
			return true;
		}
	}
	return false;
}

int32 UCoHLocationTagSubsystem::CountUnresolvedForMap(const FString& MapName) const
{
	int32 C = 0;
	for (const FCoHIssuePinRecord& P : Pins)
		if (!P.bResolved && P.MapName.Equals(MapName, ESearchCase::IgnoreCase)) ++C;
	return C;
}

// ---------------------------------------------------------------------------
// SCoHLocationHud — Compact Always-On-Screen Location & Quick-Tag Bar
// ---------------------------------------------------------------------------

void SCoHLocationHud::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::SelfHitTestInvisible);
	PC = InArgs._PlayerController;
	OpenTagDelegate = InArgs._OnOpenTagModal;
	OpenListDelegate = InArgs._OnOpenPinList;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	ChildSlot
	.HAlign(HAlign_Right)
	.VAlign(VAlign_Top)
	.Padding(FMargin(0.f, 76.f, 14.f, 0.f))
	[
		SAssignNew(RootBorder, SBorder)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.04f, 0.08f, 0.16f, 0.84f))
		.Padding(FMargin(10.f, 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(ZoneText, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.ColorAndOpacity(FLinearColor(1.f, 0.86f, 0.34f, 1.f))
				.Text(FText::FromString(TEXT("PARAGON CITY")))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f, 2.f, 0.f, 5.f)
			[
				SAssignNew(CoordsText, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.ColorAndOpacity(FLinearColor(0.84f, 0.92f, 1.f, 1.f))
				.Text(FText::FromString(TEXT("X: 0  Y: 0  Z: 0")))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 5.f, 0.f)
				[
					SNew(SButton)
					.IsFocusable(false)
					.ContentPadding(FMargin(7.f, 3.f))
					.OnClicked_Lambda([this]() { OpenTagDelegate.ExecuteIfBound(); return FReply::Handled(); })
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.Text(FText::FromString(TEXT("TAG ISSUE (F9)")))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 5.f, 0.f)
				[
					SNew(SButton)
					.IsFocusable(false)
					.ContentPadding(FMargin(7.f, 3.f))
					.OnClicked_Lambda([this]() { OpenListDelegate.ExecuteIfBound(); return FReply::Handled(); })
					[
						SAssignNew(PinCountText, STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.Text(FText::FromString(TEXT("PINS (0)")))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.IsFocusable(false)
					.Visibility_Lambda([this]() {
						APlayerController* C = PC.Get();
						APawn* P = C ? C->GetPawn() : nullptr;
						return (P && P->HasAuthority()) ? EVisibility::Visible : EVisibility::Collapsed;
					})
					.ContentPadding(FMargin(7.f, 3.f))
					.OnClicked_Lambda([this]() {
						if (APlayerController* C = PC.Get())
							if (ACoHHeroCharacter* H = Cast<ACoHHeroCharacter>(C->GetPawn()))
								H->ToggleGMMode();
						return FReply::Handled();
					})
					[
						SAssignNew(GmBtnText, STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8))
						.Text(FText::FromString(TEXT("GM: OFF (F6)")))
					]
				]
			]
		]
	];
}

void SCoHLocationHud::ToggleVisible()
{
	bVisible = !bVisible;
	if (RootBorder.IsValid())
		RootBorder->SetVisibility(bVisible ? EVisibility::Visible : EVisibility::Collapsed);
}

void SCoHLocationHud::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!bVisible) return;
	const double Now = FPlatformTime::Seconds();
	if (Now < NextRefreshAt) return;
	NextRefreshAt = Now + 0.15;

	APlayerController* Controller = PC.Get();
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	UWorld* W = Pawn ? Pawn->GetWorld() : nullptr;
	if (!Pawn || !W) return;

	const FVector Loc = Pawn->GetActorLocation();
	FString ZId, ZName;
	UCoHLocationTagSubsystem::ResolveZoneAt(W, Loc, ZId, ZName);
	const float Yaw = Controller->PlayerCameraManager ? Controller->PlayerCameraManager->GetCameraRotation().Yaw : Pawn->GetActorRotation().Yaw;
	const FString Compass = UCoHLocationTagSubsystem::CompassFromYaw(Yaw);

	float Hour = 12.f;
	if (const ACoHDayNightDirector* DN = ACoHDayNightDirector::Get(W)) Hour = DN->CurrentHour;

	if (ZoneText.IsValid())
	{
		ZoneText->SetText(FText::FromString(FString::Printf(TEXT("%s  |  %02d:%02d  |  F7 Hide"),
			*ZName.ToUpper(), FMath::FloorToInt(Hour), FMath::FloorToInt(FMath::Frac(Hour) * 60.f))));
	}
	if (CoordsText.IsValid())
	{
		CoordsText->SetText(FText::FromString(FString::Printf(TEXT("X: %.0f  Y: %.0f  Z: %.0f  |  %.0f %s"),
			Loc.X, Loc.Y, Loc.Z, FMath::Fmod(Yaw + 360.f, 360.f), *Compass)));
	}
	if (PinCountText.IsValid())
	{
		int32 Count = 0;
		if (UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(W))
			Count = Sub->CountUnresolvedForMap(W->GetMapName());
		PinCountText->SetText(FText::FromString(FString::Printf(TEXT("PINS (%d)"), Count)));
	}
	if (GmBtnText.IsValid())
	{
		const ACoHHeroCharacter* Hero = Cast<ACoHHeroCharacter>(Pawn);
		const bool bGm = Hero && Hero->bGMMode;
		GmBtnText->SetText(FText::FromString(bGm ? TEXT("GM: ON (F6)") : TEXT("GM: OFF (F6)")));
		GmBtnText->SetColorAndOpacity(bGm ? FLinearColor(0.30f, 0.95f, 1.f, 1.f) : FLinearColor(0.85f, 0.85f, 0.85f, 1.f));
	}
}

// ---------------------------------------------------------------------------
// SCoHIssueTagModal — F9 Playtest Issue Tagging Popup
// ---------------------------------------------------------------------------

void SCoHIssueTagModal::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	CloseDelegate = InArgs._OnClose;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	FString LocSummary = TEXT("Current Location");
	if (APlayerController* Controller = PC.Get())
	{
		if (APawn* Pawn = Controller->GetPawn())
		{
			const FVector Loc = Pawn->GetActorLocation();
			FString ZId, ZName;
			UCoHLocationTagSubsystem::ResolveZoneAt(Pawn->GetWorld(), Loc, ZId, ZName);
			LocSummary = FString::Printf(TEXT("%s (%s)  |  X: %.0f  Y: %.0f  Z: %.0f"),
				*ZName, *Pawn->GetWorld()->GetMapName(), Loc.X, Loc.Y, Loc.Z);
		}
	}

	static const TCHAR* Cats[] = {
		TEXT("Lighting"), TEXT("Collision"), TEXT("Floating/Gap"),
		TEXT("Traffic/Crowd"), TEXT("NPC/Enemy"), TEXT("Visual"), TEXT("Gameplay")
	};
	TSharedRef<SHorizontalBox> CatRow1 = SNew(SHorizontalBox);
	TSharedRef<SHorizontalBox> CatRow2 = SNew(SHorizontalBox);
	for (int32 i = 0; i < UE_ARRAY_COUNT(Cats); ++i)
	{
		const FString CatStr = Cats[i];
		TSharedRef<SHorizontalBox> Row = (i < 4) ? CatRow1 : CatRow2;
		Row->AddSlot().FillWidth(1.f).Padding(2.f)
		[
			SNew(SButton)
			.ContentPadding(FMargin(6.f, 5.f))
			.OnClicked(this, &SCoHIssueTagModal::OnSelectCategory, CatStr)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.Justification(ETextJustify::Center)
				.Text(FText::FromString(CatStr))
			]
		];
	}

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SBorder)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.16f, 0.96f))
		.Padding(FMargin(22.f, 18.f))
		[
			SNew(SBox)
			.WidthOverride(520.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
					.ColorAndOpacity(FLinearColor(1.f, 0.86f, 0.32f, 1.f))
					.Text(FText::FromString(TEXT("TAG MAP LOCATION ISSUE")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 12.f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.ColorAndOpacity(FLinearColor(0.75f, 0.88f, 1.f, 1.f))
					.Text(FText::FromString(LocSummary))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SAssignNew(SelectedCatText, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ColorAndOpacity(FLinearColor::White)
					.Text(FText::FromString(TEXT("Category: Visual")))
				]
				+ SVerticalBox::Slot().AutoHeight()[CatRow1]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 12.f)[CatRow2]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ColorAndOpacity(FLinearColor::White)
					.Text(FText::FromString(TEXT("Describe the issue (saved to JSON/CSV + screenshot + copied to clipboard):")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
				[
					SAssignNew(NoteBox, SEditableTextBox)
					.HintText(FText::FromString(TEXT("e.g. Dark alley needs streetlight, floating car, missing curb collision...")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
				[
					SAssignNew(FeedbackText, STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.ColorAndOpacity(FLinearColor(0.30f, 0.95f, 0.50f, 1.f))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 8.f, 0.f)
					[
						SNew(SButton)
						.ContentPadding(FMargin(12.f, 9.f))
						.OnClicked(this, &SCoHIssueTagModal::OnSaveClicked)
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
							.Justification(ETextJustify::Center)
							.Text(FText::FromString(TEXT("SAVE PIN + SCREENSHOT + COPY")))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.ContentPadding(FMargin(16.f, 9.f))
						.OnClicked(this, &SCoHIssueTagModal::OnCancelClicked)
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
}

FReply SCoHIssueTagModal::OnSelectCategory(FString Cat)
{
	SelectedCategory = Cat;
	if (SelectedCatText.IsValid())
		SelectedCatText->SetText(FText::FromString(TEXT("Category: ") + SelectedCategory));
	return FReply::Handled();
}

FReply SCoHIssueTagModal::OnSaveClicked()
{
	if (APlayerController* Controller = PC.Get())
	{
		if (UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(Controller))
		{
			const FString Note = NoteBox.IsValid() ? NoteBox->GetText().ToString() : FString();
			const FCoHIssuePinRecord Rec = Sub->AddPin(Controller, SelectedCategory, Note, true);
			if (FeedbackText.IsValid())
				FeedbackText->SetText(FText::FromString(FString::Printf(
					TEXT("Saved PIN #%d to Saved/PlaytestReports/ & copied to clipboard!"), Rec.Id)));
		}
	}
	CloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

FReply SCoHIssueTagModal::OnCancelClicked()
{
	CloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

// ---------------------------------------------------------------------------
// SCoHIssueListModal — Browse, Teleport To, and Resolve Saved Map Pins
// ---------------------------------------------------------------------------

void SCoHIssueListModal::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	CloseDelegate = InArgs._OnClose;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SBorder)
		.BorderImage(White)
		.BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.16f, 0.96f))
		.Padding(FMargin(22.f, 18.f))
		[
			SNew(SBox)
			.WidthOverride(640.f)
			.HeightOverride(460.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
						.ColorAndOpacity(FLinearColor(1.f, 0.86f, 0.32f, 1.f))
						.Text(FText::FromString(TEXT("TAGGED MAP ISSUES (Saved/PlaytestReports)")))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.ContentPadding(FMargin(10.f, 5.f))
						.OnClicked(this, &SCoHIssueListModal::OnCopyAllClicked)
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
							.Text(FText::FromString(TEXT("COPY ALL")))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton)
						.ContentPadding(FMargin(12.f, 5.f))
						.OnClicked(this, &SCoHIssueListModal::OnCloseClicked)
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
							.Text(FText::FromString(TEXT("CLOSE")))
						]
					]
				]
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(ListBox, SVerticalBox)
					]
				]
			]
		]
	];

	RebuildList();
}

void SCoHIssueListModal::RebuildList()
{
	if (!ListBox.IsValid()) return;
	ListBox->ClearChildren();

	APlayerController* Controller = PC.Get();
	UWorld* W = Controller ? Controller->GetWorld() : nullptr;
	UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(W);
	if (!Sub || !W) return;

	const FString CurMap = W->GetMapName();
	const FSlateBrush* White = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
	int32 Shown = 0;

	for (int32 i = Sub->GetPins().Num() - 1; i >= 0; --i)
	{
		const FCoHIssuePinRecord& P = Sub->GetPins()[i];
		if (P.bResolved || !P.MapName.Equals(CurMap, ESearchCase::IgnoreCase)) continue;
		++Shown;

		const FString Line1 = FString::Printf(TEXT("PIN #%d [%s] — %s  |  X=%.0f Y=%.0f Z=%.0f  (%s)"),
			P.Id, *P.Category.ToUpper(), *P.ZoneName,
			P.LocationCm.X, P.LocationCm.Y, P.LocationCm.Z, *P.Reporter);
		const FString Line2 = P.Note.IsEmpty() ? TEXT("(no note)") : P.Note;

		ListBox->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
		[
			SNew(SBorder)
			.BorderImage(White)
			.BorderBackgroundColor(FLinearColor(0.09f, 0.13f, 0.23f, 1.f))
			.Padding(FMargin(10.f, 7.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						.ColorAndOpacity(UCoHLocationTagSubsystem::ColorForCategory(P.Category))
						.Text(FText::FromString(Line1))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
						.ColorAndOpacity(FLinearColor(0.92f, 0.94f, 0.98f, 1.f))
						.AutoWrapText(true)
						.Text(FText::FromString(Line2))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 4.f, 0.f)
				[
					SNew(SButton)
					.ContentPadding(FMargin(8.f, 5.f))
					.OnClicked(this, &SCoHIssueListModal::OnTeleportClicked, P.Id)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
						.Text(FText::FromString(TEXT("GO TO")))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ContentPadding(FMargin(8.f, 5.f))
					.OnClicked(this, &SCoHIssueListModal::OnResolveClicked, P.Id)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
						.Text(FText::FromString(TEXT("DONE")))
					]
				]
			]
		];
	}

	if (Shown == 0)
	{
		ListBox->AddSlot().AutoHeight().Padding(10.f)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
			.ColorAndOpacity(FLinearColor(0.7f, 0.78f, 0.88f, 1.f))
			.Text(FText::FromString(TEXT("No open issue pins on this map yet. Press F9 anywhere to drop a pin!")))
		];
	}
}

FReply SCoHIssueListModal::OnTeleportClicked(int32 PinId)
{
	if (APlayerController* Controller = PC.Get())
		if (UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(Controller))
			Sub->TeleportToPin(Controller, PinId);
	CloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

FReply SCoHIssueListModal::OnResolveClicked(int32 PinId)
{
	if (APlayerController* Controller = PC.Get())
		if (UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(Controller))
			Sub->ResolvePin(PinId, Controller->GetWorld());
	RebuildList();
	return FReply::Handled();
}

FReply SCoHIssueListModal::OnCopyAllClicked()
{
	APlayerController* Controller = PC.Get();
	UWorld* W = Controller ? Controller->GetWorld() : nullptr;
	UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(W);
	if (!Sub || !W) return FReply::Handled();

	FString Summary;
	for (const FCoHIssuePinRecord& P : Sub->GetPins())
	{
		if (P.bResolved) continue;
		Summary += FString::Printf(TEXT("[PIN #%d | %s] %s (%s) | X=%.0f Y=%.0f Z=%.0f | By=%s | %s\n"),
			P.Id, *P.Category.ToUpper(), *P.ZoneName, *P.MapName,
			P.LocationCm.X, P.LocationCm.Y, P.LocationCm.Z,
			*P.Reporter, P.Note.IsEmpty() ? TEXT("(no note)") : *P.Note);
	}
	if (!Summary.IsEmpty()) FPlatformApplicationMisc::ClipboardCopy(*Summary);
	return FReply::Handled();
}

FReply SCoHIssueListModal::OnCloseClicked()
{
	CloseDelegate.ExecuteIfBound();
	return FReply::Handled();
}

// ---------------------------------------------------------------------------
// Console Commands
// ---------------------------------------------------------------------------

static FAutoConsoleCommandWithWorldAndArgs GCoHPinCmd(
	TEXT("coh.Pin"),
	TEXT("Quickly drop a playtest issue pin here: coh.Pin <Category> <Note...>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(World);
		if (!PC || !Sub) return;
		const FString Cat = Args.Num() >= 1 ? Args[0] : TEXT("Visual");
		FString Note;
		for (int32 i = 1; i < Args.Num(); ++i) Note += (i > 1 ? TEXT(" ") : TEXT("")) + Args[i];
		Sub->AddPin(PC, Cat, Note, true);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCoHGotoPinCmd(
	TEXT("coh.GotoPin"),
	TEXT("Teleport directly to a saved playtest issue pin by ID: coh.GotoPin <id>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		UCoHLocationTagSubsystem* Sub = UCoHLocationTagSubsystem::Get(World);
		if (!PC || !Sub || Args.Num() == 0) return;
		Sub->TeleportToPin(PC, FCString::Atoi(*Args[0]));
	}));
