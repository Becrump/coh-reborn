#include "CoHCombat.h"
#include "CoHNemesis.h"
#include "CoHWorldGameplay.h"
#include "CoHPowers.h"
#include "Components/PointLightComponent.h"
#include "CoHBodyAnim.h"
#include "CoHActiveRagdoll.h"
#include "CoHGameRules.h"
#include "CoHEffects.h"
#include "CoHHeroProgress.h"
#include "CoHSocial.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/SkeletalMeshActor.h"
#include "CoHLifeManager.h"
#include "GameFramework/PlayerController.h"
#include "AIController.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "EngineUtils.h"
#include "Navigation/PathFollowingComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavigationInvokerComponent.h"
#include "EngineUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_EDITOR
#include "PhysicsAssetUtils.h"
#include "AssetRegistry/AssetRegistryModule.h"
#endif
ACoHCombatEnemy::ACoHCombatEnemy()
{
 PrimaryActorTick.bCanEverTick=true; PrimaryActorTick.TickInterval=.05f;
 AIControllerClass=AAIController::StaticClass(); AutoPossessAI=EAutoPossessAI::PlacedInWorldOrSpawned;
 GetCapsuleComponent()->InitCapsuleSize(36.f,90.f);
 GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
 GetMesh()->SetCanEverAffectNavigation(false);
 // turn smoothly into movement while walking, and toward the target when attacking
 GetCharacterMovement()->bOrientRotationToMovement=true;
 GetCharacterMovement()->bUseControllerDesiredRotation=false;
 GetCharacterMovement()->RotationRate=FRotator(0,540,0);
 bUseControllerRotationYaw=false;
 GetCharacterMovement()->MaxWalkSpeed=360.f;
 GetCharacterMovement()->MaxAcceleration=1400.f;
 GetCharacterMovement()->BrakingDecelerationWalking=1200.f;
 GetCharacterMovement()->GroundFriction=8.f;
 GetCharacterMovement()->MaxStepHeight=55.f;
 GetCharacterMovement()->SetWalkableFloorAngle(50.f);
 GetCharacterMovement()->bUseRVOAvoidance=true;
 GetCharacterMovement()->AvoidanceConsiderationRadius=110.f;
 GetCharacterMovement()->AvoidanceWeight=0.5f;
 Tags.Add(TEXT("CoHCombatEnemy"));
 Powers=CreateDefaultSubobject<UCoHPowerComponent>(TEXT("Powers"));
 Ragdoll=CreateDefaultSubobject<UCoHActiveRagdoll>(TEXT("ActiveRagdoll"));
 Powers->bPlayerSide=false;
 Powers->ClassName=TEXT("Class_Minion_Grunt");
 Powers->Level=5;
}
void ACoHCombatEnemy::InitializeFromCatalog(const TMap<FString,FString>& Entry,const FString& FactionName,const FString& RankClass,int32 InLevel)
{
 Home=GetActorLocation();
 auto Path=[&](const TCHAR* K){const FString* P=Entry.Find(K);return P?*P:FString();};
 USkeletalMesh* Body=LoadObject<USkeletalMesh>(nullptr,*Path(TEXT("mesh")));
 if(!Body) return;
 GetMesh()->SetSkeletalMeshAsset(Body);
 // the original villain meshes face -Y in their rest pose, and their
 // animations turn the body round to +Y: in motion they face +Y, so a -90
 // turn makes them face the way the villain moves and aims (checked with the
 // nose bone while animating)
 MeshYaw=-90.f;
 GetMesh()->SetRelativeLocationAndRotation(FVector(0,0,-90),FRotator(0,MeshYaw,0));
 auto Load=[&](const TCHAR* Name)->UAnimSequence*{auto* Clip=LoadObject<UAnimSequence>(nullptr,*Path(Name));return Clip && Clip->GetSkeleton()==Body->GetSkeleton()?Clip:nullptr;};
 IdleClip=Load(TEXT("idle"));RunClip=Load(TEXT("run"));AttackClip=Load(TEXT("attack"));HitClip=Load(TEXT("hit"));DeathClip=Load(TEXT("death"));
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 if(IdleClip) GetMesh()->PlayAnimation(IdleClip,true);
 GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
 // numbers from the original critter class tables
 Powers->ClassName=RankClass; Powers->Level=InLevel;
 Faction=FactionName;
 Powers->DisplayName=FactionName+(RankClass.Contains(TEXT("Boss"))?TEXT(" Boss"):RankClass.Contains(TEXT("Lt_"))?TEXT(" Lieutenant"):TEXT(""));
 if(const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this))
  if(const FCoHClassDef* C=DB->FindClass(RankClass)) AttackDamage=FMath::Max(1.f,-C->TableValue(TEXT("Melee_Damage"),InLevel));
 Powers->InitStats();
 PublishLook();
 SpawnDefaultController();
}
void ACoHCombatEnemy::ApplyVillain(const FString& VillainName,int32 InLevel)
{
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 const FCoHVillainDef* V=DB?DB->Villains.Find(VillainName):nullptr;
 if(!V) return;
 Villain=VillainName;
 AIConfigName=V->AIConfig;
 Rank=V->Rank;
 // the leash: the config's protect-spawn radius plus the distance allowed
 // outside it (100 + 20 ft by default) with some slack for the chase
 const FCoHAIConfig& Cfg=DB->AIConfig(V->AIConfig);
 LeashRange=(Cfg.ProtectSpawnRadius+Cfg.ProtectSpawnOutsideRadius)*30.48f+1500.f;
 AggroRange=1800.f;
 IdleBehavior=FMath::FRand()<0.5f?TEXT("Loiter"):TEXT("Wander");
 IdleUntil=GetWorld()->GetTimeSeconds()+FMath::FRandRange(0.f,6.f);
 Powers->SetClassAndLevel(V->Class,InLevel);
 Powers->DisplayName=V->Name.Replace(TEXT("_"),TEXT(" "));
 Attacks.Reset(); Powers->Tray.Reset(); Powers->Tray.SetNum(10);
 int32 Auto=0;
 for(const FName& Id:V->Powers)
 {
  const FCoHPowerDef* P=DB->FindPower(Id); if(!P) continue;
  if(P->Type==TEXT("kAuto")){ if(Auto<10) Powers->Tray[Auto++]=Id; }
  else if(P->Type==TEXT("kClick") && P->Target==TEXT("kFoe")) Attacks.Add(Id);
 }
 // support villains (runes, healers) still swing when cornered, and so run the full brain
 if(Attacks.Num()==0 && DB->FindPower(TEXT("Inherent.Inherent.Brawl"))) Attacks.Add(TEXT("Inherent.Inherent.Brawl"));
}
FName ACoHCombatEnemy::PickAttack(float Distance,float& OutReach) const
{
 // the strongest ready attack that reaches; OutReach = reach of the shortest
 // one, so the villain knows how close to get
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 FName Best; float BestScore=-1; OutReach=0;
 if(!DB) return Best;
 for(const FName& Id:Attacks)
 {
  const FCoHPowerDef* P=DB->FindPower(Id); if(!P) continue;
  const float Reach=FMath::Max(P->Range,7.f)*30.48f+60.f;
  OutReach=OutReach<=0?Reach:FMath::Min(OutReach,Reach);
  if(Reach<Distance || Powers->RechargeLeft(Id)>0.f || Powers->Endurance<P->EndCost) continue;
  float Score=0; for(const FCoHMod& M:P->Mods) if(M.Aspect==TEXT("kAbs")) Score+=FMath::Abs(M.Scale);
  if(Score>BestScore){BestScore=Score;Best=Id;}
 }
 return Best;
}
void ACoHCombatEnemy::OnHurt(AActor* Causer,float Damage)
{
 // a patch on the ground (Rain of Fire, Caltrops) can't be fought: its caster takes the blame
 if(const ACoHCombatEnemy* Pet=Cast<ACoHCombatEnemy>(Causer)) if(Pet->bPet && Pet->Powers && Pet->Powers->bUntouchable) Causer=CreditFor(Causer);
 if(bPet)
 {
  // pets answer in PetThink (no shouting to the villains)
  if(APawn* P=Cast<APawn>(Causer)) Threat.FindOrAdd(P)+=FMath::Max(1.f,Damage);
  Causer=nullptr;
 }
 if(APawn* P=Cast<APawn>(Causer))
 {
  const bool bNew=!Threat.Contains(P);
  Threat.FindOrAdd(P)+=FMath::Max(1.f,Damage);
  LastEvent.Add(P,GetWorld()->GetTimeSeconds());
  bReturning=false;
  if(bNew) Shout(P);
  if(!Target) Target=P;
 }
 // Archvillain / Rival Phase 2 Enrage at 50% HP & Interruptible Escape at <=24% HP (ONLY if already flagged as Rival!)
 if(HasAuthority() && !bPet && Powers && !IsDead() && Powers->MaxHealth>1.f)
 {
  const float HpPct=Powers->Health/Powers->MaxHealth;
  APawn* HeroAttacker=Cast<APawn>(CreditFor(Causer));
  if((bIsRival || bIsArchVillain) && !bPhase2Triggered && HpPct<=0.50f)
  {
   bPhase2Triggered=true;
   Powers->Heal(Powers->MaxHealth*0.10f);
   Powers->AddTimedBuff(TEXT("kSmashing_Dmg"),TEXT("kRes"),0.15f,30.f,FName(TEXT("Nemesis.Phase2")));
   Powers->AddTimedBuff(TEXT("kEnergy_Dmg"),TEXT("kRes"),0.15f,30.f,FName(TEXT("Nemesis.Phase2")));
   Powers->AddTimedBuff(TEXT("kFire_Dmg"),TEXT("kRes"),0.15f,30.f,FName(TEXT("Nemesis.Phase2")));
   Powers->MulticastText(TEXT("PHASE 2 ENRAGED!"),FLinearColor(1.f,0.35f,0.12f));
   SayLine(TEXT("=Enough games! Reinforcements — crush them!"),HeroAttacker);
   if(ACoHNemesisDirector* Dir=ACoHNemesisDirector::Get(GetWorld()))
    Dir->SpawnPhase2Reinforcements(this,HeroAttacker?HeroAttacker:Target.Get(),bInShowdown?3:2);
  }
  // CRITICAL RULE: ONLY already-flagged Rivals/Nemeses attempt escape routines (never normal street enemies!)
  if(bIsRival && !bEscaping && !bEscapeAttemptedThisFight && !bInShowdown && RivalStage<5 && HpPct<=0.24f)
  {
   TryStartEscape(HeroAttacker?HeroAttacker:Target.Get());
  }
 }
 if(bRagdoll || IsDead()) return;
 if(bEscaping) return; // Don't flinch-lock out of escape; players must Hold/Stun/Knockback or defeat them!
 GetWorldTimerManager().ClearTimer(AttackTimer);GetWorldTimerManager().ClearTimer(ReactionTimer);
 if(auto* AI=Cast<AAIController>(GetController()))AI->StopMovement();
 // every hit flinches: SetState skips an unchanged state, so a second hit
 // during the first flinch restarts the clip here
 if(State==ECoHEnemyState::Hit && HitClip) PlayClip(HitClip,false);
 if(UCoHBodyAnim* BA=BodyAnim()) BA->StopSegments();
 SetState(ECoHEnemyState::Hit);
 GetWorldTimerManager().SetTimer(ReactionTimer,this,&ACoHCombatEnemy::FinishReaction,HitClip ? FMath::Max(.2f,HitClip->GetPlayLength()) : .35f,false);
}
void ACoHCombatEnemy::OnDefeated(AActor* Causer)
{
 if(IsDead()) return;
 if(bPet && GetMesh()->GetSkeletalMeshAsset()==nullptr)
 {
  // a stand-in orb just goes
  if(auto* AI=Cast<AAIController>(GetController()))AI->StopMovement();
  SetState(ECoHEnemyState::Dead);GetCharacterMovement()->DisableMovement();GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  SetLifeSpan(0.3f);
  return;
 }
 if(!bPet) UCoHHeroProgress::RewardDefeat(Powers,Rank.IsEmpty()?TEXT("Minion"):Rank,Faction);
 if(HasAuthority() && !bPet && bIsRival && !RivalId.IsEmpty())
 {
  if(EscapeVfxActor.IsValid()){ EscapeVfxActor->Destroy(); EscapeVfxActor.Reset(); }
  bEscaping=false;
  APawn* CreditHero=Cast<APawn>(CreditFor(Causer));
  if(!CreditHero && Target) CreditHero=Target;
  if(UCoHNemesisSubsystem* Sub=UCoHNemesisSubsystem::Get(this))
  {
   FCoHRivalRecord OutRec;
   Sub->RecordRivalDefeated(CreditHero,RivalId,bInShowdown,OutRec);
  }
 }
 GetWorldTimerManager().ClearTimer(AttackTimer);GetWorldTimerManager().ClearTimer(ReactionTimer);
 if(auto* AI=Cast<AAIController>(GetController()))AI->StopMovement();
 SetState(ECoHEnemyState::Dead);GetCharacterMovement()->DisableMovement();GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);SetLifeSpan(10.f);
 FVector Away=Causer ? GetActorLocation()-Causer->GetActorLocation() : GetActorForwardVector();
 Away.Z=0; LaunchRagdoll(Away.GetSafeNormal()*240.f+FVector(0,0,120.f));
}
void ACoHCombatEnemy::OnMezzed(float Seconds)
{
 if(HasAuthority() && bEscaping)
  InterruptEscape(TEXT("ESCAPE INTERRUPTED!"));
 GetWorldTimerManager().ClearTimer(AttackTimer);
 if(auto* AI=Cast<AAIController>(GetController()))AI->StopMovement();
 GetCharacterMovement()->StopMovementImmediately();
 if(!bRagdoll && !IsDead()) SetState(ECoHEnemyState::Idle);
}
void ACoHCombatEnemy::Aggro(APawn* Who){ if(Who) Target=Who; }
void ACoHCombatEnemy::PlayAttackAnimation(){ if(AttackClip && !bRagdoll && !IsDead()) PlayClip(AttackClip,false); }
UCoHBodyAnim* ACoHCombatEnemy::BodyAnim() const
{
 return GetMesh()->GetAnimationMode()==EAnimationMode::AnimationBlueprint ? Cast<UCoHBodyAnim>(GetMesh()->GetAnimInstance()) : nullptr;
}
void ACoHCombatEnemy::PlayClip(UAnimSequence* Clip,bool bLoop,float Rate)
{
 if(!Clip) return;
 if(UCoHBodyAnim* BA=BodyAnim()){ BA->SetBase(Clip,bLoop,Rate); return; }
 if(GetMesh()->GetAnimationMode()!=EAnimationMode::AnimationSingleNode)
 {
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  LastSingleClip.Reset();
 }
 if(LastSingleClip.Get()!=Clip || bLastSingleLoop!=bLoop)
 {
  LastSingleClip=Clip;
  bLastSingleLoop=bLoop;
  GetMesh()->PlayAnimation(Clip,bLoop);
 }
 GetMesh()->SetPlayRate(Rate);
}
bool ACoHCombatEnemy::InitializeFromKit(const FString& VillainName,int32 InLevel)
{
 const UCoHGameRules* R=UCoHGameRules::Get(this);
 const FCoHKitVillain* K=R?R->Kit(VillainName):nullptr;
 if(!K) return false;
 // the villain's own model (the first costume exported), clips named after moves
 USkeletalMesh* Body=nullptr; FString Model;
 TArray<FString> Order=K->Models;
 for(int32 i=Order.Num()-1;i>0;--i) Order.Swap(i,FMath::RandRange(0,i));      // a random costume of the villain
 for(const FString& M:Order)
 {
  if(USkeletalMesh* FoundMesh=R->FindSkeletalMeshIn(R->EnemyRoot/M)){ Body=FoundMesh; Model=M; break; }
 }
 if(!Body) return false;
 Home=GetActorLocation();
 KitModel=Model;
 GetMesh()->SetSkeletalMeshAsset(Body);
 // the same facing as the earlier villain exports (they face +Y in motion)
 MeshYaw=-90.f;
 GetMesh()->SetRelativeLocationAndRotation(FVector(0,0,-90),FRotator(0,MeshYaw,0));
 const FString Folder=R->EnemyRoot/Model;
 auto Load=[&](const TCHAR* Name){ return Cast<UAnimSequence>(R->ClipIn(Folder,Name)); };
 IdleClip=Load(TEXT("idle"));RunClip=Load(TEXT("run"));AttackClip=Load(TEXT("attack"));HitClip=Load(TEXT("hit"));DeathClip=Load(TEXT("death"));
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
 GetMesh()->SetAnimInstanceClass(UCoHBodyAnim::StaticClass());
 if(UCoHBodyAnim* BA=BodyAnim()){ BA->bAutoLocomotion=false; BA->SetBase(IdleClip,true); }
 GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
 Faction=K->Group;
 Powers->Body=K->SeqType;
 PublishLook();
 ApplyVillain(VillainName,InLevel);
 if(Villain.IsEmpty())
 {
  // not in villains.json: numbers from the critter class
  Villain=VillainName; Rank=K->Rank; Powers->SetClassAndLevel(K->Class,InLevel); Powers->DisplayName=VillainName.Replace(TEXT("_"),TEXT(" "));
 }
 SpawnDefaultController();
 return true;
}
bool ACoHCombatEnemy::PlayPowerMoves(FName Power)
{
 const UCoHGameRules* R=UCoHGameRules::Get(this);
 const FCoHKitVillain* K=R?R->Kit(Villain):nullptr;
 UCoHBodyAnim* BA=BodyAnim();
 if(!K || !BA || KitModel.IsEmpty() || bRagdoll || IsDead()) return false;
 const FCoHPowerAnim* A=R->VillainPowerAnim(Villain,Power);
 TArray<FCoHAnimSegment> Segs;
 if(!A || (!R->VillainSegments(*K,KitModel,*A,TEXT("AttackBits"),Segs) && !R->VillainSegments(*K,KitModel,*A,TEXT("ActivationBits"),Segs))) return false;
 BA->PlaySegments(Segs);
 return true;
}
void ACoHCombatEnemy::SetEncounterIdle(const FString& Behavior)
{
 EncounterIdle=Behavior;
 ProtectUntil=0;
}
void ACoHCombatEnemy::InitializeFromPreview(AActor* Preview,const TMap<FString,FString>& Clips)
{
 Home=GetActorLocation();
 auto* Source=Preview->FindComponentByClass<USkeletalMeshComponent>();
 if (!Source) return;
 GetMesh()->SetSkeletalMeshAsset(Source->GetSkeletalMeshAsset());
 GetMesh()->SetRelativeLocation(FVector(0,0,-90));
 GetMesh()->SetRelativeScale3D(Source->GetComponentScale());
 // CoH exports carry a 180-degree facing correction in their preview actor.
 GetMesh()->SetRelativeRotation(FRotator(0,180,0));
 for(int32 i=0;i<Source->GetNumMaterials();++i) GetMesh()->SetMaterial(i,Source->GetMaterial(i));
 auto Load=[&](const TCHAR* Name)->UAnimSequence* {
  const FString* Path=Clips.Find(Name);
  auto* Clip=Path ? LoadObject<UAnimSequence>(nullptr,**Path) : nullptr;
  return Clip && Clip->GetSkeleton()==Source->GetSkeletalMeshAsset()->GetSkeleton() ? Clip : nullptr;
 };
 IdleClip=Load(TEXT("idle"));RunClip=Load(TEXT("run"));AttackClip=Load(TEXT("attack"));HitClip=Load(TEXT("hit"));DeathClip=Load(TEXT("death"));
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 if(IdleClip) GetMesh()->PlayAnimation(IdleClip,true);
 GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
 MeshYaw=180.f;
 PublishLook();
 SpawnDefaultController();
}
bool ACoHCombatEnemy::CanSee(APawn* Pawn) const
{
 if(!Pawn) return false;
 if(const UCoHPowerComponent* PC=UCoHPowerComponent::Of(Pawn))
  if(PC->bUntouchable) return false;
 FHitResult Hit;FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHEnemySight),true,this);   // complex: the tiles' simple boxes fill the air
 const FVector Eye=GetActorLocation()+FVector(0,0,55);
 return !GetWorld()->LineTraceSingleByChannel(Hit,Eye,Pawn->GetActorLocation(),ECC_Visibility,Params) || Hit.GetActor()==Pawn;
}
void ACoHCombatEnemy::DropInvisibleTarget(APawn* Who)
{
 if(!Who) return;
 Threat.Remove(Who);
 LastEvent.Remove(Who);
 if(TauntedBy.Get()==Who) TauntedBy.Reset();
 if(Target==Who) Target=nullptr;
}
void ACoHCombatEnemy::FaceTarget(AActor* Who)
{
 AAIController* AI=Cast<AAIController>(GetController());
 if(AI && Who) AI->SetFocus(Who);
 else if(AI) AI->ClearFocus(EAIFocusPriority::Gameplay);
 UCharacterMovementComponent* CMC=GetCharacterMovement();
 CMC->bOrientRotationToMovement=false;
 CMC->bUseControllerDesiredRotation=true;
}
void ACoHCombatEnemy::FaceMovement()
{
 if(AAIController* AI=Cast<AAIController>(GetController())) AI->ClearFocus(EAIFocusPriority::Gameplay);
 UCharacterMovementComponent* CMC=GetCharacterMovement();
 CMC->bOrientRotationToMovement=true;
 CMC->bUseControllerDesiredRotation=false;
}
void ACoHCombatEnemy::SetState(ECoHEnemyState Next)
{
 if(State==Next) return;
 State=Next;
 if(Next==ECoHEnemyState::Chase) GetCharacterMovement()->MaxWalkSpeed=460.f;
 else if(Next==ECoHEnemyState::ReturnHome) GetCharacterMovement()->MaxWalkSpeed=360.f;
 PlayStateClip(Next);
}
void ACoHCombatEnemy::PlayStateClip(ECoHEnemyState Next)
{
 UAnimSequence* Clip=Next==ECoHEnemyState::Chase || Next==ECoHEnemyState::ReturnHome ? RunClip : Next==ECoHEnemyState::Attack ? AttackClip : Next==ECoHEnemyState::Hit ? HitClip : Next==ECoHEnemyState::Dead ? DeathClip : IdleClip;
 if(!Clip) Clip=IdleClip;
 if(UCoHBodyAnim* BA=BodyAnim())
 {
  // a power's moves run over the attack state; a hit or defeat cuts them
  if(Next==ECoHEnemyState::Hit || Next==ECoHEnemyState::Dead) BA->StopSegments();
  if(Next==ECoHEnemyState::Attack) return;
 }
 if(Clip) PlayClip(Clip,Next==ECoHEnemyState::Idle || Next==ECoHEnemyState::Chase || Next==ECoHEnemyState::ReturnHome);
}
void ACoHCombatEnemy::Tick(float Delta)
{
 Super::Tick(Delta);
 UpdateBodyFx();
 if((State==ECoHEnemyState::Chase || State==ECoHEnemyState::ReturnHome) && !bRagdoll)
 {
  const float Speed2D=GetVelocity().Size2D();
  if(Speed2D>=25.f && RunClip) PlayClip(RunClip,true,FMath::Clamp(Speed2D/380.f,0.45f,1.45f));
  else if(IdleClip) PlayClip(IdleClip,true,1.f);
 }
 if(bRagdoll || State==ECoHEnemyState::Dead || State==ECoHEnemyState::Hit || State==ECoHEnemyState::Attack) return;
 auto* AI=Cast<AAIController>(GetController()); if(!AI) return;
 if(Powers && Powers->IsMezzed()){AI->StopMovement();return;}
 if(bPet){ PetThink(Delta,AI); return; }
 if(HasAuthority() && bEscaping){ if(TickEscape(Delta,AI)) return; }
 if(!bSaidIdle && !ChatIdle.IsEmpty() && !Target && HasAuthority() && GetWorld()->GetTimeSeconds()>=NextChatCheck)
 {
  // the idle line, once, when a hero first comes near (the original's Dialog_InActive)
  NextChatCheck=GetWorld()->GetTimeSeconds()+1.0;
  for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
   if(APawn* P=It->Get()?It->Get()->GetPawn():nullptr)
    if(FVector::Dist(P->GetActorLocation(),GetActorLocation())<2000.f){ bSaidIdle=true; SayLine(ChatIdle,P); break; }
 }
 if(Think(Delta,AI)) return;
 // the nearest player (any of the group) is who we care about
 const double Now=GetWorld()->GetTimeSeconds();
 APawn* Player=nullptr; float Best=TNumericLimits<float>::Max();
 for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
 {
  APawn* P=It->Get()?It->Get()->GetPawn():nullptr; const UCoHPowerComponent* C=UCoHPowerComponent::Of(P);
  if(!P || (C && (C->IsDefeated() || C->bUntouchable))) continue;
  const float D=FVector::DistSquared(P->GetActorLocation(),GetActorLocation()); if(D<Best){Best=D;Player=P;}
 }
 if(Target && (!IsValid(Target) || (UCoHPowerComponent::Of(Target) && (UCoHPowerComponent::Of(Target)->IsDefeated() || UCoHPowerComponent::Of(Target)->bUntouchable)))) Target=nullptr;
 if(!IsValid(Player)) return;
 if(FVector::DistSquared(GetActorLocation(),Home)>FMath::Square(LeashRange) || (Target && FVector::DistSquared(Player->GetActorLocation(),Home)>FMath::Square(LeashRange*1.2f)))
 {Target=nullptr;SetState(ECoHEnemyState::ReturnHome);}
 if(State==ECoHEnemyState::ReturnHome)
 {
  if(FVector::DistSquared(GetActorLocation(),Home)<FMath::Square(110.f)){AI->StopMovement();FaceMovement();SetState(ECoHEnemyState::Idle);}
  else MoveToward(AI,Home,nullptr,50.f,Now);
  return;
 }
 if(!Target && FVector::DistSquared(Player->GetActorLocation(),GetActorLocation())<FMath::Square(AggroRange) && CanSee(Player)) Target=Player;
 if(Target && Target!=Player && FVector::DistSquared(Target->GetActorLocation(),Home)>FMath::Square(LeashRange*1.2f)) Target=nullptr;
 if(!Target)
 {
  // idle: drift back to (a possibly moved) home, so groups wander together
  if(FVector::DistSquared2D(GetActorLocation(),Home)>FMath::Square(300.f)){SetState(ECoHEnemyState::ReturnHome);return;}
  FaceMovement();SetState(ECoHEnemyState::Idle);return;
 }
 const float Distance=FVector::Dist(GetActorLocation(),Target->GetActorLocation());
 if(Attacks.Num())
 {
  // villain from the rules: use its own powers (range, recharge, endurance)
  float Reach=0; const FName Use=PickAttack(Distance,Reach);
  const bool bInReach=Reach>0 && Distance<=Reach && CanSee(Target);
  if(bInReach)
  {
   AI->StopMovement();GetCharacterMovement()->StopMovementImmediately();
   FaceTarget(Target);
   if(!Use.IsNone() && Now>=NextAttackTime)
   {
    const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
    const FCoHPowerDef* P=DB?DB->FindPower(Use):nullptr;
    const float Cast=P?FMath::Max(.5f,P->Activate):1.f;
    SetState(ECoHEnemyState::Attack);
    Powers->ServerActivate(Use,Target,Target->GetActorLocation());
    NextAttackTime=Now+Cast+0.4f;
    GetWorldTimerManager().SetTimer(ReactionTimer,this,&ACoHCombatEnemy::FinishReaction,Cast,false);
   }
   else SetState(ECoHEnemyState::Idle);
  }
  else
  {
   SetState(ECoHEnemyState::Chase);
   MoveToward(AI,Target->GetActorLocation(),Target,FMath::Max(80.f,(Reach>0?Reach:AttackRange)*.7f),Now);
  }
  return;
 }
 if(Distance<=AttackRange && CanSee(Target))
 {
  AI->StopMovement();GetCharacterMovement()->StopMovementImmediately();
  FaceTarget(Target);
  if(Now>=NextAttackTime)
  {
   SetState(ECoHEnemyState::Attack);NextAttackTime=Now+AttackCooldown;
   const float Duration=AttackClip ? FMath::Max(.35f,AttackClip->GetPlayLength()) : .8f;
   GetWorldTimerManager().SetTimer(AttackTimer,this,&ACoHCombatEnemy::LandAttack,Duration*.4f,false);
   GetWorldTimerManager().SetTimer(ReactionTimer,this,&ACoHCombatEnemy::FinishReaction,Duration,false);
  }
  else SetState(ECoHEnemyState::Idle);
 }
 else
 {
  SetState(ECoHEnemyState::Chase);
  MoveToward(AI,Target->GetActorLocation(),Target,AttackRange*.7f,Now);
 }
}
void ACoHCombatEnemy::LandAttack()
{
 if(State==ECoHEnemyState::Attack && IsValid(Target) && FVector::Dist(GetActorLocation(),Target->GetActorLocation())<=AttackRange+30 && CanSee(Target))
  UGameplayStatics::ApplyDamage(Target,AttackDamage,GetController(),this,UDamageType::StaticClass());
}
void ACoHCombatEnemy::FinishReaction(){if(!bRagdoll && State!=ECoHEnemyState::Dead)SetState(ECoHEnemyState::Idle);}
float ACoHCombatEnemy::TakeDamage(float Damage,const FDamageEvent& Event,AController* EventInstigator,AActor* Causer)
{
 // everything goes through the power component (resistances, defeat, numbers)
 if(IsDead() || Damage<=0 || !Powers)return 0;
 AActor* Who=EventInstigator && EventInstigator->GetPawn() ? EventInstigator->GetPawn() : Causer;
 const float Done=Powers->ApplyDamage(Damage,ECoHDamage::Smashing,Who);
 Health=Powers->Health;
 return Done;
}
ACoHCombatDirector::ACoHCombatDirector(){PrimaryActorTick.bCanEverTick=true;PrimaryActorTick.TickInterval=.5f;}
void ACoHCombatDirector::BeginPlay()
{
 Super::BeginPlay();FString Json;TSharedPtr<FJsonObject> Root;
 if(FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/CatalogRelativePath)) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root))
  for(const auto& Entry:Root->Values)
  {const auto& Object=Entry.Value->AsObject();if(!Object)continue;TMap<FString,FString> Clips;for(const auto& C:Object->Values){FString Path;if(C.Value->TryGetString(Path))Clips.Add(FString(C.Key),Path);}Catalog.Add(FString(Entry.Key),MoveTemp(Clips));}
 UE_LOG(LogTemp,Log,TEXT("CoH combat director loaded %d animation sets"),Catalog.Num());
}
void ACoHCombatDirector::Tick(float Delta)
{
 Super::Tick(Delta);
 if(!HasAuthority())return;
 TArray<FVector> PlayerLocs;
 for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
  if(const APlayerController* PC=It->Get())
   if(const APawn* P=PC->GetPawn())PlayerLocs.Add(P->GetActorLocation());
 if(PlayerLocs.IsEmpty())return;
 auto NearestPlayerDistSq=[&PlayerLocs](const FVector& Pos)
 {
  float BestSq=FLT_MAX;
  for(const FVector& L:PlayerLocs)BestSq=FMath::Min(BestSq,FVector::DistSquared(Pos,L));
  return BestSq;
 };
 for(auto It=Active.CreateIterator();It;++It)
 {
  AActor* Preview=It.Key().Get();ACoHCombatEnemy* Enemy=It.Value().Get();
  if(Enemy && Enemy->IsDead())Defeated.Add(It.Key());
  if(!Enemy || NearestPlayerDistSq(Enemy->GetActorLocation())>FMath::Square(ActivationRadius+1200))
  {if(Enemy)Enemy->Destroy();if(Preview && !Defeated.Contains(It.Key()))Preview->SetActorHiddenInGame(false);It.RemoveCurrent();}
 }
 struct FCandidate{AActor* Actor;float Distance;};TArray<FCandidate> Candidates;
 for(TActorIterator<AActor> It(GetWorld());It;++It)
 {
  AActor* A=*It;if(!A->ActorHasTag(TEXT("CoHCombatCandidate")) || A->IsHidden() || Active.Contains(A) || Defeated.Contains(A))continue;
  const float D=NearestPlayerDistSq(A->GetActorLocation());if(D<FMath::Square(ActivationRadius))Candidates.Add({A,D});
 }
 Candidates.Sort([](const FCandidate& A,const FCandidate& B){return A.Distance<B.Distance;});
 auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
 for(const auto& Candidate:Candidates)
 {
  if(Active.Num()>=MaxActiveEnemies || !Nav)break;
  AActor* Preview=Candidate.Actor;FString Costume;
  for(const FName& Tag:Preview->Tags){const FString S=Tag.ToString();if(S.StartsWith(TEXT("Costume_")))Costume=S.Mid(8);}
  const auto* Clips=Catalog.Find(Costume);if(!Clips)continue;
  FNavLocation Ground;if(!Nav->ProjectPointToNavigation(Preview->GetActorLocation(),Ground,FVector(150,150,200)))continue;
  FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
  auto* Enemy=GetWorld()->SpawnActor<ACoHCombatEnemy>(Ground.Location+FVector(0,0,92),FRotator(0,Preview->GetActorRotation().Yaw-180,0),Params);
  if(!Enemy)continue;Enemy->InitializeFromPreview(Preview,*Clips);Preview->SetActorHiddenInGame(true);Active.Add(Preview,Enemy);
 }
 ActiveCount=Active.Num();
}
void ACoHCombatDirector::EndPlay(const EEndPlayReason::Type Reason)
{
 for(auto& Pair:Active){if(Pair.Key.IsValid() && !Defeated.Contains(Pair.Key))Pair.Key->SetActorHiddenInGame(false);if(Pair.Value.IsValid())Pair.Value->Destroy();}
 Active.Empty();Super::EndPlay(Reason);
}

