#include "CoHNemesis.h"
#include "CoHCombat.h"
#include "CoHEffects.h"
#include "CoHGameRules.h"
#include "CoHHeroCharacter.h"
#include "CoHHeroProgress.h"
#include "CoHStory.h"
#include "CoHWorldGameplay.h"

#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

// ---------------------------------------------------------------------------
// FCoHRivalRecord helpers
// ---------------------------------------------------------------------------

FString FCoHRivalRecord::StageTitle(int32 InStage)
{
	switch (FMath::Clamp(InStage, 0, 5))
	{
	case 0: return TEXT("Marked");
	case 1: return TEXT("Rising");
	case 2: return TEXT("Crew Boss");
	case 3: return TEXT("Gang Legend");
	case 4: return TEXT("Breakout");
	default: return TEXT("Supervillain");
	}
}

FString FCoHRivalRecord::EscapeMethodLabel(ECoHEscapeMethod Method)
{
	switch (Method)
	{
	case ECoHEscapeMethod::SmokeBombSprint: return TEXT("SMOKE BOMB FLEE");
	case ECoHEscapeMethod::PortalWarp: return TEXT("DIMENSIONAL PORTAL WARP");
	case ECoHEscapeMethod::JetpackLiftOff: return TEXT("JETPACK LIFT-OFF");
	case ECoHEscapeMethod::SuperLeapEscape: return TEXT("SUPER-LEAP ESCAPE");
	default: return TEXT("ESCAPE");
	}
}

// ---------------------------------------------------------------------------
// UCoHNemesisSubsystem
// ---------------------------------------------------------------------------

void UCoHNemesisSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UE_LOG(LogTemp, Log, TEXT("CoH Nemesis subsystem initialized"));
}

void UCoHNemesisSubsystem::Deinitialize()
{
	Cache.Reset();
	Super::Deinitialize();
}

UCoHNemesisSubsystem* UCoHNemesisSubsystem::Get(const UObject* WorldContext)
{
	if (!WorldContext) return nullptr;
	if (UWorld* W = WorldContext->GetWorld())
		if (UGameInstance* GI = W->GetGameInstance())
			return GI->GetSubsystem<UCoHNemesisSubsystem>();
	return nullptr;
}

FString UCoHNemesisSubsystem::HeroNameOf(const APawn* Hero)
{
	if (!Hero) return TEXT("Hero");
	if (const UCoHHeroProgress* P = UCoHHeroProgress::Of(Hero))
	{
		if (!P->Hero.Name.IsEmpty()) return P->Hero.Name;
		if (!P->SaveFile.IsEmpty()) return FPaths::GetBaseFilename(P->SaveFile);
	}
	if (const UCoHPowerComponent* Pow = UCoHPowerComponent::Of(Hero))
		if (!Pow->DisplayName.IsEmpty()) return Pow->DisplayName;
	return TEXT("Hero");
}

static FString SafeFileToken(const FString& In)
{
	FString Out = In;
	Out.TrimStartAndEndInline();
	if (Out.IsEmpty()) return TEXT("Hero");
	for (TCHAR& Ch : Out)
	{
		if (!FChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('-') && Ch != TEXT(' '))
			Ch = TEXT('_');
	}
	return Out;
}

FString UCoHNemesisSubsystem::RivalsFileForHero(const FString& HeroName) const
{
	const FString Dir = UCoHHeroProgress::LocalHeroDir();
	IFileManager::Get().MakeDirectory(*Dir, true);
	return Dir / (SafeFileToken(HeroName) + TEXT(".rivals.json"));
}

FString UCoHNemesisSubsystem::DamageTypeToName(ECoHDamage Type)
{
	switch (Type)
	{
	case ECoHDamage::Smashing: return TEXT("Smashing");
	case ECoHDamage::Lethal: return TEXT("Lethal");
	case ECoHDamage::Fire: return TEXT("Fire");
	case ECoHDamage::Cold: return TEXT("Cold");
	case ECoHDamage::Energy: return TEXT("Energy");
	case ECoHDamage::NegativeEnergy: return TEXT("Negative Energy");
	case ECoHDamage::Psionic: return TEXT("Psionic");
	case ECoHDamage::Toxic: return TEXT("Toxic");
	default: return TEXT("Smashing");
	}
}

