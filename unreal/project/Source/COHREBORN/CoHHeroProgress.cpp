#include "CoHHeroProgress.h"
#include "CoHHeroCharacter.h"
#include "CoHItems.h"
#include "CoHSocial.h"
#include "CoHBadges.h"
#include "CoHCombat.h"
#include "CoHStory.h"
#include "CoHPowers.h"
#include "CoHWorldGameplay.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"

namespace
{
	bool CoHSaveStringAtomic(const FString& Path, const FString& Content)
	{
		const FString Tmp = Path + TEXT(".tmp");
		if (FFileHelper::SaveStringToFile(Content, *Tmp))
		{
			if (IFileManager::Get().Move(*Path, *Tmp, true, true, false, true)) return true;
			IFileManager::Get().Delete(*Tmp, false, true, true);
		}
		return FFileHelper::SaveStringToFile(Content, *Path);
	}
}

UCoHHeroProgress::UCoHHeroProgress()
{
	SetIsReplicatedByDefault(true);
}

void UCoHHeroProgress::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UCoHHeroProgress, Hero, COND_OwnerOnly);
	DOREPLIFETIME(UCoHHeroProgress, Appearance);
	DOREPLIFETIME(UCoHHeroProgress, bHasRecord);
	DOREPLIFETIME(UCoHHeroProgress, CombatLevel);
}

void UCoHHeroProgress::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UWorld* W = GetWorld())
	{
		W->GetTimerManager().ClearTimer(SaveDebounceTimer);
	}
	if (bSavePending && GetOwnerRole() == ROLE_Authority && bHasRecord)
	{
		bSavePending = false;
		Save();
	}
	Super::EndPlay(Reason);
}

UCoHHeroProgress* UCoHHeroProgress::Of(const AActor* A) { return A ? A->FindComponentByClass<UCoHHeroProgress>() : nullptr; }
UCoHPowerComponent* UCoHHeroProgress::Powers() const { return UCoHPowerComponent::Of(GetOwner()); }

void UCoHHeroProgress::Say(const FString& Text, FLinearColor Colour) const
{
	UE_LOG(LogTemp, Log, TEXT("CoH hero %s: %s"), *Hero.Name, *Text);
	if (UCoHPowerComponent* P = Powers()) P->MulticastText(Text, Colour);
}

bool UCoHHeroProgress::LoadHeroFile(const FString& File)
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || GetOwnerRole() != ROLE_Authority) return false;
	FCoHHeroRecord H;
	if (!R->LoadHero(File, H)) return false;
	LoadHeroRecord(H);
	return true;
}

FString UCoHHeroProgress::LocalHeroDir() { return FPaths::ProjectSavedDir() / TEXT("Heroes"); }

void UCoHHeroProgress::ApplyLooks(const TArray<FCoHPowerLook>& Looks)
{
	UCoHPowerComponent* P = Powers();
	if (!P) return;
	for (const FCoHPowerLook& K : Looks)
	{
		FCoHPowerStyle& S = P->Styles.FindOrAdd(K.Power);
		S.Emitter = (ECoHEmitter)FMath::Clamp(K.Emitter, 0, 8); S.bCustomEmitter = K.bEmitter;
		S.Tint = K.Tint; S.Tint2 = K.Tint2; S.Theme = K.Theme;
		S.bCustomPoint = K.bPoint; S.PointBone = K.PointBone; S.PointOffset = K.PointOffset;
		S.Clip = K.Clip.IsEmpty() ? FSoftObjectPath() : FSoftObjectPath(K.Clip);
		S.bMirror = K.bMirror;
	}
}

TArray<FCoHPowerLook> UCoHHeroProgress::LooksFromStyles() const
{
	TArray<FCoHPowerLook> Out;
	if (const UCoHPowerComponent* P = Powers())
		for (const TPair<FName, FCoHPowerStyle>& KV : P->Styles)
		{
			const FCoHPowerStyle& S = KV.Value;
			if (!S.bCustomEmitter && S.Tint.A <= 0.f && S.Tint2.A <= 0.f && S.Theme < 0 && !S.Clip.IsValid() && !S.bMirror) continue;     // nothing changed
			FCoHPowerLook K;
			K.Power = KV.Key; K.Emitter = (int32)S.Emitter; K.bEmitter = S.bCustomEmitter;
			K.Tint = S.Tint; K.Tint2 = S.Tint2; K.Theme = S.Theme;
			K.bPoint = S.bCustomPoint; K.PointBone = S.PointBone; K.PointOffset = S.PointOffset;
			K.Clip = S.Clip.IsValid() ? S.Clip.ToString() : FString();
			K.bMirror = S.bMirror;
			Out.Add(K);
		}
	return Out;
}