void ACoHCombatEnemy::BeginPlay()
{
 Super::BeginPlay();
 Home=GetActorLocation();
 SpawnDefaultController();
 if(!BodyAnim())
 {
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  if (IdleClip) GetMesh()->PlayAnimation(IdleClip,true);
 }
}

void ACoHCombatEnemy::LaunchRagdoll(FVector LaunchVelocity)
{
 // Archvillains, Elite Bosses & Rivals resist full ragdoll flings while alive (stagger instead, and interrupt escape!)
 const bool bHeavyBoss=!IsDead() && (bIsArchVillain || bIsRival
  || Rank.Contains(TEXT("Arch"),ESearchCase::IgnoreCase)
  || Rank.Contains(TEXT("Elite"),ESearchCase::IgnoreCase)
  || Rank.Contains(TEXT("Giant"),ESearchCase::IgnoreCase));
 if(bHeavyBoss)
 {
  if(HasAuthority())
  {
   if(bEscaping) InterruptEscape(TEXT("KNOCKED OUT OF ESCAPE!"));
   FVector Shove=LaunchVelocity.GetSafeNormal2D()*180.f+FVector(0,0,75.f);
   LaunchCharacter(Shove,true,false);
   if(Powers) Powers->MulticastText(TEXT("STAGGERED (KB RESIST)"),FLinearColor(1.f,0.78f,0.28f));
  }
  return;
 }
 // the host decides; every PC (the host too) throws the body
 if(HasAuthority()) MulticastRagdoll(LaunchVelocity,IsDead());
}
void ACoHCombatEnemy::MulticastRagdoll_Implementation(FVector_NetQuantize10 LaunchVelocity,bool bDefeated)
{
 DoRagdoll(LaunchVelocity,bDefeated);
}
UAnimSequence* ACoHCombatEnemy::ReactionClip(const TCHAR* Move) const
{
 // the villain's own move (clips are named after moves); any PC can look it up
 const UCoHGameRules* R=UCoHGameRules::Get(this);
 if(!R || KitModel.IsEmpty()) return nullptr;
 return Cast<UAnimSequence>(R->ClipIn(R->EnemyRoot/KitModel,Move));
}
void ACoHCombatEnemy::DoRagdoll(FVector LaunchVelocity,bool bDefeated)
{
 USkeletalMeshComponent* BodyMesh = GetMesh();
 UPhysicsAsset* Physics = BodyMesh->GetPhysicsAsset();
 if (!Physics || Physics->SkeletalBodySetups.Num()==0)
 {
  UE_LOG(LogTemp, Warning, TEXT("CoH ragdoll unavailable: %s has no physics bodies"), *GetName());
  if (!bDefeated && HasAuthority()) LaunchCharacter(LaunchVelocity,true,true);
  return;
 }
 GetWorldTimerManager().ClearTimer(AttackTimer);
 GetWorldTimerManager().ClearTimer(ReactionTimer);
 GetWorldTimerManager().ClearTimer(GetUpTimer);
 const bool bAlreadyDown=bRagdoll && !bGettingUp;
 bGettingUp=false;
 if (auto* AI=Cast<AAIController>(GetController())) AI->StopMovement();
 GetCharacterMovement()->StopMovementImmediately();
 GetCharacterMovement()->DisableMovement();
 GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
 // the pose the muscles hold while it flies: the original knock move (a
 // short shove plays the knockdown); defeated, the death move already plays
 if (UCoHBodyAnim* BA=BodyAnim()) BA->StopSegments();
 if (!bDefeated && !bAlreadyDown)
 {
  const bool bShove=LaunchVelocity.Size2D()<400.f && LaunchVelocity.Z<400.f;
  UAnimSequence* Pose=ReactionClip(bShove?TEXT("knockdown"):TEXT("knockback"));
  if(!Pose) Pose=ReactionClip(bShove?TEXT("knockback"):TEXT("knockdown"));
  if(Pose) PlayClip(Pose,false);
 }
 if (!Ragdoll || !Ragdoll->StartRagdoll(LaunchVelocity,bDefeated))
 {
  BodyMesh->SetCollisionProfileName(TEXT("Ragdoll"));
  BodyMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
  BodyMesh->SetEnableGravity(true);
  BodyMesh->SetAllBodiesSimulatePhysics(true);
  BodyMesh->WakeAllRigidBodies();
  BodyMesh->AddImpulse(LaunchVelocity,NAME_None,true);
 }
 bRagdoll=true;
 RagdollStarted=GetWorld()->GetTimeSeconds();
 // only the host decides when it gets up (MulticastGetUp), so every PC
 // stands it up at the same spot
 if (bDefeated) GetWorldTimerManager().ClearTimer(RagdollTimer);
 else if (HasAuthority()) GetWorldTimerManager().SetTimer(RagdollTimer,this,&ACoHCombatEnemy::RecoverRagdoll,1.f,false);
}
void ACoHCombatEnemy::RecoverRagdoll()
{
 if (IsDead() || !HasAuthority()) return;
 USkeletalMeshComponent* BodyMesh=GetMesh();
 const FVector Body=Ragdoll ? Ragdoll->PelvisLocation() : BodyMesh->GetBoneLocation(BodyMesh->GetBoneName(0));
 FHitResult Floor;
 FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHRagdollLanding),false,this);
 const bool bFloor=GetWorld()->LineTraceSingleByChannel(Floor,Body+FVector(0,0,40),Body-FVector(0,0,220),ECC_Visibility,Params) && Floor.ImpactNormal.Z>.5f;
 const bool bSettled=Ragdoll ? Ragdoll->IsSettled(120.f) : BodyMesh->GetPhysicsLinearVelocity().Size()<160.f;
 if ((!bFloor || !bSettled) && GetWorld()->GetTimeSeconds()-RagdollStarted<8.f)
 {
  GetWorldTimerManager().SetTimer(RagdollTimer,this,&ACoHCombatEnemy::RecoverRagdoll,.25f,false);
  return;
 }
 FVector Destination=bFloor ? Floor.ImpactPoint+FVector(0,0,92) : Home;
 FHitResult Block;
 if (GetWorld()->SweepSingleByChannel(Block,Destination,Destination,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(36,90),Params)) Destination=Home;
 bool bFaceUp=true;
 const float Yaw=Ragdoll ? Ragdoll->GetUpYaw(bFaceUp) : GetActorRotation().Yaw;
 MulticastGetUp(Destination,Yaw);
}
void ACoHCombatEnemy::MulticastGetUp_Implementation(FVector_NetQuantize Destination,float Yaw)
{
 if (!bRagdoll || IsDead()) return;
 USkeletalMeshComponent* BodyMesh=GetMesh();
 GetWorldTimerManager().ClearTimer(RagdollTimer);
 // where the mesh will sit once the capsule stands at Destination
 const FTransform Capsule(FRotator(0,Yaw,0),FVector(Destination));
 const FTransform MeshAt=FTransform(FRotator(0,MeshYaw,0),FVector(0,0,-90),BodyMesh->GetRelativeScale3D())*Capsule;
 TArray<FTransform> Lying;
 const bool bPose=Ragdoll && Ragdoll->CaptureLocalPose(MeshAt,Lying);
 if (Ragdoll) Ragdoll->StopPhysics();
 else
 {
  BodyMesh->SetAllBodiesSimulatePhysics(false);
  BodyMesh->SetSimulatePhysics(false);
  BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
 }
 BodyMesh->AttachToComponent(GetCapsuleComponent(),FAttachmentTransformRules::KeepRelativeTransform);
 BodyMesh->SetRelativeLocationAndRotation(FVector(0,0,-90),FRotator(0,MeshYaw,0));
 SetActorLocationAndRotation(Destination,FRotator(0,Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
 if (AController* C=GetController()) C->SetControlRotation(FRotator(0,Yaw,0));
 GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
 // stand up with the original GetUp move, starting from how the body lies
 UAnimSequence* GetUp=ReactionClip(TEXT("getup"));
 float Seconds=.3f;
 if (GetUp){ PlayClip(GetUp,false); Seconds=FMath::Max(.3f,GetUp->GetPlayLength()); }
 else PlayStateClip(State);
 if (bPose)
  if (UCoHBodyAnim* BA=BodyAnim()) BA->BlendFromPose(MoveTemp(Lying),Ragdoll->GetUpBlendSeconds);
 bGettingUp=true;
 GetWorldTimerManager().SetTimer(GetUpTimer,this,&ACoHCombatEnemy::FinishGetUp,Seconds,false);
}
void ACoHCombatEnemy::FinishGetUp()
{
 bGettingUp=false;
 bRagdoll=false;
 if (IsDead()) return;
 if (!HasAuthority()) { PlayStateClip(State); return; }
 GetCharacterMovement()->SetMovementMode(MOVE_Falling);
 State=ECoHEnemyState::Hit;
 SetState(ECoHEnemyState::Idle);
}

bool ACoHCombatEnemy::EnsureRagdollPhysics(USkeletalMesh* BodyMesh)
{
#if WITH_EDITOR
 if (!BodyMesh) return false;
 if (BodyMesh->GetPhysicsAsset() && BodyMesh->GetPhysicsAsset()->SkeletalBodySetups.Num()>0) return true;
 const FString PackageName=FString(TEXT("/Game/CoH/Combat/Physics/PA_"))+BodyMesh->GetName();
 UPackage* Package=CreatePackage(*PackageName);
 const FName Name(*(FString(TEXT("PA_"))+BodyMesh->GetName()));
 UPhysicsAsset* Physics=FindObject<UPhysicsAsset>(Package,*Name.ToString());
 if (!Physics) Physics=NewObject<UPhysicsAsset>(Package,Name,RF_Public|RF_Standalone|RF_Transactional);
 FPhysAssetCreateParams Params; Params.MinBoneSize=8.f;
 FText Error;
 if (!FPhysicsAssetUtils::CreateFromSkeletalMesh(Physics,BodyMesh,Params,Error,true,false)) { UE_LOG(LogTemp,Error,TEXT("Ragdoll generation failed: %s"),*Error.ToString()); return false; }
 FAssetRegistryModule::AssetCreated(Physics);
 Physics->MarkPackageDirty(); BodyMesh->MarkPackageDirty();
 return Physics->SkeletalBodySetups.Num()>0;
#else
 return false;
#endif
}


// ------------------------------------------------------------------ brain (rules villains)
void ACoHCombatEnemy::Taunt(APawn* Who,float Seconds)
{
 if(!Who) return;
 TauntedBy=Who; TauntUntil=GetWorld()->GetTimeSeconds()+Seconds;
 Threat.FindOrAdd(Who)+=100.f;
 Target=Who;
}
void ACoHCombatEnemy::Alert(APawn* Who)
{
 if(!Who || IsDead()) return;
 Threat.FindOrAdd(Who)+=1.f;
 if(!Target) Target=Who;
}
void ACoHCombatEnemy::SayLine(const FString& Var,APawn* About)
{
 const UCoHGameRules* GR=UCoHGameRules::Get(this);
 if(!GR || IsDead() || !HasAuthority()) return;
 FString Line=GR->ChatterLine(ChatFile,Var);
 if(Line.IsEmpty()) return;
 const UCoHSocial* AboutS=UCoHSocial::Of(About);
 const FString HeroName=AboutS?AboutS->Name():FString(TEXT("hero"));
 Line=Line.Replace(TEXT("{HeroName}"),*HeroName).Replace(TEXT("$name"),*HeroName).Replace(TEXT("$Name"),*HeroName);
 const FString Who=Powers && !Powers->DisplayName.IsEmpty()?Powers->DisplayName:Villain;
 if(Powers) Powers->MulticastText(Line,FLinearColor(0.95f,0.95f,0.85f));
 // local chat: heroes within the original's 100 feet
 for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
  if(APawn* P=It->Get()?It->Get()->GetPawn():nullptr)
   if(UCoHSocial* S=UCoHSocial::Of(P)) if(FVector::Dist(P->GetActorLocation(),GetActorLocation())<=S->LocalRangeCm) S->Tell(ECoHChat::Local,Who,Line);
}
void ACoHCombatEnemy::Shout(APawn* Who)
{
 // call for help (AI config: ShoutChance % to each friend within ShoutRadius;
 // the spawn group always hears it)
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 const FCoHAIConfig& Cfg=DB?DB->AIConfig(AIConfigName):FCoHAIConfig();
 for(TActorIterator<ACoHCombatEnemy> It(GetWorld());It;++It)
 {
  ACoHCombatEnemy* F=*It;
  if(F==this || F->IsDead() || F->Target || F->bPet) continue;
  const bool bGroup=GroupId!=INDEX_NONE && F->GroupId==GroupId;
  const bool bNear=FVector::Dist(F->GetActorLocation(),GetActorLocation())<=Cfg.ShoutRadius*30.48f;
  if(bGroup || (bNear && FMath::FRand()*100.f<Cfg.ShoutChance)) F->Alert(Who);
 }
}
APawn* ACoHCombatEnemy::ChooseTarget()
{
 const double Now=GetWorld()->GetTimeSeconds();
 auto Valid=[](APawn* P){ const UCoHPowerComponent* C=UCoHPowerComponent::Of(P); return IsValid(P) && (!C || (!C->IsDefeated() && !C->bUntouchable)); };
 if(TauntedBy.IsValid() && Now<TauntUntil && Valid(TauntedBy.Get())) return TauntedBy.Get();
 // highest threat (damage done to me, decaying), ties to the nearest
 APawn* Best=nullptr; float BestT=-1;
 for(auto It=Threat.CreateIterator();It;++It)
 {
  APawn* P=It.Key().Get();
  if(!Valid(P) || FVector::DistSquared(P->GetActorLocation(),Home)>FMath::Square(LeashRange*1.3f))
  {
   UE_LOG(LogTemp,Log,TEXT("CoH AI %s drops %s: %s (%.0f m from home)"),*GetName(),*GetNameSafe(P),Valid(P)?TEXT("too far from home"):TEXT("gone or defeated"),P?FVector::Dist(P->GetActorLocation(),Home)/100.f:0.f);
   It.RemoveCurrent(); continue;
  }
  const float T=It.Value()-FVector::Dist(P->GetActorLocation(),GetActorLocation())*0.0001f;
  if(T>BestT){BestT=T;Best=P;}
 }
 return Best;
}
bool ACoHCombatEnemy::UseSupportPower(const TCHAR* Group)
{
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 if(!DB) return false;
 const FCoHVillainDef* V=DB->Villains.Find(Villain);
 if(!V) return false;
 for(const FName& Id:V->Powers)
 {
  const FCoHPowerDef* P=DB->FindPower(Id);
  if(!P || !P->AIGroups.Contains(Group) || P->Type==TEXT("kAuto") || Powers->RechargeLeft(Id)>0.f || Powers->Endurance<P->EndCost) continue;
  if(P->Type==TEXT("kToggle") && Powers->IsToggleOn(Id)) continue;
  Powers->ServerActivate(Id,this,GetActorLocation());
  return true;
 }
 return false;
}
bool ACoHCombatEnemy::Think(float Delta,AAIController* AI)
{
 // villains from the rules: perception with a field of view, shouting for
 // help, threat and taunt, attack choice by the AI config's melee / ranged
 // preference, ranged standoff, support powers and running away when hurt
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 if(!DB || Attacks.Num()==0) return false;
 const FCoHAIConfig& Cfg=DB->AIConfig(AIConfigName);
 const double Now=GetWorld()->GetTimeSeconds();
 for(auto& KV:Threat) KV.Value*=FMath::Pow(0.95f,Delta);      // threat fades ~5% a second
 // notice players in front (field of view) and within aggro range
 for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
 {
  APawn* P=It->Get()?It->Get()->GetPawn():nullptr; const UCoHPowerComponent* C=UCoHPowerComponent::Of(P);
  if(!P || (C && (C->IsDefeated() || C->bUntouchable)) || bReturning) continue;
  const FVector To=P->GetActorLocation()-GetActorLocation();
  if(To.Size()>AggroRange) continue;
  const float Ang=FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(To.GetSafeNormal2D(),GetActorForwardVector())));
  if((!Threat.Contains(P) && Ang>Cfg.FOVDegrees*0.5f) || !CanSee(P)) continue;
  LastEvent.Add(P,Now);
  if(Threat.Contains(P)) continue;
  Threat.Add(P,1.f);
  if(!bSaidAlert && !ChatAlert.IsEmpty()){ bSaidAlert=true; bSaidIdle=true; SayLine(ChatAlert,P); }
  Shout(P);
 }
 for(auto It=Threat.CreateIterator();It;++It)
 {
  const UCoHPowerComponent* TC=UCoHPowerComponent::Of(It.Key().Get());
  int32& D=DefeatsSeen.FindOrAdd(It.Key(),TC?TC->Defeats:0);
  if(TC && TC->Defeats!=D){ DefeatsSeen.Remove(It.Key()); LastEvent.Remove(It.Key()); It.RemoveCurrent(); continue; }
  const double* Seen=LastEvent.Find(It.Key());
  if(Seen && Now-*Seen>Cfg.EventMemoryDuration){ LastEvent.Remove(It.Key()); It.RemoveCurrent(); }
 }
 APawn* Was=Target;
 Target=ChooseTarget();
 if(!Target)
 {
  if(Was)
  {
   // lost the fight's target: go back and guard the spawn for ProtectSpawnTime
   bReturning=FVector::Dist2D(GetActorLocation(),Home)>300.f;
   ProtectUntil=Now+Cfg.ProtectSpawnTime;
  }
  bFled=false; bBuffed=false; bCalledHelp=false;
  if(HarassRole==0) AI->ClearFocus(EAIFocusPriority::Gameplay);
  if(HarassRole!=0 && Harass(AI,Now)) return true;
  Idle(AI,Now);
  return true;
 }
 if(HarassRole!=0 || bHarassPosed){ HarassRole=0; bHarassPosed=false; if(GetMesh()->GetAnimationMode()==EAnimationMode::AnimationSingleNode) GetMesh()->SetPlayRate(1.f); }
 if(Target!=Was && !Was) Shout(Target);
 const float Distance=FVector::Dist(GetActorLocation(),Target->GetActorLocation());
 // leashed too far from home: give up and go back
 // a helper on its way to the caller is not leashed until it gets there
 if(bHelping && FVector::DistSquared(GetActorLocation(),Home)<FMath::Square(LeashRange*0.5f)) bHelping=false;
 if(!bHelping && FVector::DistSquared(GetActorLocation(),Home)>FMath::Square(LeashRange))
 {
  Threat.Reset(); LastEvent.Reset(); Target=nullptr; Thought=TEXT("going home");
  bReturning=true; ProtectUntil=Now+Cfg.ProtectSpawnTime;
  UE_LOG(LogTemp,Log,TEXT("CoH AI %s leashed: %.0f m from home"),*GetName(),FVector::Dist(GetActorLocation(),Home)/100.f);
  SetState(ECoHEnemyState::ReturnHome); MoveToward(AI,Home,nullptr,50.f,Now);
  return true;
 }
 // hurt: call every villain within 500 ft for help (once per fight)
 const float HPNow=Powers->MaxHealth>0?Powers->Health/Powers->MaxHealth:1.f;
 if(!bCalledHelp && HPNow<0.7f)
 {
  bCalledHelp=true; CallForHelp(Target,500.f);
  Thought=TEXT("calling for help");
 }
 // hurt badly: some minions run for it (grief), once per fight
 const float HP=Powers->MaxHealth>0?Powers->Health/Powers->MaxHealth:1.f;
 if(!bFled && !Powers->ClassName.Contains(TEXT("Boss")) && HP<1.f-Cfg.GriefHPRatio && FMath::FRand()<Cfg.Fear*2.f)
 {
  bFled=true; FleeUntil=Now+FMath::FRandRange(Cfg.GriefTimeBegin,Cfg.GriefTimeEnd)*0.4f;
 }
 if(Now<FleeUntil)
 {
  Thought=TEXT("fleeing");
  FaceMovement();
  SetState(ECoHEnemyState::Chase);
  const FVector Away=(GetActorLocation()-Target->GetActorLocation()).GetSafeNormal2D();
  MoveToward(AI,GetActorLocation()+Away*1200.f,nullptr,100.f,Now);
  return true;
 }
 // support powers: buffs and toggles once the fight starts, a self heal when low
 if(Now>=NextSupportTime && Now>=NextAttackTime)
 {
  NextSupportTime=Now+2.0;
  if((!bBuffed && (UseSupportPower(TEXT("kBuff")) || UseSupportPower(TEXT("kToggleDefense")))) || (HP<0.5f && UseSupportPower(TEXT("kHealSelf"))))
  {
   bBuffed=true; Thought=TEXT("support power"); NextAttackTime=Now+1.2; return true;
  }
  bBuffed=true;
 }
 // attack: the config's preference weights melee or ranged powers
 FName Use; float Reach=0, BestScore=-1, MinReach=0, MaxReach=0;
 for(const FName& Id:Attacks)
 {
  const FCoHPowerDef* P=DB->FindPower(Id); if(!P) continue;
  const float R=FMath::Max(P->Range,7.f)*30.48f+60.f;
  MinReach=MinReach<=0?R:FMath::Min(MinReach,R); MaxReach=FMath::Max(MaxReach,R);
  if(R<Distance || Powers->RechargeLeft(Id)>0.f || Powers->Endurance<P->EndCost) continue;
  float Score=0; for(const FCoHMod& M:P->Mods) if(M.Aspect==TEXT("kAbs")) Score+=FMath::Abs(M.Scale);
  const bool bMeleePower=P->IsMelee();
  const bool bRangedRank=Cfg.bPreferRanged || Rank==TEXT("Lieutenant");
  if(Cfg.bPreferMelee && bMeleePower) Score*=Cfg.MeleeScale;
  if(bRangedRank && !bMeleePower) Score*=FMath::Max(Cfg.RangedScale,2.f);
  if(bRangedRank && bMeleePower) Score*=0.25f;
  // area and lingering powers (Molotov, grenades) by their AI group or area:
  // worth using whenever they are ready, whatever their small damage
  if(P->Area!=TEXT("kCharacter") || P->AIGroups.Num()) Score=FMath::Max(Score,0.8f);
  if(Id==LastAttack) Score*=0.6f;
  Score*=FMath::FRandRange(0.75f,1.25f);
  if(Score>BestScore){BestScore=Score;Use=Id;Reach=R;}
 }
 const bool bRangedStyle=Cfg.bPreferRanged || Rank==TEXT("Lieutenant") || (!Cfg.bPreferMelee && MaxReach>800.f && Distance>MinReach);
 const float Standoff=FMath::Max(Cfg.Standoff*30.48f,500.f);
 FVector Aim=Target->GetActorLocation()-GetActorLocation();Aim.Z=0;
 if(Now<BackoffUntil && bRangedStyle && !Cfg.bDoNotMove)
 {
  Thought=TEXT("backing off"); SetState(ECoHEnemyState::Chase);
  MoveToward(AI,GetActorLocation()-Aim.GetSafeNormal()*Standoff,nullptr,80.f,Now);
  return true;
 }
 if(!Use.IsNone() && CanSee(Target))
 {
  // ranged villains keep their distance cleanly on a cooldown instead of flickering every tick
  if(bRangedStyle && Distance<Standoff*0.55f && MaxReach>Standoff && !Cfg.bDoNotMove && Now>=NextBackoffAllowed)
  {
   BackoffUntil=Now+1.0; NextBackoffAllowed=Now+4.5;
   Thought=TEXT("backing off"); SetState(ECoHEnemyState::Chase);
   MoveToward(AI,GetActorLocation()-Aim.GetSafeNormal()*Standoff,nullptr,80.f,Now);
   return true;
  }
  AI->StopMovement();GetCharacterMovement()->StopMovementImmediately();
  FaceTarget(Target);
  if(Now>=NextAttackTime)
  {
   const FCoHPowerDef* P=DB->FindPower(Use);
   const float Cast=P?FMath::Max(.5f,P->Activate):1.f;
   Thought=FString::Printf(TEXT("attacking with %s"),*Use.ToString());
   SetState(ECoHEnemyState::Attack);
   Powers->ServerActivate(Use,Target,Target->GetActorLocation());
   LastAttack=Use;
   LastEvent.Add(Target,Now);
   NextAttackTime=Now+Cast+0.4f;
   GetWorldTimerManager().SetTimer(ReactionTimer,this,&ACoHCombatEnemy::FinishReaction,Cast,false);
  }
  else { Thought=TEXT("waiting for recharge"); SetState(ECoHEnemyState::Idle); }
  return true;
 }
 // ranged villains in reach of their longest power wait for it instead of walking in
 if(bRangedStyle && Distance<=MaxReach && CanSee(Target))
 {
  AI->StopMovement(); FaceTarget(Target);
  Thought=TEXT("holding range, recharging"); SetState(ECoHEnemyState::Idle); return true;
 }
 // close in: ranged villains stop at their standoff, melee ones get close
 if(Cfg.bDoNotMove){ SetState(ECoHEnemyState::Idle); Thought=TEXT("holding position"); return true; }
 Thought=FString::Printf(TEXT("closing in (%.0f m, nav %s)"),Distance/100.f,AI->GetPathFollowingComponent() && AI->GetPathFollowingComponent()->GetStatus()==EPathFollowingStatus::Moving?TEXT("moving"):TEXT("no path")); SetState(ECoHEnemyState::Chase);
 const float Want=bRangedStyle?FMath::Min(MaxReach*0.8f,FMath::Max(Standoff,MinReach*0.8f)):FMath::Max(80.f,MinReach*0.7f);
 MoveToward(AI,Target->GetActorLocation(),Target,Want,Now);
 return true;
}