bool UCoHNemesisSubsystem::ParseDamageTypeName(const FString& Name, ECoHDamage& Out)
{
	if (Name.Equals(TEXT("Smashing"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Smashing; return true; }
	if (Name.Equals(TEXT("Lethal"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Lethal; return true; }
	if (Name.Equals(TEXT("Fire"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Fire; return true; }
	if (Name.Equals(TEXT("Cold"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Cold; return true; }
	if (Name.Equals(TEXT("Energy"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Energy; return true; }
	if (Name.Contains(TEXT("Negative"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::NegativeEnergy; return true; }
	if (Name.Equals(TEXT("Psionic"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Psionic; return true; }
	if (Name.Equals(TEXT("Toxic"), ESearchCase::IgnoreCase)) { Out = ECoHDamage::Toxic; return true; }
	return false;
}

FString UCoHNemesisSubsystem::DamageTypeToAttrib(ECoHDamage Type)
{
	switch (Type)
	{
	case ECoHDamage::Smashing: return TEXT("kSmashing_Dmg");
	case ECoHDamage::Lethal: return TEXT("kLethal_Dmg");
	case ECoHDamage::Fire: return TEXT("kFire_Dmg");
	case ECoHDamage::Cold: return TEXT("kCold_Dmg");
	case ECoHDamage::Energy: return TEXT("kEnergy_Dmg");
	case ECoHDamage::NegativeEnergy: return TEXT("kNegative_Energy_Dmg");
	case ECoHDamage::Psionic: return TEXT("kPsionic_Dmg");
	case ECoHDamage::Toxic: return TEXT("kToxic_Dmg");
	default: return TEXT("kSmashing_Dmg");
	}
}

FString UCoHNemesisSubsystem::RankForStage(int32 Stage)
{
	if (Stage >= 4) return TEXT("Archvillain");
	if (Stage >= 2) return TEXT("Elite Boss");
	return TEXT("Boss");
}

ECoHEscapeMethod UCoHNemesisSubsystem::PickEscapeMethodForFaction(const FString& Faction, ECoHEscapeMethod Avoid)
{
	TArray<ECoHEscapeMethod> Preferred;
	const FString F = Faction.ToLower();
	if (F.Contains(TEXT("clockwork")) || F.Contains(TEXT("arachnos")) || F.Contains(TEXT("nemesis"))
		|| F.Contains(TEXT("5th")) || F.Contains(TEXT("council")) || F.Contains(TEXT("sky")) || F.Contains(TEXT("crey")))
	{
		Preferred = { ECoHEscapeMethod::JetpackLiftOff, ECoHEscapeMethod::SmokeBombSprint, ECoHEscapeMethod::PortalWarp };
	}
	else if (F.Contains(TEXT("circle")) || F.Contains(TEXT("thorn")) || F.Contains(TEXT("vahzilok"))
		|| F.Contains(TEXT("carnival")) || F.Contains(TEXT("banished")) || F.Contains(TEXT("cot")))
	{
		Preferred = { ECoHEscapeMethod::PortalWarp, ECoHEscapeMethod::SmokeBombSprint, ECoHEscapeMethod::SuperLeapEscape };
	}
	else if (F.Contains(TEXT("troll")) || F.Contains(TEXT("outcast")) || F.Contains(TEXT("freak"))
		|| F.Contains(TEXT("warrior")) || F.Contains(TEXT("devouring")))
	{
		Preferred = { ECoHEscapeMethod::SuperLeapEscape, ECoHEscapeMethod::SmokeBombSprint, ECoHEscapeMethod::JetpackLiftOff };
	}
	else
	{
		Preferred = { ECoHEscapeMethod::SmokeBombSprint, ECoHEscapeMethod::SuperLeapEscape, ECoHEscapeMethod::PortalWarp, ECoHEscapeMethod::JetpackLiftOff };
	}

	for (ECoHEscapeMethod M : Preferred)
	{
		if (M != Avoid) return M;
	}
	return Preferred[0];
}

FString UCoHNemesisSubsystem::GenerateSupervillainName(const FString& Faction, const FString& BaseName)
{
	static const TCHAR* HellionNames[] = { TEXT("Cinderfang"), TEXT("Pyroclast"), TEXT("Ashbrand"), TEXT("Brimstone Jack"), TEXT("Scorchmark"), TEXT("Blazeheart") };
	static const TCHAR* SkullNames[] = { TEXT("Bonebreaker"), TEXT("Grimjaw"), TEXT("Marrow"), TEXT("Deadeye Vance"), TEXT("Gravewalker"), TEXT("Rattlebone") };
	static const TCHAR* ClockworkNames[] = { TEXT("Gearwright Prime"), TEXT("Brass Warden"), TEXT("Iron Pendulum"), TEXT("Voltsprocket"), TEXT("Cogmaster X") };
	static const TCHAR* VahzilokNames[] = { TEXT("Dr. Mortis"), TEXT("Stitchwork"), TEXT("Cadaver Rex"), TEXT("Blightsurgeon"), TEXT("Plagueweaver") };
	static const TCHAR* OutcastNames[] = { TEXT("Stormvein"), TEXT("Cryoshard"), TEXT("Voltstrike"), TEXT("Frostburn"), TEXT("Fluxbane") };
	static const TCHAR* CircleNames[] = { TEXT("Malakor"), TEXT("Thornweaver"), TEXT("Vexaris"), TEXT("Dreadspire"), TEXT("Hexlord Kael") };
	static const TCHAR* TrollNames[] = { TEXT("Cragfist"), TEXT("Rageskull"), TEXT("Bouldermaw"), TEXT("Supra-Rex"), TEXT("Bruiser Grim") };
	static const TCHAR* ArachnosNames[] = { TEXT("Venomfang"), TEXT("Black Widow Vex"), TEXT("Tarantula Rex"), TEXT("Webstalker"), TEXT("Crimson Fang") };
	static const TCHAR* FallbackNames[] = { TEXT("Ironclad"), TEXT("Nightshade"), TEXT("Vipera"), TEXT("Dreadnought"), TEXT("Shadowblade"), TEXT("Overlord Cross") };

	static const TCHAR* Epithets[] = {
		TEXT("the Relentless"), TEXT("the Scarred"), TEXT("of Paragon"), TEXT("the Unbroken"),
		TEXT("the Vengeful"), TEXT("the Cruel"), TEXT("the Ruthless"), TEXT("the Undying")
	};

	const FString F = Faction.ToLower();
	const TCHAR* Pick = FallbackNames[FMath::RandRange(0, UE_ARRAY_COUNT(FallbackNames) - 1)];
	if (F.Contains(TEXT("hellion"))) Pick = HellionNames[FMath::RandRange(0, UE_ARRAY_COUNT(HellionNames) - 1)];
	else if (F.Contains(TEXT("skull"))) Pick = SkullNames[FMath::RandRange(0, UE_ARRAY_COUNT(SkullNames) - 1)];
	else if (F.Contains(TEXT("clockwork"))) Pick = ClockworkNames[FMath::RandRange(0, UE_ARRAY_COUNT(ClockworkNames) - 1)];
	else if (F.Contains(TEXT("vahzilok"))) Pick = VahzilokNames[FMath::RandRange(0, UE_ARRAY_COUNT(VahzilokNames) - 1)];
	else if (F.Contains(TEXT("outcast"))) Pick = OutcastNames[FMath::RandRange(0, UE_ARRAY_COUNT(OutcastNames) - 1)];
	else if (F.Contains(TEXT("circle")) || F.Contains(TEXT("thorn"))) Pick = CircleNames[FMath::RandRange(0, UE_ARRAY_COUNT(CircleNames) - 1)];
	else if (F.Contains(TEXT("troll"))) Pick = TrollNames[FMath::RandRange(0, UE_ARRAY_COUNT(TrollNames) - 1)];
	else if (F.Contains(TEXT("arachnos"))) Pick = ArachnosNames[FMath::RandRange(0, UE_ARRAY_COUNT(ArachnosNames) - 1)];

	// 50% chance to append a comic-book epithet
	if (FMath::RandBool())
	{
		return FString::Printf(TEXT("%s %s"), Pick, Epithets[FMath::RandRange(0, UE_ARRAY_COUNT(Epithets) - 1)]);
	}
	return FString(Pick);
}

bool UCoHNemesisSubsystem::LoadRivals(const FString& HeroName, TArray<FCoHRivalRecord>& Out)
{
	Out.Reset();
	if (const TArray<FCoHRivalRecord>* Cached = Cache.Find(HeroName))
	{
		Out = *Cached;
		return true;
	}

	const FString File = RivalsFileForHero(HeroName);
	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *File))
	{
		Cache.Add(HeroName, Out);
		return false;
	}

	TSharedPtr<FJsonValue> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root)
	{
		Cache.Add(HeroName, Out);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (Root->Type == EJson::Array) List = &Root->AsArray();
	else if (Root->Type == EJson::Object) Root->AsObject()->TryGetArrayField(TEXT("rivals"), List);

	if (List)
	{
		for (const TSharedPtr<FJsonValue>& V : *List)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!V || !V->TryGetObject(Obj) || !Obj || !Obj->IsValid()) continue;
			const FJsonObject& O = **Obj;

			FCoHRivalRecord R;
			O.TryGetStringField(TEXT("id"), R.Id);
			O.TryGetStringField(TEXT("name"), R.Name);
			if (R.Name.IsEmpty()) continue;
			if (R.Id.IsEmpty()) R.Id = FGuid::NewGuid().ToString(EGuidFormats::Short);
			O.TryGetStringField(TEXT("faction"), R.Faction);
			O.TryGetStringField(TEXT("villainDef"), R.VillainDef);
			O.TryGetStringField(TEXT("rank"), R.Rank);
			O.TryGetStringField(TEXT("status"), R.Status);
			if (R.Status.IsEmpty()) R.Status = TEXT("at large");
			O.TryGetBoolField(TEXT("isNemesis"), R.bNemesis);
			O.TryGetNumberField(TEXT("level"), R.Level);
			O.TryGetNumberField(TEXT("stage"), R.Stage);
			O.TryGetNumberField(TEXT("grudge"), R.Grudge);
			O.TryGetNumberField(TEXT("arrests"), R.Arrests);
			O.TryGetStringField(TEXT("adaptedDamage"), R.AdaptedDamage);
			O.TryGetStringField(TEXT("lastZone"), R.LastZone);
			int32 MethodInt = (int32)ECoHEscapeMethod::SmokeBombSprint;
			if (O.TryGetNumberField(TEXT("escapeMethod"), MethodInt))
				R.EscapeMethod = (ECoHEscapeMethod)FMath::Clamp(MethodInt, 0, (int32)ECoHEscapeMethod::SuperLeapEscape);
			else
				R.EscapeMethod = PickEscapeMethodForFaction(R.Faction);
			O.TryGetNumberField(TEXT("breakoutReadyAt"), R.BreakoutReadyAt);

			const TArray<TSharedPtr<FJsonValue>>* Hist = nullptr;
			if (O.TryGetArrayField(TEXT("history"), Hist) && Hist)
			{
				for (const TSharedPtr<FJsonValue>& HV : *Hist)
				{
					const TSharedPtr<FJsonObject>* HO = nullptr;
					if (!HV || !HV->TryGetObject(HO) || !HO || !HO->IsValid()) continue;
					FCoHRivalHistoryItem Item;
					(*HO)->TryGetStringField(TEXT("t"), Item.Time);
					(*HO)->TryGetStringField(TEXT("event"), Item.Event);
					(*HO)->TryGetStringField(TEXT("hero"), Item.Hero);
					(*HO)->TryGetStringField(TEXT("power"), Item.Power);
					R.History.Add(MoveTemp(Item));
				}
			}
			Out.Add(MoveTemp(R));
		}
	}

	Out.Sort([](const FCoHRivalRecord& A, const FCoHRivalRecord& B)
	{
		if (A.IsForeverDefeated() != B.IsForeverDefeated()) return !A.IsForeverDefeated();
		if (A.bNemesis != B.bNemesis) return A.bNemesis;
		if (A.Stage != B.Stage) return A.Stage > B.Stage;
		return A.Grudge > B.Grudge;
	});

	Cache.Add(HeroName, Out);
	return true;
}

bool UCoHNemesisSubsystem::SaveRivals(const FString& HeroName, const TArray<FCoHRivalRecord>& In)
{
	TArray<FCoHRivalRecord> Sorted = In;
	Sorted.Sort([](const FCoHRivalRecord& A, const FCoHRivalRecord& B)
	{
		if (A.IsForeverDefeated() != B.IsForeverDefeated()) return !A.IsForeverDefeated();
		if (A.bNemesis != B.bNemesis) return A.bNemesis;
		if (A.Stage != B.Stage) return A.Stage > B.Stage;
		return A.Grudge > B.Grudge;
	});
	Cache.Add(HeroName, Sorted);

	TArray<TSharedPtr<FJsonValue>> Arr;
	for (const FCoHRivalRecord& R : Sorted)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("id"), R.Id);
		O->SetStringField(TEXT("name"), R.Name);
		O->SetStringField(TEXT("faction"), R.Faction);
		O->SetStringField(TEXT("villainDef"), R.VillainDef);
		O->SetStringField(TEXT("rank"), R.Rank);
		O->SetStringField(TEXT("status"), R.Status);
		O->SetBoolField(TEXT("isNemesis"), R.bNemesis);
		O->SetNumberField(TEXT("level"), R.Level);
		O->SetNumberField(TEXT("stage"), R.Stage);
		O->SetNumberField(TEXT("grudge"), R.Grudge);
		O->SetNumberField(TEXT("arrests"), R.Arrests);
		O->SetStringField(TEXT("adaptedDamage"), R.AdaptedDamage);
		O->SetNumberField(TEXT("escapeMethod"), (int32)R.EscapeMethod);
		O->SetStringField(TEXT("lastZone"), R.LastZone);
		O->SetNumberField(TEXT("breakoutReadyAt"), R.BreakoutReadyAt);

		TArray<TSharedPtr<FJsonValue>> HistArr;
		for (const FCoHRivalHistoryItem& H : R.History)
		{
			TSharedRef<FJsonObject> HO = MakeShared<FJsonObject>();
			HO->SetStringField(TEXT("t"), H.Time);
			HO->SetStringField(TEXT("event"), H.Event);
			HO->SetStringField(TEXT("hero"), H.Hero);
			HO->SetStringField(TEXT("power"), H.Power);
			HistArr.Add(MakeShared<FJsonValueObject>(HO));
		}
		O->SetArrayField(TEXT("history"), HistArr);
		Arr.Add(MakeShared<FJsonValueObject>(O));
	}

	FString OutJson;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutJson);
	FJsonSerializer::Serialize(Arr, Writer);
	const FString File = RivalsFileForHero(HeroName);
	const bool bOk = FFileHelper::SaveStringToFile(OutJson, *File);
	if (bOk)
	{
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: saved %d rival(s) for '%s' -> %s"), Sorted.Num(), *HeroName, *File);
	}
	return bOk;
}

bool UCoHNemesisSubsystem::GetActiveRival(const FString& HeroName, FCoHRivalRecord& Out)
{
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);
	for (const FCoHRivalRecord& R : List)
	{
		if (R.IsAtLarge() && !R.IsForeverDefeated())
		{
			Out = R;
			return true;
		}
	}
	return false;
}

bool UCoHNemesisSubsystem::GetShowdownNemesis(const FString& HeroName, FCoHRivalRecord& Out)
{
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);
	for (const FCoHRivalRecord& R : List)
	{
		if (R.IsAtLarge() && !R.IsForeverDefeated() && R.Stage >= 4)
		{
			Out = R;
			return true;
		}
	}
	return false;
}

bool UCoHNemesisSubsystem::FindRivalById(const FString& HeroName, const FString& RivalId, FCoHRivalRecord& Out)
{
	if (RivalId.IsEmpty()) return false;
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);
	for (const FCoHRivalRecord& R : List)
	{
		if (R.Id.Equals(RivalId, ESearchCase::IgnoreCase))
		{
			Out = R;
			return true;
		}
	}
	return false;
}

static FString NowStamp()
{
	return FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M"));
}

bool UCoHNemesisSubsystem::RecordHeroDefeatedBy(APawn* Hero, ACoHCombatEnemy* Killer, const FString& LastPowerUsed,
	ECoHDamage LastDamageType, FCoHRivalRecord& OutRecord, bool& bOutNewlyFlagged)
{
	bOutNewlyFlagged = false;
	if (!Hero || !Killer || Killer->bPet) return false;

	const FString HeroName = HeroNameOf(Hero);
	const UCoHPowerComponent* HeroPow = UCoHPowerComponent::Of(Hero);
	const int32 HeroLvl = HeroPow ? FMath::Max(1, HeroPow->Level) : 5;
	const FString PowerLabel = LastPowerUsed.IsEmpty() ? TEXT("street brawl") : LastPowerUsed;
	const FString DmgName = DamageTypeToName(LastDamageType);

	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);

	int32 ExistingIdx = INDEX_NONE;
	if (Killer->bIsRival && !Killer->RivalId.IsEmpty())
	{
		for (int32 i = 0; i < List.Num(); ++i)
		{
			if (List[i].Id == Killer->RivalId) { ExistingIdx = i; break; }
		}
	}

	if (ExistingIdx != INDEX_NONE)
	{
		FCoHRivalRecord& R = List[ExistingIdx];
		R.Stage = FMath::Clamp(R.Stage + 1, 0, 5);
		R.Grudge = FMath::Clamp(R.Grudge + 3, 1, 10);
		R.Level = FMath::Max(R.Level + 1, HeroLvl + 1);
		R.Rank = RankForStage(R.Stage);
		R.Status = TEXT("at large");
		if (R.Stage >= 2 || R.Grudge >= 6) R.bNemesis = true;
		R.AdaptedDamage = DmgName;
		R.History.Insert({ NowStamp(), TEXT("DEFEATED YOU"), HeroName, PowerLabel }, 0);
		if (R.History.Num() > 16) R.History.SetNum(16);

		Killer->RivalStage = R.Stage;
		Killer->bIsArchVillain = (R.Stage >= 4 || R.bNemesis);
		Killer->AdaptedDamageName = R.AdaptedDamage;

		OutRecord = R;
		SaveRivals(HeroName, List);

		PushAlert(
			R.bNemesis ? TEXT("NEMESIS RISING!") : TEXT("RIVAL PROMOTED!"),
			FString::Printf(TEXT("%s defeated you! Now Stage %d (%s) — Adapted to %s damage."),
				*R.Name, R.Stage, *FCoHRivalRecord::StageTitle(R.Stage), *R.AdaptedDamage),
			FLinearColor(0.95f, 0.16f, 0.18f, 1.f),
			7.5f);
		CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::NemesisSting);
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: '%s' defeated '%s' -> promoted to Stage %d (%s), Grudge %d/10"),
			*R.Name, *HeroName, R.Stage, *FCoHRivalRecord::StageTitle(R.Stage), R.Grudge);
		return true;
	}

	// Brand-new Rival created ONLY because this villain defeated the player!
	FCoHRivalRecord R;
	R.Id = FGuid::NewGuid().ToString(EGuidFormats::Short);
	R.Faction = Killer->Faction.IsEmpty() ? TEXT("Rogue Syndicate") : Killer->Faction;
	R.VillainDef = Killer->Villain;
	const FString BaseDisp = (Killer->Powers && !Killer->Powers->DisplayName.IsEmpty())
		? Killer->Powers->DisplayName : Killer->Villain;
	R.Name = GenerateSupervillainName(R.Faction, BaseDisp);
	R.Stage = 0;
	R.Grudge = 4;
	R.Level = FMath::Clamp(HeroLvl + 1, 2, 54);
	R.Rank = RankForStage(R.Stage);
	R.Status = TEXT("at large");
	R.bNemesis = false;
	R.AdaptedDamage = DmgName;
	R.EscapeMethod = PickEscapeMethodForFaction(R.Faction);
	R.History.Add({ NowStamp(), TEXT("MARKED AS RIVAL"), HeroName, PowerLabel });

	// Tag the live enemy actor immediately so they remember this victory!
	Killer->bIsRival = true;
	Killer->RivalId = R.Id;
	Killer->RivalDisplayName = R.Name;
	Killer->RivalStage = 0;
	Killer->AdaptedDamageName = R.AdaptedDamage;
	if (Killer->Powers) Killer->Powers->DisplayName = R.Name;
	Killer->ApplyNemesisVisuals();
	Killer->SayLine(FString::Printf(TEXT("=Remember my name, %s! I am %s — and next time I won't be alone!"), *HeroName, *R.Name), Hero);

	List.Insert(R, 0);
	SaveRivals(HeroName, List);
	OutRecord = R;
	bOutNewlyFlagged = true;

	PushAlert(
		TEXT("NEW RIVAL MARKED!"),
		FString::Printf(TEXT("%s (%s) defeated you! Freedom Corps opened a Nemesis File — watch for them to escape next time!"),
			*R.Name, *R.Faction),
		FLinearColor(0.95f, 0.22f, 0.16f, 1.f),
		8.0f);
	CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::NemesisSting);
	UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: NEW RIVAL '%s' (%s, def=%s) flagged after defeating '%s'"),
		*R.Name, *R.Faction, *R.VillainDef, *HeroName);
	return true;
}