void UCoHHeroProgress::SyncAppearance()
{
	if (GetOwnerRole() != ROLE_Authority || !bHasRecord) return;
	Appearance.Preset = Hero.Preset;
	Appearance.Costume = Hero.Costume;
	Appearance.Looks = LooksFromStyles();
}

void UCoHHeroProgress::OnRep_Appearance()
{
	APawn* Pawn = Cast<APawn>(GetOwner());
	if (Pawn && !Pawn->IsLocallyControlled())
	{
		Hero.Preset = Appearance.Preset;
		Hero.Costume = Appearance.Costume;
		Hero.Looks = Appearance.Looks;
		ApplyLooks(Appearance.Looks);
		if (ACoHHeroCharacter* HeroChar = Cast<ACoHHeroCharacter>(GetOwner()))
		{
			HeroChar->RefreshBodyAndCostume();
		}
	}
}

void UCoHHeroProgress::OnRep_Hero()
{
	if (ACoHHeroCharacter* HeroChar = Cast<ACoHHeroCharacter>(GetOwner()))
	{
		HeroChar->ApplyCoHBody();
		HeroChar->ApplyCostumeGear();
	}
}

void UCoHHeroProgress::SaveLooks()
{
	if (!bHasRecord) return;
	if (GetOwnerRole() == ROLE_Authority) { Hero.Looks = LooksFromStyles(); SyncAppearance(); RequestSave(true); }
	else ServerSetLooks(LooksFromStyles());
}

void UCoHHeroProgress::SaveCostume()
{
	if (!bHasRecord) return;
	if (GetOwnerRole() == ROLE_Authority) { SyncAppearance(); RequestSave(true); }
}

void UCoHHeroProgress::ServerSetLooks_Implementation(const TArray<FCoHPowerLook>& Looks)
{
	if (!bHasRecord) return;
	ApplyLooks(Looks);
	Hero.Looks = Looks;
	SyncAppearance();
	RequestSave(true);
}

void UCoHHeroProgress::LoadHeroRecord(const FCoHHeroRecord& H)
{
	if (GetOwnerRole() != ROLE_Authority) return;
	Hero = H;
	bHasRecord = true;
	Apply(true);
	// the powers the hero restyled
	ApplyLooks(Hero.Looks);
	SyncAppearance();
	UE_LOG(LogTemp, Log, TEXT("CoH hero: %s, %s level %d (%d XP), %s / %s, %d picks, preset %s"), *Hero.Name, *Hero.Class, Hero.Level, Hero.XP,
		*Hero.Primary, *Hero.Secondary, Hero.Picks.Num(), *Hero.Preset);
}