// ------------------------------------------------------------------ spawner

void ACoHCombatEnemy::MoveToward(AAIController* AI,const FVector& Goal,AActor* GoalActor,float Acceptance,double Now)
{
 if(!AI) return;
 FaceMovement();
 if(Now<SideStepUntil) return;
 if(ProgressCheckTime<=0.0){ ProgressCheckPos=GetActorLocation(); ProgressCheckTime=Now; }
 UPathFollowingComponent* PFC=AI->GetPathFollowingComponent();
 const bool bMoving=PFC && PFC->GetStatus()==EPathFollowingStatus::Moving;
 // Stuck recovery: if we intended to move for 0.65 s and barely shifted, sidestep around clutter/curbs
 if(Now-ProgressCheckTime>=0.65)
 {
  const float Moved=FVector::Dist2D(GetActorLocation(),ProgressCheckPos);
  ProgressCheckPos=GetActorLocation();
  ProgressCheckTime=Now;
  if(Moved<30.f && FVector::Dist2D(GetActorLocation(),Goal)>Acceptance+60.f)
  {
   const FVector Dir=(Goal-GetActorLocation()).GetSafeNormal2D();
   const float Sign=(FMath::RandBool()?1.f:-1.f);
   const FVector Side1=FRotator(0.f,65.f*Sign,0.f).RotateVector(Dir);
   const FVector Side2=FRotator(0.f,-65.f*Sign,0.f).RotateVector(Dir);
   const FVector Eye=GetActorLocation()+FVector(0,0,40.f);
   FHitResult H1; FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHAISideStep),false,this);
   const bool bBlocked1=GetWorld()->LineTraceSingleByChannel(H1,Eye,Eye+Side1*260.f,ECC_Visibility,Q);
   const FVector ChosenSide=(!bBlocked1)?Side1:Side2;
   SideStepGoal=GetActorLocation()+ChosenSide*260.f;
   SideStepUntil=Now+0.65;
   if(CanJump() && bBlocked1) Jump();
   AI->MoveToLocation(SideStepGoal,25.f,true,false,false);
   LastMoveGoal=SideStepGoal; LastMoveActor=nullptr; bMoveUsedStraightLine=true; NextPathTime=Now+0.7;
   return;
  }
 }
 const bool bActorChanged=GoalActor!=LastMoveActor.Get();
 const bool bGoalShifted=FVector::DistSquared2D(Goal,LastMoveGoal)>FMath::Square(160.f);
 const bool bRetryNav=bMoveUsedStraightLine && Now>=NextPathTime;
 if(bMoving && !bActorChanged && !bGoalShifted && !bRetryNav) return;

 if(!FindComponentByClass<UNavigationInvokerComponent>())
 {
  auto* Inv=NewObject<UNavigationInvokerComponent>(this); Inv->SetGenerationRadii(2500.f,3500.f); Inv->RegisterComponent();
 }
 EPathFollowingRequestResult::Type Res=EPathFollowingRequestResult::Failed;
 if(GoalActor) Res=AI->MoveToActor(GoalActor,Acceptance);
 else Res=AI->MoveToLocation(Goal,Acceptance);

 if(Res==EPathFollowingRequestResult::Failed)
 {
  if(auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
  {
   FNavLocation Projected;
   if(Nav->ProjectPointToNavigation(Goal,Projected,FVector(300.f,300.f,400.f)))
    Res=AI->MoveToLocation(Projected.Location,Acceptance);
  }
 }
 if(Res==EPathFollowingRequestResult::Failed)
 {
  AI->MoveToLocation(Goal,Acceptance,true,false,false);
  bMoveUsedStraightLine=true;
  NextPathTime=Now+1.0;
 }
 else
 {
  bMoveUsedStraightLine=false;
  NextPathTime=Now+0.4;
 }
 LastMoveGoal=Goal;
 LastMoveActor=GoalActor;
}
void ACoHCombatEnemy::GoTo(const FVector& Where,float Acceptance)
{
 auto* AI=Cast<AAIController>(GetController()); if(!AI || !GetWorld()) return;
 MoveToward(AI,Where,nullptr,Acceptance,GetWorld()->GetTimeSeconds());
}
void ACoHCombatEnemy::GoToActor(AActor* Who,float Acceptance)
{
 auto* AI=Cast<AAIController>(GetController()); if(!AI || !Who || !GetWorld()) return;
 MoveToward(AI,Who->GetActorLocation(),Who,Acceptance,GetWorld()->GetTimeSeconds());
}
void ACoHCombatEnemy::CallForHelp(APawn* Who,float RadiusFeet)
{
 // every villain within the radius joins (OldCallForHelp: Radius(500))
 for(TActorIterator<ACoHCombatEnemy> It(GetWorld());It;++It)
 {
  ACoHCombatEnemy* F=*It;
  if(F==this || F->IsDead() || F->Target || F->bPet || F->Faction!=Faction) continue;
  if(FVector::Dist(F->GetActorLocation(),GetActorLocation())<=RadiusFeet*30.48f)
  {
   // helpers come to the caller: the fight there becomes their home ground,
   // and they carry their own nav mesh so they can path all the way
   F->Home=GetActorLocation(); F->bReturning=false; F->ProtectUntil=0; F->bHelping=true;
   if(!F->FindComponentByClass<UNavigationInvokerComponent>())
   {
    auto* Inv=NewObject<UNavigationInvokerComponent>(F); Inv->SetGenerationRadii(2500.f,3500.f); Inv->RegisterComponent();
   }
   F->Alert(Who);
  }
 }
}
void ACoHCombatEnemy::Idle(AAIController* AI,double Now)
{
 // no one to fight: walk home first, guard the spawn for a while after a
 // chase, then the idle routine from behavior_aliases (Loiter / Wander)
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 const FCoHIdleRecipe& R=DB?DB->IdleRecipe(IdleBehavior):FCoHIdleRecipe();
 const float FromHome=FVector::Dist2D(GetActorLocation(),Home);
 if(bReturning || FromHome>R.Radius*30.48f+400.f)
 {
  if(FromHome<200.f){ bReturning=false; AI->StopMovement(); SetState(ECoHEnemyState::Idle); IdleUntil=Now+FMath::FRandRange(R.StandMin,R.StandMax); bIdleWalking=false; return; }
  Thought=FString::Printf(TEXT("%s (%.0f m to go)"),bReturning?TEXT("going home"):TEXT("rejoining the group"),FromHome/100.f);
  GetCharacterMovement()->MaxWalkSpeed=360.f;
  SetState(ECoHEnemyState::ReturnHome);
  if(Now>NextPathTime){GoTo(Home,80);NextPathTime=Now+.6;}
  return;
 }
 if(!EncounterIdle.IsEmpty() && FromHome<=R.Radius*30.48f+400.f)
 {
  // the original encounter idle (AI_InActive): stay and play its moves
  Thought=FString::Printf(TEXT("idle: %s"),*EncounterIdle);
  if(State!=ECoHEnemyState::Idle){AI->StopMovement();SetState(ECoHEnemyState::Idle);}
  UCoHBodyAnim* BA=BodyAnim();
  const UCoHGameRules* GR=UCoHGameRules::Get(this);
  const FCoHKitVillain* K=GR?GR->Kit(Villain):nullptr;
  const TArray<FString>* Moves=K?K->IdleMoves(EncounterIdle):nullptr;
  if(BA && Moves && !BA->IsPlayingSegments())
  {
   TArray<FCoHAnimSegment> Segs;
   if(GR->MoveSegments(KitModel,*Moves,Segs)) BA->PlaySegments(Segs);
  }
  return;
 }
 if(Now<ProtectUntil){ Thought=TEXT("guarding its spot"); if(State!=ECoHEnemyState::Idle){AI->StopMovement();SetState(ECoHEnemyState::Idle);} return; }
 if(Now<IdleUntil)
 {
  Thought=bIdleWalking?FString::Printf(TEXT("%s: strolling"),*IdleBehavior):FString::Printf(TEXT("%s: standing (%s)"),*IdleBehavior,*R.StandAnim);
  if(bIdleWalking && AI->GetPathFollowingComponent() && AI->GetPathFollowingComponent()->GetStatus()!=EPathFollowingStatus::Moving) SetState(ECoHEnemyState::Idle);
  return;
 }
 if(!bIdleWalking)
 {
  // stroll to a random reachable spot within the recipe radius of home
  FNavLocation To;
  auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
  if(Nav && Nav->GetRandomReachablePointInRadius(Home,R.Radius*30.48f,To))
  {
   GetCharacterMovement()->MaxWalkSpeed=150.f;      // a walk, not the combat run
   AI->MoveToLocation(To.Location,40);
   SetState(ECoHEnemyState::ReturnHome);            // plays the move clip
  }
  bIdleWalking=true; IdleUntil=Now+FMath::FRandRange(R.WalkMin,R.WalkMax);
 }
 else
 {
  AI->StopMovement(); SetState(ECoHEnemyState::Idle);
  bIdleWalking=false; IdleUntil=Now+FMath::FRandRange(R.StandMin,R.StandMax);
 }
}