bool UCoHNemesisSubsystem::RecordRivalEscaped(APawn* Hero, const FString& RivalId, ECoHEscapeMethod Method,
	ECoHDamage LastDamageTaken, const FString& LastPowerUsed, FCoHRivalRecord& OutRecord)
{
	if (!Hero || RivalId.IsEmpty()) return false;
	const FString HeroName = HeroNameOf(Hero);
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);

	for (FCoHRivalRecord& R : List)
	{
		if (R.Id != RivalId) continue;
		R.Stage = FMath::Clamp(R.Stage + 1, 0, 5);
		R.Grudge = FMath::Clamp(R.Grudge + 2, 1, 10);
		R.Level = FMath::Clamp(R.Level + 1, 2, 54);
		R.Rank = RankForStage(R.Stage);
		R.Status = TEXT("escaped");
		if (R.Stage >= 2 || R.Grudge >= 6) R.bNemesis = true;
		R.AdaptedDamage = DamageTypeToName(LastDamageTaken);
		// Rotate escape trick so their next getaway feels unpredictable
		R.EscapeMethod = PickEscapeMethodForFaction(R.Faction, Method);
		const FString MethodStr = FCoHRivalRecord::EscapeMethodLabel(Method);
		R.History.Insert({ NowStamp(), TEXT("ESCAPED"), HeroName,
			FString::Printf(TEXT("%s (%s)"), *MethodStr, LastPowerUsed.IsEmpty() ? TEXT("combat") : *LastPowerUsed) }, 0);
		if (R.History.Num() > 16) R.History.SetNum(16);

		OutRecord = R;
		SaveRivals(HeroName, List);

		const FString ShowdownHint = (R.Stage >= 4)
			? TEXT(" A Crimson Showdown Lair Door has appeared in the city!")
			: TEXT("");
		PushAlert(
			TEXT("RIVAL GOT AWAY!"),
			FString::Printf(TEXT("%s escaped via %s! Climbed to Stage %d (%s) & adapted to %s.%s"),
				*R.Name, *MethodStr, R.Stage, *FCoHRivalRecord::StageTitle(R.Stage), *R.AdaptedDamage, *ShowdownHint),
			FLinearColor(1.f, 0.55f, 0.12f, 1.f),
			8.0f);
		CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::EscapeAlarm);
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: '%s' ESCAPED (%s) -> Stage %d (%s), Adapted=%s"),
			*R.Name, *MethodStr, R.Stage, *FCoHRivalRecord::StageTitle(R.Stage), *R.AdaptedDamage);
		return true;
	}
	return false;
}

bool UCoHNemesisSubsystem::RecordRivalDefeated(APawn* Hero, const FString& RivalId, bool bWasShowdown, FCoHRivalRecord& OutRecord)
{
	if (!Hero || RivalId.IsEmpty()) return false;
	const FString HeroName = HeroNameOf(Hero);
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);

	for (FCoHRivalRecord& R : List)
	{
		if (R.Id != RivalId) continue;
		++R.Arrests;

		if (bWasShowdown || R.Stage >= 5)
		{
			R.Status = TEXT("defeated forever");
			R.History.Insert({ NowStamp(), TEXT("VANQUISHED"), HeroName, TEXT("Nemesis Showdown") }, 0);
			if (UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Hero))
			{
				Prog->Award(1200 + R.Level * 85, 2500 + R.Level * 120);
			}
			PushAlert(
				TEXT("ARCHVILLAIN VANQUISHED!"),
				FString::Printf(TEXT("%s has been defeated forever! Freedom Corps awards massive XP & Influence."), *R.Name),
				FLinearColor(0.25f, 0.92f, 0.45f, 1.f),
				8.5f);
			CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::LevelUp);
		}
		else
		{
			R.Status = TEXT("in Zigursky");
			if (const UWorld* W = Hero->GetWorld())
				R.BreakoutReadyAt = W->GetTimeSeconds() + FMath::FRandRange(90.0, 150.0);
			R.History.Insert({ NowStamp(), TEXT("ARRESTED"), HeroName, TEXT("Sent to Zigursky Penitentiary") }, 0);
			if (UCoHHeroProgress* Prog = UCoHHeroProgress::Of(Hero))
			{
				Prog->Award(400 + R.Level * 45, 700 + R.Level * 60);
			}
			PushAlert(
				TEXT("RIVAL ARRESTED!"),
				FString::Printf(TEXT("%s captured and sent to Zigursky Penitentiary (Arrest #%d). Watch for a breakout!"),
					*R.Name, R.Arrests),
				FLinearColor(0.30f, 0.78f, 1.f, 1.f),
				7.0f);
			CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::LevelUp);
		}
		if (R.History.Num() > 16) R.History.SetNum(16);

		OutRecord = R;
		SaveRivals(HeroName, List);
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: '%s' defeated (showdown=%d) -> status='%s'"),
			*R.Name, bWasShowdown ? 1 : 0, *R.Status);
		return true;
	}
	return false;
}

