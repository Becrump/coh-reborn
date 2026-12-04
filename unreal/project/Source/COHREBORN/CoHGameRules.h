// The game-systems rules from the original data, loaded once per game
// instance (all derived from the game files, kept outside git):
//
//   power_anims.json   (coh2unreal.powanim)  power -> moves per body, hit
//   timing, effects hero_rules.json    (tools/rules/coh_build.py)   archetypes,
//   power picks, pools, epics, inherents rewards.json
//   (tools/rules/coh_rewards.py) XP, influence, debt, inspiration drops
//   kit.json, encounters.json (coh2unreal.enemies, tools/ai/coh_encounters.py)
//
// The hero build rules (requires, can_pick, options, auto_powers) and the
// reward rules (defeat, give_xp, defeated) are ports of those Python tools,
// line for line, so the server builds and levels a hero exactly as the
// selftests check.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CoHBodyAnim.h"
#include "CoHGameRules.generated.h"


class UAnimSequenceBase;
class FJsonObject;
class FJsonValue;

/** A power's presentation from power_anims.json: timing, effects and moves. */
struct FCoHPowerAnim {
  int32 FramesBeforeHit = 15;
  int32 AttackFrames = 0;
  bool bDelayedHit = false;
  float ProjectileSpeed = 0.f; // ft/s
  TMap<FString, FString> FX;   // ActivationFX, AttackFX, HitFX, ContinuingFX,
                               // WindUpFX, InitialAttackFX ...
  /** body (male, fem, huge or a villain's seq type) -> bit field -> [move,
   * anim, first, last] */
  TMap<FString, TMap<FString, TArray<TTuple<FString, FString, int32, int32>>>>
      Moves;
  /** Seconds from the start of the attack to the hit (projectiles: plus
   * travel). */
  float HitDelay(float DistanceCm) const;
};

/** One bought power: the level it was taken at. */
USTRUCT(BlueprintType)
struct FCoHHeroPick {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Level = 1;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FName Power;
};

/** How the hero restyled one power (the saved form of FCoHPowerStyle): cast
 * point, colours, theme, clip. */
USTRUCT(BlueprintType)
struct FCoHPowerLook {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FName Power;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emitter = 0; // ECoHEmitter
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bEmitter = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor Tint = FLinearColor(0, 0, 0, 0);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor Tint2 = FLinearColor(0, 0, 0, 0);
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Theme = -1;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bPoint = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FName PointBone;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector PointOffset = FVector::ZeroVector;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Clip;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bMirror = false;
};