bool ACoHCombatEnemy::Harass(AAIController* AI,double Now)
{
 // the grabber stands at the civilian holding them, the other leans in and threatens
 const FVector To=HarassSpot-GetActorLocation();
 const float Want=HarassRole==1?110.f:230.f;
 if(To.Size2D()>Want+60.f)
 {
  Thought=HarassRole==1?TEXT("going to grab a civilian"):TEXT("joining the shakedown");
  bHarassPosed=false;
  GetCharacterMovement()->MaxWalkSpeed=200.f;
  SetState(ECoHEnemyState::ReturnHome);
  if(Now>NextPathTime){GoTo(HarassSpot,Want);NextPathTime=Now+.5;}
  return true;
 }
 AI->StopMovement();
 AI->SetFocalPoint(HarassSpot);
 if(!bHarassPosed && AttackClip)
 {
  // placeholder poses until proper clips exist: the attack clip held at its
  // reach (grab) or played slowly on a loop (threaten). State stays Idle so
  // the brain keeps looking around while posing.
  bHarassPosed=true; State=ECoHEnemyState::Idle;
  if(BodyAnim()) PlayClip(AttackClip,true,HarassRole==1?0.f:0.35f);
  else if(GetMesh()->GetAnimationMode()==EAnimationMode::AnimationSingleNode)
  {
   GetMesh()->PlayAnimation(AttackClip,HarassRole==2);
   if(HarassRole==1){ GetMesh()->SetPosition(AttackClip->GetPlayLength()*0.4f); GetMesh()->SetPlayRate(0.f); }
   else GetMesh()->SetPlayRate(0.35f);
  }
 }
 Thought=HarassRole==1?TEXT("holding a civilian"):TEXT("threatening a civilian");
 return true;
}