bool UCoHNemesisSubsystem::TriggerZigurskyBreakout(APawn* Hero, FCoHRivalRecord& OutRecord)
{
	if (!Hero) return false;
	const FString HeroName = HeroNameOf(Hero);
	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);

	for (FCoHRivalRecord& R : List)
	{
		if (!R.IsInPrison()) continue;
		R.Stage = FMath::Max(R.Stage + 1, 4);
		R.bNemesis = true;
		R.Rank = TEXT("Archvillain");
		R.Status = TEXT("at large");
		R.Grudge = FMath::Clamp(R.Grudge + 2, 1, 10);
		R.BreakoutReadyAt = 0.0;
		R.History.Insert({ NowStamp(), TEXT("ZIGURSKY BREAKOUT"), HeroName, TEXT("Escaped maximum security!") }, 0);
		if (R.History.Num() > 16) R.History.SetNum(16);

		OutRecord = R;
		SaveRivals(HeroName, List);
		PushAlert(
			TEXT("ZIGURSKY PRISON BREAKOUT!"),
			FString::Printf(TEXT("ALERT: %s broke out of Zigursky as a Stage %d Archvillain! Track their Crimson Showdown Lair!"),
				*R.Name, R.Stage),
			FLinearColor(1.f, 0.14f, 0.22f, 1.f),
			8.5f);
		CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::NemesisSting);
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: ZIGURSKY BREAKOUT for '%s' (Stage %d)"), *R.Name, R.Stage);
		return true;
	}
	return false;
}

bool UCoHNemesisSubsystem::EnsureRivalForPlaytest(APawn* Hero, int32 MinStage, FCoHRivalRecord& OutRecord)
{
	if (!Hero) return false;
	const FString HeroName = HeroNameOf(Hero);
	const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero);
	const int32 Lvl = HP ? FMath::Max(2, HP->Level + 1) : 6;

	TArray<FCoHRivalRecord> List;
	LoadRivals(HeroName, List);

	for (FCoHRivalRecord& R : List)
	{
		if (!R.IsForeverDefeated())
		{
			R.Status = TEXT("at large");
			R.Stage = FMath::Max(R.Stage, MinStage);
			if (R.Stage >= 2) R.bNemesis = true;
			R.Rank = RankForStage(R.Stage);
			R.Level = FMath::Max(R.Level, Lvl);
			OutRecord = R;
			SaveRivals(HeroName, List);
			return true;
		}
	}

	FCoHRivalRecord R;
	R.Id = FGuid::NewGuid().ToString(EGuidFormats::Short);
	R.Faction = TEXT("Hellions");
	R.Name = GenerateSupervillainName(R.Faction, TEXT("Hellion"));
	R.Stage = FMath::Clamp(MinStage, 0, 5);
	R.bNemesis = (R.Stage >= 2);
	R.Rank = RankForStage(R.Stage);
	R.Level = Lvl;
	R.Grudge = FMath::Clamp(4 + R.Stage, 4, 10);
	R.Status = TEXT("at large");
	R.AdaptedDamage = TEXT("Fire");
	R.EscapeMethod = PickEscapeMethodForFaction(R.Faction);
	R.History.Add({ NowStamp(), TEXT("MARKED AS RIVAL"), HeroName, TEXT("Playtest encounter") });
	List.Insert(R, 0);
	SaveRivals(HeroName, List);
	OutRecord = R;
	return true;
}

void UCoHNemesisSubsystem::PushAlert(const FString& Title, const FString& Body, FLinearColor AccentColor, float DurationSeconds)
{
	AlertTitle = Title;
	AlertBody = Body;
	AlertColor = AccentColor;
	AlertExpiresAt = FPlatformTime::Seconds() + FMath::Max(2.5f, DurationSeconds);
}

// ---------------------------------------------------------------------------
// ACoHNemesisDoor — Glowing Crimson Showdown Lair Door
// ---------------------------------------------------------------------------

ACoHNemesisDoor::ACoHNemesisDoor()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Beam = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Beam"));
	Beam->SetupAttachment(Root);
	Beam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Beam->SetCanEverAffectNavigation(false);
	if (UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		Beam->SetStaticMesh(Cyl);
	Beam->SetRelativeLocation(FVector(0.f, 0.f, 220.f));
	Beam->SetRelativeScale3D(FVector(0.65f, 0.65f, 4.4f));

	Ring = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Ring"));
	Ring->SetupAttachment(Root);
	Ring->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Ring->SetCanEverAffectNavigation(false);
	if (UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		Ring->SetStaticMesh(Cyl);
	Ring->SetRelativeLocation(FVector(0.f, 0.f, 6.f));
	Ring->SetRelativeScale3D(FVector(2.2f, 2.2f, 0.08f));

	GlowLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("GlowLight"));
	GlowLight->SetupAttachment(Root);
	GlowLight->SetRelativeLocation(FVector(0.f, 0.f, 160.f));
	GlowLight->SetIntensity(8000.f);
	GlowLight->SetAttenuationRadius(750.f);
	GlowLight->SetLightColor(FLinearColor(1.f, 0.12f, 0.16f));

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(Root);
	Label->SetRelativeLocation(FVector(0.f, 0.f, 265.f));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextCenter);
	Label->SetWorldSize(26.f);
	Label->SetTextRenderColor(FColor(255, 85, 85));
}

void ACoHNemesisDoor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACoHNemesisDoor, RivalId);
	DOREPLIFETIME(ACoHNemesisDoor, RivalName);
	DOREPLIFETIME(ACoHNemesisDoor, Faction);
	DOREPLIFETIME(ACoHNemesisDoor, OwnerHeroName);
	DOREPLIFETIME(ACoHNemesisDoor, bIsExit);
}

void ACoHNemesisDoor::OnRep_Door()
{
	RefreshVisuals();
}

void ACoHNemesisDoor::RefreshVisuals()
{
	const FLinearColor Col = bIsExit ? FLinearColor(0.20f, 0.85f, 1.f) : FLinearColor(1.f, 0.12f, 0.18f);
	if (GlowLight) GlowLight->SetLightColor(Col);
	if (UMaterialInterface* BaseMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (Beam)
		{
			UMaterialInstanceDynamic* M = Beam->CreateAndSetMaterialInstanceDynamicFromMaterial(0, BaseMat);
			if (M) M->SetVectorParameterValue(TEXT("Color"), Col);
		}
		if (Ring)
		{
			UMaterialInstanceDynamic* M = Ring->CreateAndSetMaterialInstanceDynamicFromMaterial(0, BaseMat);
			if (M) M->SetVectorParameterValue(TEXT("Color"), Col);
		}
	}
	if (Label)
	{
		Label->SetTextRenderColor(bIsExit ? FColor(90, 225, 255) : FColor(255, 95, 95));
		const FString Text = bIsExit
			? TEXT("EXIT NEMESIS LAIR\nPress E to Return to Paragon City")
			: FString::Printf(TEXT("NEMESIS SHOWDOWN: %s\nPress E to Enter Lair"),
				RivalName.IsEmpty() ? TEXT("ARCHVILLAIN") : *RivalName.ToUpper());
		Label->SetText(FText::FromString(Text));
	}
}

void ACoHNemesisDoor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UWorld* W = GetWorld();
	if (!W || W->GetNetMode() == NM_DedicatedServer) return;
	if (APlayerController* PC = W->GetFirstPlayerController())
	{
		if (PC->PlayerCameraManager && Label)
		{
			const FVector Cam = PC->PlayerCameraManager->GetCameraLocation();
			FRotator Face = (Cam - Label->GetComponentLocation()).Rotation();
			Face.Pitch = 0.f; Face.Roll = 0.f;
			Label->SetWorldRotation(Face);
		}
	}
	// Subtle pulse on the beacon ring
	if (Ring)
	{
		const float Pulse = 2.15f + 0.18f * FMath::Sin(W->GetTimeSeconds() * 3.2f);
		Ring->SetRelativeScale3D(FVector(Pulse, Pulse, 0.08f));
	}
}

// ---------------------------------------------------------------------------
// ACoHNemesisDirector
// ---------------------------------------------------------------------------

ACoHNemesisDirector::ACoHNemesisDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 1.5f;
}

ACoHNemesisDirector* ACoHNemesisDirector::Get(const UWorld* World)
{
	if (!World) return nullptr;
	for (TActorIterator<ACoHNemesisDirector> It(World); It; ++It) return *It;
	return nullptr;
}

void ACoHNemesisDirector::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		UE_LOG(LogTemp, Log, TEXT("CoH Nemesis director active (ambushes, Zigursky breakouts & showdown lairs ready)"));
	}
}

void ACoHNemesisDirector::EndPlay(const EEndPlayReason::Type Reason)
{
	for (FShowdownInstance& Inst : Showdowns)
	{
		if (Inst.MapActor.IsValid()) Inst.MapActor->Destroy();
		if (Inst.ExitDoor.IsValid()) Inst.ExitDoor->Destroy();
	}
	Showdowns.Reset();
	Super::EndPlay(Reason);
}