void UCoHHeroProgress::Apply(bool bRefillTray)
{
	UCoHPowerComponent* P = Powers();
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	const UCoHPowerDatabase* DB = UCoHPowerDatabase::Get(this);
	if (!P || !R || !DB) return;
	P->DisplayName = Hero.Name;
	// on a team the hero fights at the leader's level, as the original's sidekick
	// (up to one below the leader) and exemplar (down to the leader)
	const int32 OldCombat = CombatLevel;
	CombatLevel = GetOwnerRole() == ROLE_Authority ? UCoHSocial::CombatLevelFor(GetOwner(), Hero.Level) : CombatLevel;
	const int32 Lv = EffectiveLevel();
	if (CombatLevel != OldCombat && bHasRecord)
		Say(CombatLevel == 0 ? FString::Printf(TEXT("Back to your own level, %d"), Hero.Level)
			: CombatLevel > Hero.Level ? FString::Printf(TEXT("Sidekicked to level %d"), CombatLevel)
			: FString::Printf(TEXT("Exemplared to level %d"), CombatLevel), FLinearColor(0.5f, 0.85f, 1.f));
	P->SetClassAndLevel(Hero.Class, Lv);
	// owned: the picks plus the free auto-issued powers for this level; an
	// exemplar keeps the powers picked up to 5 levels above its combat level
	TArray<FName> Owned;
	for (const FCoHHeroPick& Pk : Hero.Picks) if (Lv >= Hero.Level || Pk.Level <= Lv + 5) Owned.AddUnique(Pk.Power);
	FCoHHeroRecord AtLevel = Hero;
	AtLevel.Level = FMath::Min(Lv, Hero.Level);
	for (const FName& A : R->AutoPowers(AtLevel)) Owned.AddUnique(A);
	Owned.AddUnique(CoHTravel::Climb);
	P->Owned = Owned;
	P->SetBoosts(Hero.Boosts, Hero.Origin, Lv);
	// the tray: bought powers in order, then the inherent click / toggle powers
	// (Brawl, Sprint, Rest); passives (Defiance, Fitness) run on their own
	if (P->Tray.Num() < 10) P->Tray.SetNum(10);
	if (bRefillTray) for (FName& T : P->Tray) T = NAME_None;
	for (const FName& Id : Owned)
	{
		const FCoHPowerDef* Def = DB->FindPower(Id);
		if (!Def || Def->Type == TEXT("kAuto") || P->Tray.Contains(Id)) continue;
		const int32 Free = P->Tray.IndexOfByKey(NAME_None);
		if (Free == INDEX_NONE) break;
		P->Tray[Free] = Id;
	}
}

int32 UCoHHeroProgress::XPLevel() const
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	return R ? R->XPLevel(Hero.XP) : Hero.Level;
}

int32 UCoHHeroProgress::PicksOpen() const
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	return R && bHasRecord ? FMath::Max(0, R->PicksAllowed(Hero.Level) - Hero.Picks.Num()) : 0;
}

void UCoHHeroProgress::XPBar(int32& Into, int32& Span) const
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	Into = 0; Span = 1;
	if (!R || !R->HasRewards()) return;
	const int32 Lv = FMath::Min(XPLevel(), 49);
	const int32 Base = R->XPFor(Lv), Next = R->XPFor(Lv + 1);
	Into = Hero.XP - Base; Span = FMath::Max(1, Next - Base);
}

TArray<FName> UCoHHeroProgress::Options() const
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	return R && bHasRecord ? R->Options(Hero) : TArray<FName>();
}

void UCoHHeroProgress::Award(int32 XP, int32 Influence)
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || !bHasRecord || GetOwnerRole() != ROLE_Authority) return;
	const int32 DebtBefore = Hero.Debt, XPBefore = Hero.XP, LvBefore = XPLevel();
	R->GiveXP(Hero, XP);
	Hero.Influence += Influence;
	const int32 Paid = DebtBefore - Hero.Debt;
	FString Msg = FString::Printf(TEXT("+%d XP"), Hero.XP - XPBefore);
	if (Paid > 0) Msg += FString::Printf(TEXT("  (%d to debt)"), Paid);
	if (Influence > 0) Msg += FString::Printf(TEXT("  +%d influence"), Influence);
	Say(Msg, FLinearColor(0.55f, 0.85f, 1.f));
	if (XPLevel() > LvBefore)
	{
		Say(FString::Printf(TEXT("LEVEL UP! Visit Ms. Liberty / a Hero Trainer (or press L) to train to level %d"), XPLevel()), FLinearColor(1.f, 0.85f, 0.2f));
		CoHWorldAudio::PlayCue(GetOwner(), ECoHAudioCue::LevelUp);
	}
	RequestSave(false);
}

void UCoHHeroProgress::OnDefeatedByVillains()
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || !bHasRecord || GetOwnerRole() != ROLE_Authority) return;
	const int32 Added = R->Defeated(Hero);
	if (Added > 0) Say(FString::Printf(TEXT("Defeated: %d XP debt"), Added), FLinearColor(0.7f, 0.3f, 1.f));
	Save();
}