float ACoHCombatEnemy::ScatterChance(APawn* Hero) const
{
 const UCoHPowerComponent* H=UCoHPowerComponent::Of(Hero);
 if(!H || !Powers) return 0.f;
 // level gap: nothing until the hero is 3+ levels above, then 5% a level
 float C=FMath::Max(0,H->Level-Powers->Level-2)*0.05f;
 // reputation (vigilantes) / notoriety (heroes): up to +25%
 C+=FMath::Clamp(H->Reputation,0.f,1.f)*0.25f;
 // lieutenants and bosses are steadier
 if(Rank==TEXT("Lieutenant")) C*=0.6f; else if(Rank!=TEXT("Minion")) C*=0.25f;
 return FMath::Clamp(C,0.f,0.9f);
}

bool ACoHCombatEnemy::ShouldScatter(APawn* Hero) const
{
 return ACoHEnemySpawner::bMoraleOn && FMath::FRand()<ScatterChance(Hero);
}

void ACoHEnemySpawner::TickHarassment(double Now)
{
 // an idle gang picks one civilian walking within ~20 m, one villain grabs,
 // one threatens; the civilian cowers. 30-60 s later (no hero near) they let
 // go and the civilian flees; a fight lets them go at once and the
 // civilian thanks the hero and runs
 ACoHLifeManager* Life=ACoHLifeManager::Get(this);
 if(!Life) return;
 for(FGroup& G:Groups)
 {
  TArray<ACoHCombatEnemy*> Free;
  bool bFighting=false;
  for(auto& E:G.Members) if(E.IsValid() && !E->IsDead()){ if(E->Target) bFighting=true; else Free.Add(E.Get()); }
  if(G.bHolding)
  {
   AActor* Hero=nullptr;
   for(auto& E:G.Members) if(E.IsValid() && E->Target){ Hero=E->Target; break; }
   const bool bDone=bFighting || Now>G.HarassUntil || Free.Num()<2 || !bCivilianHarassment;
   if(bDone)
   {
    Life->ReleaseCivilian(G.Victim,G.Id,G.Center,Hero);
    for(auto& E:G.Members) if(E.IsValid()){ if(E->bHarassPosed && !E->Target){ if(E->GetMesh()->GetAnimationMode()==EAnimationMode::AnimationSingleNode) E->GetMesh()->SetPlayRate(1.f); E->State=ECoHEnemyState::Hit; E->SetState(ECoHEnemyState::Idle); } E->HarassRole=0; E->bHarassPosed=false; }
    G.bHolding=false; G.Victim=INDEX_NONE; G.NextHarass=Now+FMath::FRandRange(40.f,90.f);
    continue;
   }
   // renew the hold once the grabber has reached them
   ACoHCombatEnemy* Grabber=nullptr; for(ACoHCombatEnemy* E:Free) if(E->HarassRole==1) Grabber=E;
   if(Grabber && FVector::Dist2D(Grabber->GetActorLocation(),Life->CivilianLocation(G.Victim))<260.f)
    Life->HoldCivilian(G.Victim,G.Id,Grabber->GetActorLocation(),3.f);
   else if(Grabber) Life->HoldCivilian(G.Victim,G.Id,Grabber->GetActorLocation(),3.f);   // freeze them as the grabber walks up
   continue;
  }
  if(!bCivilianHarassment || bFighting || Free.Num()<2 || Now<G.NextHarass) continue;
  G.NextHarass=Now+5.0;
  const int32 Civ=Life->FindCivilianNear(G.Center,2000.f);
  if(Civ==INDEX_NONE) continue;
  const FVector Spot=Life->CivilianLocation(Civ);
  bool bBlocked=false; for(const FVector& Z:NoSpawn) if(FVector::Dist2D(Spot,FVector(Z.X,Z.Y,0))<Z.Z) bBlocked=true;
  if(bBlocked) continue;
  if(!Life->HoldCivilian(Civ,G.Id,Free[0]->GetActorLocation(),3.f)) continue;
  G.bHolding=true; G.Victim=Civ; G.HarassUntil=Now+FMath::FRandRange(30.f,60.f);
  // grabber: a minion if there is one; threatener: the next
  Free.Sort([](const ACoHCombatEnemy& A,const ACoHCombatEnemy& B){ return (A.Rank==TEXT("Minion"))>(B.Rank==TEXT("Minion")); });
  Free[0]->HarassRole=1; Free[0]->HarassSpot=Spot;
  Free[1]->HarassRole=2; Free[1]->HarassSpot=Spot;
 }
}

bool ACoHEnemySpawner::bMoraleOn=true;
static double NextPreviewSweep=0;

ACoHEnemySpawner::ACoHEnemySpawner()
{
 PrimaryActorTick.bCanEverTick=true; PrimaryActorTick.TickInterval=1.f;
 Factions.Add(TEXT("Hellions"),3.f); Factions.Add(TEXT("Skulls"),3.f); Factions.Add(TEXT("Clockwork"),2.f);
 Factions.Add(TEXT("Outcasts"),2.f); Factions.Add(TEXT("Vahzilok"),1.5f); Factions.Add(TEXT("Arachnos"),0.5f);
}
TArray<FVector> ACoHEnemySpawner::NoSpawn;
void ACoHEnemySpawner::BeginPlay()
{
 Super::BeginPlay();
 NoSpawn=NoSpawnZones;
 FString Json;TSharedPtr<FJsonObject> Root;
 if(FFileHelper::LoadFileToString(Json,*(FPaths::ProjectContentDir()/CatalogRelativePath)) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Root))
  for(const auto& F:Root->Values)
   for(const auto& E:F.Value->AsArray())
   {
    TMap<FString,FString> Entry; for(const auto& KV:E->AsObject()->Values) Entry.Add(FString(KV.Key),KV.Value->AsString());
    Catalog.FindOrAdd(FString(F.Key)).Add(MoveTemp(Entry));
   }
 UE_LOG(LogTemp,Log,TEXT("CoH enemy spawner: %d factions in the catalog"),Catalog.Num());
}
static float GOpenGroundRefZ=TNumericLimits<float>::Max();
static bool OpenGround(UWorld* W,FVector XY,FVector& Out)
{
 // a spot on the landscape or a CoH street tile, not a roof or inside a building
 FHitResult Hit;FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHSpawnGround),false);
 for(const FVector& Z:ACoHEnemySpawner::NoSpawn) if(FVector::Dist2D(XY,FVector(Z.X,Z.Y,0))<Z.Z) return false;
 const float RefZ = (GOpenGroundRefZ < TNumericLimits<float>::Max()) ? GOpenGroundRefZ : XY.Z;
 if(W->LineTraceSingleByChannel(Hit,FVector(XY.X,XY.Y,RefZ+400.f),FVector(XY.X,XY.Y,RefZ-1400.f),ECC_Visibility,Q))
 {
  if(!Hit.bStartPenetrating && Hit.ImpactNormal.Z>=0.85f && !Cast<APawn>(Hit.GetActor()) && Hit.ImpactPoint.Z>=-500.f)
  {
   Out=Hit.ImpactPoint;return true;
  }
 }
 if(!W->LineTraceSingleByChannel(Hit,FVector(XY.X,XY.Y,30000.f),FVector(XY.X,XY.Y,-5000.f),ECC_Visibility,Q)) return false;
 const AActor* A=Hit.GetActor();
 if(!A || (!A->GetClass()->GetName().Contains(TEXT("Landscape")) && Hit.ImpactNormal.Z<0.90f)) return false;
 if(Hit.ImpactPoint.Z< -50.f) return false;      // under the bay
 Out=Hit.ImpactPoint;return true;
}
const TMap<FString,FString>& ACoHEnemySpawner::BodyFor(const FCoHVillainDef* V,int32 Level,const TArray<TMap<FString,FString>>& Members) const
{
 // the villain's own costumes at that level (Thug_Hellion_01...) when we have the mesh
 if(V)
  if(const TArray<FString>* Names=V->CostumesAt(Level))
  {
   TArray<const TMap<FString,FString>*> Match;
   for(const auto& M:Members) for(const FString& N:*Names) if(M.FindRef(TEXT("name")).Equals(N,ESearchCase::IgnoreCase)) Match.Add(&M);
   if(Match.Num()) return *Match[FMath::RandRange(0,Match.Num()-1)];
  }
 // no costume of its own: a plain member of the gang. The catalog files other
 // groups' bodies under a faction (Mastermind demonlings, a Behemoth and Duke
 // Mordrogar under Hellions, Necromancy undead under Skulls) and named
 // characters (archvillains, Godwin Blaire, Kelvin): never a random street thug
 const bool bAllowBoss=V && V->Rank.Contains(TEXT("Boss"));
 auto Special=[bAllowBoss](const FString& N)
 {
  static const TCHAR* Prefixes[]={TEXT("Mastermind_"),TEXT("Behemoth"),TEXT("Duke_"),TEXT("Model_"),TEXT("Necromancy_"),TEXT("Eidolon_")};
  for(const TCHAR* P:Prefixes) if(N.StartsWith(P,ESearchCase::IgnoreCase)) return true;
  if(!bAllowBoss && N.Contains(TEXT("Boss"),ESearchCase::IgnoreCase)) return true;
  return N.Contains(TEXT("_AV_"),ESearchCase::IgnoreCase) || N.Contains(TEXT("Demon"),ESearchCase::IgnoreCase);
 };
 TArray<const TMap<FString,FString>*> Plain;
 for(const auto& M:Members) if(!Special(M.FindRef(TEXT("name")))) Plain.Add(&M);
 if(Plain.Num()) return *Plain[FMath::RandRange(0,Plain.Num()-1)];
 return Members[FMath::RandRange(0,Members.Num()-1)];
}
bool ACoHEnemySpawner::SpawnGroup(APawn* Near,const FString& ForceFaction,int32 ForceLevel,float ForceDistance)
{
 UWorld* W=GetWorld();
 float Total=0; for(const auto& F:Factions) if(Catalog.Contains(F.Key)) Total+=F.Value;
 if(Total<=0) return false;
 float Pick=FMath::FRand()*Total; FString Faction;
 for(const auto& F:Factions){ if(!Catalog.Contains(F.Key)) continue; Pick-=F.Value; if(Pick<=0){Faction=F.Key;break;} }
 if(!ForceFaction.IsEmpty()) Faction=ForceFaction;
 if(Faction.IsEmpty() || !Catalog.Contains(Faction)) return false;
 FVector Center=FVector::ZeroVector; bool bFound=false;
 for(int32 Try=0;Try<12 && !bFound;++Try)
 {
  const FVector Dir=FVector(FMath::FRandRange(-1.f,1.f),FMath::FRandRange(-1.f,1.f),0).GetSafeNormal();
  bFound=OpenGround(W,Near->GetActorLocation()+Dir*(ForceDistance>0?ForceDistance:FMath::FRandRange(MinDistance,MaxDistance)),Center);
 }
 if(!bFound) return false;
 const UCoHPowerComponent* PC=UCoHPowerComponent::Of(Near);
 const int32 Base=ForceLevel>0?ForceLevel:(PC?PC->Level:5);
 const auto& Members=Catalog[Faction];
 FGroup G; G.Faction=Faction; G.Center=Center; G.NextWander=W->GetTimeSeconds()+FMath::FRandRange(20.f,40.f);
 const int32 Count=FMath::RandRange(3,5);
 for(int32 i=0;i<Count;++i)
 {
  FVector At; if(!OpenGround(W,Center+FVector(FMath::FRandRange(-400.f,400.f),FMath::FRandRange(-400.f,400.f),0),At)) At=Center;
  FActorSpawnParameters P;P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
  auto* E=W->SpawnActor<ACoHCombatEnemy>(At+FVector(0,0,95),FRotator(0,FMath::FRandRange(0.f,360.f),0),P);
  if(!E) continue;
  // the villain: the group's leader is a lieutenant (sometimes a boss), the
  // rest minions, all from this faction's definitions in the rules
  const FString Want=i==0 ? (FMath::FRand()<0.12f?TEXT("Boss"):TEXT("Lieutenant")) : TEXT("Minion");
  TArray<const FCoHVillainDef*> Pool;
  if(const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this))
   for(const auto& KV:DB->Villains)
    if(KV.Value.Group==Faction && KV.Value.Rank==Want && KV.Value.Powers.Num()
       && !KV.Key.Contains(TEXT("Trial")) && !KV.Key.Contains(TEXT("Tutorial")) && !KV.Key.Contains(TEXT("_TF")) && !KV.Key.Contains(TEXT("Event")))
     Pool.Add(&KV.Value);
  const int32 Lvl=FMath::Max(1,Base+FMath::RandRange(-LevelBelow,LevelAbove)+(i==0?1:0));
  const FCoHVillainDef* Who=Pool.Num()?Pool[FMath::RandRange(0,Pool.Num()-1)]:nullptr;
  E->InitializeFromCatalog(BodyFor(Who,Lvl,Members),Faction,Who?Who->Class:TEXT("Class_Minion_Grunt"),Lvl);
  if(Who) E->ApplyVillain(Who->Name,Lvl);
  if(i==0)
  {
   // the group's own nav mesh, so it can walk wherever it was put
   auto* Inv=NewObject<UNavigationInvokerComponent>(E); Inv->SetGenerationRadii(2500.f,3500.f); Inv->RegisterComponent();
  }
  E->GroupId=NextGroupId;
  G.Members.Add(E);
 }
 G.Id=NextGroupId; G.NextHarass=W->GetTimeSeconds()+FMath::FRandRange(5.f,20.f);
 ++NextGroupId;
 if(G.Members.Num()==0) return false;
 Groups.Add(MoveTemp(G));
 return true;
}
void ACoHEnemySpawner::Tick(float Delta)
{
 Super::Tick(Delta);
 if(!HasAuthority()) return;
 UWorld* W=GetWorld(); const double Now=W->GetTimeSeconds();
 TArray<APawn*> Players;
 for(FConstPlayerControllerIterator It=W->GetPlayerControllerIterator();It;++It) if(It->Get() && It->Get()->GetPawn()) Players.Add(It->Get()->GetPawn());
 if(Players.Num()==0) return;
 for(int32 g=Groups.Num()-1;g>=0;--g)
 {
  FGroup& G=Groups[g];
  G.Members.RemoveAll([](const TWeakObjectPtr<ACoHCombatEnemy>& E){return !E.IsValid() || E->IsDead();});
  float Nearest=TNumericLimits<float>::Max();
  for(APawn* P:Players) Nearest=FMath::Min(Nearest,(float)FVector::Dist(P->GetActorLocation(),G.Center));
  if(G.Members.Num()==0 || Nearest>DespawnDistance)
  {
   if(G.bHolding) if(ACoHLifeManager* Life=ACoHLifeManager::Get(this)) Life->ReleaseCivilian(G.Victim,G.Id,G.Center,nullptr);
   for(auto& E:G.Members) if(E.IsValid()) E->Destroy();
   Groups.RemoveAt(g); continue;
  }
  if(Now>G.NextWander && (bWanderingGangs || !G.bEncounter))
  {
   FVector To; const FVector Dir=FVector(FMath::FRandRange(-1.f,1.f),FMath::FRandRange(-1.f,1.f),0).GetSafeNormal();
   if(OpenGround(W,G.Center+Dir*FMath::FRandRange(800.f,2500.f),To))
   {
    G.Center=To;
    for(auto& E:G.Members) if(E.IsValid() && !E->IsBusy()) E->SetHome(To+FVector(FMath::FRandRange(-300.f,300.f),FMath::FRandRange(-300.f,300.f),0));
   }
   G.NextWander=Now+FMath::FRandRange(25.f,45.f);
  }
 }
 AliveGroups=Groups.Num();
 bMoraleOn=bMorale;
 // the map's original encounter figures (layout previews, placed from the
 // original spawn spots) are not fighters: with the original-encounters mode
 // on, live groups take their place, so the previews are hidden as their
 // cells stream in (they were the "enemies" that could not be targeted)
 if(bOriginalEncounters && (Now>=NextPreviewSweep || NextPreviewSweep-Now>5.0))      // a new play session restarts the clock
 {
  NextPreviewSweep=Now+3.0;
  int32 Hidden=0;
  for(TActorIterator<ASkeletalMeshActor> It(W);It;++It)
  {
   if(It->IsHidden()) continue;
   const USkeletalMesh* M=It->GetSkeletalMeshComponent()?It->GetSkeletalMeshComponent()->GetSkeletalMeshAsset():nullptr;
   if(!M || !M->GetPathName().StartsWith(TEXT("/Game/Characters/OriginalEnemies/"))) continue;
   It->SetActorHiddenInGame(true); It->SetActorEnableCollision(false);
   if(USkeletalMeshComponent* C=It->GetSkeletalMeshComponent()) C->SetComponentTickEnabled(false);
   ++Hidden;
  }
  if(Hidden) UE_LOG(LogTemp,Log,TEXT("CoH spawner: hid %d original encounter preview figures"),Hidden);
 }
 TickHarassment(Now);
 // wandering gangs: a server setting (on by default), capped by the player
 // count so 7 players do not fill the zone
 const int32 Cap=FMath::Min(MaxGroups,FMath::Max(1,Players.Num())*GroupsPerPlayer);
 const UCoHGameRules* GR=UCoHGameRules::Get(this);
 const bool bEnc=bOriginalEncounters && GR && GR->Encounters.Num()>0;
 if(bSpawning && (bWanderingGangs || bEnc) && Groups.Num()<Cap && Now>=NextSpawn)
 {
  APawn* Near=Players[FMath::RandRange(0,Players.Num()-1)];
  if(bEnc)
  {
   // a zone spawn: a group and kind picked by how many original spots use them
   const UCoHPowerComponent* PC=UCoHPowerComponent::Of(Near);
   SpawnEncounter(Near,FString(),FString(),PC?PC->Level:1,FMath::FRandRange(MinDistance,MaxDistance));
  }
  else SpawnGroup(Near);
  NextSpawn=Now+2.0;
 }
}
void ACoHEnemySpawner::EndPlay(const EEndPlayReason::Type Reason)
{
 for(auto& G:Groups) for(auto& E:G.Members) if(E.IsValid()) E->Destroy();
 Groups.Empty(); Super::EndPlay(Reason);
}