bool ACoHNemesisDirector::FindGroundedSpot(const FVector& Near, float MinDist, float MaxDist, FVector& Out) const
{
	UWorld* W = GetWorld();
	if (!W) return false;
	for (int32 Try = 0; Try < 16; ++Try)
	{
		const float Ang = FMath::FRandRange(0.f, TWO_PI);
		const float Dist = FMath::FRandRange(MinDist, MaxDist);
		const FVector Probe = Near + FVector(FMath::Cos(Ang) * Dist, FMath::Sin(Ang) * Dist, 0.f);
		FHitResult Hit;
		FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHNemesisGround), true);
		if (W->LineTraceSingleByObjectType(Hit, Probe + FVector(0, 0, 1200.f), Probe - FVector(0, 0, 2500.f),
			FCollisionObjectQueryParams(ECC_WorldStatic), Q))
		{
			if (Hit.ImpactNormal.Z > 0.65f)
			{
				Out = Hit.ImpactPoint + FVector(0, 0, 96.f);
				return true;
			}
		}
	}
	Out = Near + FVector(MinDist, 0.f, 40.f);
	return true;
}

ACoHCombatEnemy* ACoHNemesisDirector::SpawnFactionVillain(const FString& PreferredDef, const FString& Faction,
	int32 Level, const FVector& At, const FRotator& Rot) const
{
	UWorld* W = GetWorld();
	const UCoHPowerDatabase* DB = UCoHPowerDatabase::Get(this);
	if (!W || !DB) return nullptr;

	FString ChosenDef = PreferredDef;
	if (ChosenDef.IsEmpty() || !DB->Villains.Contains(ChosenDef))
	{
		TArray<FString> Matches;
		TArray<FString> BossMatches;
		for (const auto& KV : DB->Villains)
		{
			const FCoHVillainDef& V = KV.Value;
			if (!Faction.IsEmpty() && !V.Group.Equals(Faction, ESearchCase::IgnoreCase)
				&& !V.Group.Contains(Faction, ESearchCase::IgnoreCase))
				continue;
			if (V.Rank.Contains(TEXT("Boss"), ESearchCase::IgnoreCase) || V.Rank.Contains(TEXT("Arch"), ESearchCase::IgnoreCase))
				BossMatches.Add(KV.Key);
			else
				Matches.Add(KV.Key);
		}
		if (BossMatches.Num()) ChosenDef = BossMatches[FMath::RandRange(0, BossMatches.Num() - 1)];
		else if (Matches.Num()) ChosenDef = Matches[FMath::RandRange(0, Matches.Num() - 1)];
		else if (DB->Villains.Num())
		{
			for (const auto& KV : DB->Villains) { ChosenDef = KV.Key; break; }
		}
	}

	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	ACoHCombatEnemy* E = W->SpawnActor<ACoHCombatEnemy>(At, Rot, SP);
	if (!E) return nullptr;

	if (!E->InitializeFromKit(ChosenDef, Level))
	{
		E->ApplyVillain(ChosenDef, Level);
	}
	E->SetHome(At);
	return E;
}

void ACoHNemesisDirector::ApplyRivalTuning(ACoHCombatEnemy* Enemy, const FCoHRivalRecord& Record, int32 HeroLevel, bool bInShowdown)
{
	if (!Enemy || !Enemy->Powers) return;

	const int32 TargetLvl = FMath::Clamp(FMath::Max(Record.Level, HeroLevel + (bInShowdown ? 2 : 1)), 2, 54);
	Enemy->bIsRival = true;
	Enemy->bInShowdown = bInShowdown;
	Enemy->bIsArchVillain = (Record.Stage >= 3 || Record.bNemesis || bInShowdown);
	Enemy->RivalId = Record.Id;
	Enemy->RivalDisplayName = Record.Name;
	Enemy->RivalStage = Record.Stage;
	Enemy->AdaptedDamageName = Record.AdaptedDamage;
	Enemy->EscapeMethodRaw = (uint8)Record.EscapeMethod;
	Enemy->Rank = Record.Rank.IsEmpty() ? UCoHNemesisSubsystem::RankForStage(Record.Stage) : Record.Rank;
	if (!Record.Faction.IsEmpty()) Enemy->Faction = Record.Faction;

	Enemy->Powers->Level = TargetLvl;
	Enemy->Powers->DisplayName = Record.Name;

	// Scale Archvillain / Rival HP cleanly above ordinary street minions so fights feel heroic
	const float HpMult = bInShowdown
		? (3.6f + Record.Stage * 0.45f)
		: (1.85f + Record.Stage * 0.35f);
	Enemy->Powers->MaxHealth = FMath::Max(Enemy->Powers->MaxHealth, 160.f) * HpMult;
	Enemy->Powers->Health = Enemy->Powers->MaxHealth;
	Enemy->Health = Enemy->Powers->Health;
	Enemy->AggroRange = 2800.f;
	Enemy->LeashRange = 6500.f;

	// Apply Adaptive Damage Resistance learned from previous clashes!
	ECoHDamage AdaptedType = ECoHDamage::Smashing;
	if (!Record.AdaptedDamage.IsEmpty() && UCoHNemesisSubsystem::ParseDamageTypeName(Record.AdaptedDamage, AdaptedType))
	{
		const float ResBonus = FMath::Clamp(0.25f + Record.Stage * 0.06f, 0.25f, 0.55f);
		Enemy->Powers->AddTimedBuff(UCoHNemesisSubsystem::DamageTypeToAttrib(AdaptedType), TEXT("kRes"), ResBonus, 3600.f, FName(TEXT("Nemesis.AdaptedResistance")));
	}

	// Slightly taller imposing presence + crimson Nemesis aura
	Enemy->GetMesh()->SetRelativeScale3D(Enemy->GetMesh()->GetRelativeScale3D() * (Enemy->bIsArchVillain ? 1.15f : 1.07f));
	Enemy->ApplyNemesisVisuals();
}

ACoHCombatEnemy* ACoHNemesisDirector::SpawnNemesisAmbush(APawn* Hero, const FCoHRivalRecord& Record, float DistanceCm, bool bInShowdown)
{
	UWorld* W = GetWorld();
	if (!W || !Hero) return nullptr;

	// Don't spawn a duplicate of the same live rival
	for (TActorIterator<ACoHCombatEnemy> It(W); It; ++It)
	{
		if (!It->IsDead() && It->bIsRival && It->RivalId == Record.Id)
			return *It;
	}

	const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero);
	const int32 HeroLvl = HP ? HP->Level : 5;
	const FVector Forward = Hero->GetActorForwardVector().GetSafeNormal2D();
	FVector Spot = Hero->GetActorLocation() + Forward * DistanceCm;
	FindGroundedSpot(Hero->GetActorLocation() + Forward * (DistanceCm * 0.6f), DistanceCm * 0.35f, DistanceCm * 0.8f, Spot);

	const FRotator Facing = (Hero->GetActorLocation() - Spot).GetSafeNormal2D().Rotation();
	ACoHCombatEnemy* Boss = SpawnFactionVillain(Record.VillainDef, Record.Faction, FMath::Max(Record.Level, HeroLvl + 1), Spot, Facing);
	if (!Boss) return nullptr;

	ApplyRivalTuning(Boss, Record, HeroLvl, bInShowdown);
	Boss->Aggro(Hero);

	// Stage-scaled ambush crew (1..3 faction minions/lieutenants)
	const int32 CrewCount = FMath::Clamp(1 + Record.Stage / 2, 1, 3);
	for (int32 i = 0; i < CrewCount; ++i)
	{
		const float Ang = (i - (CrewCount - 1) * 0.5f) * 1.1f;
		const FVector Offset = Facing.RotateVector(FVector(-120.f, FMath::Sin(Ang) * 260.f, 0.f));
		FVector CrewSpot = Spot + Offset;
		FindGroundedSpot(CrewSpot, 60.f, 220.f, CrewSpot);
		if (ACoHCombatEnemy* Minion = SpawnFactionVillain(FString(), Record.Faction, FMath::Max(1, HeroLvl), CrewSpot, Facing))
		{
			Minion->Aggro(Hero);
		}
	}

	const FString HeroName = UCoHNemesisSubsystem::HeroNameOf(Hero);
	const FString LastPow = Record.History.Num() && !Record.History[0].Power.IsEmpty()
		? Record.History[0].Power : TEXT("tricks");
	Boss->SayLine(FString::Printf(TEXT("=We meet again, %s! Your %s won't stop %s!"), *HeroName, *LastPow, *Record.Name), Hero);

	if (UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(this))
	{
		Sub->PushAlert(
			Record.bNemesis ? TEXT("NEMESIS AMBUSH!") : TEXT("RIVAL AMBUSH!"),
			FString::Printf(TEXT("%s (Stage %d %s) has tracked you down with %s backup!"),
				*Record.Name, Record.Stage, *FCoHRivalRecord::StageTitle(Record.Stage), *Record.Faction),
			FLinearColor(0.95f, 0.16f, 0.20f, 1.f),
			6.5f);
	}
	CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::NemesisSting);
	UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: spawned ambush '%s' (Stage %d, Crew=%d) near '%s'"),
		*Record.Name, Record.Stage, CrewCount, *HeroName);
	return Boss;
}