void UCoHHeroProgress::AddInspiration(FName Inspiration)
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || Inspiration.IsNone() || GetOwnerRole() != ROLE_Authority) return;
	const FIntPoint Tray = R->InspirationTray(Hero.Level);
	if (Hero.Inspirations.Num() >= Tray.X * Tray.Y) { Say(TEXT("Inspiration tray full"), FLinearColor::White); return; }
	Hero.Inspirations.Add(Inspiration);
	FString Short = Inspiration.ToString();
	int32 Dot; if (Short.FindLastChar(TEXT('.'), Dot)) Short = Short.Mid(Dot + 1);
	Say(TEXT("Inspiration: ") + Short.Replace(TEXT("_"), TEXT(" ")), FLinearColor(0.9f, 0.6f, 1.f));
}

void UCoHHeroProgress::Train() { ServerTrain(); }
void UCoHHeroProgress::Pick(FName Power) { ServerPick(Power); }
void UCoHHeroProgress::UseInspiration(int32 Index) { ServerUseInspiration(Index); }

void UCoHHeroProgress::ServerTrain_Implementation()
{
	if (!CanTrain()) { Say(TEXT("Not enough XP to train"), FLinearColor::White); return; }
	// one level per visit to the trainer, as in the original
	Hero.Level = FMath::Min(Hero.Level + 1, 50);
	Apply(false);
	FString Msg = FString::Printf(TEXT("Trained to level %d"), Hero.Level);
	if (PicksOpen() > 0) Msg += TEXT(": choose a new power (P)");
	Say(Msg, FLinearColor(1.f, 0.85f, 0.2f));
	if (Hero.Level == 24 || Hero.Level == 34 || Hero.Level == 44)
	{
		// the original's respec trials (Terra Volta, Eden, Sewer) aren't in: the respec comes with the level
		++Hero.Respecs;
		Say(TEXT("You earned a respec (/respec to rebuild your powers)"), FLinearColor(1.f, 0.85f, 0.2f));
	}
	if (const UCoHBadges* B = UCoHBadges::Get(this)) B->Check(GetOwner());      // level badges
	if (UCoHSocial* So = UCoHSocial::Of(GetOwner())) So->RefreshTeamLevels();      // a leader's new level moves the team
	Save();
}

static TAutoConsoleVariable<bool> CVarRespecFree(TEXT("coh.Hero.RespecFree"), false,
	TEXT("Tests: /respec works without a respec in hand"), ECVF_Default);

void UCoHHeroProgress::ServerRespec_Implementation()
{
	if (!bHasRecord) return;
	if (Hero.Respecs <= 0 && !CVarRespecFree.GetValueOnGameThread())
	{
		Say(TEXT("No respec available: you earn one at levels 24, 34 and 44"), FLinearColor::White);
		return;
	}
	if (Hero.Respecs > 0) --Hero.Respecs;
	// enhancements come out of their slots into the inventory; slots are placed again
	for (const FCoHPowerSlots& Ps : Hero.Boosts.Slots)
		for (const FString& E : Ps.Enh) if (!E.IsEmpty()) Hero.Boosts.Inventory.Add(E);
	Hero.Boosts.Slots.Reset();
	// every pick again, from the level 1 powers up (same archetype and sets)
	Hero.Picks.Reset();
	if (UCoHPowerComponent* C = Powers()) { C->ActiveToggles.Reset(); }
	ACoHCombatEnemy::DismissPets(GetOwner(), NAME_None);
	Apply(true);
	Say(FString::Printf(TEXT("Respec: choose your %d powers again (P), then place your enhancement slots"), PicksOpen()), FLinearColor(1.f, 0.85f, 0.2f));
	Save();
}

void UCoHHeroProgress::ServerPick_Implementation(FName Power)
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || !bHasRecord) return;
	if (PicksOpen() <= 0) { Say(TEXT("No power pick open"), FLinearColor::White); return; }
	// the server checks every pick against the original rules
	const int32 N = Hero.Picks.Num();
	const int32 At = FMath::Max(R->PickLevel(N), 1);
	const FString Why = R->CanPick(Hero, Power, At, N);
	if (!Why.IsEmpty()) { Say(TEXT("Can't take that power: ") + Why, FLinearColor(1, 0.4f, 0.4f)); return; }
	Hero.Picks.Add({ At, Power });      // the level of the pick's slot (exemplars keep powers by it)
	Apply(false);
	Say(TEXT("New power: ") + Power.ToString().Mid(Power.ToString().Find(TEXT("."), ESearchCase::IgnoreCase, ESearchDir::FromEnd) + 1).Replace(TEXT("_"), TEXT(" ")), FLinearColor(1.f, 0.85f, 0.2f));
	Save();
}