void ACoHEnemySpawner::SetSpawning(bool bOn)
{
 bSpawning=bOn;
 if(!bOn){ for(auto& G:Groups) for(auto& E:G.Members) if(E.IsValid()) E->Destroy(); Groups.Empty(); }
}
ACoHCombatEnemy* ACoHEnemySpawner::SpawnVillainNear(const FString& VillainName,int32 Level,APawn* Near,float Distance)
{
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 const FCoHVillainDef* V=DB?DB->Villains.Find(VillainName):nullptr;
 if(!V || !Near) return nullptr;
 const auto* Members=Catalog.Find(V->Group);
 if(!Members || Members->Num()==0) return nullptr;
 // open ground in front of the player (not a roof or a tree)
 FVector At=Near->GetActorLocation();
 bool bFound=false;
 for(int32 Try=0;Try<16 && !bFound;++Try)
 {
  const FVector Dir=Try==0?Near->GetActorForwardVector():FVector(FMath::FRandRange(-1.f,1.f),FMath::FRandRange(-1.f,1.f),0).GetSafeNormal();
  bFound=OpenGround(GetWorld(),Near->GetActorLocation()+Dir*Distance,At);
 }
 if(!bFound) return nullptr;
 FActorSpawnParameters P;P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
 auto* E=GetWorld()->SpawnActor<ACoHCombatEnemy>(At+FVector(0,0,95),(Near->GetActorLocation()-At).Rotation(),P);
 if(!E) return nullptr;
 E->InitializeFromCatalog(BodyFor(V,Level,*Members),V->Group,V->Class,Level);
 E->ApplyVillain(VillainName,Level);
 auto* Inv=NewObject<UNavigationInvokerComponent>(E); Inv->SetGenerationRadii(2500.f,3500.f); Inv->RegisterComponent();
 FGroup G; G.Faction=V->Group; G.Center=At; G.Members.Add(E); G.NextWander=GetWorld()->GetTimeSeconds()+1e6; Groups.Add(MoveTemp(G));
 return E;
}

bool ACoHEnemySpawner::SpawnTestGroup(APawn* Near,const FString& Faction,int32 Level,float Distance,const FString& Kind)
{
 const UCoHGameRules* GR=UCoHGameRules::Get(this);
 if(bOriginalEncounters && GR && GR->Encounters.Num() && SpawnEncounter(Near,Faction,Kind,Level,Distance)) return true;
 return SpawnGroup(Near,Faction,Level,Distance);
}
ACoHCombatEnemy* ACoHEnemySpawner::SpawnKitVillain(const FString& VillainName,int32 Level,const FVector& At,const FRotator& Rot)
{
 FActorSpawnParameters P;P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
 auto* E=GetWorld()->SpawnActor<ACoHCombatEnemy>(At+FVector(0,0,95),Rot,P);
 if(!E) return nullptr;
 if(E->InitializeFromKit(VillainName,Level)) return E;
 // model not imported: the earlier catalog mesh with the same rules
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
 const FCoHVillainDef* V=DB?DB->Villains.Find(VillainName):nullptr;
 const auto* Members=V?Catalog.Find(V->Group):nullptr;
 if(!V || !Members || Members->Num()==0){ E->Destroy(); return nullptr; }
 const TMap<FString,FString>& Body=BodyFor(V,Level,*Members);
 UE_LOG(LogTemp,Log,TEXT("CoH spawn: %s has no imported model, using catalog body %s"),*VillainName,*Body.FindRef(TEXT("name")));
 E->InitializeFromCatalog(Body,V->Group,V->Class,Level);
 E->ApplyVillain(VillainName,Level);
 return E;
}
bool ACoHEnemySpawner::SpawnEncounter(APawn* Near,const FString& Group,const FString& Kind,int32 Level,float Distance)
{
 const UCoHGameRules* GR=UCoHGameRules::Get(this);
 UWorld* W=GetWorld();
 if(!GR || !Near || !W) return false;
 const TArray<FCoHEncounter>& EncList=GR->EncountersAt(W,Near->GetActorLocation());   // the zone the player is in
 // spawn definitions of the group / kind at this level, weighted by the
 // number of spots in the zone's layers that use them (mission and named
 // spawns are left to their own systems)
 // who is a foe comes from each villain's def (Ally Hero: Paragon Police,
 // Freedom Corps, on the heroes' side; as allies fighting villains: later)
 auto IsFoe=[&](const FString& V){ const FCoHKitVillain* K=GR->Kit(V); return !K || K->IsFoe(); };
 auto ActorFoe=[&](const FCoHEncounterActor& A)
 {
  if(!A.Villain.IsEmpty()) return IsFoe(A.Villain);
  for(const auto& KV:A.Rolls) for(const FString& V:KV.Value) if(IsFoe(V)) return true;
  return false;
 };
 TArray<const FCoHEncounter*> Pool; int32 Total=0;
 // the level gap of an encounter (0 = in its range, give or take one level)
 auto Gap=[Level](const FCoHEncounter& E){ return FMath::Max(0,FMath::Max(E.MinLevel-1-Level,Level-E.MaxLevel-1)); };
 int32 Fits=0, BestGap=MAX_int32;
 for(const FCoHEncounter& E:EncList)
 {
  if(!Group.IsEmpty() && !E.Groups().Contains(Group)) continue;
  if(!E.Actors.ContainsByPredicate(ActorFoe)) continue;
  if(!Kind.IsEmpty() ? !E.Kind.Equals(Kind,ESearchCase::IgnoreCase) : (E.Kind.Contains(TEXT("/")) || E.Kind.StartsWith(TEXT("mission")))) continue;
  ++Fits; BestGap=FMath::Min(BestGap,Gap(E));
 }
 // none at this level: the nearest levels instead (the encounter's own level is clamped below)
 for(const FCoHEncounter& E:EncList)
 {
  if(Fits==0) break;
  if(!Group.IsEmpty() && !E.Groups().Contains(Group)) continue;
  if(!E.Actors.ContainsByPredicate(ActorFoe)) continue;
  if(!Kind.IsEmpty() ? !E.Kind.Equals(Kind,ESearchCase::IgnoreCase) : (E.Kind.Contains(TEXT("/")) || E.Kind.StartsWith(TEXT("mission")))) continue;
  if(Gap(E)!=BestGap) continue;
  Pool.Add(&E); Total+=FMath::Max(0,E.Spots);
 }
 if(Pool.Num()==0)
 {
  UE_LOG(LogTemp,Warning,TEXT("CoH encounters: none for group '%s' kind '%s' at level %d (%d encounter definitions loaded)"),
   Group.IsEmpty()?TEXT("any"):*Group,Kind.IsEmpty()?TEXT("any"):*Kind,Level,EncList.Num());
  return false;
 }
 if(BestGap>0) UE_LOG(LogTemp,Log,TEXT("CoH encounters: nothing at level %d, using the nearest (%d levels off)"),Level,BestGap);
 const FCoHEncounter* Enc=Pool[FMath::RandRange(0,Pool.Num()-1)];
 if(Total>0){ int32 Roll=FMath::RandRange(0,Total-1); for(const FCoHEncounter* E:Pool){ if((Roll-=FMath::Max(0,E->Spots))<0){ Enc=E; break; } } }
 UE_LOG(LogTemp,Log,TEXT("CoH encounters: spawning '%s' at X %.0f m Y %.0f m (list of %d)"),*Enc->Name,
  Near->GetActorLocation().X/100.0,Near->GetActorLocation().Y/100.0,EncList.Num());
 // a spot: open ground at the distance asked (the new map's layout differs
 // from the original, so spots are placed around the players)
 FVector Center=FVector::ZeroVector; bool bFound=false;
 struct FRef{ FRef(UWorld* W,const APawn* N){ bool bLand=false; for(TActorIterator<AActor> It(W);It && !bLand;++It) bLand=It->GetClass()->GetName().Contains(TEXT("Landscape"));
  GOpenGroundRefZ=bLand?TNumericLimits<float>::Max():N->GetActorLocation().Z-90.f; } ~FRef(){ GOpenGroundRefZ=TNumericLimits<float>::Max(); } } Ref(W,Near);
 for(int32 Try=0;Try<16 && !bFound;++Try)
 {
  const FVector Dir=Try==0?Near->GetActorForwardVector():FVector(FMath::FRandRange(-1.f,1.f),FMath::FRandRange(-1.f,1.f),0).GetSafeNormal();
  bFound=OpenGround(W,Near->GetActorLocation()+Dir*Distance,Center);
 }
 if(!bFound) return false;
 // team size: the heroes near the spot, within the definition's range
 int32 Heroes=0;
 for(FConstPlayerControllerIterator It=W->GetPlayerControllerIterator();It;++It)
  if(It->Get() && It->Get()->GetPawn() && FVector::Dist(It->Get()->GetPawn()->GetActorLocation(),Center)<6000.f) ++Heroes;
 const int32 Team=FMath::Clamp(FMath::Max(1,Heroes),Enc->MinTeam,Enc->MaxTeam);
 const int32 Lvl=FMath::Clamp(Level,Enc->MinLevel,Enc->MaxLevel);
 FGroup G; G.Faction=Group.IsEmpty()?(Enc->Groups().Num()?Enc->Groups()[0]:FString()):Group; G.Center=Center; G.bEncounter=true;
 G.NextWander=W->GetTimeSeconds()+FMath::FRandRange(25.f,45.f);
 int32 Slot=0;
 for(const FCoHEncounterActor& A:Enc->Actors)
 {
  if(Team<A.MinHeroes || Team>A.MaxHeroes || !ActorFoe(A)) continue;
  for(int32 n=0;n<A.Count;++n,++Slot)
  {
   FString Who=A.Villain;
   if(Who.IsEmpty())
   {
    // the slot's roll at this level (the nearest level listed)
    const TArray<FString>* Rolls=nullptr; int32 BestD=MAX_int32;
    for(const auto& KV:A.Rolls) if(KV.Value.Num() && FMath::Abs(KV.Key-Lvl)<BestD){ BestD=FMath::Abs(KV.Key-Lvl); Rolls=&KV.Value; }
    if(!Rolls) continue;
    Who=(*Rolls)[FMath::RandRange(0,Rolls->Num()-1)];
   }
   if(!IsFoe(Who)) continue;
   // a loose circle facing its middle, as the original spot layouts do
   const float Ang=Slot*2.1f;
   FVector At; if(!OpenGround(W,Center+FVector(FMath::Cos(Ang),FMath::Sin(Ang),0)*FMath::FRandRange(150.f,320.f),At)) At=Center;
   ACoHCombatEnemy* E=SpawnKitVillain(Who,Lvl,At,(Center-At).GetSafeNormal2D().Rotation());
   if(!E) continue;
   E->SetHome(At);
   E->SetEncounterIdle(A.AIInactive);
   E->ChatFile=Enc->Dialog; E->ChatIdle=A.SayInactive; E->ChatAlert=A.SayAlerted;
   if(G.Members.Num()==0){ auto* Inv=NewObject<UNavigationInvokerComponent>(E); Inv->SetGenerationRadii(2500.f,3500.f); Inv->RegisterComponent(); }
   E->GroupId=NextGroupId;
   G.Members.Add(E);
  }
 }
 if(G.Members.Num()==0) return false;
 UE_LOG(LogTemp,Log,TEXT("CoH encounter %s (%s) level %d team %d: %d villains"),*Enc->Name,*Enc->Kind,Lvl,Team,G.Members.Num());
 G.Id=NextGroupId++; G.NextHarass=W->GetTimeSeconds()+1e9;
 Groups.Add(MoveTemp(G));
 return true;
}