void ACoHNemesisDirector::SpawnPhase2Reinforcements(ACoHCombatEnemy* Boss, APawn* TargetHero, int32 Count)
{
	if (!Boss || !HasAuthority()) return;
	const int32 Lvl = Boss->Powers ? FMath::Max(1, Boss->Powers->Level - 1) : 5;
	for (int32 i = 0; i < Count; ++i)
	{
		FVector Spot;
		FindGroundedSpot(Boss->GetActorLocation(), 240.f, 520.f, Spot);
		const FRotator Rot = TargetHero ? (TargetHero->GetActorLocation() - Spot).GetSafeNormal2D().Rotation() : Boss->GetActorRotation();
		if (ACoHCombatEnemy* Guard = SpawnFactionVillain(FString(), Boss->Faction, Lvl, Spot, Rot))
		{
			if (TargetHero) Guard->Aggro(TargetHero);
		}
	}
}

ACoHNemesisDoor* ACoHNemesisDirector::EnsureShowdownDoor(APawn* Hero, const FCoHRivalRecord& Record, float DistanceCm)
{
	UWorld* W = GetWorld();
	if (!W || !Hero) return nullptr;
	const FString HeroName = UCoHNemesisSubsystem::HeroNameOf(Hero);

	if (TWeakObjectPtr<ACoHNemesisDoor>* Existing = ActiveDoors.Find(HeroName))
	{
		if (Existing->IsValid() && (*Existing)->RivalId == Record.Id)
		{
			if (DistanceCm < 1200.f)
			{
				// Reposition close for explicit console command
				FVector Spot;
				FindGroundedSpot(Hero->GetActorLocation() + Hero->GetActorForwardVector().GetSafeNormal2D() * DistanceCm, 120.f, 320.f, Spot);
				(*Existing)->SetActorLocation(Spot - FVector(0, 0, 92.f));
			}
			return Existing->Get();
		}
		if (Existing->IsValid()) (*Existing)->Destroy();
	}

	FVector Spot;
	FindGroundedSpot(Hero->GetActorLocation() + Hero->GetActorForwardVector().GetSafeNormal2D() * DistanceCm,
		FMath::Min(DistanceCm * 0.4f, 600.f), FMath::Max(DistanceCm, 900.f), Spot);

	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACoHNemesisDoor* Door = W->SpawnActor<ACoHNemesisDoor>(Spot - FVector(0, 0, 92.f), FRotator::ZeroRotator, SP);
	if (!Door) return nullptr;

	Door->RivalId = Record.Id;
	Door->RivalName = Record.Name;
	Door->Faction = Record.Faction;
	Door->OwnerHeroName = HeroName;
	Door->bIsExit = false;
	Door->RefreshVisuals();
	ActiveDoors.Add(HeroName, Door);

	UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: placed Crimson Showdown Door for '%s' (hero '%s') at (%.0f, %.0f, %.0f)"),
		*Record.Name, *HeroName, Spot.X, Spot.Y, Spot.Z);
	return Door;
}

bool ACoHNemesisDirector::TryInteractDoor(APawn* Hero)
{
	UWorld* W = GetWorld();
	if (!W || !Hero) return false;

	ACoHNemesisDoor* Best = nullptr;
	float BestDist = 420.f;
	for (TActorIterator<ACoHNemesisDoor> It(W); It; ++It)
	{
		const float D = FVector::Dist(It->GetActorLocation(), Hero->GetActorLocation());
		if (D < BestDist)
		{
			BestDist = D;
			Best = *It;
		}
	}
	if (!Best) return false;

	if (Best->bIsExit) return ExitShowdown(Hero);
	return EnterShowdown(Hero, Best);
}

bool ACoHNemesisDirector::EnterShowdown(APawn* Hero, ACoHNemesisDoor* Door)
{
	UWorld* W = GetWorld();
	UCoHStory* Story = UCoHStory::Get(this);
	UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(this);
	if (!W || !Hero || !Door || !Sub) return false;

	const FString HeroName = UCoHNemesisSubsystem::HeroNameOf(Hero);
	FCoHRivalRecord Rec;
	if (!Sub->FindRivalById(HeroName, Door->RivalId, Rec))
		Sub->EnsureRivalForPlaytest(Hero, 4, Rec);

	// Pick an imported indoor mission layout from UCoHStory::Maps (688 indoor .umaps!)
	const FCoHMissionMap* ChosenMap = nullptr;
	if (Story && Story->Maps.Num() > 0)
	{
		TArray<const FCoHMissionMap*> ShortMaps;
		for (const auto& KV : Story->Maps)
		{
			if (KV.Value.Encounters.Num() >= 1 && KV.Value.Length <= 30)
				ShortMaps.Add(&KV.Value);
		}
		if (ShortMaps.Num()) ChosenMap = ShortMaps[FMath::RandRange(0, ShortMaps.Num() - 1)];
		else
		{
			for (const auto& KV : Story->Maps) { ChosenMap = &KV.Value; break; }
		}
	}

	if (!ChosenMap)
	{
		// Fallback: fight directly outside if indoor maps aren't loaded
		SpawnNemesisAmbush(Hero, Rec, 1400.f, true);
		return true;
	}

	const int32 Slot = NextShowdownSlot++;
	const FVector Origin(Slot * 160000.f, 180000.f, 340000.f);
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACoHMissionMap* MapActor = W->SpawnActor<ACoHMissionMap>(Origin, FRotator::ZeroRotator, SP);
	if (!MapActor) return false;

	MapActor->LevelPath = ChosenMap->Level();
	MapActor->InstanceName = FString::Printf(TEXT("NemesisShowdown_%d_%s"), Slot, *ChosenMap->Id);
	MapActor->OnRep_Map();

	FShowdownInstance Inst;
	Inst.HeroName = HeroName;
	Inst.RivalId = Rec.Id;
	Inst.Record = Rec;
	Inst.Hero = Hero;
	Inst.StreetDoor = Door;
	Inst.MapActor = MapActor;
	Inst.ReturnLoc = Hero->GetActorLocation();
	Inst.MapOrigin = Origin;
	Inst.MapId = ChosenMap->Id;
	Inst.bLoading = true;
	Inst.LoadStartedAt = W->GetTimeSeconds();
	Inst.Slot = Slot;
	Showdowns.Add(MoveTemp(Inst));

	Sub->PushAlert(
		TEXT("ENTERING NEMESIS LAIR..."),
		FString::Printf(TEXT("Streaming %s's secret hideout — prepare for final Archvillain Showdown!"), *Rec.Name),
		FLinearColor(1.f, 0.25f, 0.20f, 1.f),
		4.5f);
	UE_LOG(LogTemp, Log, TEXT("CoH Nemesis: loading indoor Showdown map '%s' for '%s'"), *ChosenMap->Level(), *Rec.Name);
	return true;
}