/** One task a hero carries (story progress, saved in the hero file). */
USTRUCT(BlueprintType)
struct FCoHTaskState {
  GENERATED_BODY()
  /** story_game.json task id: "<taskset file>#<name>" */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Task;
  /** The contact who gave it (where it is turned in). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Contact;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Progress = 0;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Needed = 0;
  /** Done: go back to the contact (or, for a delivery, it was delivered). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bComplete = false;
  /** Where to go (zero: anywhere, e.g. defeat-X tasks). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector Waypoint = FVector::ZeroVector;
  /** The line the mission window shows. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Text;
};

/** A contact the hero has met: contact points decide friend / confidant. */
USTRUCT(BlueprintType)
struct FCoHContactState {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Contact;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Points = 0;
};

/** Contacts met, tasks in hand and tasks finished (CoHStory.h). */
USTRUCT(BlueprintType)
struct FCoHStoryProgress {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHContactState> Contacts;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHTaskState> Tasks;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Done;
  /** clues the hero carries ("<file>#<clue>", story_game.json clues) */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Clues;
  /** souvenirs kept from finished story arcs (souvenir names) */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Souvenirs;
};

/** A hero file, format 2 (docs/hero-build.md), plus the leveling fields. */
/** One power's enhancement slots: each entry "<boost id>@<level>", or empty for
 * an open slot. */
USTRUCT(BlueprintType)
struct FCoHPowerSlots {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FName Power;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Enh;
};

/** A counted stat for badges ("kills.hellions", "visits.atlaspark1"), lower
 * case. */
USTRUCT(BlueprintType)
struct FCoHStat {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Key;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Value = 0;
};

/** Badges earned and the stats they count (CoHBadges.h). */
USTRUCT(BlueprintType)
struct FCoHBadgeState {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Owned;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHStat> Stats;
};

/** Slotted enhancements and the unslotted ones the hero carries (CoHItems.h).
 */
USTRUCT(BlueprintType)
struct FCoHBoostState {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHPowerSlots> Slots;
  /** "<boost id>@<level>" */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Inventory;
  /** Invention salvage (one entry per piece, "S_LuckCharm") and recipes
   * ("Invention_Damage_15"). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Salvage;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FString> Recipes;
};

/** One modular 3D gear piece attached to a skeleton bone/socket. */
USTRUCT(BlueprintType)
struct FCoHGearSlot {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Slot;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Id;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Bone;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector Offset = FVector::ZeroVector;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FRotator Rotation = FRotator::ZeroRotator;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FVector Scale = FVector(1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor Color = FLinearColor(0.15f, 0.35f, 0.85f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor AccentColor = FLinearColor(0.95f, 0.80f, 0.20f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float Metallic = 0.45f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float Emissive = 1.0f;
  /** Relative filename under Saved/CustomGear/ (e.g. "head_my_helmet.glb") for runtime-imported 3D objects. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString CustomFile;
  /** Use imported mesh's embedded/sidecar texture when true, or Hero Creator custom tint/glow when false. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bUseOriginalTexture = true;
  /** Live cloth physics simulation (gravity, inertia, body collision, stage/world wind). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bSimulateCloth = false;
  /** Cloth stiffness / damping (0.15 = flowing silk cape, 0.85 = heavy leather trench coat). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ClothStiffness = 0.45f;
  /** Automatically mask out intersecting underlying body mesh pixels inside this gear's 3D ellipsoid (prevents boot/helmet poke-through). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHideBodyUnder = false;
  /** Smoothly tuck underlying body/head vertices inward (no holes!) — ideal for open cowls, masks, vests, and armor. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bTuckBodyUnder = false;
  /** Extra outward cushion (cm) for Hide mode, or inward tuck depth (cm) for Tuck mode. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float HideBodyMargin = 1.8f;
  /** Push the gear mesh outward along its vertex normals (cm) without shifting eyehole spacing. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float GearInflate = 0.0f;
  /** Live shrink-wrap conform strength (0..1): wraps penetrating gear vertices smoothly onto the hero's body surface + ConformClearance. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ConformStrength = 0.0f;
  /** Target outward clearance (cm) above the hero's body surface when Auto-Conform is active. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ConformClearance = 0.8f;
  /** Regional top / collar / upper-strap width adjust (-0.5..+0.5) without shifting the lower edge. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FitTopWidth = 0.0f;
  /** Regional bottom / waist / chin / ankle width adjust (-0.5..+0.5) without shifting the upper edge. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FitBottomWidth = 0.0f;
  /** Regional front face / chest / buckle forward depth adjust (-0.5..+0.5) without moving back straps. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FitFrontDepth = 0.0f;
  /** Regional back plate / rear-strap hug depth adjust (-0.5..+0.5) without shifting the front. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FitBackDepth = 0.0f;
  /** Cylindrical wrap-around curve bend (-0.6..+0.6) to hug or open masks, goggles, belts, and chest plates around the body. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FitWrapCurve = 0.0f;
};

/** Saved master default fit for a specific (BodyModelKey, GearItemId) pair in Content/CoH/Data/gear_fit_defaults.json. */
struct FCoHGearFitDefault {
  FString Bone;
  int32 SideMode = 0; // 0=Both (paired), 1=Left only, 2=Right only
  FVector Offset = FVector::ZeroVector;
  FRotator Rotation = FRotator::ZeroRotator;
  FVector Scale = FVector(1.f);
  float GearInflate = 0.f;
  bool bSimulateCloth = false;
  float ClothStiffness = 0.45f;
  bool bHideBodyUnder = false;
  bool bTuckBodyUnder = false;
  float HideBodyMargin = 1.4f;
  float ConformStrength = 0.f;
  float ConformClearance = 0.8f;
  float FitTopWidth = 0.f;
  float FitBottomWidth = 0.f;
  float FitFrontDepth = 0.f;
  float FitBackDepth = 0.f;
  float FitWrapCurve = 0.f;
};

/** One parameter override stored for a Mutable UCustomizableObjectInstance. */
USTRUCT(BlueprintType)
struct FCoHMutableParam {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Option;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float FloatVal = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor ColorVal = FLinearColor::White;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  int32 Kind = 0; // 0=Int/Option, 1=Float, 2=Color
};

/** One named morph target weight stored on FCoHCostume (replicated + JSON). */
USTRUCT(BlueprintType)
struct FCoHMorphWeight {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float Weight = 0.f;
};

/** One modular piece from the original City of Heroes costume catalog. */
USTRUCT(BlueprintType)
struct FCoHClassicPart {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Slot;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString GeoId;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString PatternId;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor Color1 = FLinearColor(0.15f, 0.35f, 0.85f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor Color2 = FLinearColor(0.90f, 0.80f, 0.25f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector Offset = FVector::ZeroVector;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FRotator Rotation = FRotator::ZeroRotator;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  float Scale = 1.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector Scale3D = FVector::OneVector;
};

/** Custom appearance & modular gear exported from the Hero Creator. */
USTRUCT(BlueprintType)
struct FCoHCostume {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bEnabled = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FString BaseModel; // "", "CoHModular", "CoH", "Manny", "Quinn", "MetaHuman", "CustomBody", "Mutable"
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString MutableAsset;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BodyType;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bCustomBodyUseOriginalMats = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BuildPreset = TEXT("Athletic");
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float BodyScale = 1.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float BodyBulk = 1.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString FacePreset = TEXT("MH_Hellion_Biker");
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor SkinTone = FLinearColor(0.76f, 0.54f, 0.41f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor EyeColor = FLinearColor(0.22f, 0.55f, 0.95f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float EyeGlow = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString HairAsset = TEXT("Hair_S_Casual");
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BeardAsset;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString EyebrowAsset;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor HairColor = FLinearColor(0.10f, 0.08f, 0.06f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FVector HairOffset = FVector::ZeroVector;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float HairScale = 1.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SuitStyle = 1;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 CollarMaskMode = 1; // 0=Open, 1=Turtleneck, 2=Domino, 3=HalfCowl, 4=FullMask
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bBareArms = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bSuitBoots = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bSuitGloves = false;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SuitFinish = 0;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float SuitGlow = 1.2f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString MutablePantsGeoId;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor PrimaryColor = FLinearColor(0.12f, 0.30f, 0.80f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor SecondaryColor = FLinearColor(0.85f, 0.18f, 0.18f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FLinearColor AccentColor = FLinearColor(0.95f, 0.80f, 0.20f, 1.f);
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString CoHBody = TEXT("male");
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleHeight = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScalePhysique = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleHead = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleShoulders = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleChest = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleWaist = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleHips = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleLegs = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) float ScaleArms = 0.f;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHClassicPart> ClassicParts;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHGearSlot> Gear;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  TArray<FCoHMutableParam> MutableParams;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  TArray<FCoHMorphWeight> MorphWeights;

  bool HasMorphWeight(const FString& Key) const {
    return MorphWeights.ContainsByPredicate([&](const FCoHMorphWeight& W) { return W.Name.Equals(Key, ESearchCase::IgnoreCase); });
  }
  float GetMorphWeight(const FString& Key) const {
    for (const FCoHMorphWeight& W : MorphWeights) {
      if (W.Name.Equals(Key, ESearchCase::IgnoreCase)) return W.Weight;
    }
    return 0.f;
  }
  void SetMorphWeight(const FString& Key, float Value) {
    for (FCoHMorphWeight& W : MorphWeights) {
      if (W.Name.Equals(Key, ESearchCase::IgnoreCase)) { W.Weight = Value; return; }
    }
    FCoHMorphWeight NewW; NewW.Name = Key; NewW.Weight = Value;
    MorphWeights.Add(MoveTemp(NewW));
  }
  void RemoveMorphWeight(const FString& Key) {
    MorphWeights.RemoveAll([&](const FCoHMorphWeight& W) { return W.Name.Equals(Key, ESearchCase::IgnoreCase); });
  }
};

USTRUCT(BlueprintType)
struct FCoHHeroRecord {
  GENERATED_BODY()
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name = TEXT("New Hero");
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  FString Class = TEXT("Class_Blaster");
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Origin;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Level = 1;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 XP = 0;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Debt = 0;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Influence = 0;
  /** Respecs in hand (the original earned them from the respec trials at 24, 34
   * and 44). */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Respecs = 0;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Preset;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Primary;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Secondary;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FCoHHeroPick> Picks;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FName> Inspirations;
  UPROPERTY(EditAnywhere, BlueprintReadWrite)
  TArray<FCoHPowerLook> Looks; // restyled powers (the customize panel)
  /** Contacts, tasks and story arcs (CoHStory.h); "story" in the hero file. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FCoHStoryProgress Story;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FCoHBoostState Boosts;
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FCoHBadgeState Badges;
  /** Custom standalone Hero Creator costume & modular gear; "costume" in the
   * hero file. */
  UPROPERTY(EditAnywhere, BlueprintReadWrite) FCoHCostume Costume;
};

struct FCoHRulePower {
  FName Power;
  int32 Level = 1;
  TArray<FString> Requires; // postfix tokens (empty: none)
  bool bAuto = false, bFree = false, bPromo = false;
};

struct FCoHRuleSet {
  FString Id;
  TArray<FString> SetRequires, SpecializeRequires;
  TArray<FCoHRulePower> Powers;
};

struct FCoHRuleClass {
  FString Class, Side;
  bool bEpic = false;
  TArray<FString> Origins, Primary, Secondary;
};

/** rewards.json: one reward set of a rank's table row. */
struct FCoHRewardSet {
  float Chance = 0;
  bool bAlways = false;
  int32 XP = 0, Influence = 0;
  TArray<FString> Groups;
  bool bDefaultGroup = false;
  TArray<TPair<int32, TArray<FString>>> Drops; // weight, item sets
};

struct FCoHAward {
  int32 XP = 0, Influence = 0;
  bool bItems = false;
};

/** kit.json: a villain's presentation and moves. */
struct FCoHKitPower {
  FName Power;
  FCoHPowerAnim Anim;
};
struct FCoHKitVillain {
  FString Name, Group, Rank, Class, AIConfig, SeqType;
  /** VillainDef Ally: Hero (Paragon Police, Freedom Corps) or Monster (foes).
   */
  FString Ally = TEXT("Monster");
  bool IsFoe() const {
    return !Ally.Equals(TEXT("Hero"), ESearchCase::IgnoreCase);
  }
  TArray<FString> Costumes;
  TArray<FString> Models; // costumes with an exported model
  /** Effects it always wears: its ent type's Fx and its auto/toggle powers'
   * lasting effects (a Spectre's glow; the whole body of a Dark Servant or
   * Seeker Drone). */
  TArray<FString> BodyFx;
  /** No model at all: the effects are the body. */
  bool bFxBody = false;
  TArray<FCoHKitPower> Powers;
  TMap<FString, TArray<FString>>
      AnimLists; // anim list -> its move chain (clip names)
  TMap<FString, TArray<FString>>
      BehaviorLists; // idle behavior (<<PL_SprayPaint>>) -> anim lists
  /** Moves of an idle behavior (the first anim list it plays), or empty. */
  const TArray<FString> *IdleMoves(const FString &Behavior) const;
};

/** encounters.json: one actor slot of a spawn definition. */
struct FCoHEncounterActor {
  FString Group, Rank, Villain; // Villain set: a named villain
  int32 Count = 1, MinHeroes = 1, MaxHeroes = 8;
  FString AIInactive, AIActive;
  /** what it says idle and when it spots a hero: a var of the encounter's
   * dialog file or a message id (chatter.json) */
  FString SayInactive, SayAlerted;
  TMap<int32, TArray<FString>> Rolls; // level -> villains that slot can roll
};
struct FCoHEncounter {
  FString Name, Kind;
  /** the spawn definition's dialog file (spawndefs/dialog/hellions.dialog2),
   * lower case */
  FString Dialog;
  int32 MinLevel = 1, MaxLevel = 1, MinTeam = 1, MaxTeam = 8, Spots = 1;
  float Respawn = 300;
  TArray<FCoHEncounterActor> Actors;
  TArray<FString> Groups() const;
};

struct FCoHClassicPatternDef {
  FString Id, Name, Tex1Asset, Tex2Asset, NormalAsset, RoughAsset;
  bool bUseSkin = false;
  bool bMasked = false;
};

struct FCoHClassicGeoDef {
  FString Id, Name, MeshAsset;
  TArray<FCoHClassicPatternDef> Patterns;
};

struct FCoHClassicSlotDef {
  FString Name;
  bool bOptional = false;
  TArray<FCoHClassicGeoDef> Geos;
};

struct FCoHClassicBodyPreset {
  FString Name;
  float Global = 0.f, Bone = 0.f, Head = 0.f, Chest = 0.f, Shoulder = 0.f, Waist = 0.f, Hip = 0.f, Leg = 0.f;
};

struct FCoHClassicBodyCatalog {
  FString Body, AnchorMesh;
  TArray<FCoHClassicSlotDef> Slots;
  TArray<FCoHClassicBodyPreset> Presets;
  TMap<FString, FCoHClassicPart> Defaults;
};

struct FCoHClassicCatalog {
  TArray<FLinearColor> BodyPalette, SkinPalette;
  TMap<FString, FCoHClassicBodyCatalog> Bodies;
  bool bLoaded = false;
};

UCLASS(Config = Game)
class COHREBORN_API UCoHGameRules : public UGameInstanceSubsystem {
  GENERATED_BODY()
public:
  virtual void Initialize(FSubsystemCollectionBase &Collection) override;
  static UCoHGameRules *Get(const UObject *WorldContext);

  /** power_anims.json (player powers). Default: <RulesDir>/../powers. */
  UPROPERTY(Config) FString PowerAnimsFile;
  /** hero_rules.json and rewards.json. Default: the powers RulesDir. */
  UPROPERTY(Config) FString HeroRulesDir;
  /** kit.json, encounters.json, enemy_power_anims.json. */
  UPROPERTY(Config) FString EnemyDir;
  /** Hero files (format 2). */
  UPROPERTY(Config) FString HeroesDir;
  /** Imported clips: <AnimRoot>/<body>/<clip>. */
  UPROPERTY(Config) FString PlayerAnimRoot = TEXT("/Game/CoH/Player/Anims");
  /** Imported player-body presets: <PresetRoot>/<body>/<preset>/... */
  UPROPERTY(Config) FString PresetRoot = TEXT("/Game/CoH/Player/Presets");
  /** Imported villain models: <EnemyRoot>/<costume>/... */
  UPROPERTY(Config) FString EnemyRoot = TEXT("/Game/CoH/Enemies");

  // --- power animations ---------------------------------------------------
  const FCoHPowerAnim *PowerAnim(FName Power) const;
  /** The move chain of a power for a body: AttackBits, or ActivationBits for
   *  toggles and self powers, or HitBits for the victim. */
  bool Segments(const FCoHPowerAnim &A, const FString &Body,
                const FString &Bits, TArray<FCoHAnimSegment> &Out) const;
  /** A villain's move chain: each move is its own clip on the villain's model
   *  (<EnemyRoot>/<model>/<move>). Bits: AttackBits, HitBits ... */
  bool VillainSegments(const FCoHKitVillain &V, const FString &Model,
                       const FCoHPowerAnim &A, const FString &Bits,
                       TArray<FCoHAnimSegment> &Out) const;
  /** Clips for a list of move names on a villain model. */
  bool MoveSegments(const FString &Model, const TArray<FString> &Moves,
                    TArray<FCoHAnimSegment> &Out) const;
  /** A clip of the player library: "male/energy_rapid" on body "fem". */
  UAnimSequenceBase *PlayerClip(const FString &Body, const FString &Anim) const;
  /** Any clip under a folder by (case-insensitive) asset name. */
  UAnimSequenceBase *ClipIn(const FString &Folder, const FString &Name) const;
  /** The skeletal mesh of an imported preset (Model_Positron), and its body. */
  class USkeletalMesh *PresetMesh(const FString &Preset,
                                  FString &OutBody) const;
  /** First skeletal mesh found under a content folder (cached in MeshIndex). */
  class USkeletalMesh *FindSkeletalMeshIn(const FString &Folder) const;

  // --- classic CoH costume catalog ----------------------------------------
  const FCoHClassicCatalog &ClassicCatalog() const;
  const FCoHClassicPatternDef *FindClassicPattern(
      const FString &Body, const FString &Slot, const FString &GeoId,
      const FString &PatternId, const FCoHClassicGeoDef **OutGeo = nullptr) const;
  void PopulateDefaultClassicCostume(FCoHCostume &Cos, const FString &Body) const;
  /** Returns true and outputs the calibrated full-body linear SkinTone matching an HD Head pattern/geometry. */
  static bool TryGetMatchedSkinToneForHead(const FString &PatternId,
                                           const FString &GeoId,
                                           FLinearColor &OutSkinTone);

  // --- hero build ---------------------------------------------------------
  bool HasHeroRules() const { return Classes.Num() > 0; }
  const FCoHRuleClass *RuleClass(const FString &Class) const;
  bool Requires(const TArray<FString> &Expr, const FCoHHeroRecord &Hero,
                const TSet<FString> &Owned) const;
  TArray<FName> AutoPowers(const FCoHHeroRecord &Hero) const;
  TSet<FString> Owned(const FCoHHeroRecord &Hero) const;
  TArray<FString> HeroSets(const FCoHHeroRecord &Hero) const;
  /** Why the hero cannot take Power as a pick made at AtLevel after the
   *  first NumPrior picks; empty when it can. */
  FString CanPick(const FCoHHeroRecord &Hero, FName Power, int32 AtLevel,
                  int32 NumPrior) const;
  /** What the next pick may take (empty: no pick open). */
  TArray<FName> Options(const FCoHHeroRecord &Hero) const;
  int32 PicksAllowed(int32 Level) const;
  int32 PickLevel(int32 Index) const;
  FCoHHeroRecord NewHero(const FString &Class, const FString &Primary,
                         const FString &Secondary, const FString &First,
                         const FString &Name, const FString &Preset) const;
  bool LoadHero(const FString &File, FCoHHeroRecord &Out) const;
  bool SaveHero(const FString &File, const FCoHHeroRecord &Hero) const;
  /** The hero file's text (format 2) to a record and back: heroes travel as
   *  this text between a player's PC and the host. */
  bool HeroFromJson(const FString &Text, FCoHHeroRecord &Out) const;
  FString HeroToJson(const FCoHHeroRecord &Hero) const;

  /** Compute stable model key for per-body master gear fit defaults (e.g. CoHModular_male, CoHModular_fem, CustomBody_Heroic_Male). */
  static FString GearFitModelKey(const FCoHCostume &Cos);
  /** Look up a saved master default fit for (ModelKey, GearItemId), falling back to "*" if present. */
  bool TryGetGearFitDefault(const FString &ModelKey, const FString &ItemId,
                            FCoHGearFitDefault &OutFit) const;
  /** Save/update the master default fit for (ModelKey, GearItemId) into Content/CoH/Data/gear_fit_defaults.json. */
  bool SaveGearFitDefault(const FString &ModelKey, const FString &ItemId,
                          const FCoHGearFitDefault &Fit) const;

  // --- leveling -----------------------------------------------------------
  bool HasRewards() const { return XPForLevel.Num() > 0; }
  int32 XPLevel(int32 XP) const;
  int32 XPFor(int32 Level) const {
    return XPForLevel.IsValidIndex(Level - 1) ? XPForLevel[Level - 1] : 0;
  }
  /** XP and influence for each member of one team (0-based combat levels). */
  TArray<FCoHAward> Defeat(const FString &Rank, int32 Villain0,
                           const TArray<int32> &Members, float TeamShare,
                           const FString &Group) const;
  /** Applies an award: half pays debt while in debt; at 50 it becomes
   * influence. */
  void GiveXP(FCoHHeroRecord &Hero, int32 Amount) const;
  /** Debt for a defeat by villains; returns the debt added. */
  int32 Defeated(FCoHHeroRecord &Hero, bool bInMission = false) const;
  FIntPoint InspirationTray(int32 Level) const;
  /** Rolls the drop of a defeated villain: an inspiration power or None. */
  FName RollDrop(const FString &Rank, int32 Villain0,
                 const FString &Group) const;
  float KillCreditFeet = 200.f, NoDamageRewardFeet = 300.f;

  // --- enemies ------------------------------------------------------------
  const FCoHKitVillain *Kit(const FString &Villain) const {
    return Villains.Find(Villain);
  }
  const FCoHPowerAnim *VillainPowerAnim(const FString &Villain,
                                        FName Power) const;
  TArray<FCoHEncounter> Encounters;
  /** one world (L_ParagonCity): each zone's own encounter list (zone id ->
   * list, from <out>/zone_encounters/<zone>/encounters.json) and the zones'
   * rectangles in Unreal cm
   *  (<out>/zone_encounters/zone_offsets.json) */
  TMap<FString, TArray<FCoHEncounter>> ZoneEncounters;
  TArray<TPair<FString, FBox2D>> ZoneRects;
  /** the encounter list for a world position: the zone's own list in the
   * one-world map, else Encounters */
  const TArray<FCoHEncounter> &EncountersAt(const UWorld *World,
                                            const FVector &Pos) const;
  TMap<FString, FCoHKitVillain> Villains;
  /** Villain chatter (<out>/story/chatter.json, tools/story/chatter.py): a
   * random line for a dialog var of a dialog file (or any file that has the
   * var), or a message id ("K123"); empty: none. */
  FString ChatterLine(const FString &DialogFile, const FString &Var) const;
  TMap<FString, TMap<FString, TArray<FString>>> Chatter;
  TMap<FString, FString> ChatterIds;

private:
  void LoadChatter(const FString &File);
  void LoadPowerAnims(const FString &File, TMap<FName, FCoHPowerAnim> &Into);
  void LoadHeroRules(const FString &File);
  void LoadRewards(const FString &File);
  void LoadEnemies(const FString &Dir);
  void LoadEncountersFile(const FString &File, TArray<FCoHEncounter> &Out);
  void LoadZoneEncounters(const FString &Dir);
  void IndexClips(const FString &Root) const;
  const FCoHRuleSet *Set(const FString &Id) const;
  FString Kind(const FCoHHeroRecord &Hero, const FString &SetId) const;
  TArray<FCoHRewardSet> SetsFor(const FString &Rank, int32 Level0,
                                const FString &Group) const;
  TPair<int32, int32> TableXP(const FString &Rank, int32 Level0,
                              const FString &Group) const;
  TPair<float, float> Cap(const FString &Rank, int32 Exp0,
                          const FString &Group) const;
  float LevelBonus(int32 Hero0, int32 Villain0) const;

  TMap<FName, FCoHPowerAnim> PowerAnims;
  mutable TMap<FString, TMap<FString, FSoftObjectPath>>
      ClipIndex; // folder -> lower name -> clip
  mutable TMap<FString, FSoftObjectPath>
      MeshIndex; // folder -> skeletal mesh (invalid path = cached miss)
  mutable TMap<FString, TPair<FString, FSoftObjectPath>>
      PresetMeshCache; // lower preset -> (body, mesh)
  TArray<FCoHRuleClass> Classes;
  TMap<FString, FCoHRuleSet> Sets;
  TMap<FString, FString> SetCI; // lower id -> id
  TMap<FString, FName> PowerCI; // lower id -> power
  TMap<FString, const FCoHRulePower *> PowerRule;
  TArray<FString> PoolSets, EpicSets, Origins;
  TArray<int32> SchedPicks, SchedPools, SchedEpics, XPForLevel, DefeatPenalty,
      InspCols, InspRows;
  TArray<float> BonusAbove, BonusBelow;
  TMap<int32, float> TeamBonus;
  TMap<FString, int32> ConAdjust;
  TMap<FString, TMap<int32, TArray<FCoHRewardSet>>> Tables;
  TMap<FString, TArray<TPair<int32, FString>>>
      ItemSets; // weighted items (kind.item)
  int32 XPCapLevels = 4, NoItemsAbove = 3, DebtCapPenalties = 5;
  mutable FCoHClassicCatalog CachedClassicCatalog;
  mutable bool bGearFitDefaultsLoaded = false;
  mutable TMap<FString, TMap<FString, FCoHGearFitDefault>> CachedGearFitDefaults;
  void EnsureGearFitDefaultsLoaded() const;
  static FString GearFitDefaultsPath();
};