// ------------------------------------------------------------------ multiplayer
void ACoHCombatEnemy::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
 Super::GetLifetimeReplicatedProps(OutLifetimeProps);
 DOREPLIFETIME(ACoHCombatEnemy, State);
 DOREPLIFETIME(ACoHCombatEnemy, Villain);
 DOREPLIFETIME(ACoHCombatEnemy, KitModel);
 DOREPLIFETIME(ACoHCombatEnemy, NetLook);
 DOREPLIFETIME(ACoHCombatEnemy, PetLook);
 DOREPLIFETIME(ACoHCombatEnemy, bIsRival);
 DOREPLIFETIME(ACoHCombatEnemy, bIsArchVillain);
 DOREPLIFETIME(ACoHCombatEnemy, bInShowdown);
 DOREPLIFETIME(ACoHCombatEnemy, bPhase2Triggered);
 DOREPLIFETIME(ACoHCombatEnemy, bEscaping);
 DOREPLIFETIME(ACoHCombatEnemy, EscapeMethodRaw);
 DOREPLIFETIME(ACoHCombatEnemy, EscapeProgress);
 DOREPLIFETIME(ACoHCombatEnemy, EscapeTimeLeft);
 DOREPLIFETIME(ACoHCombatEnemy, RivalStage);
 DOREPLIFETIME(ACoHCombatEnemy, RivalId);
 DOREPLIFETIME(ACoHCombatEnemy, RivalDisplayName);
 DOREPLIFETIME(ACoHCombatEnemy, AdaptedDamageName);
}

void ACoHCombatEnemy::OnRep_Nemesis()
{
 ApplyNemesisVisuals();
}