void ACoHNemesisDirector::PopulateShowdown(FShowdownInstance& Inst)
{
	UWorld* W = GetWorld();
	UCoHStory* Story = UCoHStory::Get(this);
	APawn* Hero = Inst.Hero.Get();
	if (!W || !Story || !Hero) return;
	const FCoHMissionMap* M = Story->Map(Inst.MapId);
	if (!M) return;

	const FVector StartWorld = Inst.MapOrigin + M->Start;
	const FVector ExitWorld = Inst.MapOrigin + M->Exit;

	// Warm fill lights at entry & boss room so indoor lairs are crisp and readable
	auto SpawnLight = [&](const FVector& Pos, float Intensity, FLinearColor Color)
	{
		if (AActor* Lamp = W->SpawnActor<AActor>(AActor::StaticClass(), Pos, FRotator::ZeroRotator))
		{
			UPointLightComponent* PL = NewObject<UPointLightComponent>(Lamp);
			Lamp->SetRootComponent(PL);
			PL->SetIntensity(Intensity);
			PL->SetAttenuationRadius(3600.f);
			PL->SetLightColor(Color);
			PL->SetCastShadows(false);
			PL->RegisterComponent();
		}
	};
	SpawnLight(StartWorld + FVector(0, 0, 260.f), 14000.f, FLinearColor(1.f, 0.92f, 0.80f));

	// Exit door near start
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ACoHNemesisDoor* Exit = W->SpawnActor<ACoHNemesisDoor>(ExitWorld, FRotator::ZeroRotator, SP))
	{
		Exit->bIsExit = true;
		Exit->RivalId = Inst.RivalId;
		Exit->RivalName = Inst.Record.Name;
		Exit->OwnerHeroName = Inst.HeroName;
		Exit->RefreshVisuals();
		Inst.ExitDoor = Exit;
	}

	// Boss spot: furthest encounter room from Start
	FVector BossPos = StartWorld + FVector(2200.f, 0.f, 100.f);
	float BestDist = 0.f;
	for (const FCoHMapSpot& S : M->Encounters)
	{
		const FVector P = Inst.MapOrigin + S.Pos;
		const float D = FVector::Dist(P, StartWorld);
		if (D > BestDist) { BestDist = D; BossPos = P + FVector(0, 0, 96.f); }
	}
	SpawnLight(BossPos + FVector(0, 0, 280.f), 18000.f, FLinearColor(1.f, 0.55f, 0.45f));

	const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero);
	const int32 HeroLvl = HP ? HP->Level : 10;

	// Spawn Archvillain Nemesis in the boss room
	if (ACoHCombatEnemy* Boss = SpawnFactionVillain(Inst.Record.VillainDef, Inst.Record.Faction, FMath::Max(Inst.Record.Level, HeroLvl + 2), BossPos, FRotator::ZeroRotator))
	{
		ApplyRivalTuning(Boss, Inst.Record, HeroLvl, true);
		Inst.Boss = Boss;
	}

	// Spawn 2 guard rooms on the way
	int32 GuardRooms = 0;
	for (const FCoHMapSpot& S : M->Encounters)
	{
		if (GuardRooms >= 2) break;
		const FVector P = Inst.MapOrigin + S.Pos;
		if (FVector::Dist(P, BossPos) < 600.f || FVector::Dist(P, StartWorld) < 600.f) continue;
		for (int32 g = 0; g < 2; ++g)
		{
			const FVector GPos = P + FVector(g * 140.f - 70.f, 0.f, 96.f);
			if (ACoHCombatEnemy* G = SpawnFactionVillain(FString(), Inst.Record.Faction, HeroLvl, GPos, FRotator::ZeroRotator))
				Inst.Guards.Add(G);
		}
		++GuardRooms;
	}

	// Teleport Hero inside the indoor lair!
	Hero->SetActorLocationAndRotation(StartWorld + FVector(0, 0, 105.f), FRotator(0.f, M->StartYaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
	Inst.bInside = true;
	Inst.bLoading = false;

	if (UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(this))
	{
		Sub->PushAlert(
			TEXT("NEMESIS SHOWDOWN!"),
			FString::Printf(TEXT("Hunt down and vanquish %s in their inner sanctum!"), *Inst.Record.Name),
			FLinearColor(1.f, 0.16f, 0.22f, 1.f),
			6.5f);
	}
	CoHWorldAudio::PlayCue(Hero, ECoHAudioCue::NemesisSting);
}

bool ACoHNemesisDirector::ExitShowdown(APawn* Hero)
{
	if (!Hero) return false;
	for (int32 i = Showdowns.Num() - 1; i >= 0; --i)
	{
		FShowdownInstance& Inst = Showdowns[i];
		if (Inst.Hero.Get() != Hero) continue;
		Hero->SetActorLocation(Inst.ReturnLoc + FVector(0, 0, 30.f), false, nullptr, ETeleportType::TeleportPhysics);
		if (Inst.Boss.IsValid()) Inst.Boss->Destroy();
		for (auto& G : Inst.Guards) if (G.IsValid()) G->Destroy();
		if (Inst.ExitDoor.IsValid()) Inst.ExitDoor->Destroy();
		if (Inst.MapActor.IsValid()) Inst.MapActor->Destroy();
		if (Inst.StreetDoor.IsValid())
		{
			FCoHRivalRecord Check;
			if (UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(this))
				if (!Sub->GetShowdownNemesis(Inst.HeroName, Check))
					Inst.StreetDoor->Destroy();
		}
		Showdowns.RemoveAt(i);
		return true;
	}
	return false;
}

void ACoHNemesisDirector::TickShowdowns()
{
	UWorld* W = GetWorld();
	if (!W) return;
	const double Now = W->GetTimeSeconds();
	for (int32 i = Showdowns.Num() - 1; i >= 0; --i)
	{
		FShowdownInstance& Inst = Showdowns[i];
		if (!Inst.Hero.IsValid())
		{
			if (Inst.MapActor.IsValid()) Inst.MapActor->Destroy();
			if (Inst.ExitDoor.IsValid()) Inst.ExitDoor->Destroy();
			Showdowns.RemoveAt(i);
			continue;
		}
		if (Inst.bLoading)
		{
			const bool bReady = Inst.MapActor.IsValid() && Inst.MapActor->IsReady();
			const bool bTimedOut = (Now - Inst.LoadStartedAt) > 12.0;
			if (bReady)
			{
				PopulateShowdown(Inst);
			}
			else if (bTimedOut)
			{
				Inst.bLoading = false;
				if (Inst.MapActor.IsValid()) Inst.MapActor->Destroy();
				SpawnNemesisAmbush(Inst.Hero.Get(), Inst.Record, 1400.f, true);
				Showdowns.RemoveAt(i);
			}
		}
	}
}

void ACoHNemesisDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority()) return;
	UWorld* W = GetWorld();
	UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(this);
	if (!W || !Sub) return;

	TickShowdowns();

	const double Now = W->GetTimeSeconds();
	for (FConstPlayerControllerIterator It = W->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		APawn* Hero = PC ? PC->GetPawn() : nullptr;
		const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero);
		if (!Hero || !HP || HP->IsDefeated() || HP->bUntouchable) continue;

		// Skip indoor mission spaces
		if (Hero->GetActorLocation().Z > 120000.f) continue;

		const FString HeroName = UCoHNemesisSubsystem::HeroNameOf(Hero);

		// 1. Check Zigursky Prison Breakouts
		double& NextBreak = NextBreakoutCheckAt.FindOrAdd(HeroName);
		if (Now >= NextBreak)
		{
			NextBreak = Now + 25.0;
			TArray<FCoHRivalRecord> List;
			Sub->LoadRivals(HeroName, List);
			for (const FCoHRivalRecord& R : List)
			{
				if (R.IsInPrison() && R.BreakoutReadyAt > 0.0 && Now >= R.BreakoutReadyAt)
				{
					FCoHRivalRecord Out;
					if (Sub->TriggerZigurskyBreakout(Hero, Out))
						EnsureShowdownDoor(Hero, Out, 3600.f);
					break;
				}
			}
		}

		// 2. Ensure Crimson Showdown Lair Door exists for any Stage 4/5 Nemesis
		FCoHRivalRecord ShowdownRec;
		if (Sub->GetShowdownNemesis(HeroName, ShowdownRec))
		{
			if (!ActiveDoors.Contains(HeroName) || !ActiveDoors[HeroName].IsValid())
				EnsureShowdownDoor(Hero, ShowdownRec, 4200.f);
		}

		// 3. Periodic street Rival/Nemesis ambush (cooldown 140-220s, hero healthy, outside City Hall plaza)
		double& NextAmbush = NextAmbushAt.FindOrAdd(HeroName);
		if (NextAmbush <= 0.0)
		{
			NextAmbush = Now + FMath::FRandRange(110.0, 175.0);
			continue;
		}
		if (Now >= NextAmbush && (HP->Health / FMath::Max(1.f, HP->MaxHealth)) > 0.65f)
		{
			// Skip Atlas Plaza safe center (~30m around origin on Atlas Park)
			if (Hero->GetActorLocation().Size2D() < 3000.f)
			{
				NextAmbush = Now + 25.0;
				continue;
			}
			FCoHRivalRecord Active;
			if (Sub->GetActiveRival(HeroName, Active))
			{
				SpawnNemesisAmbush(Hero, Active, 2200.f, false);
				NextAmbush = Now + FMath::FRandRange(150.0, 230.0);
			}
			else
			{
				NextAmbush = Now + 60.0;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// SCoHBossBar — Comic-Book Top-of-Screen Archvillain & Escape HUD
// ---------------------------------------------------------------------------

void SCoHBossBar::Construct(const FArguments& InArgs)
{
	SetVisibility(EVisibility::SelfHitTestInvisible);
	PC = InArgs._PlayerController;
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));

	ChildSlot
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Top)
	.Padding(FMargin(0.f, 22.f, 0.f, 0.f))
	[
		SNew(SVerticalBox)

		// 1. Archvillain / Nemesis Boss Health Panel
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		[
			SAssignNew(BossContainer, SBorder)
			.Visibility(EVisibility::Collapsed)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(FLinearColor(0.05f, 0.06f, 0.11f, 0.88f))
			.Padding(FMargin(16.f, 10.f))
			[
				SNew(SBox)
				.WidthOverride(560.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						[
							SAssignNew(BossTagText, STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
							.ColorAndOpacity(FLinearColor(1.f, 0.32f, 0.28f, 1.f))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SAssignNew(BossHpText, STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
							.ColorAndOpacity(FLinearColor(0.95f, 0.96f, 1.f, 1.f))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 2.f, 0.f, 4.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SAssignNew(BossNameText, STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
							.ColorAndOpacity(FLinearColor(1.f, 0.94f, 0.82f, 1.f))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Bottom)
						[
							SAssignNew(BossSubText, STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
							.ColorAndOpacity(FLinearColor(1.f, 0.78f, 0.30f, 1.f))
						]
					]
					// HP Bar
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(FLinearColor(0.16f, 0.04f, 0.06f, 1.f))
						.Padding(2.f)
						[
							SNew(SBox)
							.HeightOverride(16.f)
							.HAlign(HAlign_Left)
							[
								SAssignNew(HpFillBox, SBox)
								.WidthOverride(524.f)
								[
									SNew(SBorder)
									.BorderImage(WhiteBrush)
									.BorderBackgroundColor(FLinearColor(0.88f, 0.14f, 0.18f, 1.f))
								]
							]
						]
					]
					// Escape in Progress Warning Bar!
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.f, 6.f, 0.f, 0.f)
					[
						SAssignNew(EscapeBanner, SBorder)
						.Visibility(EVisibility::Collapsed)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(FLinearColor(0.35f, 0.14f, 0.02f, 0.95f))
						.Padding(FMargin(8.f, 5.f))
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SAssignNew(EscapeText, STextBlock)
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
								.ColorAndOpacity(FLinearColor(1.f, 0.88f, 0.25f, 1.f))
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(0.f, 3.f, 0.f, 0.f)
							[
								SNew(SBorder)
								.BorderImage(WhiteBrush)
								.BorderBackgroundColor(FLinearColor(0.12f, 0.06f, 0.02f, 1.f))
								.Padding(1.f)
								[
									SNew(SBox)
									.HeightOverride(8.f)
									.HAlign(HAlign_Left)
									[
										SAssignNew(EscapeFillBox, SBox)
										.WidthOverride(100.f)
										[
											SNew(SBorder)
											.BorderImage(WhiteBrush)
											.BorderBackgroundColor(FLinearColor(1.f, 0.65f, 0.08f, 1.f))
										]
									]
								]
							]
						]
					]
				]
			]
		]

		// 2. Dramatic Comic-Book Nemesis / Rival Alert Toast
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.f, 10.f, 0.f, 0.f)
		[
			SAssignNew(AlertBanner, SBorder)
			.Visibility(EVisibility::Collapsed)
			.BorderImage(WhiteBrush)
			.BorderBackgroundColor(FLinearColor(0.12f, 0.04f, 0.07f, 0.94f))
			.Padding(FMargin(20.f, 12.f))
			[
				SNew(SBox)
				.MaxDesiredWidth(640.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					[
						SAssignNew(AlertTitleText, STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 18))
						.ColorAndOpacity(FLinearColor(1.f, 0.30f, 0.24f, 1.f))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.f, 4.f, 0.f, 0.f)
					[
						SAssignNew(AlertBodyText, STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
						.ColorAndOpacity(FLinearColor(0.96f, 0.97f, 1.f, 1.f))
						.AutoWrapText(true)
						.Justification(ETextJustify::Center)
					]
				]
			]
		]
	];
}