void UCoHHeroProgress::ServerUseInspiration_Implementation(int32 Index)
{
	if (!Hero.Inspirations.IsValidIndex(Index)) return;
	const FName P = Hero.Inspirations[Index];
	Hero.Inspirations.RemoveAt(Index);
	if (UCoHPowerComponent* C = Powers()) C->UseFreePower(P);
}

void UCoHHeroProgress::RequestSave(bool bImmediate)
{
	if (GetOwnerRole() != ROLE_Authority || !bHasRecord) return;
	UWorld* W = GetWorld();
	if (bImmediate || !W)
	{
		if (W) W->GetTimerManager().ClearTimer(SaveDebounceTimer);
		bSavePending = false;
		Save();
		return;
	}
	bSavePending = true;
	if (!W->GetTimerManager().IsTimerActive(SaveDebounceTimer))
	{
		W->GetTimerManager().SetTimer(SaveDebounceTimer, this, &UCoHHeroProgress::FlushPendingSave, 5.0f, false);
	}
}

void UCoHHeroProgress::FlushPendingSave()
{
	if (!bSavePending || GetOwnerRole() != ROLE_Authority || !bHasRecord)
	{
		bSavePending = false;
		return;
	}
	bSavePending = false;
	Save();
}

void UCoHHeroProgress::Save()
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || !bHasRecord || GetOwnerRole() != ROLE_Authority) return;
	bSavePending = false;
	// the powers' looks are the component's styles: written as they stand
	FCoHHeroRecord Out = Hero;
	Out.Looks = LooksFromStyles();
	const FString Json = R->HeroToJson(Out);
	// the player's own PC keeps the hero (a Client call runs locally for the host's own hero)
	ClientSaveHero(Json);
	// the host keeps a backup per player, in case a PC loses its file
	// by the player's hero file (TestA, Robert...), else their name in game
	FString Player = BackupName.IsEmpty() ? FString(TEXT("Player")) : BackupName;
	if (BackupName.IsEmpty())
		if (const APawn* Pawn = Cast<APawn>(GetOwner()))
			if (const APlayerState* PS = Pawn->GetPlayerState()) Player = PS->GetPlayerName();
	const FString Backup = FPaths::ProjectSavedDir() / TEXT("HeroBackups") / FPaths::MakeValidFileName(Player) / FPaths::MakeValidFileName(Out.Name) + TEXT(".json");
	CoHSaveStringAtomic(Backup, Json);
}

void UCoHHeroProgress::SaveLocal()
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || !bHasRecord || SaveFile.IsEmpty()) return;
	FCoHHeroRecord Out = Hero;
	Out.Looks = LooksFromStyles();
	ClientSaveHero_Implementation(R->HeroToJson(Out));
}

void UCoHHeroProgress::ClientSaveHero_Implementation(const FString& Json)
{
	if (SaveFile.IsEmpty()) return;
	// a player who already left: the host runs this itself, and the file isn't the host's
	if (const APawn* Pawn = Cast<APawn>(GetOwner()); Pawn && !Pawn->IsLocallyControlled()) return;
	const FString Path = LocalHeroDir() / SaveFile;
	if (CoHSaveStringAtomic(Path, Json)) { UE_LOG(LogTemp, Log, TEXT("CoH hero saved: %s"), *Path); }
	else { UE_LOG(LogTemp, Warning, TEXT("CoH hero: could not save %s"), *Path); }
}