void ACoHCombatEnemy::ApplyNemesisVisuals()
{
 if(bNemesisVisualsApplied || (!bIsRival && !bIsArchVillain)) return;
 bNemesisVisualsApplied=true;
 UPointLightComponent* Aura=NewObject<UPointLightComponent>(this);
 Aura->SetupAttachment(GetCapsuleComponent());
 Aura->SetRelativeLocation(FVector(0.f,0.f,45.f));
 Aura->SetIntensity(bIsArchVillain ? 5500.f : 3200.f);
 Aura->SetAttenuationRadius(420.f);
 Aura->SetLightColor(bIsArchVillain ? FLinearColor(1.f,0.12f,0.16f) : FLinearColor(1.f,0.38f,0.10f));
 Aura->SetCastShadows(false);
 Aura->RegisterComponent();

 if(UStaticMesh* Cyl=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
 {
  UStaticMeshComponent* Ring=NewObject<UStaticMeshComponent>(this);
  Ring->SetupAttachment(GetCapsuleComponent());
  Ring->SetStaticMesh(Cyl);
  Ring->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  Ring->SetCanEverAffectNavigation(false);
  Ring->SetRelativeLocation(FVector(0.f,0.f,-86.f));
  Ring->SetRelativeScale3D(FVector(1.35f,1.35f,0.03f));
  Ring->RegisterComponent();
  if(UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
   if(UMaterialInstanceDynamic* M=Ring->CreateAndSetMaterialInstanceDynamicFromMaterial(0,Base))
    M->SetVectorParameterValue(TEXT("Color"),bIsArchVillain ? FLinearColor(1.f,0.10f,0.14f) : FLinearColor(1.f,0.45f,0.08f));
 }
}

void ACoHCombatEnemy::TryStartEscape(APawn* Hero)
{
 if(!HasAuthority() || !bIsRival || bEscaping || bEscapeAttemptedThisFight || bInShowdown || IsDead()) return;
 bEscapeAttemptedThisFight=true;
 bEscaping=true;
 EscapeHero=Hero;
 EscapeOrigin=GetActorLocation();
 EscapeElapsed=0.f;
 EscapeLeapCount=0;
 NextEscapeLeapAt=0.0;

 ECoHEscapeMethod Method=(ECoHEscapeMethod)EscapeMethodRaw;
 if(Method==ECoHEscapeMethod::None)
 {
  Method=UCoHNemesisSubsystem::PickEscapeMethodForFaction(Faction);
  EscapeMethodRaw=(uint8)Method;
 }

 switch(Method)
 {
 case ECoHEscapeMethod::PortalWarp:
  EscapeDuration=4.8f;
  SayLine(TEXT("=Opening a dimensional rift! You'll never catch me!"),Hero);
  break;
 case ECoHEscapeMethod::JetpackLiftOff:
  EscapeDuration=4.6f;
  GetCharacterMovement()->SetMovementMode(MOVE_Flying);
  SayLine(TEXT("=Thrusters engaged — see you next time, hero!"),Hero);
  break;
 case ECoHEscapeMethod::SuperLeapEscape:
  EscapeDuration=5.5f;
  SayLine(TEXT("=Eat shockwave — I'm out of here!"),Hero);
  if(ACharacter* HeroChar=Cast<ACharacter>(Hero))
  {
   FVector Push=(HeroChar->GetActorLocation()-GetActorLocation()).GetSafeNormal2D()*520.f+FVector(0,0,220.f);
   HeroChar->LaunchCharacter(Push,true,false);
  }
  break;
 case ECoHEscapeMethod::SmokeBombSprint:
 default:
  EscapeDuration=5.8f;
  GetCharacterMovement()->MaxWalkSpeed=760.f;
  SayLine(TEXT("=Smoke out! This isn't over!"),Hero);
  break;
 }

 EscapeProgress=0.f;
 EscapeTimeLeft=EscapeDuration;
 if(Powers) Powers->MulticastText(FString::Printf(TEXT("ESCAPING: %s!"),*FCoHRivalRecord::EscapeMethodLabel(Method)),FLinearColor(1.f,0.72f,0.10f));
 CoHWorldAudio::PlayCue(this,ECoHAudioCue::EscapeAlarm);

 // Visual beacon/smoke/portal marker during escape
 if(UWorld* W=GetWorld())
 {
  if(AActor* Vfx=W->SpawnActor<AActor>(AActor::StaticClass(),GetActorLocation(),FRotator::ZeroRotator))
  {
   UStaticMeshComponent* M=NewObject<UStaticMeshComponent>(Vfx);
   Vfx->SetRootComponent(M);
   UStaticMesh* Shape=LoadObject<UStaticMesh>(nullptr,
    Method==ECoHEscapeMethod::PortalWarp ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") : TEXT("/Engine/BasicShapes/Sphere.Sphere"));
   if(Shape) M->SetStaticMesh(Shape);
   M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
   M->SetCanEverAffectNavigation(false);
   M->SetWorldScale3D(Method==ECoHEscapeMethod::PortalWarp ? FVector(2.2f,2.2f,0.12f) : FVector(2.8f,2.8f,2.8f));
   M->RegisterComponent();
   if(UMaterialInterface* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
    if(UMaterialInstanceDynamic* Mat=M->CreateAndSetMaterialInstanceDynamicFromMaterial(0,Base))
    {
     const FLinearColor C=(Method==ECoHEscapeMethod::PortalWarp) ? FLinearColor(0.75f,0.15f,1.f)
      : (Method==ECoHEscapeMethod::JetpackLiftOff ? FLinearColor(1.f,0.55f,0.12f) : FLinearColor(0.28f,0.28f,0.32f));
     Mat->SetVectorParameterValue(TEXT("Color"),C);
    }
   Vfx->SetLifeSpan(Method==ECoHEscapeMethod::PortalWarp ? EscapeDuration+0.5f : 1.8f);
   EscapeVfxActor=Vfx;
  }
 }
 UE_LOG(LogTemp,Log,TEXT("CoH Nemesis: '%s' started escape routine '%s' (%.1fs)"),*RivalDisplayName,*FCoHRivalRecord::EscapeMethodLabel(Method),EscapeDuration);
}

void ACoHCombatEnemy::InterruptEscape(const TCHAR* Reason)
{
 if(!bEscaping) return;
 bEscaping=false;
 EscapeProgress=0.f;
 EscapeTimeLeft=0.f;
 if(EscapeVfxActor.IsValid()){ EscapeVfxActor->Destroy(); EscapeVfxActor.Reset(); }
 if(GetCharacterMovement()->MovementMode==MOVE_Flying)
  GetCharacterMovement()->SetMovementMode(MOVE_Falling);
 GetCharacterMovement()->MaxWalkSpeed=420.f;
 if(Powers) Powers->MulticastText(Reason ? Reason : TEXT("ESCAPE INTERRUPTED!"),FLinearColor(0.25f,0.95f,0.45f));
 SayLine(TEXT("=Ugh! You stopped my getaway — then we settle this here!"),EscapeHero.Get());
 UE_LOG(LogTemp,Log,TEXT("CoH Nemesis: '%s' escape interrupted (%s)"),*RivalDisplayName,Reason?Reason:TEXT("mez"));
}

void ACoHCombatEnemy::FinishEscapeSuccess()
{
 if(!HasAuthority() || !bEscaping || IsDead()) return;
 bEscaping=false;
 if(EscapeVfxActor.IsValid()){ EscapeVfxActor->Destroy(); EscapeVfxActor.Reset(); }
 APawn* Hero=EscapeHero.IsValid() ? EscapeHero.Get() : Target.Get();
 if(!Hero)
 {
  if(APlayerController* PC=GetWorld()?GetWorld()->GetFirstPlayerController():nullptr)
   Hero=PC->GetPawn();
 }
 if(UCoHNemesisSubsystem* Sub=UCoHNemesisSubsystem::Get(this))
 {
  FCoHRivalRecord OutRec;
  Sub->RecordRivalEscaped(Hero,RivalId,(ECoHEscapeMethod)EscapeMethodRaw,LastHeroDamageType,LastHeroPowerHit,OutRec);
 }
 if(Powers) Powers->MulticastText(TEXT("ESCAPED!"),FLinearColor(1.f,0.45f,0.1f));
 Destroy();
}

bool ACoHCombatEnemy::TickEscape(float Delta,AAIController* AI)
{
 if(!bEscaping || IsDead()) return false;
 EscapeElapsed+=Delta;
 EscapeProgress=FMath::Clamp(EscapeElapsed/FMath::Max(0.5f,EscapeDuration),0.f,1.f);
 EscapeTimeLeft=FMath::Max(0.f,EscapeDuration-EscapeElapsed);

 APawn* Hero=EscapeHero.IsValid()?EscapeHero.Get():Target.Get();
 FVector Away=Hero ? (GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D() : GetActorForwardVector().GetSafeNormal2D();
 if(Away.IsNearlyZero()) Away=FVector::ForwardVector;
 const ECoHEscapeMethod Method=(ECoHEscapeMethod)EscapeMethodRaw;
 const double Now=GetWorld()->GetTimeSeconds();

 switch(Method)
 {
 case ECoHEscapeMethod::PortalWarp:
  if(AI) AI->StopMovement();
  GetCharacterMovement()->StopMovementImmediately();
  SetActorRotation(FRotator(0.f,GetActorRotation().Yaw+Delta*180.f,0.f));
  SetState(ECoHEnemyState::Idle);
  break;

 case ECoHEscapeMethod::JetpackLiftOff:
  if(AI) AI->StopMovement();
  if(GetCharacterMovement()->MovementMode!=MOVE_Flying)
   GetCharacterMovement()->SetMovementMode(MOVE_Flying);
  SetActorLocation(GetActorLocation()+(FVector(0,0,460.f)+Away*190.f)*Delta,true);
  SetActorRotation(Away.Rotation());
  if(GetActorLocation().Z-EscapeOrigin.Z>=1950.f){ FinishEscapeSuccess(); return true; }
  break;

 case ECoHEscapeMethod::SuperLeapEscape:
  if(Now>=NextEscapeLeapAt && EscapeLeapCount<3)
  {
   ++EscapeLeapCount;
   NextEscapeLeapAt=Now+1.75;
   LaunchCharacter(Away*1150.f+FVector(0,0,680.f),true,true);
   SetActorRotation(Away.Rotation());
   SetState(ECoHEnemyState::Chase);
  }
  break;

 case ECoHEscapeMethod::SmokeBombSprint:
 default:
  SetState(ECoHEnemyState::Chase);
  GetCharacterMovement()->MaxWalkSpeed=760.f;
  MoveToward(AI,GetActorLocation()+Away*1400.f,nullptr,60.f,Now);
  if(Hero && FVector::Dist2D(GetActorLocation(),Hero->GetActorLocation())>=5500.f)
  {
   FinishEscapeSuccess();
   return true;
  }
  break;
 }

 if(EscapeElapsed>=EscapeDuration)
 {
  FinishEscapeSuccess();
  return true;
 }
 return true;
}
void ACoHCombatEnemy::PublishLook()
{
 if(!HasAuthority()) return;
 FCoHEnemyLook L;
 L.Mesh=GetMesh()->GetSkeletalMeshAsset();
 L.bBodyAnim=BodyAnim()!=nullptr;
 L.MeshYaw=MeshYaw;
 L.MeshScale=GetMesh()->GetRelativeScale3D();
 L.Idle=IdleClip; L.Run=RunClip; L.Attack=AttackClip; L.Hit=HitClip; L.Death=DeathClip;
 NetLook=L;
}
void ACoHCombatEnemy::OnRep_Look()
{
 // a player's PC: the same model and clips the host chose
 const FCoHEnemyLook& L=NetLook;
 if(!L.Mesh) return;
 GetMesh()->SetSkeletalMeshAsset(L.Mesh);
 MeshYaw=L.MeshYaw;
 GetMesh()->SetRelativeLocationAndRotation(FVector(0,0,-90),FRotator(0,MeshYaw,0));
 GetMesh()->SetRelativeScale3D(L.MeshScale);
 IdleClip=L.Idle; RunClip=L.Run; AttackClip=L.Attack; HitClip=L.Hit; DeathClip=L.Death;
 if(L.bBodyAnim)
 {
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
  GetMesh()->SetAnimInstanceClass(UCoHBodyAnim::StaticClass());
  if(UCoHBodyAnim* BA=BodyAnim()){ BA->bAutoLocomotion=false; if(IdleClip) BA->SetBase(IdleClip,true); }
 }
 else GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 GetMesh()->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
 if(!bRagdoll) PlayStateClip(State);
}
void ACoHCombatEnemy::OnRep_State()
{
 if(!bRagdoll) PlayStateClip(State);
}

// Test command for the host (press ~ in game): "coh.SpawnNear [group]" puts an
// original encounter about 15 m in front of the host's hero, so a playtest can
// see villains up close and try hits without hunting for a spawn. Normal spawns
// land 35-110 m away, and never in the City Hall plaza.
static FAutoConsoleCommandWithWorldAndArgs GCoHSpawnNearCommand(
	TEXT("coh.SpawnNear"),
	TEXT("Host only: spawn an original encounter about 15 m in front of your hero. Optional: a group name, e.g. Hellions."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World || World->GetNetMode() == NM_Client) { UE_LOG(LogTemp, Warning, TEXT("coh.SpawnNear: only the host can spawn")); return; }
		APlayerController* LocalPC = World->GetFirstPlayerController();
		APawn* Hero = LocalPC ? LocalPC->GetPawn() : nullptr;
		TActorIterator<ACoHEnemySpawner> Spawner(World);
		if (!Hero || !Spawner) { UE_LOG(LogTemp, Warning, TEXT("coh.SpawnNear: no hero or no enemy spawner in this map")); return; }
		const UCoHPowerComponent* HeroPowers = UCoHPowerComponent::Of(Hero);
		const FString Group = Args.Num() > 0 ? Args[0] : FString();
		const bool bOk = Spawner->SpawnEncounter(Hero, Group, FString(), HeroPowers ? HeroPowers->Level : 1, 1500.f);
		UE_LOG(LogTemp, Log, TEXT("coh.SpawnNear: %s"), bOk ? TEXT("spawned") : TEXT("no spot (inside the City Hall no-spawn circle? step out of the plaza) or no encounter for that group"));
	}));

// ------------------------------------------------------------------ pets
// The original kEntCreate mods call an entity def (a villain) for the caster.
// Real pets (Fire Imps, Phantasm, henchmen) follow and fight; pseudo-pets
// (Rain of Fire, Ice Slick: AIConfig Pets_Ignore with Pets.ResistAll) sit
// unseen at the spot and pulse their auto powers until their time is up.
ACoHCombatEnemy* ACoHCombatEnemy::SpawnPet(AActor* Owner,FName Power,const FString& VillainName,int32 InLevel,const FVector& At,float Duration)
{
 UWorld* W=Owner?Owner->GetWorld():nullptr;
 const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(Owner);
 const FCoHVillainDef* V=DB?DB->Villains.Find(VillainName):nullptr;
 const UCoHPowerComponent* OP=UCoHPowerComponent::Of(Owner);
 if(!W || !V || !OP || OP->IsDefeated()){ UE_LOG(LogTemp,Warning,TEXT("CoH pet %s: no villain def"),*VillainName); return nullptr; }
 bool bUntouchablePet=false;
 for(const FName& Id:V->Powers) if(Id.ToString().StartsWith(TEXT("Pets.ResistAll"))) bUntouchablePet=true;
 if(V->AIConfig.Contains(TEXT("Untargetable"))) bUntouchablePet=true;
 bool bHazardCostume=false;
 if(const TArray<FString>* Costumes=V->CostumesAt(InLevel))
 {
  for(const FString& C:*Costumes)
  {
   if(C.Equals(TEXT("Puddle"),ESearchCase::IgnoreCase) || C.Equals(TEXT("Pet_NoCollision"),ESearchCase::IgnoreCase)
      || C.Contains(TEXT("Invisible"),ESearchCase::IgnoreCase) || C.Equals(TEXT("None"),ESearchCase::IgnoreCase) || C.Equals(TEXT("Empty"),ESearchCase::IgnoreCase))
   { bHazardCostume=true; break; }
  }
 }
 bool bHasClickFoe=false;
 for(const FName& Id:V->Powers)
 {
  if(Id.ToString().StartsWith(TEXT("Pets.ResistAll"))) continue;
  if(const FCoHPowerDef* PDef=DB->FindPower(Id))
   if(PDef->Type==TEXT("kClick") && PDef->Target==TEXT("kFoe")) { bHasClickFoe=true; break; }
 }
 bool bStill=V->AIConfig==TEXT("Pets_Ignore") || V->AIConfig==TEXT("Pets_Workbench") || V->AIConfig.Contains(TEXT("Stationary"));
 const bool bInvisiblePatch=bUntouchablePet && (bStill || bHazardCostume || !bHasClickFoe);
 if(bInvisiblePatch) bStill=true;
 // on the ground under the spot
 FVector Spot=At; FHitResult Hit; FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHPetSpot),false,Owner);
 if(W->LineTraceSingleByChannel(Hit,At+FVector(0,0,300),At-FVector(0,0,2000),ECC_Visibility,Q)) Spot=Hit.ImpactPoint;
 const FRotator Rot(0,Owner->GetActorRotation().Yaw,0);
 FActorSpawnParameters SP; SP.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
 ACoHCombatEnemy* E=W->SpawnActor<ACoHCombatEnemy>(Spot+FVector(0,0,95),Rot,SP);
 if(!E) return nullptr;
 E->Home=E->GetActorLocation();
 // Never substitute random gang human models from Catalog[Group] for pets or hazard puddles
 if(bInvisiblePatch || !E->InitializeFromKit(VillainName,InLevel))
 {
  E->ApplyVillain(VillainName,InLevel);
  E->SpawnDefaultController();
  if(E->Ragdoll) E->Ragdoll->bEnabled=false;
  if(!bUntouchablePet && !bInvisiblePatch){ E->PetLook=1; E->OnRep_PetLook(); }
 }
 E->bPet=true; E->bStationaryPet=bStill; E->PetOwner=Owner; E->PetPower=Power;
 E->Faction=FString(); E->GroupId=INDEX_NONE; E->IdleBehavior=TEXT("Loiter");
 E->Powers->bPlayerSide=OP->bPlayerSide;
 E->Powers->bUntouchable=bUntouchablePet;
 E->Powers->DisplayName=OP->DisplayName.IsEmpty()?E->Powers->DisplayName:FString::Printf(TEXT("%s (%s)"),*E->Powers->DisplayName,*OP->DisplayName);
 if(E->Attacks.Num()==1 && E->Attacks[0]==FName(TEXT("Inherent.Inherent.Brawl")) && bUntouchablePet) E->Attacks.Reset();   // patches don't punch
 if(bUntouchablePet && bStill)
 {
  // nothing to see or bump into: the effect is its powers' FX
  E->SetActorEnableCollision(false);
  E->GetCharacterMovement()->DisableMovement();
  E->GetCharacterMovement()->GravityScale=0.f;
  E->SetActorLocation(Spot+FVector(0,0,95));
 }
 if(bStill) E->GetCharacterMovement()->DisableMovement();
 if(Duration>0.f && Duration<9000.f) E->SetLifeSpan(Duration);
 UE_LOG(LogTemp,Log,TEXT("CoH pet %s (level %d, %s%s) for %s"),*VillainName,InLevel,bUntouchablePet?TEXT("untouchable "):TEXT(""),bStill?TEXT("stationary"):TEXT("follows"),*GetNameSafe(Owner));
 return E;
}
void ACoHCombatEnemy::DismissPets(const AActor* Owner,FName Power)
{
 if(!Owner) return;
 for(TActorIterator<ACoHCombatEnemy> It(Owner->GetWorld());It;++It)
  if(It->bPet && It->PetOwner.Get()==Owner && (Power.IsNone() || It->PetPower==Power)) It->Destroy();
}
void ACoHCombatEnemy::CommandPets(const AActor* Owner,ECoHPetCommand Cmd,ECoHPetStance Stance,bool bChangeCmd,bool bChangeStance,AActor* TargetActor)
{
 if(!Owner || !Owner->GetWorld()) return;
 for(TActorIterator<ACoHCombatEnemy> It(Owner->GetWorld());It;++It)
 {
  if(!It->bPet || It->PetOwner.Get()!=Owner || It->bStationaryPet) continue;
  if(bChangeCmd)
  {
   It->PetCommand=Cmd;
   if(Cmd==ECoHPetCommand::Stay){ It->PetStaySpot=It->GetActorLocation(); It->Target=nullptr; It->PetCommandTarget.Reset(); }
   else if(Cmd==ECoHPetCommand::Follow){ It->Target=nullptr; It->PetCommandTarget.Reset(); }
   else if(Cmd==ECoHPetCommand::Attack){ It->PetCommandTarget=Cast<APawn>(TargetActor); if(APawn* P=Cast<APawn>(TargetActor)) It->Target=P; }
  }
  if(bChangeStance)
  {
   It->PetStance=Stance;
   if(Stance==ECoHPetStance::Passive){ It->Target=nullptr; It->PetCommandTarget.Reset(); }
  }
 }
}
AActor* ACoHCombatEnemy::CreditFor(AActor* Causer)
{
 const ACoHCombatEnemy* E=Cast<ACoHCombatEnemy>(Causer);
 return E && E->bPet && E->PetOwner.IsValid() ? E->PetOwner.Get() : Causer;
}
void ACoHCombatEnemy::UpdateBodyFx()
{
 UWorld* W=GetWorld();
 if(!W || W->GetNetMode()==NM_DedicatedServer || Villain.IsEmpty()) return;
 const double Now=W->GetTimeSeconds();
 if(Now<NextBodyFxCheck) return;
 NextBodyFxCheck=Now+1.0;
 const UCoHGameRules* R=UCoHGameRules::Get(this);
 const FCoHKitVillain* K=R?R->Kit(Villain):nullptr;
 if(!K || K->BodyFx.Num()==0) return;
 // worn near the player only (80 m on, 100 m off), so a whole zone of glows costs nothing
 const APlayerController* PC=W->GetFirstPlayerController();
 const APawn* Me=PC?PC->GetPawn():nullptr;
 const float D=Me?FVector::Dist(Me->GetActorLocation(),GetActorLocation()):1e9f;
 BodyFxRuns.RemoveAll([](const TWeakObjectPtr<ACoHFxRunner>& X){ return !X.IsValid(); });
 const bool bWant=D<(BodyFxRuns.Num()?10000.f:8000.f) && State!=ECoHEnemyState::Dead;
 if(!bWant){ for(auto& X:BodyFxRuns) if(X.IsValid()) X->Stop(); BodyFxRuns.Reset(); return; }
 if(BodyFxRuns.Num()) return;
 for(const FString& Fx:K->BodyFx)
  if(ACoHFxRunner* Run=UCoHFxLibrary::Play(this,Fx,nullptr))
  { Run->bPersistent=true; Run->Holder=this; BodyFxRuns.Add(Run); }
}
void ACoHCombatEnemy::EndPlay(const EEndPlayReason::Type Reason)
{
 for(auto& X:BodyFxRuns) if(X.IsValid()) X->Stop();
 BodyFxRuns.Reset();
 Super::EndPlay(Reason);
}
void ACoHCombatEnemy::OnRep_PetLook()
{
 if(PetLook==0 || GetMesh()->GetSkeletalMeshAsset()) return;
 // an effect-only pet (Dark Servant, Seeker Drones): its body effects are its look
 if(const UCoHGameRules* GR=UCoHGameRules::Get(this)) if(const FCoHKitVillain* K=GR->Kit(Villain)) if(K->BodyFx.Num()) return;
 // no imported model yet: a glowing orb at chest height stands in
 UStaticMesh* Sphere=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
 if(!Sphere || FindComponentByTag<UStaticMeshComponent>(TEXT("CoHPetOrb"))) return;
 auto* Orb=NewObject<UStaticMeshComponent>(this);
 Orb->ComponentTags.Add(TEXT("CoHPetOrb"));
 Orb->SetStaticMesh(Sphere);
 Orb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
 Orb->SetCanEverAffectNavigation(false);
 Orb->SetupAttachment(GetCapsuleComponent());
 Orb->SetRelativeLocation(FVector(0,0,20));
 Orb->SetRelativeScale3D(FVector(0.45f));
 Orb->RegisterComponent();
 if(UMaterialInstanceDynamic* M=Orb->CreateDynamicMaterialInstance(0)) M->SetVectorParameterValue(TEXT("Color"),FLinearColor(1.f,0.55f,0.15f));
}
void ACoHCombatEnemy::PetThink(float Delta,AAIController* AI)
{
 if(!HasAuthority()) return;
 AActor* O=PetOwner.Get();
 const UCoHPowerComponent* OP=UCoHPowerComponent::Of(O);
 // the owner left or went down: the pet goes too (the original unsummons them)
 if(!O || (OP && OP->IsDefeated())){ Destroy(); return; }
 if(Powers->bUntouchable && bStationaryPet) return;        // a patch: its auto powers do the work
 const double Now=GetWorld()->GetTimeSeconds();
 if(!bStationaryPet && FVector::Dist(GetActorLocation(),O->GetActorLocation())>6000.f)
 {
  // left far behind (a jump, a train): catch up
  Target=nullptr; AI->StopMovement();
  SetActorLocation(O->GetActorLocation()-O->GetActorForwardVector()*200.f+FVector(0,0,20),false,nullptr,ETeleportType::TeleportPhysics);
  Home=GetActorLocation();
 }
 auto Valid=[&](APawn* P)
 {
  const UCoHPowerComponent* C=UCoHPowerComponent::Of(P);
  return IsValid(P) && C && !C->IsDefeated() && !C->bUntouchable && Powers->IsFoe(C);
 };
 if(Target && (!Valid(Target) || FVector::Dist(Target->GetActorLocation(),O->GetActorLocation())>2500.f)) Target=nullptr;
 if(PetCommand==ECoHPetCommand::Attack && PetCommandTarget.IsValid() && Valid(PetCommandTarget.Get()))
  Target=PetCommandTarget.Get();
 if(PetStance==ECoHPetStance::Passive && PetCommand!=ECoHPetCommand::Attack)
  Target=nullptr;
 if(TauntedBy.IsValid() && Now<TauntUntil && Valid(TauntedBy.Get())) Target=TauntedBy.Get();
 if(Now>=NextPetScan && PetStance!=ECoHPetStance::Passive)
 {
  NextPetScan=Now+0.5;
  // who to fight: Aggressive hunts nearby foes; Defensive only fights foes threatening owner/pet
  APawn* Best=nullptr; float BestScore=-1.f;
  const float Reach=bStationaryPet?FMath::Max(AggroRange,2000.f):1500.f;
  for(TActorIterator<ACharacter> It(GetWorld());It;++It)
  {
   APawn* P=*It;
   if(!Valid(P)) continue;
   const ACoHCombatEnemy* V=Cast<ACoHCombatEnemy>(P);
   const bool bAttackingUs=(Threat.Contains(P) || (V && (V->Target==O || V->Target==this)));
   if(PetStance==ECoHPetStance::Defensive && !bAttackingUs && P!=PetCommandTarget.Get()) continue;
   const float DMe=FVector::Dist(P->GetActorLocation(),GetActorLocation());
   const float DOwner=FVector::Dist(P->GetActorLocation(),O->GetActorLocation());
   if(FMath::Min(DMe,DOwner)>Reach || !CanSee(P)) continue;
   float Score=10000.f-DMe;
   if(const float* T=Threat.Find(P)) Score+=*T*100.f;
   if(V && (V->Target==O || V->Target==this)) Score+=3000.f;   // defend
   if(P==Target) Score+=1500.f;      // stick with it
   if(Score>BestScore){BestScore=Score;Best=P;}
  }
  if(Best || PetCommand!=ECoHPetCommand::Attack) Target=Best;
 }
 if(!Target)
 {
  AI->ClearFocus(EAIFocusPriority::Gameplay);
  if(bStationaryPet){ SetState(ECoHEnemyState::Idle); return; }
  if(PetCommand==ECoHPetCommand::Stay)
  {
   if(FVector::Dist2D(GetActorLocation(),PetStaySpot)>180.f)
   { SetState(ECoHEnemyState::Chase); MoveToward(AI,PetStaySpot,nullptr,90.f,Now); }
   else { AI->StopMovement(); SetState(ECoHEnemyState::Idle); }
   return;
  }
  // heel: stay near the owner
  if(FVector::Dist2D(GetActorLocation(),O->GetActorLocation())>400.f)
  {
   SetState(ECoHEnemyState::Chase);
   GetCharacterMovement()->MaxWalkSpeed=FMath::Max(640.f,O->GetVelocity().Size2D()*1.1f);
   MoveToward(AI,O->GetActorLocation(),O,250.f,Now);
  }
  else { AI->StopMovement(); FaceMovement(); SetState(ECoHEnemyState::Idle); }
  return;
 }
 const float Distance=FVector::Dist(GetActorLocation(),Target->GetActorLocation());
 float Reach=0; const FName Use=PickAttack(Distance,Reach);
 if(Reach>0 && Distance<=Reach && CanSee(Target))
 {
  AI->StopMovement(); GetCharacterMovement()->StopMovementImmediately(); FaceTarget(Target);
  if(!Use.IsNone() && Now>=NextAttackTime)
  {
   const UCoHPowerDatabase* DB=UCoHPowerDatabase::Get(this);
   const FCoHPowerDef* P=DB?DB->FindPower(Use):nullptr;
   const float Cast=P?FMath::Max(.5f,P->Activate):1.f;
   SetState(ECoHEnemyState::Attack);
   Powers->ServerActivate(Use,Target,Target->GetActorLocation());
   NextAttackTime=Now+Cast+0.4f;
   GetWorldTimerManager().SetTimer(ReactionTimer,this,&ACoHCombatEnemy::FinishReaction,Cast,false);
  }
  else SetState(ECoHEnemyState::Idle);
  return;
 }
 if(bStationaryPet || Reach<=0){ SetState(ECoHEnemyState::Idle); return; }
 SetState(ECoHEnemyState::Chase);
 MoveToward(AI,Target->GetActorLocation(),Target,FMath::Max(80.f,Reach*0.7f),Now);
}