ACoHCombatEnemy* SCoHBossBar::FindRelevantBoss() const
{
	APlayerController* Controller = PC.Get();
	APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
	UWorld* W = Hero ? Hero->GetWorld() : nullptr;
	if (!W || !Hero) return nullptr;

	// Prefer current target if it's a Rival/Archvillain/Boss
	if (const UCoHPowerComponent* HP = UCoHPowerComponent::Of(Hero))
	{
		if (ACoHCombatEnemy* T = Cast<ACoHCombatEnemy>(HP->GetTargetActor()))
		{
			if (!T->IsDead() && (T->bIsRival || T->bIsArchVillain
				|| T->Rank.Contains(TEXT("Arch"), ESearchCase::IgnoreCase)
				|| T->Rank.Contains(TEXT("Elite"), ESearchCase::IgnoreCase)
				|| T->Rank.Contains(TEXT("Giant"), ESearchCase::IgnoreCase)))
				return T;
		}
	}

	// Otherwise nearest live Rival / Archvillain within 65m
	ACoHCombatEnemy* Best = nullptr;
	float BestDist = 6500.f;
	for (TActorIterator<ACoHCombatEnemy> It(W); It; ++It)
	{
		ACoHCombatEnemy* E = *It;
		if (!E || E->bPet || E->IsDead()) continue;
		const bool bBoss = E->bIsRival || E->bIsArchVillain
			|| E->Rank.Contains(TEXT("Arch"), ESearchCase::IgnoreCase)
			|| E->Rank.Contains(TEXT("Elite"), ESearchCase::IgnoreCase)
			|| E->Rank.Contains(TEXT("Giant"), ESearchCase::IgnoreCase);
		if (!bBoss) continue;
		const float D = FVector::Dist(E->GetActorLocation(), Hero->GetActorLocation());
		if (D < BestDist) { BestDist = D; Best = E; }
	}
	return Best;
}

void SCoHBossBar::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// 1. Update Alert Banner
	if (APlayerController* Controller = PC.Get())
	{
		if (UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(Controller))
		{
			const bool bShowAlert = FPlatformTime::Seconds() < Sub->AlertExpiresAt && !Sub->AlertTitle.IsEmpty();
			if (AlertBanner.IsValid())
				AlertBanner->SetVisibility(bShowAlert ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
			if (bShowAlert)
			{
				if (AlertTitleText.IsValid())
				{
					AlertTitleText->SetText(FText::FromString(Sub->AlertTitle));
					AlertTitleText->SetColorAndOpacity(Sub->AlertColor);
				}
				if (AlertBodyText.IsValid())
					AlertBodyText->SetText(FText::FromString(Sub->AlertBody));
			}
		}
	}

	// 2. Update Boss Health Bar
	ACoHCombatEnemy* Boss = FindRelevantBoss();
	TrackedBoss = Boss;
	if (!Boss || !Boss->Powers || Boss->IsDead())
	{
		if (BossContainer.IsValid()) BossContainer->SetVisibility(EVisibility::Collapsed);
		return;
	}

	if (BossContainer.IsValid()) BossContainer->SetVisibility(EVisibility::HitTestInvisible);

	const float MaxHp = FMath::Max(1.f, Boss->Powers->MaxHealth);
	const float CurHp = FMath::Clamp(Boss->Powers->Health, 0.f, MaxHp);
	const float TargetPct = CurHp / MaxHp;
	DisplayedPct = FMath::FInterpTo(DisplayedPct, TargetPct, InDeltaTime, 10.f);

	const FString DisplayName = !Boss->RivalDisplayName.IsEmpty()
		? Boss->RivalDisplayName
		: (!Boss->Powers->DisplayName.IsEmpty() ? Boss->Powers->DisplayName : Boss->Villain);

	FString BossTag;
	if (Boss->bIsRival)
	{
		BossTag = FString::Printf(TEXT("%s  |  STAGE %d: %s  |  LVL %d  |  %s"),
			Boss->bIsArchVillain ? TEXT("ARCHVILLAIN NEMESIS") : TEXT("FLAGGED RIVAL"),
			Boss->RivalStage,
			*FCoHRivalRecord::StageTitle(Boss->RivalStage).ToUpper(),
			Boss->Powers->Level,
			*Boss->Faction.ToUpper());
	}
	else
	{
		BossTag = FString::Printf(TEXT("%s  |  LVL %d  |  %s"),
			Boss->Rank.IsEmpty() ? TEXT("ARCHVILLAIN") : *Boss->Rank.ToUpper(),
			Boss->Powers->Level,
			*Boss->Faction.ToUpper());
	}

	FString SubChips;
	if (!Boss->AdaptedDamageName.IsEmpty())
		SubChips += FString::Printf(TEXT("ADAPTED: %s RES"), *Boss->AdaptedDamageName.ToUpper());
	if (Boss->bPhase2Triggered)
		SubChips += (SubChips.IsEmpty() ? TEXT("") : TEXT("  |  ")) + FString(TEXT("PHASE 2 ENRAGED"));

	if (BossTagText.IsValid()) BossTagText->SetText(FText::FromString(BossTag));
	if (BossNameText.IsValid()) BossNameText->SetText(FText::FromString(DisplayName.ToUpper()));
	if (BossSubText.IsValid()) BossSubText->SetText(FText::FromString(SubChips));
	if (BossHpText.IsValid())
		BossHpText->SetText(FText::FromString(FString::Printf(TEXT("%.0f / %.0f (%.0f%%)"), CurHp, MaxHp, TargetPct * 100.f)));
	if (HpFillBox.IsValid())
		HpFillBox->SetWidthOverride(FMath::Max(2.f, 524.f * DisplayedPct));

	if (EscapeBanner.IsValid())
	{
		if (Boss->bEscaping)
		{
			EscapeBanner->SetVisibility(EVisibility::HitTestInvisible);
			const ECoHEscapeMethod M = (ECoHEscapeMethod)Boss->EscapeMethodRaw;
			if (EscapeText.IsValid())
			{
				EscapeText->SetText(FText::FromString(FString::Printf(
					TEXT("ESCAPE IN PROGRESS: %s — STOP OR HOLD THEM! (%.1fs)"),
					*FCoHRivalRecord::EscapeMethodLabel(M),
					FMath::Max(0.f, Boss->EscapeTimeLeft))));
			}
			if (EscapeFillBox.IsValid())
				EscapeFillBox->SetWidthOverride(FMath::Max(4.f, 506.f * FMath::Clamp(Boss->EscapeProgress, 0.f, 1.f)));
		}
		else
		{
			EscapeBanner->SetVisibility(EVisibility::Collapsed);
		}
	}
}

// ---------------------------------------------------------------------------
// Playtest Console Commands (Host)
// ---------------------------------------------------------------------------

static FAutoConsoleCommandWithWorldAndArgs GCoHNemesisAmbushCmd(
	TEXT("coh.NemesisAmbush"),
	TEXT("Host: immediately spawn your active Rival/Nemesis 18m ahead to test boss bar, Phase 2, and escape routines."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || World->GetNetMode() == NM_Client) return;
		APlayerController* PC = World->GetFirstPlayerController();
		APawn* Hero = PC ? PC->GetPawn() : nullptr;
		UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(World);
		ACoHNemesisDirector* Dir = ACoHNemesisDirector::Get(World);
		if (!Hero || !Sub || !Dir) return;
		FCoHRivalRecord Rec;
		if (!Sub->GetActiveRival(UCoHNemesisSubsystem::HeroNameOf(Hero), Rec))
			Sub->EnsureRivalForPlaytest(Hero, 1, Rec);
		Dir->SpawnNemesisAmbush(Hero, Rec, 1800.f, false);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCoHNemesisShowdownCmd(
	TEXT("coh.NemesisShowdown"),
	TEXT("Host: place a Stage 5 Crimson Nemesis Showdown Lair Door 8m ahead."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || World->GetNetMode() == NM_Client) return;
		APlayerController* PC = World->GetFirstPlayerController();
		APawn* Hero = PC ? PC->GetPawn() : nullptr;
		UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(World);
		ACoHNemesisDirector* Dir = ACoHNemesisDirector::Get(World);
		if (!Hero || !Sub || !Dir) return;
		FCoHRivalRecord Rec;
		Sub->EnsureRivalForPlaytest(Hero, 5, Rec);
		Dir->EnsureShowdownDoor(Hero, Rec, 800.f);
		Sub->PushAlert(TEXT("NEMESIS LAIR LOCATED!"),
			FString::Printf(TEXT("Press E at the Crimson Showdown Door ahead to confront %s!"), *Rec.Name),
			FLinearColor(1.f, 0.2f, 0.2f, 1.f), 6.f);
	}));

static FAutoConsoleCommandWithWorldAndArgs GCoHNemesisBreakoutCmd(
	TEXT("coh.NemesisBreakout"),
	TEXT("Host: trigger a Zigursky Prison Breakout for an arrested rival."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || World->GetNetMode() == NM_Client) return;
		APlayerController* PC = World->GetFirstPlayerController();
		APawn* Hero = PC ? PC->GetPawn() : nullptr;
		UCoHNemesisSubsystem* Sub = UCoHNemesisSubsystem::Get(World);
		ACoHNemesisDirector* Dir = ACoHNemesisDirector::Get(World);
		if (!Hero || !Sub || !Dir) return;
		FCoHRivalRecord Rec;
		if (Sub->TriggerZigurskyBreakout(Hero, Rec))
			Dir->EnsureShowdownDoor(Hero, Rec, 1600.f);
	}));