void UCoHHeroProgress::RewardDefeat(UCoHPowerComponent* Victim, const FString& Rank, const FString& Group)
{
	const UCoHGameRules* R = UCoHGameRules::Get(Victim);
	if (!Victim || !R || !R->HasRewards() || Victim->GetOwnerRole() != ROLE_Authority) return;
	float Total = 0.f;
	for (const auto& KV : Victim->DamageBy) Total += KV.Value;
	if (Total <= 0.f) return;
	const FVector Where = Victim->GetOwner()->GetActorLocation();
	const float CreditDist = R->KillCreditFeet * 30.48f;
	UCoHHeroProgress* Top = nullptr; float TopDamage = 0.f; bool bTopItems = false;

	TMap<int32, float> TeamDamage;
	TMap<int32, TArray<UCoHHeroProgress*>> TeamMatesInRange;
	TMap<UCoHHeroProgress*, float> SoloDamage;

	for (const auto& KV : Victim->DamageBy)
	{
		AActor* Who = KV.Key.Get();
		if (!Who || KV.Value <= 0.f) continue;
		const UCoHSocial* So = UCoHSocial::Of(Who);
		if (So && So->TeamId != 0)
		{
			TeamDamage.FindOrAdd(So->TeamId) += KV.Value;
			if (!TeamMatesInRange.Contains(So->TeamId))
			{
				TArray<UCoHHeroProgress*>& List = TeamMatesInRange.Add(So->TeamId);
				for (APawn* Mate : So->TeamMembers())
				{
					if (!Mate || FVector::Dist(Mate->GetActorLocation(), Where) > CreditDist) continue;
					if (UCoHHeroProgress* H = Of(Mate); H && H->bHasRecord) List.AddUnique(H);
				}
			}
		}
		else if (FVector::Dist(Who->GetActorLocation(), Where) <= CreditDist)
		{
			if (UCoHHeroProgress* H = Of(Who); H && H->bHasRecord) SoloDamage.FindOrAdd(H) += KV.Value;
		}
	}

	auto GrantAward = [&](UCoHHeroProgress* H, const FCoHAward& Aw, float SharePct)
	{
		AActor* Who = H->GetOwner();
		UE_LOG(LogTemp, Log, TEXT("CoH reward: %s level %d %s defeated -> %s (%.0f%% damage): %d XP, %d influence"),
			*Group, Victim->Level, *Rank, *H->Hero.Name, SharePct, Aw.XP, Aw.Influence);
		H->Award(Aw.XP, Aw.Influence);
		UCoHStoryComponent::OnVillainDefeated(Who, Victim->GetOwner());      // defeat-X tasks
		const ACoHCombatEnemy* Foe = Cast<ACoHCombatEnemy>(Victim->GetOwner());
		UCoHBadges::OnDefeat(Who, Group, Rank, Foe ? Foe->Villain : FString());      // defeat badges
		const float Own = Victim->DamageBy.FindRef(Who);
		if (Own > TopDamage) { TopDamage = Own; Top = H; bTopItems = Aw.bItems; }
	};

	for (const auto& TeamPair : TeamMatesInRange)
	{
		const float TDmg = TeamDamage.FindRef(TeamPair.Key);
		const TArray<UCoHHeroProgress*>& Mates = TeamPair.Value;
		if (TDmg <= 0.f || Mates.Num() == 0) continue;
		TArray<int32> TeamLevels;
		TeamLevels.Reserve(Mates.Num());
		for (UCoHHeroProgress* H : Mates) TeamLevels.Add(H->EffectiveLevel() - 1);
		const TArray<FCoHAward> A = R->Defeat(Rank, Victim->Level - 1, TeamLevels, TDmg / Total, Group);
		for (int32 i = 0; i < Mates.Num() && i < A.Num(); ++i)
		{
			GrantAward(Mates[i], A[i], 100.f * TDmg / Total);
		}
	}

	for (const auto& SoloPair : SoloDamage)
	{
		UCoHHeroProgress* H = SoloPair.Key;
		const float Dmg = SoloPair.Value;
		if (!H || Dmg <= 0.f) continue;
		const TArray<FCoHAward> A = R->Defeat(Rank, Victim->Level - 1, { H->EffectiveLevel() - 1 }, Dmg / Total, Group);
		if (A.Num() > 0) GrantAward(H, A[0], 100.f * Dmg / Total);
	}

	if (Top && bTopItems) Top->AddInspiration(R->RollDrop(Rank, Victim->Level - 1, Group));
	if (Top && bTopItems) UCoHEnhancements::OnVillainDefeated(Top->GetOwner(), Victim->Level);      // and sometimes an enhancement
	if (Top && bTopItems) UCoHEnhancements::OnVillainDefeatedInventions(Top->GetOwner(), Rank, Victim->Level, Group);      // salvage and recipes
}
