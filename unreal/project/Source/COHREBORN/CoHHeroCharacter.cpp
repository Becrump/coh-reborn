#include "CoHHeroCharacter.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/Skeleton.h"
#include "CoHActiveRagdoll.h"
#include "CoHBodyAnim.h"
#include "CoHCityLighting.h"
#include "CoHCivilians.h"
#include "CoHCombat.h"
#include "CoHCustomMeshLoader.h"
#include "CoHFrontend.h"
#include "CoHGameRules.h"
#include "CoHGraphicsMenu.h"
#include "CoHHeroProgress.h"
#include "CoHItems.h"
#include "CoHLocationTagging.h"
#include "CoHMixamoRetargetAnim.h"
#include "CoHNemesis.h"
#include "CoHPowerUI.h"
#include "CoHPowers.h"
#include "CoHSocial.h"
#include "CoHStory.h"
#include "CoHTargetRing.h"
#include "CoHWorldGameplay.h"
#include "CoHZoneEvents.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Framework/Application/NavigationConfig.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputChord.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/Volume.h"
#include "Kismet/GameplayStatics.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NavigationInvokerComponent.h"
#include "Net/UnrealNetwork.h"
#include "RebornMonorail.h"
#include "Rendering/PositionVertexBuffer.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Templates/UnrealTemplate.h"
#include "TimerManager.h"
#include "Widgets/SWeakWidget.h"

#include "Animation/AnimSequenceBase.h"
#include "Camera/CameraComponent.h"
#include "CoHLifeManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpringArmComponent.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomComponent.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableSkeletalComponent.h"

ACoHHeroCharacter::ACoHHeroCharacter() {
  PrimaryActorTick.bCanEverTick = true;
  GetCapsuleComponent()->InitCapsuleSize(42.f, 96.f);
  bUseControllerRotationYaw = false;
  bUseControllerRotationPitch = false;
  bUseControllerRotationRoll = false;

  UCharacterMovementComponent *MoveComp = GetCharacterMovement();
  MoveComp->bOrientRotationToMovement = true;
  MoveComp->RotationRate = FRotator(0.f, 540.f, 0.f);
  MoveComp->MaxWalkSpeed = RunSpeed;
  MoveComp->JumpZVelocity = 900.f; // heroic hop; Super Jump comes later
  MoveComp->AirControl = 0.4f;

  // the mesh's feet sit at the capsule bottom, facing +X
  GetMesh()->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -96.f),
                                            FRotator(0.f, -90.f, 0.f));

  Boom = CreateDefaultSubobject<USpringArmComponent>(TEXT("Boom"));
  Boom->SetupAttachment(RootComponent);
  Boom->TargetArmLength = 450.f;
  Boom->SocketOffset = FVector(0.f, 60.f, 80.f);
  Boom->bUsePawnControlRotation = true;
  Boom->bEnableCameraLag = true;
  Boom->CameraLagSpeed = 12.f;

  Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
  Camera->SetupAttachment(Boom, USpringArmComponent::SocketName);
  Camera->bUsePawnControlRotation = false;

  Powers = CreateDefaultSubobject<UCoHPowerComponent>(TEXT("Powers"));
  Ragdoll = CreateDefaultSubobject<UCoHActiveRagdoll>(TEXT("ActiveRagdoll"));
  Powers->bPlayerSide = true;
  Progress = CreateDefaultSubobject<UCoHHeroProgress>(TEXT("Progress"));
  Story = CreateDefaultSubobject<UCoHStoryComponent>(TEXT("Story"));
  Enhancements = CreateDefaultSubobject<UCoHEnhancements>(TEXT("Enhancements"));
  Social = CreateDefaultSubobject<UCoHSocial>(TEXT("Social"));
}

void ACoHHeroCharacter::BeginPlay() {
  if (USkeletalMesh *HeroAsset = Cast<USkeletalMesh>(HeroMesh.TryLoad())) {
    GetMesh()->SetSkeletalMeshAsset(HeroAsset);
    GetMesh()->SetRelativeRotation(FRotator(0.f, MeshYaw, 0.f));
    if (UClass *Anim = HeroAnimClass.TryLoadClass<UAnimInstance>()) {
      GetMesh()->SetAnimInstanceClass(Anim);
      LocomotionAnimClass = Anim;
    }
  }
  // the test hero until the player's own hero arrives from their PC
  // (SendLocalHero)
  if (HasAuthority()) {
    Powers->ClassName = TestArchetype;
    Powers->Level = FMath::Clamp(TestLevel, 1, 50);
    Powers->DisplayName = TEXT("Test Hero");
    Powers->Tray.SetNum(10);
    for (int32 i = 0; i < StartTray.Num() && i < 10; ++i)
      Powers->Tray[i] = StartTray[i];
  }
  Super::BeginPlay();
  if (GetMesh() && !BoneTransformsFinalizedHandle.IsValid()) {
    BoneTransformsFinalizedHandle =
        GetMesh()->RegisterOnBoneTransformsFinalizedDelegate(
            FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateUObject(
                this, &ACoHHeroCharacter::UpdateGearHideMasks));
  }
  // the original civilians and traffic: one per PC, cosmetic, not replicated
  if (GetNetMode() != NM_DedicatedServer && GetWorld() &&
      !ACoHCivilians::Get(GetWorld())) {
    const UCoHFrontend *Front = UCoHFrontend::Get(this);
    if (!Front || !Front->IsFrontendMap(GetWorld()))
      GetWorld()->SpawnActor<ACoHCivilians>(ACoHCivilians::StaticClass(),
                                            FTransform::Identity);
  }
  Health = MaxHealth;
  RespawnLocation = GetActorLocation();
  auto *Invoker = NewObject<UNavigationInvokerComponent>(this);
  Invoker->SetGenerationRadii(3500.f, 5000.f);
  Invoker->RegisterComponent();
  EnsureLocalClientInit();
}

void ACoHHeroCharacter::PawnClientRestart() {
  Super::PawnClientRestart();
  EnsureLocalClientInit();
}

void ACoHHeroCharacter::OnRep_Controller() {
  Super::OnRep_Controller();
  EnsureLocalClientInit();
}

void ACoHHeroCharacter::EnsureLocalClientInit() {
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!PC || !PC->IsLocalController())
    return;

  if (!bInputMappingAdded && Mapping) {
    if (UEnhancedInputLocalPlayerSubsystem *Sub =
            ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(
                PC->GetLocalPlayer())) {
      Sub->AddMappingContext(Mapping, 0);
      bInputMappingAdded = true;
    }
  }
  if (!Hud && GEngine && GEngine->GameViewport) {
    Hud = CreateWidget<UCoHHudWidget>(PC, UCoHHudWidget::StaticClass());
    if (Hud)
      Hud->AddToViewport(5);
    RestoreGameInput(PC);
    UCoHGraphicsMenu::ApplyComic(this, UCoHGraphicsMenu::SavedComic());
  }
  if (Enhancements)
    Enhancements->EnsureLocalUI();
  if (Social)
    Social->EnsureLocalUI();
  if (Story)
    Story->EnsureLocalUI();
  if (GEngine && GEngine->GameViewport && !bShowcase) {
    if (!BossBarWidget.IsValid()) {
      BossBarWidget = SNew(SCoHBossBar).PlayerController(PC);
      GEngine->GameViewport->AddViewportWidgetContent(
          BossBarWidget.ToSharedRef(), 24);
    }
    if (!ZoneBannerWidget.IsValid()) {
      ZoneBannerWidget = SNew(SCoHZoneBanner).PlayerController(PC);
      GEngine->GameViewport->AddViewportWidgetContent(
          ZoneBannerWidget.ToSharedRef(), 23);
    }
    if (!PetBarWidget.IsValid()) {
      PetBarWidget = SNew(SCoHPetBar).PlayerController(PC);
      GEngine->GameViewport->AddViewportWidgetContent(
          PetBarWidget.ToSharedRef(), 22);
    }
    if (!DefeatModalWidget.IsValid()) {
      DefeatModalWidget = SNew(SCoHDefeatModal).PlayerController(PC);
      GEngine->GameViewport->AddViewportWidgetContent(
          DefeatModalWidget.ToSharedRef(), 40);
    }
    if (!LocationHudWidget.IsValid()) {
      LocationHudWidget =
          SNew(SCoHLocationHud)
              .PlayerController(PC)
              .OnOpenTagModal(FSimpleDelegate::CreateUObject(
                  this, &ACoHHeroCharacter::OpenIssueTagModal))
              .OnOpenPinList(FSimpleDelegate::CreateUObject(
                  this, &ACoHHeroCharacter::OpenIssueListModal));
      GEngine->GameViewport->AddViewportWidgetContent(
          LocationHudWidget.ToSharedRef(), 25);
      if (UCoHLocationTagSubsystem *TagSub =
              UCoHLocationTagSubsystem::Get(this))
        TagSub->SpawnWorldPinsForMap(GetWorld());
    }
  }
}

void ACoHHeroCharacter::SetupPlayerInputComponent(UInputComponent *Input) {
  Super::SetupPlayerInputComponent(Input);
  Input->BindKey(EKeys::F10, IE_Pressed, this,
                 &ACoHHeroCharacter::ToggleGraphicsMenu);
  // Esc: back to the HQ lobby (in the editor's Play-In-Editor, Esc stops play
  // first)
  Input->BindKey(EKeys::Escape, IE_Pressed, this,
                 &ACoHHeroCharacter::ToggleLeaveMenu);
  // power tray: 1..0 fire the slot once; Ctrl + 1..0 locks that power as
  // the auto attack (Ctrl + the same number again unlocks). Each press is
  // logged ("CoH key ...") so a test shows which key did what.
  const FKey SlotKeys[10] = {
      EKeys::One, EKeys::Two,   EKeys::Three, EKeys::Four, EKeys::Five,
      EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero};
  for (int32 i = 0; i < 10; ++i) {
    FInputKeyBinding KB(FInputChord(SlotKeys[i]), IE_Pressed);
    KB.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i] {
      const APlayerController *PC = Cast<APlayerController>(GetController());
      if (!Powers || (PC && (PC->IsInputKeyDown(EKeys::LeftControl) ||
                             PC->IsInputKeyDown(EKeys::RightControl) ||
                             PC->IsInputKeyDown(EKeys::LeftAlt) ||
                             PC->IsInputKeyDown(EKeys::RightAlt))))
        return;
      UE_LOG(LogTemp, Log, TEXT("CoH key: %d -> fire slot %d once%s"),
             (i + 1) % 10, i + 1,
             PC && (PC->IsInputKeyDown(EKeys::LeftShift) ||
                    PC->IsInputKeyDown(EKeys::RightShift))
                 ? TEXT(" (Shift held: no effect)")
                 : TEXT(""));
      Powers->ActivateSlot(i);
    });
    Input->KeyBindings.Add(KB);
    FInputKeyBinding Lock(FInputChord(SlotKeys[i], false, true, false, false),
                          IE_Pressed);
    Lock.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i] {
      UE_LOG(LogTemp, Log,
             TEXT("CoH key: Ctrl+%d -> auto lock toggle on slot %d"),
             (i + 1) % 10, i + 1);
      if (Powers)
        Powers->ToggleAutoSlot(i);
    });
    Input->KeyBindings.Add(Lock);
    // Alt + number: use that inspiration
    FInputKeyBinding Insp(FInputChord(SlotKeys[i], false, false, true, false),
                          IE_Pressed);
    Insp.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i] {
      if (Progress)
        Progress->UseInspiration(i);
    });
    Input->KeyBindings.Add(Insp);
  }
  Input->BindKey(EKeys::Tab, IE_Pressed, this, &ACoHHeroCharacter::CycleTarget);
  Input->BindKey(EKeys::P, IE_Pressed, this,
                 &ACoHHeroCharacter::TogglePowerBrowser);
  Input->BindKey(EKeys::E, IE_Pressed, this,
                 &ACoHHeroCharacter::Interact); // talk to a contact, use a
                                                // mission door or objective
  Input->BindKey(EKeys::V, IE_Pressed, this,
                 &ACoHHeroCharacter::ToggleClimbPower);
  Input->BindKey(EKeys::T, IE_Pressed, this,
                 &ACoHHeroCharacter::PerformTeleport);
  Input->BindKey(EKeys::F6, IE_Pressed, this, &ACoHHeroCharacter::ToggleGMMode);
  Input->BindKey(EKeys::F7, IE_Pressed, this,
                 &ACoHHeroCharacter::ToggleLocationHud);
  Input->BindKey(EKeys::F8, IE_Pressed, this,
                 &ACoHHeroCharacter::ToggleAnimBench);
  {
    FInputKeyBinding TagKey(FInputChord(EKeys::F9), IE_Pressed);
    TagKey.KeyDelegate.GetDelegateForManualSet().BindLambda([this] {
      const APlayerController *PC = Cast<APlayerController>(GetController());
      if (PC && (PC->IsInputKeyDown(EKeys::LeftShift) ||
                 PC->IsInputKeyDown(EKeys::RightShift))) {
        if (IssueListModalWidget.IsValid())
          CloseIssueListModal();
        else
          OpenIssueListModal();
      } else {
        if (IssueTagModalWidget.IsValid())
          CloseIssueTagModal();
        else
          OpenIssueTagModal();
      }
    });
    Input->KeyBindings.Add(TagKey);
  }
  // N: the Enhancements window
  {
    FInputKeyBinding Enh(FInputChord(EKeys::N), IE_Pressed);
    Enh.KeyDelegate.GetDelegateForManualSet().BindLambda([this] {
      if (Enhancements)
        Enhancements->TogglePanel();
    });
    Input->KeyBindings.Add(Enh);
  }
  // H: to the hospital while defeated
  Input->BindKey(EKeys::H, IE_Pressed, this, &ACoHHeroCharacter::GoHospital);
  // Enter: the chat line
  {
    FInputKeyBinding Chat(FInputChord(EKeys::Enter), IE_Pressed);
    Chat.KeyDelegate.GetDelegateForManualSet().BindLambda([this] {
      if (Social)
        Social->FocusChat();
    });
    Input->KeyBindings.Add(Chat);
  }
  // L: train to the next level (the original trainer step)
  {
    FInputKeyBinding Train(FInputChord(EKeys::L), IE_Pressed);
    Train.KeyDelegate.GetDelegateForManualSet().BindLambda([this] {
      if (Progress)
        Progress->Train();
    });
    Input->KeyBindings.Add(Train);
  }

  // input assets built here so the project needs none
  Mapping = NewObject<UInputMappingContext>(this);
  MoveAction = NewObject<UInputAction>(this);
  MoveAction->ValueType = EInputActionValueType::Axis2D;
  LookAction = NewObject<UInputAction>(this);
  LookAction->ValueType = EInputActionValueType::Axis2D;
  JumpAction = NewObject<UInputAction>(this);
  SprintAction = NewObject<UInputAction>(this);
  SuperJumpAction = NewObject<UInputAction>(this);
  FlightAction = NewObject<UInputAction>(this);
  SuperSpeedAction = NewObject<UInputAction>(this);
  FlyDownAction = NewObject<UInputAction>(this);
  LetGoAction = NewObject<UInputAction>(this);
  SelectAction = NewObject<UInputAction>(this);
  CameraDragAction = NewObject<UInputAction>(this);
  ZoomAction = NewObject<UInputAction>(this);
  ZoomAction->ValueType = EInputActionValueType::Axis1D;

  // WASD -> (x = right, y = forward)
  auto MapKey = [this](const FKey &Key, bool bSwizzle, bool bNegate) {
    FEnhancedActionKeyMapping &M = Mapping->MapKey(MoveAction, Key);
    if (bSwizzle) {
      M.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Mapping));
    }
    if (bNegate) {
      M.Modifiers.Add(NewObject<UInputModifierNegate>(Mapping));
    }
  };
  MapKey(EKeys::W, true, false);
  MapKey(EKeys::S, true, true);
  MapKey(EKeys::D, false, false);
  MapKey(EKeys::A, false, true);
  FEnhancedActionKeyMapping &Mouse =
      Mapping->MapKey(LookAction, EKeys::Mouse2D);
  UInputModifierNegate *InvertY = NewObject<UInputModifierNegate>(Mapping);
  InvertY->bX = false;
  InvertY->bZ = false;
  Mouse.Modifiers.Add(InvertY);
  Mapping->MapKey(JumpAction, EKeys::SpaceBar);
  Mapping->MapKey(SprintAction, EKeys::LeftShift);
  Mapping->MapKey(SuperJumpAction, EKeys::F);
  Mapping->MapKey(FlightAction, EKeys::G);
  Mapping->MapKey(SuperSpeedAction, EKeys::R);
  Mapping->MapKey(
      FlyDownAction,
      EKeys::X); // CoH descend: X, Z, or C (when flying)
  Mapping->MapKey(FlyDownAction, EKeys::Z);
  Mapping->MapKey(FlyDownAction, EKeys::C);
  Mapping->MapKey(LetGoAction, EKeys::C);
  Mapping->MapKey(SelectAction, EKeys::LeftMouseButton); // select, never attack
  Mapping->MapKey(CameraDragAction,
                  EKeys::RightMouseButton); // hold to turn the camera
  Mapping->MapKey(ZoomAction, EKeys::MouseWheelAxis);

  if (UEnhancedInputComponent *EI = Cast<UEnhancedInputComponent>(Input)) {
    EI->BindAction(MoveAction, ETriggerEvent::Triggered, this,
                   &ACoHHeroCharacter::Move);
    EI->BindAction(LookAction, ETriggerEvent::Triggered, this,
                   &ACoHHeroCharacter::Look);
    EI->BindAction(JumpAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::Jump);
    EI->BindAction(JumpAction, ETriggerEvent::Triggered, this,
                   &ACoHHeroCharacter::FlyUp);
    EI->BindAction(FlyDownAction, ETriggerEvent::Triggered, this,
                   &ACoHHeroCharacter::FlyDown);
    EI->BindAction(FlightAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::ToggleFlight);
    EI->BindAction(SuperSpeedAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::ToggleSuperSpeed);
    EI->BindAction(JumpAction, ETriggerEvent::Completed, this,
                   &ACharacter::StopJumping);
    EI->BindAction(SprintAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::SprintOn);
    EI->BindAction(SprintAction, ETriggerEvent::Completed, this,
                   &ACoHHeroCharacter::SprintOff);
    EI->BindAction(SuperJumpAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::ToggleSuperJump);
    EI->BindAction(LetGoAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::LetGo);
    EI->BindAction(SelectAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::SelectTarget);
    EI->BindAction(CameraDragAction, ETriggerEvent::Started, this,
                   &ACoHHeroCharacter::CameraDragOn);
    EI->BindAction(CameraDragAction, ETriggerEvent::Completed, this,
                   &ACoHHeroCharacter::CameraDragOff);
    EI->BindAction(ZoomAction, ETriggerEvent::Triggered, this,
                   &ACoHHeroCharacter::Zoom);
    EI->BindAction(MoveAction, ETriggerEvent::Completed, this,
                   &ACoHHeroCharacter::Move);
  }
  EnsureLocalClientInit();
}

void ACoHHeroCharacter::ToggleGraphicsMenu() {
  if (!GraphicsMenu)
    GraphicsMenu = NewObject<UCoHGraphicsMenu>(this);
  GraphicsMenu->Toggle(Cast<APlayerController>(GetController()));
}

void ACoHHeroCharacter::ToggleLeaveMenu() {
  if (UCoHFrontend *Front = UCoHFrontend::Get(this))
    Front->ToggleLeaveMenu(Cast<APlayerController>(GetController()));
}

void ACoHHeroCharacter::EndPlay(const EEndPlayReason::Type Reason) {
  // leaving or quitting: one last save (the host's backup always gets it)
  // (a player who leaves has no PlayerState by now: the backup is named by
  // their hero file)
  if (HasAuthority() && !bShowcase && Progress && Progress->bHasRecord)
    Progress->Save();
  // a player's own PC writes its file too: the host's last save can't reach a
  // PC that left
  else if (!HasAuthority() && IsLocallyControlled() && Progress &&
           Progress->bHasRecord)
    Progress->SaveLocal();
  if (UWorld *W = GetWorld()) {
    W->GetTimerManager().ClearTimer(AutoSaveTimer);
    W->GetTimerManager().ClearTimer(DayNightTimer);
  }
  if (GraphicsMenu)
    GraphicsMenu->Close();
  if (Hud) {
    Hud->RemoveFromParent();
    Hud = nullptr;
  }
  if (GEngine && GEngine->GameViewport) {
    if (BossBarWidget.IsValid()) {
      GEngine->GameViewport->RemoveViewportWidgetContent(
          BossBarWidget.ToSharedRef());
      BossBarWidget.Reset();
    }
    if (ZoneBannerWidget.IsValid()) {
      GEngine->GameViewport->RemoveViewportWidgetContent(
          ZoneBannerWidget.ToSharedRef());
      ZoneBannerWidget.Reset();
    }
    if (PetBarWidget.IsValid()) {
      GEngine->GameViewport->RemoveViewportWidgetContent(
          PetBarWidget.ToSharedRef());
      PetBarWidget.Reset();
    }
    if (DefeatModalWidget.IsValid()) {
      GEngine->GameViewport->RemoveViewportWidgetContent(
          DefeatModalWidget.ToSharedRef());
      DefeatModalWidget.Reset();
    }
    CloseTrainerDialog();
    if (LocationHudWidget.IsValid()) {
      GEngine->GameViewport->RemoveViewportWidgetContent(
          LocationHudWidget.ToSharedRef());
      LocationHudWidget.Reset();
    }
    CloseIssueTagModal();
    CloseIssueListModal();
  }
  if (GetMesh() && BoneTransformsFinalizedHandle.IsValid()) {
    GetMesh()->UnregisterOnBoneTransformsFinalizedDelegate(
        BoneTransformsFinalizedHandle);
    BoneTransformsFinalizedHandle.Reset();
  }
  Super::EndPlay(Reason);
}

void ACoHHeroCharacter::Move(const FInputActionValue &Value) {
  if (bDowned) {
    MoveInput = FVector2D::ZeroVector;
    return;
  }
  const FVector2D V = Value.Get<FVector2D>();
  MoveInput = V;
  if (!Controller) {
    return;
  }
  if (bClimbing) {
    // on a wall: forward/back = up/down, left/right = along the wall
    const FVector Right =
        FVector::CrossProduct(FVector::UpVector, WallNormal).GetSafeNormal();
    AddMovementInput(FVector::UpVector, V.Y);
    AddMovementInput(-Right, V.X);
    return;
  }
  if (bFlight) {
    // Authentic CoH 3D Flight: W/S moves along the full 3D camera aim (look up to climb,
    // look down to dive), while A/D strafes horizontally; Space rises, X/Z/C descends!
    const FRotator Aim = Controller->GetControlRotation();
    const FRotator YawOnly(0.f, Aim.Yaw, 0.f);
    AddMovementInput(FRotationMatrix(Aim).GetUnitAxis(EAxis::X), V.Y);
    AddMovementInput(FRotationMatrix(YawOnly).GetUnitAxis(EAxis::Y), V.X);
    return;
  }
  const FRotator Yaw(0.f, Controller->GetControlRotation().Yaw, 0.f);
  AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::X), V.Y);
  AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y), V.X);
}

void ACoHHeroCharacter::RestoreGameInput(APlayerController *PC) {
  if (!PC)
    return;
  if (FSlateApplication::IsInitialized()) {
    TSharedRef<FNavigationConfig> Nav = FSlateApplication::Get().GetNavigationConfig();
    Nav->bTabNavigation = false;
  }
  PC->SetShowMouseCursor(true);
  FInputModeGameAndUI Mode;
  Mode.SetHideCursorDuringCapture(false);
  Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
  PC->SetInputMode(Mode);
}

void ACoHHeroCharacter::CameraDragOn(const FInputActionValue &) {
  bCameraDrag = true;
  if (APlayerController *PC = Cast<APlayerController>(GetController()))
    PC->SetShowMouseCursor(false);
}

void ACoHHeroCharacter::CameraDragOff(const FInputActionValue &) {
  bCameraDrag = false;
  if (APlayerController *PC = Cast<APlayerController>(GetController()))
    PC->SetShowMouseCursor(true);
}

void ACoHHeroCharacter::Look(const FInputActionValue &Value) {
  // the camera turns only while the right button is held (first person
  // keeps free mouse-look)
  if (!bCameraDrag && !bFirstPerson)
    return;
  const FVector2D V = Value.Get<FVector2D>();
  AddControllerYawInput(V.X);
  AddControllerPitchInput(V.Y);
}

bool ACoHHeroCharacter::ClimbPowerOn() const {
  return Powers && Powers->IsToggleOn(CoHTravel::Climb);
}
bool ACoHHeroCharacter::SprintPowerOn() const {
  return Powers && Powers->IsToggleOn(CoHTravel::Sprint);
}

void ACoHHeroCharacter::ToggleClimbPower() {
  if (Powers)
    Powers->ActivatePower(CoHTravel::Climb);
}

void ACoHHeroCharacter::SprintOn(const FInputActionValue &) {
  bSprint = true;
  ApplyMovementMode();
  PushTravel();
}

void ACoHHeroCharacter::SprintOff(const FInputActionValue &) {
  bSprint = false;
  ApplyMovementMode();
  PushTravel();
}

void ACoHHeroCharacter::SetSuperJumpEnabled(bool bEnabled) {
  if (bSuperJump == bEnabled)
    return;
  bSuperJump = bEnabled;
  ApplyMovementMode();
  PushTravel();
  UE_LOG(LogTemp, Log, TEXT("Super Jump %s"),
         bSuperJump ? TEXT("on") : TEXT("off"));
  if (GEngine && IsLocallyControlled())
    GEngine->AddOnScreenDebugMessage(7123, 2.f, FColor::Cyan,
                                     bSuperJump ? TEXT("Super Jump ON")
                                                : TEXT("Super Jump OFF"));
}

void ACoHHeroCharacter::ToggleSuperJump(const FInputActionValue &) {
  SetSuperJumpEnabled(!bSuperJump);
}

void ACoHHeroCharacter::ApplyMovementMode() {
  UCharacterMovementComponent *M = GetCharacterMovement();
  const float BaseRun = bSuperSpeed
                            ? SuperSpeedRunSpeed
                            : (bSuperJump ? SuperJumpRunSpeed : RunSpeed);
  const float Run =
      bGMMode ? (bSuperSpeed ? 3800.f : (bSprint ? 2600.f : 1400.f)) : BaseRun;
  M->MaxWalkSpeed = (bSprint || SprintPowerOn())
                        ? FMath::Max(Run, bGMMode ? 2800.f : SprintSpeed)
                        : Run;
  M->JumpZVelocity =
      bSuperJump ? (bGMMode ? 2200.f : SuperJumpVelocity) : 900.f;
  M->AirControl = (bSuperJump || bGMMode) ? 0.95f : 0.4f;
  M->GravityScale = bSuperJump ? 1.5f : 1.f;
  const float GmFly = (bSuperSpeed || bSprint) ? 6500.f : 3600.f;
  M->MaxFlySpeed =
      bClimbing ? ClimbSpeed *
                      ((ClimbPowerOn() || bGMMode) ? ClimbPowerSpeedScale : 1.f)
                : (bGMMode ? GmFly
                           : (bSuperSpeed ? SuperSpeedRunSpeed : FlightSpeed));
  M->MaxAcceleration = (bSuperSpeed || bGMMode) ? 8000.f : 2048.f;
  M->BrakingDecelerationFlying =
      bClimbing ? 4000.f : (bGMMode ? 4800.f : 3200.f);
}

void ACoHHeroCharacter::Jump() {
  if (bDowned || bFlight)
    return;
  if (bClimbing) {
    // kick off the wall
    const FVector Off =
        WallNormal * 600.f + FVector::UpVector * (bSuperJump ? 1200.f : 650.f);
    StopClimb();
    LaunchCharacter(Off, true, true);
    return;
  }
  Super::Jump();
}

void ACoHHeroCharacter::Punch(const FInputActionValue &) {
  if (bDowned || bClimbing || PunchAnims.Num() == 0) {
    return;
  }
  if (!CoHBodyType.IsEmpty()) {
    if (PunchTimeLeft <= 0.f)
      PlayPowerAnimation(0, 0.8f, -1);
    return;
  }
  if (PunchTimeLeft > 0.f) {
    bQueuedPunch = true; // chain into the next punch when this one lands
    return;
  }
  if (ComboWindow <= 0.f) {
    ComboStep = 0;
  }
  UAnimSequenceBase *Anim = Cast<UAnimSequenceBase>(
      PunchAnims[ComboStep % PunchAnims.Num()].TryLoad());
  if (!Anim) {
    return;
  }
  // play the punch straight on the mesh (the locomotion blueprint has no
  // attack slot), then hand back to locomotion in EndPunch
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  GetMesh()->PlayAnimation(Anim, false);
  PunchTimeLeft = Anim->GetPlayLength() * 0.8f;
  PunchHitTimeLeft = Anim->GetPlayLength() * 0.35f;
  bPunchLanded = false;
  if (Controller)
    SetActorRotation(FRotator(0.f, Controller->GetControlRotation().Yaw, 0.f));
  ComboStep = (ComboStep + 1) % PunchAnims.Num();
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
  // a fight breaks out: civilians nearby run, traffic stops
  ACoHLifeManager::ReportDanger(this, GetActorLocation(), 1500.f, 4.f);
}

void ACoHHeroCharacter::EndPunch() {
  PunchTimeLeft = 0.f;
  bUppercutPunch = false;
  ComboWindow = 0.6f;
  if (bShowcase) {
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
  } else {
    GetCharacterMovement()->SetMovementMode(bFlight ? MOVE_Flying
                                                    : MOVE_Falling);
  }
  if (!bShowcase && bQueuedPunch) {
    bQueuedPunch = false;
    Punch(FInputActionValue());
    if (PunchTimeLeft > 0.f) {
      return;
    }
  }
  RestoreLocomotion();
}

void ACoHHeroCharacter::RestoreLocomotion() {
  if (CustomRetargetMeshComp) {
    if (UCoHMixamoRetargetAnim *MixAnim = Cast<UCoHMixamoRetargetAnim>(
            CustomRetargetMeshComp->GetAnimInstance())) {
      MixAnim->SetMirrorActive(false);
    }
  }
  if (GetMesh()->GetAnimationMode() == EAnimationMode::AnimationSingleNode)
    GetMesh()->SetPlayRate(1.f);
  if (bShowcase) {
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
    ApplyShowcaseBasePose(false);
    return;
  }
  if (LocomotionAnimClass) {
    // a CoH body keeps its anim instance: moves end back in locomotion by
    // themselves
    if (BodyAnim())
      return;
    GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
    GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
    SetupBodyAnim();
  }
}

UCoHBodyAnim *ACoHHeroCharacter::BodyAnim() const {
  return GetMesh()->GetAnimationMode() == EAnimationMode::AnimationBlueprint
             ? Cast<UCoHBodyAnim>(GetMesh()->GetAnimInstance())
             : nullptr;
}

namespace {
FTransform CoHRefBoneCS(const USkeletalMesh *SkelMesh, int32 BoneIdx) {
  FTransform Out = FTransform::Identity;
  if (!SkelMesh || BoneIdx == INDEX_NONE)
    return Out;
  const FReferenceSkeleton &Ref = SkelMesh->GetRefSkeleton();
  const TArray<FTransform> &Poses = Ref.GetRefBonePose();
  int32 Cur = BoneIdx;
  while (Cur != INDEX_NONE && Poses.IsValidIndex(Cur)) {
    Out = Out * Poses[Cur];
    Cur = Ref.GetParentIndex(Cur);
  }
  return Out;
}

FName CoHResolveGearBone(const USkeletalMeshComponent *MeshComp,
                         const FString &RawBone) {
  FName Raw = !RawBone.IsEmpty() ? FName(*RawBone) : FName(TEXT("CHEST"));
  if (MeshComp->GetBoneIndex(Raw) != INDEX_NONE)
    return Raw;

  FName Mapped = NAME_None;
  FName MixMapped = NAME_None;
  if (RawBone.Equals(TEXT("HEAD"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("head"));
    MixMapped = FName(TEXT("Head"));
  } else if (RawBone.Equals(TEXT("CHEST"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("spine_03"));
    MixMapped = FName(TEXT("Spine2"));
  } else if (RawBone.Equals(TEXT("WAIST"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("spine_01"));
    MixMapped = FName(TEXT("Spine"));
  } else if (RawBone.Equals(TEXT("HIPS"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("pelvis"));
    MixMapped = FName(TEXT("Hips"));
  } else if (RawBone.Equals(TEXT("UARML"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("upperarm_l"));
    MixMapped = FName(TEXT("LeftArm"));
  } else if (RawBone.Equals(TEXT("UARMR"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("upperarm_r"));
    MixMapped = FName(TEXT("RightArm"));
  } else if (RawBone.Equals(TEXT("LARML"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("lowerarm_l"));
    MixMapped = FName(TEXT("LeftForeArm"));
  } else if (RawBone.Equals(TEXT("LARMR"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("lowerarm_r"));
    MixMapped = FName(TEXT("RightForeArm"));
  } else if (RawBone.Equals(TEXT("HANDL"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("hand_l"));
    MixMapped = FName(TEXT("LeftHand"));
  } else if (RawBone.Equals(TEXT("HANDR"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("hand_r"));
    MixMapped = FName(TEXT("RightHand"));
  } else if (RawBone.Equals(TEXT("CALFL"), ESearchCase::IgnoreCase)) {
    if (MeshComp->GetBoneIndex(TEXT("LLEGL")) != INDEX_NONE)
      return FName(TEXT("LLEGL"));
    Mapped = FName(TEXT("calf_l"));
    MixMapped = FName(TEXT("LeftLeg"));
  } else if (RawBone.Equals(TEXT("CALFR"), ESearchCase::IgnoreCase)) {
    if (MeshComp->GetBoneIndex(TEXT("LLEGR")) != INDEX_NONE)
      return FName(TEXT("LLEGR"));
    Mapped = FName(TEXT("calf_r"));
    MixMapped = FName(TEXT("RightLeg"));
  } else if (RawBone.Equals(TEXT("FOOTL"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("foot_l"));
    MixMapped = FName(TEXT("LeftFoot"));
  } else if (RawBone.Equals(TEXT("FOOTR"), ESearchCase::IgnoreCase)) {
    Mapped = FName(TEXT("foot_r"));
    MixMapped = FName(TEXT("RightFoot"));
  }
  if (Mapped != NAME_None && MeshComp->GetBoneIndex(Mapped) != INDEX_NONE)
    return Mapped;
  if (MixMapped != NAME_None) {
    if (MeshComp->GetBoneIndex(MixMapped) != INDEX_NONE)
      return MixMapped;
    const FName MixColon(*(TEXT("mixamorig:") + MixMapped.ToString()));
    if (MeshComp->GetBoneIndex(MixColon) != INDEX_NONE)
      return MixColon;
    const FName MixUnder(*(TEXT("mixamorig_") + MixMapped.ToString()));
    if (MeshComp->GetBoneIndex(MixUnder) != INDEX_NONE)
      return MixUnder;
  }

  if (MeshComp->GetBoneIndex(TEXT("spine_03")) != INDEX_NONE)
    return FName(TEXT("spine_03"));
  if (MeshComp->GetBoneIndex(TEXT("Spine2")) != INDEX_NONE)
    return FName(TEXT("Spine2"));
  if (MeshComp->GetBoneIndex(TEXT("mixamorig:Spine2")) != INDEX_NONE)
    return FName(TEXT("mixamorig:Spine2"));
  if (MeshComp->GetBoneIndex(TEXT("CHEST")) != INDEX_NONE)
    return FName(TEXT("CHEST"));
  return MeshComp->GetBoneName(0);
}

void CoHSyncMutableParams(UCustomizableObjectInstance *Inst,
                          const FCoHCostume &Cos) {
  if (!Inst)
    return;
  static const float FinishMet[] = {0.04f, 0.14f, 0.18f, 0.08f, 0.03f, 0.86f};
  static const float FinishRgh[] = {0.44f, 0.34f, 0.56f, 0.17f, 0.54f, 0.20f};
  const int32 Fin = FMath::Clamp(Cos.SuitFinish, 0, 5);

  bool bHas3DBoots = false, bHas3DBootsHide = false;
  bool bHas3DBracers = false, bHas3DBracersHide = false;
  bool bHas3DHeadHide = false;
  for (const FCoHGearSlot &G : Cos.Gear) {
    if (G.Id.IsEmpty() && G.CustomFile.IsEmpty())
      continue;
    if (G.Slot.Equals(TEXT("boots"), ESearchCase::IgnoreCase)) {
      bHas3DBoots = true;
      if (G.bHideBodyUnder)
        bHas3DBootsHide = true;
    } else if (G.Slot.Equals(TEXT("forearms"), ESearchCase::IgnoreCase)) {
      bHas3DBracers = true;
      if (G.bHideBodyUnder)
        bHas3DBracersHide = true;
    } else if (G.Slot.Equals(TEXT("head"), ESearchCase::IgnoreCase)) {
      if (G.bHideBodyUnder)
        bHas3DHeadHide = true;
    }
  }

  Inst->SetColorParameterSelectedOption(TEXT("PrimaryColor"), Cos.PrimaryColor);
  Inst->SetColorParameterSelectedOption(TEXT("SecondaryColor"),
                                        Cos.SecondaryColor);
  Inst->SetColorParameterSelectedOption(TEXT("AccentColor"), Cos.AccentColor);
  Inst->SetColorParameterSelectedOption(TEXT("SkinColor"), Cos.SkinTone);
  Inst->SetFloatParameterSelectedOption(TEXT("SuitPattern"),
                                        (float)FMath::Max(1, Cos.SuitStyle));
  if (Inst->ContainsFloatParameter(TEXT("FinishType")))
    Inst->SetFloatParameterSelectedOption(TEXT("FinishType"), (float)Fin);
  Inst->SetFloatParameterSelectedOption(TEXT("BareArms"),
                                        Cos.bBareArms ? 1.f : 0.f);
  if (Inst->ContainsFloatParameter(TEXT("SuitBoots")))
    Inst->SetFloatParameterSelectedOption(
        TEXT("SuitBoots"), (Cos.bSuitBoots && !bHas3DBoots) ? 1.f : 0.f);
  if (Inst->ContainsFloatParameter(TEXT("SuitGloves")))
    Inst->SetFloatParameterSelectedOption(
        TEXT("SuitGloves"), (Cos.bSuitGloves && !bHas3DBracers) ? 1.f : 0.f);
  Inst->SetFloatParameterSelectedOption(TEXT("Metallic"), FinishMet[Fin]);
  Inst->SetFloatParameterSelectedOption(TEXT("Roughness"), FinishRgh[Fin]);
  Inst->SetFloatParameterSelectedOption(TEXT("EmissiveStrength"),
                                        FMath::Max(0.f, Cos.SuitGlow));
  if (Inst->ContainsFloatParameter(TEXT("MuscleDepth"))) {
    const float MorphMuscle =
        FMath::Max3(Cos.GetMorphWeight(TEXT("Muscular")),
                    Cos.GetMorphWeight(TEXT("Colossus")),
                    Cos.GetMorphWeight(TEXT("Athletic_Tone")));
    const float MD =
        FMath::Clamp(0.65f + FMath::Max(Cos.ScalePhysique, MorphMuscle) * 0.60f,
                     0.25f, 1.45f);
    Inst->SetFloatParameterSelectedOption(TEXT("MuscleDepth"), MD);
  }

  // Automatically enable Mutable ClipMorph zones whenever 3D
  // boots/bracers/closed helmets with bHideBodyUnder are equipped (still
  // overridable via Cos.MutableParams!)
  auto SetBoolSafe = [&](const FString &Name, bool bVal) {
    if (Inst->ContainsBoolParameter(Name)) {
      Inst->SetBoolParameterSelectedOption(Name, bVal);
    }
  };
  SetBoolSafe(TEXT("ClipBoots"), bHas3DBootsHide);
  SetBoolSafe(TEXT("ClipForearms"), bHas3DBracersHide);
  SetBoolSafe(TEXT("ClipHead"), bHas3DHeadHide);
  SetBoolSafe(TEXT("ClipHands"), false);

  for (const FCoHMutableParam &P : Cos.MutableParams) {
    if (P.Name.IsEmpty())
      continue;
    if (P.Kind == 0 && !P.Option.IsEmpty()) {
      if (Inst->ContainsBoolParameter(P.Name))
        Inst->SetBoolParameterSelectedOption(
            P.Name, P.Option.Equals(TEXT("On"), ESearchCase::IgnoreCase) ||
                        P.Option.Equals(TEXT("true"), ESearchCase::IgnoreCase));
      else
        Inst->SetIntParameterSelectedOption(P.Name, P.Option);
    } else if (P.Kind == 1)
      Inst->SetFloatParameterSelectedOption(P.Name, P.FloatVal);
    else if (P.Kind == 2)
      Inst->SetColorParameterSelectedOption(P.Name, P.ColorVal);
  }
}

bool CoHResolveMetaHumanPreset(const FString &RawPreset,
                               USkeletalMesh *&OutBody,
                               USkeletalMesh *&OutFace) {
  const FString Requested =
      (RawPreset.IsEmpty() ||
       RawPreset.Equals(TEXT("MH_Hellion_Biker"), ESearchCase::IgnoreCase))
          ? FString(TEXT("MH_Hero_Male"))
          : RawPreset;

  auto TryLoadPair = [&](const TCHAR *Root, const FString &PresetName) -> bool {
    const FString FacePath = FString::Printf(TEXT("%s/%s/Face/SKM_%s_FaceMesh"),
                                             Root, *PresetName, *PresetName);
    const FString BodyPath = FString::Printf(TEXT("%s/%s/Body/SKM_%s_BodyMesh"),
                                             Root, *PresetName, *PresetName);
    USkeletalMesh *F = LoadObject<USkeletalMesh>(nullptr, *FacePath);
    USkeletalMesh *B = LoadObject<USkeletalMesh>(nullptr, *BodyPath);
    if (F && B) {
      OutFace = F;
      OutBody = B;
      return true;
    }
    return false;
  };

  if (TryLoadPair(TEXT("/Game/Characters/MetaHumans/Heroes"), Requested))
    return true;
  if (!Requested.Equals(TEXT("MH_Hero_Male"), ESearchCase::IgnoreCase) &&
      TryLoadPair(TEXT("/Game/Characters/MetaHumans/Heroes"),
                  TEXT("MH_Hero_Male")))
    return true;
  if (!Requested.Equals(TEXT("MH_Hero_Bruce"), ESearchCase::IgnoreCase) &&
      TryLoadPair(TEXT("/Game/Characters/MetaHumans/Heroes"),
                  TEXT("MH_Hero_Bruce")))
    return true;
  if (TryLoadPair(TEXT("/Game/Characters/MetaHumans/Unpacked"), Requested))
    return true;
  return false;
}

FTransform CoHComputeGroomHeadRelTransform(USkeletalMeshComponent *HeadSkelComp,
                                           const TCHAR *SubDir,
                                           const FString &AssetName,
                                           const FVector &CharSpaceOffset,
                                           float Scale) {
  const FName HeadBoneName(TEXT("head"));
  const USkeletalMesh *RefMeshForAlign = nullptr;
  if (SubDir && !AssetName.IsEmpty()) {
    const FString BindPath1 =
        FString::Printf(TEXT("/MetaHumanCharacter/Optional/Grooms/Bindings/%s/"
                             "%s_Binding.%s_Binding"),
                        SubDir, *AssetName, *AssetName);
    const FString BindPath2 = FString::Printf(
        TEXT("/MetaHumanCharacter/Optional/Grooms/Bindings/%s/%s.%s"), SubDir,
        *AssetName, *AssetName);
    UGroomBindingAsset *Bind = LoadObject<UGroomBindingAsset>(
        nullptr, *BindPath1, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Bind)
      Bind = LoadObject<UGroomBindingAsset>(nullptr, *BindPath2, nullptr,
                                            LOAD_NoWarn | LOAD_Quiet);
    if (Bind)
      RefMeshForAlign = Bind->GetSourceSkeletalMesh();
  }
  if (!RefMeshForAlign)
    RefMeshForAlign = LoadObject<USkeletalMesh>(
        nullptr, TEXT("/MetaHumanCharacter/Face/SKM_Face"));
  if (!RefMeshForAlign && HeadSkelComp)
    RefMeshForAlign = HeadSkelComp->GetSkeletalMeshAsset();

  const int32 RefHeadBoneIdx =
      RefMeshForAlign
          ? RefMeshForAlign->GetRefSkeleton().FindBoneIndex(HeadBoneName)
          : INDEX_NONE;
  const FTransform SrcHeadRefCS = CoHRefBoneCS(RefMeshForAlign, RefHeadBoneIdx);
  const float S = FMath::Clamp(Scale > 0.f ? Scale : 1.f, 0.5f, 1.8f);
  // Center at the authored head bone first so HairScale scales around the skull
  // (not the floor), then rotate into head-bone space
  const FTransform ToHeadOrigin(-SrcHeadRefCS.GetLocation());
  const FTransform ScaleAndOffset(FRotator::ZeroRotator, CharSpaceOffset,
                                  FVector(S));
  const FTransform ToHeadRot(SrcHeadRefCS.GetRotation().Inverse());
  return ToHeadOrigin * ScaleAndOffset * ToHeadRot;
}

UGroomComponent *CoHAttachGroomSlot(
    AActor *Owner, USkeletalMeshComponent *HeadSkelComp, const TCHAR *SubDir,
    const FString &AssetName, const FLinearColor &HairColor,
    const FVector &CharSpaceOffset = FVector::ZeroVector, float Scale = 1.f) {
  if (!Owner || !HeadSkelComp || !HeadSkelComp->GetSkeletalMeshAsset() ||
      AssetName.IsEmpty())
    return nullptr;
  const FString GroomPath = FString::Printf(
      TEXT("/MetaHumanCharacter/Optional/Grooms/GroomAssets/%s/%s/%s"), SubDir,
      *AssetName, *AssetName);
  UGroomAsset *Asset = LoadObject<UGroomAsset>(nullptr, *GroomPath);
  if (!Asset) {
    UE_LOG(LogTemp, Warning, TEXT("CoH groom: missing %s"), *GroomPath);
    return nullptr;
  }

  // Each MetaHuman Optional Groom may be authored on MH_Groom_Head,
  // SKM_Groom_Head_Legacy01, or Legacy02 (different head Z!). Resolve its own
  // Binding's SourceSkeletalMesh head bone inverse so every hairstyle & beard
  // snaps straight onto any head.
  const FName HeadBoneName(TEXT("head"));
  const int32 TargetHeadBoneIdx = HeadSkelComp->GetBoneIndex(HeadBoneName);

  UGroomComponent *Comp = NewObject<UGroomComponent>(Owner);
  if (!Comp)
    return nullptr;
  Comp->SetGroomAsset(Asset);
  Comp->SetEnableSimulation(false);
  Comp->bUseCards = false; // procedural strands work across all MetaHuman/UE5
                           // heads without baked card atlases
  Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  if (TargetHeadBoneIdx != INDEX_NONE) {
    Comp->SetupAttachment(HeadSkelComp, HeadBoneName);
    Comp->SetRelativeTransform(CoHComputeGroomHeadRelTransform(
        HeadSkelComp, SubDir, AssetName, CharSpaceOffset, Scale));
  } else {
    Comp->SetupAttachment(HeadSkelComp);
  }
  Comp->RegisterComponent();
  Comp->SetEnableSimulation(false);

  UMaterialInterface *FallbackMat = LoadObject<UMaterialInterface>(
      nullptr, FCString::Stricmp(SubDir, TEXT("Hair")) == 0
                   ? TEXT("/MetaHumanCharacter/Materials/MI_Hair")
                   : TEXT("/MetaHumanCharacter/Materials/MI_Facial_Hair"));
  const float Melanin =
      FMath::Clamp(1.f - HairColor.GetLuminance() * 0.9f, 0.f, 1.f);
  const int32 NumMats = FMath::Max(1, Asset->GetHairGroupsMaterials().Num());
  for (int32 i = 0; i < NumMats; ++i) {
    UMaterialInterface *Src =
        Comp->GetMaterial(i, EHairGeometryType::Strands, true);
    if (!Src)
      Src = FallbackMat;
    if (!Src)
      continue;
    if (UMaterialInstanceDynamic *Mid =
            Comp->CreateDynamicMaterialInstance(i, Src)) {
      Mid->SetVectorParameterValue(TEXT("hairDye"), HairColor);
      Mid->SetVectorParameterValue(TEXT("PaintColor"), HairColor);
      Mid->SetScalarParameterValue(TEXT("hairMelanin"), Melanin);
      Mid->SetScalarParameterValue(TEXT("Intensity"), 1.0f);
    }
  }
  return Comp;
}
} // namespace

static void CoHApplyClassicMaterialParams(
    USkeletalMeshComponent *Comp, const FCoHClassicPatternDef *Pat,
    const FLinearColor &C1, const FLinearColor &C2,
    const FLinearColor &SkinTone, UMaterialInterface *MatOpaque,
    UMaterialInterface *MatMasked, UTexture2D *WhiteTex,
    UTexture2D *FlatNormalTex, UTexture2D *DefaultRoughTex,
    float FinishType = 0.f, bool bForceMasked = false) {
  if (!Comp)
    return;
  const bool bMasked = Pat && Pat->bMasked;
  const bool bUseSkin = Pat && Pat->bUseSkin;
  UMaterialInterface *Base =
      ((bMasked || bForceMasked) && MatMasked) ? MatMasked : MatOpaque;
  if (!Base)
    return;

  UTexture2D *T1 = (Pat && !Pat->Tex1Asset.IsEmpty())
                       ? LoadObject<UTexture2D>(nullptr, *Pat->Tex1Asset)
                       : nullptr;
  UTexture2D *T2 = (Pat && !Pat->Tex2Asset.IsEmpty())
                       ? LoadObject<UTexture2D>(nullptr, *Pat->Tex2Asset)
                       : nullptr;
  UTexture2D *TN = (Pat && !Pat->NormalAsset.IsEmpty())
                       ? LoadObject<UTexture2D>(nullptr, *Pat->NormalAsset)
                       : nullptr;
  UTexture2D *TR = (Pat && !Pat->RoughAsset.IsEmpty())
                       ? LoadObject<UTexture2D>(nullptr, *Pat->RoughAsset)
                       : nullptr;
  const int32 FinIdx = FMath::Clamp(FMath::RoundToInt(FinishType), 0, 5);
  if (!bUseSkin) {
    static const TCHAR *FabricNormPaths[6] = {
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Spandex_Normal.T_Fabric_Spandex_Normal"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_HexMesh_Normal.T_Fabric_HexMesh_Normal"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Kevlar_Normal.T_Fabric_Kevlar_Normal"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_SatinLatex_Normal.T_Fabric_SatinLatex_Normal"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_RibbedJersey_Normal.T_Fabric_RibbedJersey_Normal"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Leather_Normal.T_Fabric_Leather_Normal")};
    static const TCHAR *FabricOrmPaths[6] = {
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Spandex_ORM.T_Fabric_Spandex_ORM"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_HexMesh_ORM.T_Fabric_HexMesh_ORM"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Kevlar_ORM.T_Fabric_Kevlar_ORM"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_SatinLatex_ORM.T_Fabric_SatinLatex_ORM"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_RibbedJersey_ORM.T_Fabric_RibbedJersey_ORM"),
        TEXT("/Game/CoH/HeroCreator/Textures/Fabrics/T_Fabric_Leather_ORM.T_Fabric_Leather_ORM")};
    if (!TN)
      TN = LoadObject<UTexture2D>(nullptr, FabricNormPaths[FinIdx], nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!TR)
      TR = LoadObject<UTexture2D>(nullptr, FabricOrmPaths[FinIdx], nullptr, LOAD_NoWarn | LOAD_Quiet);
  }
  if (!T1)
    T1 = WhiteTex;
  if (!T2)
    T2 = WhiteTex;
  if (!TN)
    TN = FlatNormalTex;
  if (!TR)
    TR = DefaultRoughTex;

  const FLinearColor OutC1 = bUseSkin ? SkinTone : C1;
  const FLinearColor OutC2 = bUseSkin ? C1 : C2;

  static const float ClassicFinishMet[] = {0.04f, 0.16f, 0.12f, 0.10f, 0.02f, 0.86f};
  static const float ClassicFinishRgh[] = {0.42f, 0.34f, 0.62f, 0.18f, 0.72f, 0.22f};
  const int32 NumM = Comp->GetNumMaterials();
  for (int32 i = 0; i < NumM; ++i) {
    if (UMaterialInstanceDynamic *Mid =
            Comp->CreateDynamicMaterialInstance(i, Base)) {
      if (T1)
        Mid->SetTextureParameterValue(TEXT("Tex1"), T1);
      if (T2)
        Mid->SetTextureParameterValue(TEXT("Tex2"), T2);
      if (TN)
        Mid->SetTextureParameterValue(TEXT("NormalTex"), TN);
      if (TR)
        Mid->SetTextureParameterValue(TEXT("RoughTex"), TR);
      Mid->SetVectorParameterValue(TEXT("Color1"), OutC1);
      Mid->SetVectorParameterValue(TEXT("Color2"), OutC2);
      Mid->SetScalarParameterValue(TEXT("Roughness"), bUseSkin ? 0.52f : ClassicFinishRgh[FinIdx]);
      Mid->SetScalarParameterValue(TEXT("Metallic"), bUseSkin ? 0.0f : ClassicFinishMet[FinIdx]);
      Mid->SetScalarParameterValue(TEXT("UseSkin"), bUseSkin ? 1.0f : 0.0f);
      Mid->SetScalarParameterValue(TEXT("FinishType"), FinishType);
      Mid->SetScalarParameterValue(TEXT("UseTex2Alpha"), bMasked ? 1.0f : 0.0f);
      Mid->SetScalarParameterValue(TEXT("HideCount"), 0.0f);
    }
  }
}

void ACoHHeroCharacter::RefreshBodyAndCostume() {
  bBodyApplied = false;
  ApplyCoHBody();
}

void ACoHHeroCharacter::ApplyCoHBody() {
  // the preset or modern UE5/MetaHuman/Mutable model named by the hero file
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  if (!bCoHBody || !R || !Progress || !Progress->bHasRecord || bBodyApplied)
    return;
  bBodyApplied = true;

  for (USkeletalMeshComponent *CP : ClassicPartComps) {
    if (CP)
      CP->DestroyComponent();
  }
  ClassicPartComps.Reset();
  for (USceneComponent *G : GroomComps) {
    if (G)
      G->DestroyComponent();
  }
  GroomComps.Reset();
  AppliedGroomSignature.Reset();
  if (FaceMeshComp) {
    FaceMeshComp->DestroyComponent();
    FaceMeshComp = nullptr;
  }
  if (CustomRetargetMeshComp) {
    CustomRetargetMeshComp->DestroyComponent();
    CustomRetargetMeshComp = nullptr;
  }
  if (MutablePantsComp) {
    MutablePantsComp->DestroyComponent();
    MutablePantsComp = nullptr;
  }
  AppliedMutablePantsKey.Reset();
  if (MutableComp) {
    MutableComp->DestroyComponent();
    MutableComp = nullptr;
  }
  MutableInst = nullptr;

  const FCoHCostume &Cos = Progress->Hero.Costume;
  const FString Mode = Cos.BaseModel;

  auto ApplyModernUE5Skeleton = [&](USkeletalMesh *MeshAsset,
                                    USkeletalMesh *OptionalFaceMesh,
                                    const FString &Label) {
    if (!MeshAsset)
      return false;
    BodyPreset = Label;
    CoHBodyType.Reset();
    if (Powers)
      Powers->Body.Reset();
    GetMesh()->SetVisibility(true, false);
    GetMesh()->SetSkeletalMeshAsset(MeshAsset);
    GetMesh()->SetRelativeRotation(FRotator(0.f, MeshYaw, 0.f));
    if (UClass *Anim = HeroAnimClass.TryLoadClass<UAnimInstance>()) {
      LocomotionAnimClass = Anim;
      if (!bShowcase) {
        GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
        GetMesh()->SetAnimInstanceClass(Anim);
      }
    }
    if (bShowcase) {
      ApplyShowcaseBasePose(false);
    }
    if (OptionalFaceMesh) {
      FaceMeshComp = NewObject<USkeletalMeshComponent>(this);
      if (FaceMeshComp) {
        FaceMeshComp->SetSkeletalMeshAsset(OptionalFaceMesh);
        FaceMeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        FaceMeshComp->bVisibleInRayTracing = false;
        FaceMeshComp->SetupAttachment(GetMesh());
        FaceMeshComp->RegisterComponent();
        FaceMeshComp->SetLeaderPoseComponent(GetMesh());
      }
    }
    ApplyCostumeAppearance();
    ApplyCostumeGear();
    UE_LOG(LogTemp, Log, TEXT("CoH hero: modern body %s"), *Label);
    return true;
  };

  if (Mode.Equals(TEXT("CoHModular"), ESearchCase::IgnoreCase)) {
    FString Body = Cos.CoHBody.ToLower();
    if (Body != TEXT("fem") && Body != TEXT("huge"))
      Body = TEXT("male");

    FString AnchorPath;
    if (const FCoHClassicBodyCatalog *BC =
            R->ClassicCatalog().Bodies.Find(Body)) {
      AnchorPath = BC->AnchorMesh;
    }
    if (AnchorPath.IsEmpty()) {
      AnchorPath =
          Body == TEXT("fem")
              ? TEXT("/Game/CoH/Player/Presets/fem/Model_MsLiberty/"
                     "Model_MsLiberty_ue.Model_MsLiberty_ue")
          : Body == TEXT("huge")
              ? TEXT("/Game/CoH/Player/Presets/huge/Model_Back_Alley_Brawler/"
                     "Model_Back_Alley_Brawler_ue.Model_Back_Alley_Brawler_ue")
              : TEXT("/Game/CoH/Player/Presets/male/Model_Positron/"
                     "Model_Positron_ue.Model_Positron_ue");
    }
    USkeletalMesh *AnchorMesh = LoadObject<USkeletalMesh>(nullptr, *AnchorPath);
    if (!AnchorMesh) {
      FString DummyBody;
      const FString FallbackPreset =
          Body == TEXT("fem")    ? TEXT("Model_MsLiberty")
          : Body == TEXT("huge") ? TEXT("Model_Back_Alley_Brawler")
                                 : TEXT("Model_Positron");
      AnchorMesh = R->PresetMesh(FallbackPreset, DummyBody);
    }
    if (AnchorMesh) {
      BodyPreset = TEXT("CoHModular_") + Body;
      CoHBodyType = Body;
      if (Powers)
        Powers->Body = Body;
      GetMesh()->SetSkeletalMeshAsset(AnchorMesh);
      GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
      GetMesh()->VisibilityBasedAnimTickOption =
          EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
      GetMesh()->SetVisibility(false, false);
      LocomotionAnimClass = UCoHBodyAnim::StaticClass();
      GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
      GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
      SetupBodyAnim();
      if (Progress->Hero.Costume.ClassicParts.IsEmpty()) {
        R->PopulateDefaultClassicCostume(Progress->Hero.Costume, Body);
      }
      RebuildClassicModularParts();
      ApplyCostumeAppearance();
      ApplyCostumeGear();
      UE_LOG(LogTemp, Log, TEXT("CoH hero: modular body %s (%d parts)"), *Body,
             ClassicPartComps.Num());
      return;
    }
  }

  if (Mode.Equals(TEXT("Mutable"), ESearchCase::IgnoreCase)) {
    FString CoPath = Cos.MutableAsset.IsEmpty()
                         ? TEXT("/Game/CoH/HeroCreator/CO_CoHMale")
                         : Cos.MutableAsset;
    UCustomizableObject *CO = LoadObject<UCustomizableObject>(nullptr, *CoPath);
    if (!CO && !CoPath.Equals(TEXT("/Game/CoH/HeroCreator/CO_CoHHero"))) {
      CoPath = TEXT("/Game/CoH/HeroCreator/CO_CoHHero");
      CO = LoadObject<UCustomizableObject>(nullptr, *CoPath);
    }
    if (CO && !CO->IsCompiled()) {
      FCompileParams Params;
      Params.bAsync = false;
      Params.bSkipIfCompiled = true;
      Params.bSkipIfNotOutOfDate = true;
      CO->Compile(Params);
    }
    if (CO && CO->IsCompiled()) {
      USkeletalMesh *RefManny =
          CO->GetComponentCount() > 0
              ? CO->GetSkeletalMeshComponentReferenceSkeletalMesh(
                    CO->GetComponentName(0))
              : nullptr;
      if (!RefManny)
        RefManny = LoadObject<USkeletalMesh>(
            nullptr,
            TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));

      const bool bIsCoHMutable =
          RefManny &&
          RefManny->GetRefSkeleton().FindBoneIndex(TEXT("CHEST")) !=
              INDEX_NONE &&
          RefManny->GetRefSkeleton().FindBoneIndex(TEXT("PELVIS")) !=
              INDEX_NONE;

      const bool bIsMixamoMutable =
          !bIsCoHMutable && RefManny &&
          (RefManny->GetRefSkeleton().FindBoneIndex(TEXT("mixamorig:Hips")) !=
               INDEX_NONE ||
           (RefManny->GetRefSkeleton().FindBoneIndex(TEXT("Hips")) !=
                INDEX_NONE &&
            RefManny->GetRefSkeleton().FindBoneIndex(TEXT("LeftArm")) !=
                INDEX_NONE));

      USkeletalMeshComponent *TargetMutableParent = GetMesh();
      if (bIsCoHMutable) {
        FString Body = TEXT("male");
        if (CoPath.Contains(TEXT("Fem"), ESearchCase::IgnoreCase))
          Body = TEXT("fem");
        else if (CoPath.Contains(TEXT("Huge"), ESearchCase::IgnoreCase))
          Body = TEXT("huge");
        BodyPreset = TEXT("CoHMutable_") + Body;
        CoHBodyType = Body;
        if (Powers)
          Powers->Body = Body;
        GetMesh()->SetSkeletalMeshAsset(RefManny);
        GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
        GetMesh()->VisibilityBasedAnimTickOption =
            EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        GetMesh()->bEnableUpdateRateOptimizations = false;
        GetMesh()->SetVisibility(true, false);
        LocomotionAnimClass = UCoHBodyAnim::StaticClass();
        GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
        GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
        SetupBodyAnim();
        TargetMutableParent = GetMesh();
      } else if (bIsMixamoMutable) {
        USkeletalMesh *MannyDriver = LoadObject<USkeletalMesh>(
            nullptr,
            TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
        if (MannyDriver) {
          BodyPreset = TEXT("Mutable");
          CoHBodyType.Reset();
          if (Powers)
            Powers->Body.Reset();
          GetMesh()->SetSkeletalMeshAsset(MannyDriver);
          GetMesh()->SetRelativeRotation(FRotator(0.f, MeshYaw, 0.f));
          GetMesh()->VisibilityBasedAnimTickOption =
              EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
          GetMesh()->bEnableUpdateRateOptimizations = false;
          GetMesh()->SetVisibility(false, false);
          if (bShowcase) {
            if (UClass *Anim = HeroAnimClass.TryLoadClass<UAnimInstance>())
              LocomotionAnimClass = Anim;
            ApplyShowcaseBasePose(false);
          } else if (UClass *Anim =
                         HeroAnimClass.TryLoadClass<UAnimInstance>()) {
            GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
            GetMesh()->SetAnimInstanceClass(Anim);
            LocomotionAnimClass = Anim;
          }
          CustomRetargetMeshComp = NewObject<USkeletalMeshComponent>(this);
          if (CustomRetargetMeshComp) {
            CustomRetargetMeshComp->SetSkeletalMeshAsset(RefManny);
            CustomRetargetMeshComp->SetCollisionEnabled(
                ECollisionEnabled::NoCollision);
            CustomRetargetMeshComp->bVisibleInRayTracing = false;
            CustomRetargetMeshComp->CastShadow = true;
            CustomRetargetMeshComp->VisibilityBasedAnimTickOption =
                EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            CustomRetargetMeshComp->bEnableUpdateRateOptimizations = false;
            CustomRetargetMeshComp->SetupAttachment(GetMesh());
            CustomRetargetMeshComp->AddTickPrerequisiteComponent(GetMesh());
            CustomRetargetMeshComp->RegisterComponent();
            CustomRetargetMeshComp->SetAnimationMode(
                EAnimationMode::AnimationBlueprint);
            CustomRetargetMeshComp->SetAnimInstanceClass(
                UCoHMixamoRetargetAnim::StaticClass());
            TargetMutableParent = CustomRetargetMeshComp;
          }
        }
      } else {
        ApplyModernUE5Skeleton(RefManny, nullptr, TEXT("Mutable"));
      }

      if (UCustomizableObjectInstance *Inst = CO->CreateInstance()) {
        MutableInst = Inst;
        CoHSyncMutableParams(MutableInst, Cos);
        MutableComp = NewObject<UCustomizableSkeletalComponent>(this);
        if (MutableComp) {
          MutableComp->SetComponentName(CO->GetComponentCount() > 0
                                            ? CO->GetComponentName(0)
                                            : FName(TEXT("Body")));
          MutableComp->SetupAttachment(TargetMutableParent);
          MutableComp->SetCustomizableObjectInstance(MutableInst);
          MutableComp->RegisterComponent();
          MutableComp->UpdateSkeletalMeshAsync(true);
        }
      }
      if (bIsCoHMutable || bIsMixamoMutable) {
        ApplyCostumeAppearance();
        ApplyCostumeGear();
      }
      return;
    }
    UE_LOG(LogTemp, Warning,
           TEXT("CoH hero: Mutable %s is not compiled yet; falling back to "
                "SKM_Manny_Simple"),
           *CoPath);
    USkeletalMesh *FallbackManny = LoadObject<USkeletalMesh>(
        nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
    ApplyModernUE5Skeleton(FallbackManny, nullptr, TEXT("Mutable"));
    return;
  }

  if (Mode.Equals(TEXT("Manny"), ESearchCase::IgnoreCase)) {
    if (ApplyModernUE5Skeleton(
            LoadObject<USkeletalMesh>(
                nullptr,
                TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple")),
            nullptr, TEXT("Manny")))
      return;
  } else if (Mode.Equals(TEXT("Quinn"), ESearchCase::IgnoreCase)) {
    if (ApplyModernUE5Skeleton(
            LoadObject<USkeletalMesh>(
                nullptr,
                TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple")),
            nullptr, TEXT("Quinn")))
      return;
  } else if (Mode.Equals(TEXT("MetaHuman"), ESearchCase::IgnoreCase)) {
    USkeletalMesh *MhBody = nullptr;
    USkeletalMesh *MhFace = nullptr;
    if (!CoHResolveMetaHumanPreset(Cos.FacePreset, MhBody, MhFace)) {
      MhBody = LoadObject<USkeletalMesh>(
          nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
    }
    if (ApplyModernUE5Skeleton(MhBody, MhFace, TEXT("MetaHuman")))
      return;
  } else if (Mode.Equals(TEXT("CustomBody"), ESearchCase::IgnoreCase)) {
    USkeletalMesh *CustomMesh = nullptr;
    FString BodyId = Cos.BodyType;
    if (!BodyId.IsEmpty()) {
      const FString CleanId = FPaths::MakeValidFileName(BodyId);
      const FString AssetPath = FString::Printf(
          TEXT("/Game/CoH/HeroCreator/Bodies/%s.%s"), *CleanId, *CleanId);
      CustomMesh = LoadObject<USkeletalMesh>(nullptr, *AssetPath);
      if (!CustomMesh && !CleanId.StartsWith(TEXT("SKM_"))) {
        const FString PrefPath = FString::Printf(
            TEXT("/Game/CoH/HeroCreator/Bodies/SKM_Body_%s.SKM_Body_%s"),
            *CleanId, *CleanId);
        CustomMesh = LoadObject<USkeletalMesh>(nullptr, *PrefPath);
      }
    }
    if (!CustomMesh) {
      CustomMesh = LoadObject<USkeletalMesh>(
          nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
    }

    const bool bIsNativeMixamo =
        CustomMesh &&
        (CustomMesh->GetRefSkeleton().FindBoneIndex(TEXT("mixamorig:Hips")) !=
             INDEX_NONE ||
         (CustomMesh->GetRefSkeleton().FindBoneIndex(TEXT("Hips")) !=
              INDEX_NONE &&
          CustomMesh->GetRefSkeleton().FindBoneIndex(TEXT("LeftArm")) !=
              INDEX_NONE));
    if (bIsNativeMixamo) {
      // Hidden SKM_Manny_Simple driver plays ABP_Unarmed + all powers/combat;
      // visible CustomRetargetMeshComp keeps 100% native Mixamo skeleton &
      // skinning driven live via UE 5.8 RTG_Manny_to_Mixamo!
      USkeletalMesh *MannyDriver = LoadObject<USkeletalMesh>(
          nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
      if (MannyDriver) {
        BodyPreset = BodyId.IsEmpty() ? TEXT("CustomBody") : BodyId;
        CoHBodyType.Reset();
        if (Powers)
          Powers->Body.Reset();
        GetMesh()->SetSkeletalMeshAsset(MannyDriver);
        GetMesh()->SetRelativeRotation(FRotator(0.f, MeshYaw, 0.f));
        GetMesh()->VisibilityBasedAnimTickOption =
            EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        GetMesh()->bEnableUpdateRateOptimizations = false;
        GetMesh()->SetVisibility(false, false);
        if (bShowcase) {
          if (UClass *Anim = HeroAnimClass.TryLoadClass<UAnimInstance>()) {
            LocomotionAnimClass = Anim;
          }
          ApplyShowcaseBasePose(false);
        } else if (UClass *Anim = HeroAnimClass.TryLoadClass<UAnimInstance>()) {
          GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
          GetMesh()->SetAnimInstanceClass(Anim);
          LocomotionAnimClass = Anim;
        }

        CustomRetargetMeshComp = NewObject<USkeletalMeshComponent>(this);
        if (CustomRetargetMeshComp) {
          CustomRetargetMeshComp->SetSkeletalMeshAsset(CustomMesh);
          CustomRetargetMeshComp->SetCollisionEnabled(
              ECollisionEnabled::NoCollision);
          CustomRetargetMeshComp->bVisibleInRayTracing = false;
          CustomRetargetMeshComp->CastShadow = true;
          CustomRetargetMeshComp->VisibilityBasedAnimTickOption =
              EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
          CustomRetargetMeshComp->bEnableUpdateRateOptimizations = false;
          CustomRetargetMeshComp->SetupAttachment(GetMesh());
          CustomRetargetMeshComp->AddTickPrerequisiteComponent(GetMesh());
          CustomRetargetMeshComp->RegisterComponent();
          CustomRetargetMeshComp->SetAnimationMode(
              EAnimationMode::AnimationBlueprint);
          CustomRetargetMeshComp->SetAnimInstanceClass(
              UCoHMixamoRetargetAnim::StaticClass());
        }
        ApplyCostumeAppearance();
        ApplyCostumeGear();
        UE_LOG(LogTemp, Log, TEXT("CoH hero: native Mixamo retarget body %s"),
               *BodyPreset);
        return;
      }
    }

    if (ApplyModernUE5Skeleton(CustomMesh, nullptr,
                               BodyId.IsEmpty() ? TEXT("CustomBody")
                                                : BodyId)) {
      if (!BodyId.IsEmpty()) {
        const FString CleanId = FPaths::MakeValidFileName(BodyId);
        const FString CustomAbpPath = FString::Printf(
            TEXT("/Game/CoH/HeroCreator/Bodies/ABP_%s.ABP_%s_C"), *CleanId,
            *CleanId);
        if (UClass *CustomAnim =
                FSoftClassPath(CustomAbpPath).TryLoadClass<UAnimInstance>()) {
          LocomotionAnimClass = CustomAnim;
          if (!bShowcase) {
            GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
            GetMesh()->SetAnimInstanceClass(CustomAnim);
          }
        }
      }
      return;
    }
  }

  FString Body;
  const FString Preset = Progress->Hero.Preset.IsEmpty()
                             ? TEXT("Model_Positron")
                             : Progress->Hero.Preset;
  USkeletalMesh *BodyMesh = R->PresetMesh(Preset, Body);
  if (!BodyMesh) {
    UE_LOG(
        LogTemp, Warning,
        TEXT("CoH hero: preset %s is not imported (/Game/CoH/Player/Presets)"),
        *Preset);
    return;
  }
  BodyPreset = Preset;
  CoHBodyType = Body;
  if (Powers)
    Powers->Body = Body;
  GetMesh()->SetVisibility(true, false);
  GetMesh()->SetSkeletalMeshAsset(BodyMesh);
  GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
  LocomotionAnimClass = UCoHBodyAnim::StaticClass();
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
  GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
  SetupBodyAnim();
  ApplyCostumeAppearance();
  ApplyCostumeGear();
  UE_LOG(LogTemp, Log, TEXT("CoH hero: body %s (%s)"), *Preset, *Body);
}

static void CoHApplyClassicPartTransform(USkeletalMeshComponent *Comp,
                                         const FCoHClassicPart &Part) {
  if (!Comp)
    return;
  const float U =
      FMath::Clamp(Part.Scale > 0.01f ? Part.Scale : 1.f, 0.60f, 1.60f);
  const FVector AxisS(
      FMath::Clamp(Part.Scale3D.X > 0.01f ? Part.Scale3D.X : 1.f, 0.55f, 1.65f),
      FMath::Clamp(Part.Scale3D.Y > 0.01f ? Part.Scale3D.Y : 1.f, 0.55f, 1.65f),
      FMath::Clamp(Part.Scale3D.Z > 0.01f ? Part.Scale3D.Z : 1.f, 0.55f,
                   1.65f));
  const FVector S3D = AxisS * U;
  const bool bIdentity = Part.Offset.IsNearlyZero(0.01f) &&
                         Part.Rotation.IsNearlyZero(0.01f) &&
                         S3D.Equals(FVector::OneVector, 0.001f);
  if (bIdentity) {
    Comp->SetRelativeLocationAndRotation(FVector::ZeroVector,
                                         FRotator::ZeroRotator);
    Comp->SetRelativeScale3D(FVector::OneVector);
    return;
  }
  // Pivot scale & rotation around the part mesh's own center (e.g. mask/helmet
  // center rather than the floor), then apply user Offset (X=L/R, Y=Fwd/Back,
  // Z=Up/Down).
  const USkeletalMesh *Mesh = Comp->GetSkeletalMeshAsset();
  const FVector Pivot =
      Mesh ? Mesh->GetImportedBounds().Origin : FVector::ZeroVector;
  const FQuat RotQ = Part.Rotation.Quaternion();
  const FVector RelLoc = (Pivot - RotQ.RotateVector(Pivot * S3D)) + Part.Offset;
  Comp->SetRelativeLocationAndRotation(RelLoc, Part.Rotation);
  Comp->SetRelativeScale3D(S3D);
}

void ACoHHeroCharacter::RebuildClassicModularParts() {
  for (USkeletalMeshComponent *CP : ClassicPartComps) {
    if (CP)
      CP->DestroyComponent();
  }
  ClassicPartComps.Reset();
  ClassicPartSlots.Reset();
  bFullLengthPantsCoverBoots = false;

  const UCoHGameRules *R = UCoHGameRules::Get(this);
  if (!R || !Progress || !Progress->bHasRecord || !GetMesh())
    return;
  const FCoHCostume &Cos = Progress->Hero.Costume;
  if (!Cos.BaseModel.Equals(TEXT("CoHModular"), ESearchCase::IgnoreCase))
    return;

  FString Body = Cos.CoHBody.ToLower();
  if (Body != TEXT("fem") && Body != TEXT("huge"))
    Body = TEXT("male");

  // Detect if equipped Pants extend down below mid-calf (< 28cm from floor,
  // e.g. Baggy Pants, Loose Pants, Jeans) so we automatically hide the covered
  // shin/boot shaft inside the pant legs (ZERO calf/boot clipping through
  // pants!).
  for (const FCoHClassicPart &Part : Cos.ClassicParts) {
    if (!Part.Slot.Equals(TEXT("Pants"), ESearchCase::IgnoreCase) ||
        Part.GeoId.IsEmpty() ||
        Part.GeoId.Equals(TEXT("None"), ESearchCase::IgnoreCase))
      continue;
    const FCoHClassicGeoDef *Geo = nullptr;
    R->FindClassicPattern(Body, Part.Slot, Part.GeoId, Part.PatternId, &Geo);
    if (Geo && !Geo->MeshAsset.IsEmpty()) {
      if (const USkeletalMesh *PM =
              LoadObject<USkeletalMesh>(nullptr, *Geo->MeshAsset)) {
        const FBoxSphereBounds B = PM->GetImportedBounds();
        const float MinZ = B.Origin.Z - B.BoxExtent.Z;
        if (MinZ < 28.f) {
          bFullLengthPantsCoverBoots = true;
        }
      }
    }
  }

  UMaterialInterface *MatOpaque = LoadObject<UMaterialInterface>(
      nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart"));
  UMaterialInterface *MatMasked = LoadObject<UMaterialInterface>(
      nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart_Masked"));
  UTexture2D *WhiteTex = LoadObject<UTexture2D>(
      nullptr, TEXT("/Game/CoH/Costume/Textures/coh_white.coh_white"));
  UTexture2D *FlatNormalTex = LoadObject<UTexture2D>(
      nullptr,
      TEXT("/Game/CoH/Costume/Textures/coh_flat_normal.coh_flat_normal"));
  UTexture2D *DefaultRoughTex = LoadObject<UTexture2D>(
      nullptr,
      TEXT("/Game/CoH/Costume/Textures/coh_default_rough.coh_default_rough"));

  for (const FCoHClassicPart &Part : Cos.ClassicParts) {
    if (Part.GeoId.IsEmpty() ||
        Part.GeoId.Equals(TEXT("None"), ESearchCase::IgnoreCase))
      continue;
    const FCoHClassicGeoDef *Geo = nullptr;
    const FCoHClassicPatternDef *Pat = R->FindClassicPattern(
        Body, Part.Slot, Part.GeoId, Part.PatternId, &Geo);
    if (!Geo || Geo->MeshAsset.IsEmpty())
      continue;

    USkeletalMesh *PartMesh =
        LoadObject<USkeletalMesh>(nullptr, *Geo->MeshAsset);
    if (!PartMesh)
      continue;

    USkeletalMeshComponent *Comp = NewObject<USkeletalMeshComponent>(this);
    if (!Comp)
      continue;
    Comp->SetSkeletalMeshAsset(PartMesh);
    Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Comp->SetGenerateOverlapEvents(false);
    Comp->bVisibleInRayTracing = false;
    Comp->CastShadow = true;
    Comp->bDisableClothSimulation = false;
    Comp->SetupAttachment(GetMesh());
    Comp->RegisterComponent();
    Comp->SetLeaderPoseComponent(GetMesh());
    CoHApplyClassicPartTransform(Comp, Part);
    const bool bForceMaskPart =
        bUsingMaskedBodyForGear ||
        (bFullLengthPantsCoverBoots &&
         Part.Slot.Equals(TEXT("Boots"), ESearchCase::IgnoreCase));
    CoHApplyClassicMaterialParams(Comp, Pat, Part.Color1, Part.Color2,
                                  Cos.SkinTone, MatOpaque, MatMasked, WhiteTex,
                                  FlatNormalTex, DefaultRoughTex,
                                  (float)Cos.SuitFinish, bForceMaskPart);
    ClassicPartComps.Add(Comp);
    ClassicPartSlots.Add(Part.Slot);
  }
}

void ACoHHeroCharacter::ApplyCostumeAppearance() {
  if (!Progress || !Progress->bHasRecord || !GetMesh())
    return;
  const FCoHCostume &Cos = Progress->Hero.Costume;

  if (Cos.BaseModel.Equals(TEXT("CoHModular"), ESearchCase::IgnoreCase)) {
    for (USceneComponent *G : GroomComps) {
      if (G)
        G->DestroyComponent();
    }
    GroomComps.Reset();
    AppliedGroomSignature.Reset();

    const float Height =
        FMath::Clamp(1.f + Cos.ScaleHeight * 0.16f, 0.82f, 1.22f);
    GetMesh()->SetRelativeScale3D(FVector(Height));

    if (UCoHBodyAnim *BA = BodyAnim()) {
      FCoHBodyScales Scales;
      Scales.Physique = Cos.ScalePhysique;
      Scales.Head = Cos.ScaleHead;
      Scales.Shoulders = Cos.ScaleShoulders;
      Scales.Chest = Cos.ScaleChest;
      Scales.Waist = Cos.ScaleWaist;
      Scales.Hips = Cos.ScaleHips;
      Scales.Legs = Cos.ScaleLegs;
      Scales.Arms = Cos.ScaleArms;
      BA->SetBodyScales(Scales);
    }

    const UCoHGameRules *R = UCoHGameRules::Get(this);
    UMaterialInterface *MatOpaque = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart"));
    UMaterialInterface *MatMasked = LoadObject<UMaterialInterface>(
        nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart_Masked"));
    UTexture2D *WhiteTex = LoadObject<UTexture2D>(
        nullptr, TEXT("/Game/CoH/Costume/Textures/coh_white.coh_white"));
    UTexture2D *FlatNormalTex = LoadObject<UTexture2D>(
        nullptr,
        TEXT("/Game/CoH/Costume/Textures/coh_flat_normal.coh_flat_normal"));
    UTexture2D *DefaultRoughTex = LoadObject<UTexture2D>(
        nullptr,
        TEXT("/Game/CoH/Costume/Textures/coh_default_rough.coh_default_rough"));
    FString Body = Cos.CoHBody.ToLower();
    if (Body != TEXT("fem") && Body != TEXT("huge"))
      Body = TEXT("male");

    int32 CompIdx = 0;
    bool bNeedRebuild = false;
    if (R) {
      for (const FCoHClassicPart &Part : Cos.ClassicParts) {
        if (Part.GeoId.IsEmpty() ||
            Part.GeoId.Equals(TEXT("None"), ESearchCase::IgnoreCase))
          continue;
        const FCoHClassicGeoDef *Geo = nullptr;
        const FCoHClassicPatternDef *Pat = R->FindClassicPattern(
            Body, Part.Slot, Part.GeoId, Part.PatternId, &Geo);
        if (!Geo || Geo->MeshAsset.IsEmpty())
          continue;
        if (!ClassicPartComps.IsValidIndex(CompIdx) ||
            !ClassicPartComps[CompIdx]) {
          bNeedRebuild = true;
          break;
        }
        const bool bForceMaskPart =
            bUsingMaskedBodyForGear ||
            (bFullLengthPantsCoverBoots &&
             Part.Slot.Equals(TEXT("Boots"), ESearchCase::IgnoreCase));
        CoHApplyClassicPartTransform(ClassicPartComps[CompIdx], Part);
        CoHApplyClassicMaterialParams(
            ClassicPartComps[CompIdx], Pat, Part.Color1, Part.Color2,
            Cos.SkinTone, MatOpaque, MatMasked, WhiteTex, FlatNormalTex,
            DefaultRoughTex, (float)Cos.SuitFinish, bForceMaskPart);
        ++CompIdx;
      }
      if (CompIdx != ClassicPartComps.Num())
        bNeedRebuild = true;
    }
    if (bNeedRebuild) {
      RebuildClassicModularParts();
    }
    if (GearHideVolumes.Num() > 0 || bFullLengthPantsCoverBoots) {
      UpdateGearHideMasks();
    }
    return;
  }

  const bool bIsCustomBody =
      Cos.BaseModel.Equals(TEXT("CustomBody"), ESearchCase::IgnoreCase);
  const float Height =
      FMath::Clamp(Cos.BodyScale > 0.f ? Cos.BodyScale : 1.f, 0.80f, 1.35f);
  const float Bulk =
      FMath::Clamp(Cos.BodyBulk > 0.f ? Cos.BodyBulk : 1.f, 0.78f, 1.38f);
  // Keep MetaHuman & CustomBody GetMesh() scale strictly uniform so bone
  // transforms and attached gear/grooms never shear!
  GetMesh()->SetRelativeScale3D(
      (FaceMeshComp || bIsCustomBody)
          ? FVector(Height, Height, Height)
          : FVector(Height * Bulk, Height * Bulk, Height));

  if (FaceMeshComp) {
    // Keep FaceMeshComp at exact 1:1 scale so the head/neck collar stays welded
    // to GetMesh() across all Bulk presets
    FaceMeshComp->SetRelativeScale3D(FVector::OneVector);
  }

  // Push live parameters to compiled Mutable instance if active
  if (MutableInst && MutableComp) {
    if (!CoHBodyType.IsEmpty()) {
      const float CoHHeight =
          FMath::Clamp(1.f + Cos.ScaleHeight * 0.16f, 0.82f, 1.22f);
      GetMesh()->SetRelativeScale3D(FVector(CoHHeight));
      if (UCoHBodyAnim *BA = BodyAnim()) {
        FCoHBodyScales Scales;
        Scales.Physique = Cos.ScalePhysique;
        Scales.Head = Cos.ScaleHead;
        Scales.Shoulders = Cos.ScaleShoulders;
        Scales.Chest = Cos.ScaleChest;
        Scales.Waist = Cos.ScaleWaist;
        Scales.Hips = Cos.ScaleHips;
        Scales.Legs = Cos.ScaleLegs;
        Scales.Arms = Cos.ScaleArms;
        BA->SetBodyScales(Scales);
      }
    }
    CoHSyncMutableParams(MutableInst, Cos);
    // Optional full 3D Pants / Leg Geometry overlay for CoH Mutable Heroes (Tight, Basic, Cargo, Baggy Jeans, Skirt, Clockwork)
    if (!CoHBodyType.IsEmpty()) {
      const FString ReqPants = Cos.MutablePantsGeoId.TrimStartAndEnd();
      const bool bWantPants = !ReqPants.IsEmpty() &&
                              !ReqPants.Equals(TEXT("None"), ESearchCase::IgnoreCase) &&
                              !ReqPants.Equals(TEXT("Tights"), ESearchCase::IgnoreCase);
      if (!bWantPants) {
        if (MutablePantsComp) {
          MutablePantsComp->DestroyComponent();
          MutablePantsComp = nullptr;
        }
        AppliedMutablePantsKey.Reset();
      } else if (const UCoHGameRules *Rules = UCoHGameRules::Get(this)) {
        const FCoHClassicGeoDef *PickedGeo = nullptr;
        const FCoHClassicPatternDef *PickedPat =
            Rules->FindClassicPattern(CoHBodyType, TEXT("Pants"), ReqPants, TEXT(""), &PickedGeo);
        if (!PickedGeo) {
          if (const FCoHClassicBodyCatalog *BodyCat =
                  Rules->ClassicCatalog().Bodies.Find(CoHBodyType.ToLower())) {
            for (const FCoHClassicSlotDef &SlotDef : BodyCat->Slots) {
              if (!SlotDef.Name.Equals(TEXT("Pants"), ESearchCase::IgnoreCase))
                continue;
              for (const FCoHClassicGeoDef &G : SlotDef.Geos) {
                if (G.Id.Contains(ReqPants, ESearchCase::IgnoreCase) ||
                    G.Name.Contains(ReqPants, ESearchCase::IgnoreCase)) {
                  PickedGeo = &G;
                  PickedPat = G.Patterns.Num() > 0 ? &G.Patterns[0] : nullptr;
                  break;
                }
              }
              break;
            }
          }
        }
        USkeletalMesh *PantsMesh = (PickedGeo && !PickedGeo->MeshAsset.IsEmpty())
                                       ? LoadObject<USkeletalMesh>(nullptr, *PickedGeo->MeshAsset)
                                       : nullptr;
        if (PantsMesh) {
          const FString PantsKey = CoHBodyType + TEXT("|") + PickedGeo->Id;
          if (!MutablePantsComp) {
            MutablePantsComp = NewObject<USkeletalMeshComponent>(this);
            MutablePantsComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            MutablePantsComp->SetGenerateOverlapEvents(false);
            MutablePantsComp->CastShadow = true;
            MutablePantsComp->bVisibleInRayTracing = false;
            MutablePantsComp->VisibilityBasedAnimTickOption =
                EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            MutablePantsComp->SetupAttachment(GetMesh());
            MutablePantsComp->RegisterComponent();
          }
          if (AppliedMutablePantsKey != PantsKey) {
            MutablePantsComp->SetSkeletalMeshAsset(PantsMesh);
            MutablePantsComp->SetLeaderPoseComponent(GetMesh());
            // Slight 1.2% outward clearance eliminates any z-fighting against Mutable tights
            MutablePantsComp->SetRelativeScale3D(FVector(1.012f, 1.012f, 1.002f));
            AppliedMutablePantsKey = PantsKey;
          }
          MutablePantsComp->SetVisibility(true, false);

          UMaterialInterface *MatOpaque = LoadObject<UMaterialInterface>(
              nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart.M_CoHCostumePart"));
          UMaterialInterface *MatMasked = LoadObject<UMaterialInterface>(
              nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart_Masked.M_CoHCostumePart_Masked"));
          UTexture2D *WhiteTex = LoadObject<UTexture2D>(
              nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
          UTexture2D *FlatNormalTex = LoadObject<UTexture2D>(
              nullptr, TEXT("/Engine/EngineMaterials/FlatNormal.FlatNormal"));
          UTexture2D *DefaultRoughTex = LoadObject<UTexture2D>(
              nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
          CoHApplyClassicMaterialParams(
              MutablePantsComp, PickedPat, Cos.SecondaryColor, Cos.PrimaryColor,
              Cos.SkinTone, MatOpaque, MatMasked, WhiteTex, FlatNormalTex,
              DefaultRoughTex, (float)Cos.SuitFinish, false);

          // Automatically clip painted boots if wearing full-length baggy/jeans/cargo pants
          const bool bBaggyCover =
              PickedGeo->Id.Contains(TEXT("Loose"), ESearchCase::IgnoreCase) ||
              PickedGeo->Id.Contains(TEXT("Baggy"), ESearchCase::IgnoreCase) ||
              PickedGeo->Id.Contains(TEXT("Jeans"), ESearchCase::IgnoreCase);
          if (bBaggyCover && MutableInst->ContainsBoolParameter(TEXT("ClipBoots"))) {
            MutableInst->SetBoolParameterSelectedOption(TEXT("ClipBoots"), true);
          }
        }
      }
    }
    MutableComp->UpdateSkeletalMeshAsync(true);
  } else if (CoHBodyType.IsEmpty()) {
    const bool bIsDefaultSkin =
        Cos.SkinTone.Equals(FLinearColor(0.76f, 0.54f, 0.41f, 1.f), 0.025f);
    const float SkinBlend = bIsDefaultSkin ? 0.f : 0.85f;
    const FLinearColor SkinMult(
        FMath::Clamp(Cos.SkinTone.R / 0.76f, 0.45f, 1.35f),
        FMath::Clamp(Cos.SkinTone.G / 0.54f, 0.42f, 1.35f),
        FMath::Clamp(Cos.SkinTone.B / 0.41f, 0.40f, 1.35f), 1.f);
    // UE 5.8 MetaHuman Face/Body materials drive skin tone via HSV Global
    // parameters (Basecolor Global Hue/Saturation/Value [+ Post])!
    // Leave at natural 0/1/1 when SkinTone is default so every MetaHuman keeps
    // its authentic photo-real ethnicity without darkening!
    const FLinearColor TargetHSV = Cos.SkinTone.LinearRGBToHSV();
    const FLinearColor RefHSV =
        FLinearColor(0.76f, 0.54f, 0.41f, 1.f).LinearRGBToHSV();
    float HueDelta = bIsDefaultSkin ? 0.f : ((TargetHSV.R - RefHSV.R) / 360.f);
    if (HueDelta > 0.5f)
      HueDelta -= 1.f;
    if (HueDelta < -0.5f)
      HueDelta += 1.f;
    const float SatMult =
        bIsDefaultSkin ? 1.f
                       : FMath::Clamp(TargetHSV.G / FMath::Max(0.05f, RefHSV.G),
                                      0.35f, 1.85f);
    const float ValMult =
        bIsDefaultSkin ? 1.f
                       : FMath::Clamp(TargetHSV.B / FMath::Max(0.05f, RefHSV.B),
                                      0.45f, 1.35f);

    auto ApplySkinToneToMID = [&](UMaterialInstanceDynamic *Mid) {
      if (!Mid)
        return;
      FLinearColor DummyVec;
      float DummyScalar = 0.f;
      // 1. UE 5.8 MetaHuman HSV Global Skin parameters (MI_Face_* / MI_Body_*)
      auto TrySetScalar = [&](const TCHAR *PName, float Val) {
        if (Mid->GetScalarParameterValue(FHashedMaterialParameterInfo(PName),
                                         DummyScalar)) {
          Mid->SetScalarParameterValue(PName, Val);
        }
      };
      TrySetScalar(TEXT("Basecolor Global Hue"), HueDelta);
      TrySetScalar(TEXT("Basecolor Global Hue Post"), HueDelta);
      TrySetScalar(TEXT("Basecolor Global Saturation"), SatMult);
      TrySetScalar(TEXT("Basecolor Global Saturation Post"), SatMult);
      TrySetScalar(TEXT("Basecolor Global Value"), ValMult);
      TrySetScalar(TEXT("Basecolor Global Value Post"), ValMult);
      // 2. Legacy / custom skin multiply parameters
      auto TrySetVec = [&](const TCHAR *PName, const FLinearColor &Val) {
        if (Mid->GetVectorParameterValue(FHashedMaterialParameterInfo(PName),
                                         DummyVec)) {
          Mid->SetVectorParameterValue(PName, Val);
        }
      };
      TrySetVec(TEXT("Basecolor Global Multiply"), SkinMult);
      TrySetVec(TEXT("Basecolor Global Multiply Post-Bake"), SkinMult);
      TrySetVec(TEXT("Scatter Color Global Multiply "), SkinMult);
      TrySetVec(TEXT("Scatter Color Global Multiply"), SkinMult);
    };

    // Drive morph targets if present on both Body (GetMesh) and Face/Neck
    // (FaceMeshComp) so the collar seam stays welded
    auto ApplyMorphBoth = [&](FName MName, float W) {
      GetMesh()->SetMorphTarget(MName, W);
      if (FaceMeshComp)
        FaceMeshComp->SetMorphTarget(MName, W);
    };
    GetMesh()->ClearMorphTargets();
    if (FaceMeshComp)
      FaceMeshComp->ClearMorphTargets();
    if (!Cos.HasMorphWeight(TEXT("Muscular"))) {
      ApplyMorphBoth(
          TEXT("Muscular"),
          FMath::Clamp(FMath::Max(Cos.ScalePhysique, (Bulk - 1.f) * 2.5f), 0.f,
                       1.f));
    }
    if (!Cos.HasMorphWeight(TEXT("Colossus"))) {
      ApplyMorphBoth(TEXT("Colossus"),
                     FMath::Clamp((Bulk - 1.12f) / 0.26f, 0.f, 1.f));
    }
    if (!Cos.HasMorphWeight(TEXT("Slim"))) {
      ApplyMorphBoth(TEXT("Slim"),
                     FMath::Clamp((1.f - Bulk) / 0.22f, 0.f, 1.f));
    }
    for (const FCoHMorphWeight &MW : Cos.MorphWeights) {
      if (MW.Name.IsEmpty() || FMath::Abs(MW.Weight) < 0.001f)
        continue;
      ApplyMorphBoth(FName(*MW.Name), FMath::Clamp(MW.Weight, -0.5f, 1.5f));
    }

    auto FindMatTextureByHint =
        [](UMaterialInterface *Mat, std::initializer_list<const TCHAR *> Hints,
           std::initializer_list<const TCHAR *> Avoid) -> UTexture * {
      if (!Mat)
        return nullptr;
      TArray<FMaterialParameterInfo> Infos;
      TArray<FGuid> Ids;
      Mat->GetAllTextureParameterInfo(Infos, Ids);
      for (const TCHAR *Hint : Hints) {
        for (const FMaterialParameterInfo &Info : Infos) {
          const FString PName = Info.Name.ToString();
          if (!PName.Contains(Hint, ESearchCase::IgnoreCase))
            continue;
          bool bSkip = false;
          for (const TCHAR *Bad : Avoid) {
            if (PName.Contains(Bad, ESearchCase::IgnoreCase)) {
              bSkip = true;
              break;
            }
          }
          if (bSkip)
            continue;
          UTexture *Tex = nullptr;
          if (Mat->GetTextureParameterValue(Info, Tex) && Tex)
            return Tex;
        }
      }
      return nullptr;
    };

    static const float FinishMet[] = {0.04f, 0.14f, 0.18f, 0.08f, 0.03f, 0.86f};
    static const float FinishRgh[] = {0.44f, 0.34f, 0.56f, 0.17f, 0.54f, 0.20f};
    const int32 Fin = FMath::Clamp(Cos.SuitFinish, 0, 5);
    const bool bApplySuitShader =
        (Cos.SuitStyle > 0) &&
        (!bIsCustomBody || !Cos.bCustomBodyUseOriginalMats);

    USkeletalMeshComponent *BodyTargetComp =
        CustomRetargetMeshComp ? CustomRetargetMeshComp.Get() : GetMesh();
    if (USkeletalMesh *BodySkel = BodyTargetComp->GetSkeletalMeshAsset()) {
      const TArray<FSkeletalMaterial> &BaseMats = BodySkel->GetMaterials();
      if (bApplySuitShader) {
        if (UMaterialInterface *SuitMat = LoadObject<UMaterialInterface>(
                nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHSuit"))) {
          auto ResolveSlotTextures = [&](UMaterialInterface *MatIfc,
                                         UTexture *&OutNorm,
                                         UTexture *&OutCav) {
            if (!MatIfc)
              return;
            OutNorm = FindMatTextureByHint(
                MatIfc, {TEXT("Normal"), TEXT("Norm")},
                {TEXT("Underwear"), TEXT("Mask"), TEXT("Detail"), TEXT("Micro"),
                 TEXT("WM")});
            if (!OutNorm) {
              TArray<UTexture *> UsedTextures;
              MatIfc->GetUsedTextures(UsedTextures);
              for (UTexture *UT : UsedTextures) {
                if (UTexture2D *T2D = Cast<UTexture2D>(UT)) {
                  const FString TName = T2D->GetName();
                  if (TName.Contains(TEXT("DefaultNormal"),
                                     ESearchCase::IgnoreCase) ||
                      TName.Contains(TEXT("FlatNormal"),
                                     ESearchCase::IgnoreCase) ||
                      TName.Contains(TEXT("flat_normal"),
                                     ESearchCase::IgnoreCase)) {
                    continue;
                  }
                  if (T2D->CompressionSettings == TC_Normalmap ||
                      TName.Contains(TEXT("normal"), ESearchCase::IgnoreCase)) {
                    OutNorm = T2D;
                    break;
                  }
                }
              }
            }
            OutCav = FindMatTextureByHint(MatIfc, {TEXT("Cavity")},
                                          {TEXT("Underwear"), TEXT("Mask")});
          };
          UTexture *FallbackNorm = nullptr;
          UTexture *FallbackCav = nullptr;
          for (const FSkeletalMaterial &BM : BaseMats) {
            UTexture *SN = nullptr, *SC = nullptr;
            ResolveSlotTextures(BM.MaterialInterface, SN, SC);
            if (!FallbackNorm && SN)
              FallbackNorm = SN;
            if (!FallbackCav && SC)
              FallbackCav = SC;
          }

          const float MorphMuscle =
              FMath::Max3(Cos.GetMorphWeight(TEXT("Muscular")),
                          Cos.GetMorphWeight(TEXT("Colossus")),
                          Cos.GetMorphWeight(TEXT("Athletic_Tone")));
          const float MuscleDepth = FMath::Clamp(
              0.65f + FMath::Max(Cos.ScalePhysique, MorphMuscle) * 0.60f, 0.25f,
              1.45f);
          float BodyNeckZ = 149.f;
          int32 NeckBoneIdx =
              BodySkel->GetRefSkeleton().FindBoneIndex(TEXT("Neck"));
          if (NeckBoneIdx == INDEX_NONE)
            NeckBoneIdx =
                BodySkel->GetRefSkeleton().FindBoneIndex(TEXT("neck_01"));
          if (NeckBoneIdx != INDEX_NONE) {
            const float RefNeckZ =
                (float)CoHRefBoneCS(BodySkel, NeckBoneIdx).GetLocation().Z;
            if (RefNeckZ > 80.f && RefNeckZ < 240.f)
              BodyNeckZ = RefNeckZ;
          }
          for (int32 i = 0; i < BaseMats.Num(); ++i) {
            if (UMaterialInstanceDynamic *Mid =
                    BodyTargetComp->CreateDynamicMaterialInstance(i, SuitMat)) {
              UTexture *SlotNorm = nullptr;
              UTexture *SlotCav = nullptr;
              ResolveSlotTextures(BaseMats[i].MaterialInterface, SlotNorm,
                                  SlotCav);
              if (!SlotNorm)
                SlotNorm = FallbackNorm;
              if (!SlotCav)
                SlotCav = FallbackCav;
              Mid->SetVectorParameterValue(TEXT("PrimaryColor"),
                                           Cos.PrimaryColor);
              Mid->SetVectorParameterValue(TEXT("SecondaryColor"),
                                           Cos.SecondaryColor);
              Mid->SetVectorParameterValue(TEXT("AccentColor"),
                                           Cos.AccentColor);
              Mid->SetVectorParameterValue(TEXT("SkinColor"), Cos.SkinTone);
              Mid->SetScalarParameterValue(TEXT("SuitPattern"),
                                           (float)Cos.SuitStyle);
              Mid->SetScalarParameterValue(TEXT("FinishType"), (float)Fin);
              Mid->SetScalarParameterValue(TEXT("BareArms"),
                                           Cos.bBareArms ? 1.f : 0.f);
              Mid->SetScalarParameterValue(TEXT("IsSeparateFace"),
                                           FaceMeshComp ? 1.f : 0.f);
              Mid->SetScalarParameterValue(TEXT("FrontSign"), 1.f);
              bool bHas3DBootsM = false, bHas3DBracersM = false;
              for (const FCoHGearSlot &G : Cos.Gear) {
                if (G.Id.IsEmpty() && G.CustomFile.IsEmpty())
                  continue;
                if (G.Slot.Equals(TEXT("boots"), ESearchCase::IgnoreCase))
                  bHas3DBootsM = true;
                else if (G.Slot.Equals(TEXT("forearms"),
                                       ESearchCase::IgnoreCase))
                  bHas3DBracersM = true;
              }
              Mid->SetScalarParameterValue(
                  TEXT("SuitBoots"),
                  (Cos.bSuitBoots && !bHas3DBootsM) ? 1.f : 0.f);
              Mid->SetScalarParameterValue(
                  TEXT("SuitGloves"),
                  (Cos.bSuitGloves && !bHas3DBracersM) ? 1.f : 0.f);
              Mid->SetScalarParameterValue(TEXT("Metallic"), FinishMet[Fin]);
              Mid->SetScalarParameterValue(TEXT("Roughness"), FinishRgh[Fin]);
              Mid->SetScalarParameterValue(TEXT("EmissiveStrength"),
                                           FMath::Max(0.f, Cos.SuitGlow));
              Mid->SetScalarParameterValue(TEXT("MuscleDepth"), MuscleDepth);
              Mid->SetScalarParameterValue(TEXT("NeckZ"), BodyNeckZ);
              if (SlotNorm)
                Mid->SetTextureParameterValue(TEXT("BodyNormalTex"), SlotNorm);
              if (SlotCav)
                Mid->SetTextureParameterValue(TEXT("BodyCavityTex"), SlotCav);
            }
          }
        }
      } else {
        for (int32 i = 0; i < BaseMats.Num(); ++i) {
          if (!BaseMats[i].MaterialInterface)
            continue;
          if (bIsCustomBody) {
            BodyTargetComp->SetMaterial(i, BaseMats[i].MaterialInterface);
          } else if (UMaterialInstanceDynamic *Mid =
                         BodyTargetComp->CreateDynamicMaterialInstance(
                             i, BaseMats[i].MaterialInterface)) {
            if (FaceMeshComp)
              ApplySkinToneToMID(Mid);
          }
        }
      }
    }

    // MetaHuman Face skin tone + seamless superhero Collar/Turtleneck/Mask
    // overlay + eye iris / hero glow
    if (FaceMeshComp && FaceMeshComp->GetSkeletalMeshAsset()) {
      USkeletalMesh *FaceSkel = FaceMeshComp->GetSkeletalMeshAsset();
      UMaterialInterface *GlowEyeMat =
          Cos.EyeGlow > 0.2f
              ? LoadObject<UMaterialInterface>(
                    nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHEye"))
              : nullptr;
      UMaterialInterface *FaceSuitMat =
          (Cos.SuitStyle > 0 && Cos.CollarMaskMode > 0)
              ? LoadObject<UMaterialInterface>(
                    nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHFaceSuit"))
              : nullptr;
      const int32 HeadBoneIdx =
          FaceSkel->GetRefSkeleton().FindBoneIndex(TEXT("head"));
      const float HeadBoneZ =
          HeadBoneIdx != INDEX_NONE
              ? (float)CoHRefBoneCS(FaceSkel, HeadBoneIdx).GetLocation().Z
              : 158.2f;
      const TArray<FSkeletalMaterial> &FaceMats = FaceSkel->GetMaterials();
      for (int32 i = 0; i < FaceMats.Num(); ++i) {
        const FString Slot = FaceMats[i].MaterialSlotName.ToString();
        UMaterialInterface *Orig = FaceMats[i].MaterialInterface;
        if (!Orig)
          continue;
        if (Slot.Contains(TEXT("head"), ESearchCase::IgnoreCase)) {
          if (FaceSuitMat) {
            if (UMaterialInstanceDynamic *Mid =
                    FaceMeshComp->CreateDynamicMaterialInstance(i,
                                                                FaceSuitMat)) {
              UTexture *FBase = FindMatTextureByHint(
                  Orig,
                  {TEXT("Basecolor"), TEXT("Head_albedo"), TEXT("Color_MAIN"),
                   TEXT("Albedo")},
                  {TEXT("Mask"), TEXT("Underwear"), TEXT("Cavity"),
                   TEXT("Normal"), TEXT("WM"), TEXT("CM"), TEXT("Chest"),
                   TEXT("Delta"), TEXT("Animated")});
              UTexture *FNorm = FindMatTextureByHint(
                  Orig, {TEXT("Normal_MAIN"), TEXT("Normal")},
                  {TEXT("WM"), TEXT("Underwear"), TEXT("Mask"), TEXT("Micro"),
                   TEXT("Detail")});
              UTexture *FCav = FindMatTextureByHint(
                  Orig, {TEXT("Cavity")}, {TEXT("Underwear"), TEXT("Mask")});
              Mid->SetVectorParameterValue(TEXT("PrimaryColor"),
                                           Cos.PrimaryColor);
              Mid->SetVectorParameterValue(TEXT("SecondaryColor"),
                                           Cos.SecondaryColor);
              Mid->SetVectorParameterValue(TEXT("AccentColor"),
                                           Cos.AccentColor);
              Mid->SetVectorParameterValue(TEXT("SkinToneTarget"),
                                           Cos.SkinTone);
              Mid->SetScalarParameterValue(TEXT("SkinBlend"), SkinBlend);
              Mid->SetScalarParameterValue(TEXT("SuitPattern"),
                                           (float)Cos.SuitStyle);
              Mid->SetScalarParameterValue(TEXT("FinishType"), (float)Fin);
              Mid->SetScalarParameterValue(
                  TEXT("CollarMaskMode"),
                  (float)FMath::Clamp(Cos.CollarMaskMode, 0, 4));
              Mid->SetScalarParameterValue(TEXT("HeadZ"), HeadBoneZ);
              Mid->SetScalarParameterValue(TEXT("Metallic"), FinishMet[Fin]);
              Mid->SetScalarParameterValue(TEXT("Roughness"), FinishRgh[Fin]);
              Mid->SetScalarParameterValue(TEXT("EmissiveStrength"),
                                           FMath::Max(0.f, Cos.SuitGlow));
              if (FBase)
                Mid->SetTextureParameterValue(TEXT("FaceBaseTex"), FBase);
              if (FNorm)
                Mid->SetTextureParameterValue(TEXT("FaceNormalTex"), FNorm);
              if (FCav)
                Mid->SetTextureParameterValue(TEXT("FaceCavityTex"), FCav);
            }
          } else if (UMaterialInstanceDynamic *Mid =
                         FaceMeshComp->CreateDynamicMaterialInstance(i, Orig)) {
            ApplySkinToneToMID(Mid);
          }
        } else if (Slot.Contains(TEXT("eyeLeft"), ESearchCase::IgnoreCase) ||
                   Slot.Contains(TEXT("eyeRight"), ESearchCase::IgnoreCase)) {
          if (GlowEyeMat) {
            if (UMaterialInstanceDynamic *Mid =
                    FaceMeshComp->CreateDynamicMaterialInstance(i,
                                                                GlowEyeMat)) {
              Mid->SetVectorParameterValue(TEXT("EyeColor"), Cos.EyeColor);
              Mid->SetScalarParameterValue(TEXT("EyeGlow"), Cos.EyeGlow);
            }
          } else if (UMaterialInstanceDynamic *Mid =
                         FaceMeshComp->CreateDynamicMaterialInstance(i, Orig)) {
            FLinearColor Dummy;
            if (Mid->GetVectorParameterValue(
                    FHashedMaterialParameterInfo(TEXT("Iris Color Multiply")),
                    Dummy)) {
              Mid->SetVectorParameterValue(TEXT("Iris Color Multiply"),
                                           Cos.EyeColor * 1.4f);
            }
          }
        }
      }
    }
  }

  // Hair / Beard / Eyebrow grooms (MetaHuman only — skip on CustomBody!)
  const bool bHasFace = FaceMeshComp != nullptr;
  USkeletalMeshComponent *HeadSkelComp =
      bHasFace ? FaceMeshComp.Get() : GetMesh();
  if (!bIsCustomBody && CoHBodyType.IsEmpty() && HeadSkelComp &&
      (bHasFace || HeadSkelComp->GetBoneIndex(TEXT("head")) != INDEX_NONE)) {
    const FString NewGroomSig =
        FString::Printf(TEXT("%p|%s|%s|%s|%.3f,%.3f,%.3f"), HeadSkelComp,
                        *Cos.HairAsset, *Cos.BeardAsset, *Cos.EyebrowAsset,
                        Cos.HairColor.R, Cos.HairColor.G, Cos.HairColor.B);
    if (!NewGroomSig.Equals(AppliedGroomSignature)) {
      for (USceneComponent *G : GroomComps) {
        if (G)
          G->DestroyComponent();
      }
      GroomComps.Reset();
      AppliedGroomSignature = NewGroomSig;
      if (UGroomComponent *Hair = CoHAttachGroomSlot(
              this, HeadSkelComp, TEXT("Hair"), Cos.HairAsset, Cos.HairColor,
              Cos.HairOffset, Cos.HairScale)) {
        GroomComps.Add(Hair);
      }
      if (UGroomComponent *Beard =
              CoHAttachGroomSlot(this, HeadSkelComp, TEXT("Beards"),
                                 Cos.BeardAsset, Cos.HairColor)) {
        GroomComps.Add(Beard);
      }
      if (!Cos.EyebrowAsset.IsEmpty()) {
        if (UGroomComponent *BrowsComp =
                CoHAttachGroomSlot(this, HeadSkelComp, TEXT("Eyebrows"),
                                   Cos.EyebrowAsset, Cos.HairColor)) {
          GroomComps.Add(BrowsComp);
        }
      }
    } else if (!Cos.HairAsset.IsEmpty() && GroomComps.Num() > 0 &&
               GroomComps[0]) {
      if (HeadSkelComp->GetBoneIndex(TEXT("head")) != INDEX_NONE) {
        GroomComps[0]->SetRelativeTransform(CoHComputeGroomHeadRelTransform(
            HeadSkelComp, TEXT("Hair"), Cos.HairAsset, Cos.HairOffset,
            Cos.HairScale));
      }
    }
  } else {
    for (USceneComponent *G : GroomComps) {
      if (G)
        G->DestroyComponent();
    }
    GroomComps.Reset();
    AppliedGroomSignature.Reset();
  }
}

void ACoHHeroCharacter::ApplyCostumeGear() {
  for (UMeshComponent *C : GearComps) {
    if (C)
      C->DestroyComponent();
  }
  GearComps.Reset();
  GearHideVolumes.Reset();
  ShieldGearComp = nullptr;
  WeaponGearComps.Reset();
  bShieldOnRightArm = false;

  USkeletalMeshComponent *GearHostComp =
      CustomRetargetMeshComp ? CustomRetargetMeshComp.Get() : GetMesh();
  const USkeletalMesh *SkelMesh =
      GearHostComp ? GearHostComp->GetSkeletalMeshAsset() : nullptr;
  if (!Progress || !Progress->bHasRecord || !SkelMesh)
    return;
  const FCoHCostume &Cos = Progress->Hero.Costume;
  if (!Cos.bEnabled && Cos.Gear.Num() == 0) {
    GetMesh()->SetRelativeScale3D(FVector(1.f));
    return;
  }

  if (Cos.BaseModel.Equals(TEXT("CoHModular"), ESearchCase::IgnoreCase) ||
      !CoHBodyType.IsEmpty()) {
    const float Height =
        FMath::Clamp(1.f + Cos.ScaleHeight * 0.16f, 0.82f, 1.22f);
    GetMesh()->SetRelativeScale3D(FVector(Height));
  } else {
    const bool bUniformBody =
        FaceMeshComp != nullptr ||
        Cos.BaseModel.Equals(TEXT("CustomBody"), ESearchCase::IgnoreCase);
    const float BodyScale =
        FMath::Clamp(Cos.BodyScale > 0.f ? Cos.BodyScale : 1.f, 0.80f, 1.35f);
    const float BodyBulk =
        FMath::Clamp(Cos.BodyBulk > 0.f ? Cos.BodyBulk : 1.f, 0.78f, 1.38f);
    GetMesh()->SetRelativeScale3D(
        bUniformBody
            ? FVector(BodyScale)
            : FVector(BodyScale * BodyBulk, BodyScale * BodyBulk, BodyScale));
  }

  // CoH rest bones face -Y (so SM_Gear +Y forward rotates by 180 yaw);
  // UE5/MetaHuman rest meshes face +Y (0 yaw). NOTE: FName is case-insensitive,
  // so "HEAD" matches UE5's "head" — check CoHBodyType instead.
  const bool bIsCoHSkeleton = !CoHBodyType.IsEmpty();
  const float MeshFwdYaw = bIsCoHSkeleton ? 180.f : 0.f;
  const FQuat MeshFwdQuat = FRotator(0.f, MeshFwdYaw, 0.f).Quaternion();

  // Auto-scale gear cleanly for shorter/slender skeletons (e.g. Female 170cm vs
  // Male 182cm)
  float BodyGearFitScale = 1.f;
  {
    const FName HeadBone = CoHResolveGearBone(GearHostComp, TEXT("HEAD"));
    const int32 HeadIdx = GearHostComp->GetBoneIndex(HeadBone);
    if (HeadIdx != INDEX_NONE) {
      const float HeadZ = CoHRefBoneCS(SkelMesh, HeadIdx).GetLocation().Z;
      if (HeadZ > 80.f) {
        BodyGearFitScale = FMath::Clamp(HeadZ / 160.f, 0.84f, 1.12f);
      }
    }
  }

  UMaterialInterface *BaseMat = LoadObject<UMaterialInterface>(
      nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHGear"));
  UMaterialInterface *TexMat = LoadObject<UMaterialInterface>(
      nullptr, TEXT("/Game/CoH/Costume/M_CoHCostumePart"));
  UTexture2D *WhiteTex = LoadObject<UTexture2D>(
      nullptr, TEXT("/Game/CoH/Costume/Textures/coh_white.coh_white"));
  UTexture2D *FlatNormTex = LoadObject<UTexture2D>(
      nullptr,
      TEXT("/Game/CoH/Costume/Textures/coh_flat_normal.coh_flat_normal"));
  UTexture2D *DefRoughTex = LoadObject<UTexture2D>(
      nullptr,
      TEXT("/Game/CoH/Costume/Textures/coh_default_rough.coh_default_rough"));

  for (const FCoHGearSlot &S : Cos.Gear) {
    if (S.Id.IsEmpty() && S.CustomFile.IsEmpty())
      continue;

    const FString CustomFile =
        !S.CustomFile.IsEmpty()
            ? S.CustomFile
            : (S.Id.StartsWith(TEXT("custom:"), ESearchCase::IgnoreCase)
                   ? S.Id.Mid(7)
                   : FString());
    const bool bIsRuntimeCustom = !CustomFile.IsEmpty();

    FString EffectiveBone = S.Bone;
    const FString SafeId = FPaths::MakeValidFileName(S.Id);
    const bool bIsShieldGear =
        SafeId.Contains(TEXT("shield"), ESearchCase::IgnoreCase) &&
        !SafeId.Contains(TEXT("chest_shield"), ESearchCase::IgnoreCase);
    if (bIsShieldGear) {
      // Strap shields cleanly onto the Forearm (not wrist/hand) so wrist twists
      // never swing the shield rim into the torso!
      if (EffectiveBone.Equals(TEXT("HANDR"), ESearchCase::IgnoreCase) ||
          EffectiveBone.Equals(TEXT("RWRIST"), ESearchCase::IgnoreCase) ||
          EffectiveBone.Equals(TEXT("RightHand"), ESearchCase::IgnoreCase) ||
          EffectiveBone.Equals(TEXT("LARMR"), ESearchCase::IgnoreCase)) {
        EffectiveBone = TEXT("LARMR");
      } else {
        EffectiveBone = TEXT("LARML");
      }
    }
    const bool bFullBoot =
        !bIsRuntimeCustom &&
        (SafeId.Contains(TEXT("boot_combat"), ESearchCase::IgnoreCase) ||
         SafeId.Contains(TEXT("tripo_boots"), ESearchCase::IgnoreCase) ||
         SafeId.Contains(TEXT("boot_tripo"), ESearchCase::IgnoreCase) ||
         SafeId.Contains(TEXT("boot_trellis"), ESearchCase::IgnoreCase));
    if (bFullBoot) {
      if (EffectiveBone.Equals(TEXT("CALFL"), ESearchCase::IgnoreCase))
        EffectiveBone = TEXT("FOOTL");
      else if (EffectiveBone.Equals(TEXT("CALFR"), ESearchCase::IgnoreCase))
        EffectiveBone = TEXT("FOOTR");
    }
    const bool bIsShoulderSlot =
        S.Slot.Equals(TEXT("shoulders"), ESearchCase::IgnoreCase) ||
        EffectiveBone.Equals(TEXT("UARML"), ESearchCase::IgnoreCase) ||
        EffectiveBone.Equals(TEXT("UARMR"), ESearchCase::IgnoreCase);
    const bool bIsLeftShldBone =
        EffectiveBone.Equals(TEXT("UARML"), ESearchCase::IgnoreCase);

    FName BoneName = CoHResolveGearBone(GearHostComp, EffectiveBone);
    int32 BoneIdx = GearHostComp->GetBoneIndex(BoneName);
    FTransform BoneRefCS = CoHRefBoneCS(SkelMesh, BoneIdx);
    FVector ClavToUarmCS = FVector::ZeroVector;
    // Re-parent shoulder pads to the clavicle/shoulder-pad bone (SPADL/SPADR on
    // CoH, clavicle_l/r on MetaHuman, LeftShoulder/RightShoulder on Mixamo) so
    // pauldrons stay upright and symmetric when arms raise in combat stances!
    if (bIsShoulderSlot) {
      static const TCHAR *LeftClavCands[] = {TEXT("SPADL"),
                                             TEXT("COL_L"),
                                             TEXT("clavicle_l"),
                                             TEXT("LeftShoulder"),
                                             TEXT("mixamorig:LeftShoulder"),
                                             TEXT("mixamorig_LeftShoulder")};
      static const TCHAR *RightClavCands[] = {TEXT("SPADR"),
                                              TEXT("COL_R"),
                                              TEXT("clavicle_r"),
                                              TEXT("RightShoulder"),
                                              TEXT("mixamorig:RightShoulder"),
                                              TEXT("mixamorig_RightShoulder")};
      const TCHAR *const *Cands =
          bIsLeftShldBone ? LeftClavCands : RightClavCands;
      for (int32 ci = 0; ci < 6; ++ci) {
        const FName CandName(Cands[ci]);
        const int32 CandIdx = GearHostComp->GetBoneIndex(CandName);
        if (CandIdx != INDEX_NONE) {
          const FTransform ClavRefCS = CoHRefBoneCS(SkelMesh, CandIdx);
          if (BoneIdx != INDEX_NONE) {
            ClavToUarmCS = BoneRefCS.GetLocation() - ClavRefCS.GetLocation();
          }
          BoneName = CandName;
          BoneIdx = CandIdx;
          BoneRefCS = ClavRefCS;
          break;
        }
      }
    }
    const FQuat InvBoneRefRot = BoneRefCS.GetRotation().Inverse();

    // Pre-compute automatic surface seating offset/scale/yaw BEFORE mesh
    // creation so Live Auto-Conform knows the gear's exact target transform!
    FVector ExtraGearOffset = FVector::ZeroVector;
    FVector ExtraGearScale = FVector::OneVector;
    float ExtraGearYaw = 0.f;
    FQuat ForearmAlignQuat = FQuat::Identity;
    FVector ForearmMidCS = FVector::ZeroVector;
    const FString LowIdFit = SafeId.ToLower();
    const bool bIsGeneratedGear =
        !bIsRuntimeCustom &&
        (LowIdFit.Contains(TEXT("tripo")) ||
         LowIdFit.Contains(TEXT("trellis")) || LowIdFit.Contains(TEXT("hi3d")));
    const bool bIsHuge =
        bIsCoHSkeleton &&
        CoHBodyType.Equals(TEXT("huge"), ESearchCase::IgnoreCase);
    const bool bIsFem =
        bIsCoHSkeleton &&
        CoHBodyType.Equals(TEXT("fem"), ESearchCase::IgnoreCase);

    if (bFullBoot) {
      const bool bIsLeftFoot =
          EffectiveBone.Equals(TEXT("FOOTL"), ESearchCase::IgnoreCase);
      // All 10 normalized full boots (Tripo, Trellis, Combat) share one exact
      // convention: toe along +Y (UE5), ankle/shin shaft dead-center on (0,0),
      // sole grounded at local Z = -8.5 cm. Derive exact scale & floor
      // grounding directly from the hero's real ref-pose Calf->Foot bone
      // geometry!
      const FName CalfBone = CoHResolveGearBone(
          GearHostComp, bIsLeftFoot ? TEXT("CALFL") : TEXT("CALFR"));
      const int32 CalfIdx = GearHostComp->GetBoneIndex(CalfBone);
      const float FootZ =
          (BoneIdx != INDEX_NONE) ? (float)BoneRefCS.GetLocation().Z : 9.0f;
      float ShinLen = 42.f;
      if (CalfIdx != INDEX_NONE && BoneIdx != INDEX_NONE) {
        ShinLen = FMath::Clamp(
            (float)(CoHRefBoneCS(SkelMesh, CalfIdx).GetLocation().Z - FootZ),
            28.f, 62.f);
      }
      const float HeightFit = FMath::Clamp(ShinLen / 42.f, 0.85f, 1.32f);
      const float BulkFit = bIsHuge ? 1.36f : (bIsFem ? 0.90f : 1.04f);
      // Avoid double-scaling with BodyGearFitScale (already applied in
      // FinalGearScale)
      const float InvBodyFit = 1.f / FMath::Max(0.5f, BodyGearFitScale);
      const float SX = BulkFit * InvBodyFit;
      const float SY = FMath::Lerp(BulkFit, HeightFit, 0.45f) * InvBodyFit;
      const float SZ = HeightFit * InvBodyFit;
      ExtraGearScale = FVector(SX, SY, SZ);

      // Exact sole-to-floor grounding: local sole (-8.5 cm * SZ *
      // BodyGearFitScale) sits flush on Z = 0 regardless of
      // Female/Male/Huge/CustomBody ankle height!
      const float EffectiveSoleDrop = 8.5f * HeightFit;
      const float GroundOffsetZ =
          FMath::Clamp(EffectiveSoleDrop - FootZ, -6.5f, 4.5f);
      ExtraGearOffset = FVector(0.f, 0.f, GroundOffsetZ);

      if (!bIsLeftFoot && (LowIdFit.Contains(TEXT("tripo")) ||
                           LowIdFit.Contains(TEXT("trellis")) ||
                           LowIdFit.Contains(TEXT("boot_combat")))) {
        ExtraGearScale.X *= -1.f;
      }
    } else if (bIsGeneratedGear) {
      const float BodyOffMul = bIsHuge ? 1.30f : (bIsFem ? 0.92f : 1.0f);
      const float BodyScMul = bIsHuge ? 1.24f : (bIsFem ? 0.94f : 1.0f);
      if (S.Slot.Equals(TEXT("head"), ESearchCase::IgnoreCase) ||
          EffectiveBone.Equals(TEXT("HEAD"), ESearchCase::IgnoreCase)) {
        const bool bPreFittedHead =
            LowIdFit.Contains(TEXT("oni_mask")) ||
            LowIdFit.Contains(TEXT("steampunk_goggles")) ||
            LowIdFit.Contains(TEXT("samurai_kabuto")) ||
            LowIdFit.Contains(TEXT("paladin_greathelm")) ||
            LowIdFit.Contains(TEXT("power_mech")) ||
            LowIdFit.Contains(TEXT("valkyrie_crest")) ||
            LowIdFit.Contains(TEXT("speedster_cowl")) ||
            LowIdFit.Contains(TEXT("plague_mask")) ||
            LowIdFit.Contains(TEXT("demon_horns")) ||
            LowIdFit.Contains(TEXT("cyber_rebreather"));
        const bool bFrontFaceGear = LowIdFit.Contains(TEXT("visor")) ||
                                    LowIdFit.Contains(TEXT("goggles")) ||
                                    LowIdFit.Contains(TEXT("domino")) ||
                                    LowIdFit.Contains(TEXT("phantom"));
        const bool bIsHood = LowIdFit.Contains(TEXT("hood"));
        if (bPreFittedHead) {
          ExtraGearOffset = (bIsCoHSkeleton ? FVector(0.f, 0.5f, 0.0f)
                                            : FVector(0.f, 2.2f, 1.0f)) *
                            BodyOffMul;
          ExtraGearScale = FVector(1.02f) * BodyScMul;
        } else if (bFrontFaceGear) {
          ExtraGearOffset = FVector(0.f, 4.2f, 1.8f) * BodyOffMul;
          ExtraGearScale = FVector(1.04f) * BodyScMul;
        } else if (bIsHood) {
          ExtraGearOffset = FVector(0.f, 2.5f, 1.5f) * BodyOffMul;
          ExtraGearScale = FVector(1.04f) * BodyScMul;
        } else {
          ExtraGearOffset = FVector(0.f, 3.2f, 1.5f) * BodyOffMul;
          ExtraGearScale = FVector(1.05f) * BodyScMul;
        }
      } else if (bIsShoulderSlot) {
        const float SideSign = bIsLeftShldBone ? -1.f : 1.f;
        ExtraGearOffset = FVector(SideSign * 4.5f, 2.5f, 4.5f) * BodyOffMul;
        ExtraGearScale = FVector(1.10f) * BodyScMul;
        if (LowIdFit.Contains(TEXT("tripo"))) {
          ExtraGearYaw = bIsLeftShldBone ? 90.f : -90.f;
          if (!bIsLeftShldBone) {
            ExtraGearScale.X *= -1.f;
          }
        }
      } else if ((S.Slot.Equals(TEXT("forearms"), ESearchCase::IgnoreCase) ||
                  EffectiveBone.Equals(TEXT("LARML"),
                                       ESearchCase::IgnoreCase) ||
                  EffectiveBone.Equals(TEXT("LARMR"),
                                       ESearchCase::IgnoreCase)) &&
                 !bIsShieldGear) {
        const bool bIsRightArm =
            EffectiveBone.Equals(TEXT("LARMR"), ESearchCase::IgnoreCase);
        const FName HandBone = CoHResolveGearBone(
            GearHostComp, bIsRightArm ? TEXT("RWRIST") : TEXT("LWRIST"));
        const int32 HandIdx = GearHostComp->GetBoneIndex(HandBone);
        if (HandIdx != INDEX_NONE && BoneIdx != INDEX_NONE) {
          const FVector ElbowToWrist =
              CoHRefBoneCS(SkelMesh, HandIdx).GetLocation() -
              BoneRefCS.GetLocation();
          const float ArmLen = ElbowToWrist.Size();
          if (ArmLen > 5.f) {
            const FVector ArmDir = ElbowToWrist / ArmLen;
            // Orthonormal frame: local +Z points wrist->elbow (-ArmDir),
            // local +Y faces hero forward (+Y in MeshFwdQuat space),
            // and mirroring Scale.X on RightArm keeps dorsal/ventral 100%
            // symmetric!
            const FVector FwdDir =
                MeshFwdQuat.RotateVector(FVector(0.f, 1.f, 0.f));
            ForearmAlignQuat =
                FRotationMatrix::MakeFromZY(-ArmDir, FwdDir).ToQuat();
            ForearmMidCS = ElbowToWrist * 0.54f;
            const float LenScale = FMath::Clamp(ArmLen / 24.f, 0.85f, 1.25f) /
                                   FMath::Max(0.5f, BodyGearFitScale);
            const float RadScale =
                (bIsHuge ? 1.28f : (bIsFem ? 0.88f : 1.02f)) /
                FMath::Max(0.5f, BodyGearFitScale);
            ExtraGearScale = FVector(RadScale, RadScale, LenScale);
          }
        }
        if (bIsRightArm && (LowIdFit.Contains(TEXT("tripo")) ||
                            LowIdFit.Contains(TEXT("trellis")))) {
          ExtraGearScale.X *= -1.f;
        }
      } else if (S.Slot.Equals(TEXT("chest"), ESearchCase::IgnoreCase)) {
        const bool bPreFittedChest =
            LowIdFit.Contains(TEXT("arcane_cuirass")) ||
            LowIdFit.Contains(TEXT("mech_reactor")) ||
            LowIdFit.Contains(TEXT("tactical_vest")) ||
            LowIdFit.Contains(TEXT("gothic_collar")) ||
            LowIdFit.Contains(TEXT("brute_harness"));
        ExtraGearOffset =
            (bPreFittedChest ? (bIsCoHSkeleton ? FVector(0.f, 0.8f, 0.0f)
                                               : FVector(0.f, 2.2f, 0.8f))
                             : FVector(0.f, 2.8f, 1.0f)) *
            BodyOffMul;
        ExtraGearScale = (bPreFittedChest ? FVector(1.02f, 1.03f, 1.02f)
                                          : FVector(1.06f, 1.10f, 1.04f)) *
                         BodyScMul;
      } else if (S.Slot.Equals(TEXT("belt"), ESearchCase::IgnoreCase) ||
                 EffectiveBone.Equals(TEXT("WAIST"), ESearchCase::IgnoreCase)) {
        ExtraGearOffset = FVector(0.f, 2.5f, 0.0f) * BodyOffMul;
        ExtraGearScale = FVector(1.06f, 1.12f, 1.05f) * BodyScMul;
      } else if (S.Slot.Equals(TEXT("back"), ESearchCase::IgnoreCase)) {
        const bool bHoodedCape = LowIdFit.Contains(TEXT("hood"));
        ExtraGearOffset = (bHoodedCape ? FVector(0.f, 1.0f, 1.5f)
                                       : FVector(0.f, -2.0f, 1.5f)) *
                          BodyOffMul;
        ExtraGearScale = FVector(1.0f) * BodyScMul;
      }
    }

    const FVector DesiredMeshOffset =
        ClavToUarmCS + ForearmMidCS +
        MeshFwdQuat.RotateVector(S.Offset + ExtraGearOffset);
    const FQuat DesiredMeshRot =
        (ForearmAlignQuat * FRotator(S.Rotation.Pitch,
                                     S.Rotation.Yaw + MeshFwdYaw + ExtraGearYaw,
                                     S.Rotation.Roll)
                                .Quaternion())
            .GetNormalized();
    const FVector FinalGearScale =
        FVector(FMath::Clamp(S.Scale.X > 0.f ? S.Scale.X : 1.f, 0.15f, 4.0f),
                FMath::Clamp(S.Scale.Y > 0.f ? S.Scale.Y : 1.f, 0.15f, 4.0f),
                FMath::Clamp(S.Scale.Z > 0.f ? S.Scale.Z : 1.f, 0.15f, 4.0f)) *
        ExtraGearScale * BodyGearFitScale;

    const bool bNeedsConform = S.ConformStrength > 0.01f ||
                               FMath::Abs(S.FitTopWidth) > 0.005f ||
                               FMath::Abs(S.FitBottomWidth) > 0.005f ||
                               FMath::Abs(S.FitFrontDepth) > 0.005f ||
                               FMath::Abs(S.FitBackDepth) > 0.005f ||
                               FMath::Abs(S.FitWrapCurve) > 0.005f;

    auto ApplyLiveConform = [&](const TSharedPtr<FCoHCustomMeshData> &Src)
        -> TSharedPtr<FCoHCustomMeshData> {
      if (!bNeedsConform || !Src.IsValid() || !Src->bValid)
        return Src;
      TSharedPtr<FCoHCustomMeshData> Out = MakeShared<FCoHCustomMeshData>(*Src);
      const FVector BMin = Src->BoundsMin;
      const FVector BMax = Src->BoundsMax;
      const FVector C = 0.5 * (BMin + BMax);
      const FVector H = (0.5 * (BMax - BMin)).ComponentMax(FVector(1.0));
      const float InvSpanZ = 1.f / FMath::Max(1.f, (float)(BMax.Z - BMin.Z));

      // 1. Regional lattice sculpting (Top/Straps, Bottom/Waist, Front, Back,
      // Wrap Curve)
      for (FVector &P : Out->Vertices) {
        const float uZ =
            FMath::Clamp((float)(P.Z - BMin.Z) * InvSpanZ, 0.f, 1.f);
        const float wTop = uZ * uZ * (3.f - 2.f * uZ);
        const float wBot = 1.f - wTop;
        const float RadMul = FMath::Clamp(
            1.f + S.FitTopWidth * wTop + S.FitBottomWidth * wBot, 0.45f, 1.85f);
        P.X = C.X + (P.X - C.X) * RadMul;
        P.Y = C.Y + (P.Y - C.Y) * RadMul;

        const float dyNorm = (float)((P.Y - C.Y) / H.Y);
        if (FMath::Abs(S.FitFrontDepth) > 0.005f && dyNorm > -0.1f) {
          const float wF = FMath::SmoothStep(-0.1f, 0.85f, dyNorm);
          P.Y += S.FitFrontDepth * H.Y * wF;
        }
        if (FMath::Abs(S.FitBackDepth) > 0.005f && dyNorm < 0.1f) {
          const float wB = FMath::SmoothStep(-0.1f, 0.85f, -dyNorm);
          P.Y -= S.FitBackDepth * H.Y * wB;
        }
        if (FMath::Abs(S.FitWrapCurve) > 0.005f) {
          const float dxNorm =
              FMath::Clamp((float)((P.X - C.X) / H.X), -1.5f, 1.5f);
          P.Y -= S.FitWrapCurve * (dxNorm * dxNorm) * H.X * 0.65f;
        }
      }

      // 2. Live Body-Surface Shrink-Wrap Envelope (samples actual Hero body
      // meshes!)
      const float ConfStr = FMath::Clamp(S.ConformStrength, 0.f, 1.f);
      if (ConfStr > 0.01f) {
        constexpr int32 NZ = 32;
        constexpr int32 NA = 48;
        float BodyMaxR[NZ][NA];
        for (int32 iz = 0; iz < NZ; ++iz)
          for (int32 ia = 0; ia < NA; ++ia)
            BodyMaxR[iz][ia] = 0.f;

        const FTransform GearToCS(DesiredMeshRot,
                                  BoneRefCS.GetLocation() + DesiredMeshOffset,
                                  FinalGearScale);
        const FTransform CSToGear = GearToCS.Inverse();
        const float Pad = 14.f;
        const FVector QMin = BMin - FVector(Pad);
        const FVector QMax = BMax + FVector(Pad);
        const float ScaleAvg =
            FMath::Max(0.25f, (float)((FMath::Abs(FinalGearScale.X) +
                                       FMath::Abs(FinalGearScale.Y)) *
                                      0.5));
        const float ClearLocal =
            FMath::Clamp(S.ConformClearance, -1.f, 4.f) / ScaleAvg;

        TArray<USkeletalMeshComponent *> BodySources;
        for (USkeletalMeshComponent *CP : ClassicPartComps)
          if (CP && CP->IsVisible())
            BodySources.Add(CP);
        if (BodySources.Num() == 0 && GearHostComp)
          BodySources.Add(GearHostComp);
        if (FaceMeshComp && FaceMeshComp->IsVisible())
          BodySources.Add(FaceMeshComp);

        int32 SampledHits = 0;
        for (USkeletalMeshComponent *BodyComp : BodySources) {
          USkeletalMesh *BM =
              BodyComp ? BodyComp->GetSkeletalMeshAsset() : nullptr;
          FSkeletalMeshRenderData *SRD =
              BM ? BM->GetResourceForRendering() : nullptr;
          if (!SRD || SRD->LODRenderData.Num() == 0)
            continue;
          const FPositionVertexBuffer &PVB =
              SRD->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer;
          const int32 NumBV = PVB.GetNumVertices();
          const int32 Step = FMath::Max(1, NumBV / 6000);
          for (int32 vi = 0; vi < NumBV; vi += Step) {
            const FVector BLocal =
                CSToGear.TransformPosition(FVector(PVB.VertexPosition(vi)));
            if (BLocal.X < QMin.X || BLocal.X > QMax.X || BLocal.Y < QMin.Y ||
                BLocal.Y > QMax.Y || BLocal.Z < QMin.Z || BLocal.Z > QMax.Z)
              continue;
            const float fZ = FMath::Clamp((float)(BLocal.Z - BMin.Z) * InvSpanZ,
                                          0.f, 0.9999f);
            const int32 iz = FMath::Clamp((int32)(fZ * NZ), 0, NZ - 1);
            const double dx = BLocal.X - C.X;
            const double dy = BLocal.Y - C.Y;
            const float r = (float)FMath::Sqrt(dx * dx + dy * dy);
            const float ang = (float)FMath::Atan2(dy, dx);
            const int32 ia =
                ((int32)FMath::FloorToInt(((ang + PI) / (2.f * PI)) * NA)) % NA;
            const int32 iaSafe = (ia + NA) % NA;
            if (r > BodyMaxR[iz][iaSafe])
              BodyMaxR[iz][iaSafe] = r;
            ++SampledHits;
          }
        }

        if (SampledHits > 16) {
          // 2-pass circular + vertical dilation/smoothing to close bin gaps
          float Tmp[NZ][NA];
          for (int32 pass = 0; pass < 2; ++pass) {
            for (int32 iz = 0; iz < NZ; ++iz) {
              for (int32 ia = 0; ia < NA; ++ia) {
                float cur = BodyMaxR[iz][ia];
                const float l = BodyMaxR[iz][(ia + NA - 1) % NA];
                const float r = BodyMaxR[iz][(ia + 1) % NA];
                const float u = iz + 1 < NZ ? BodyMaxR[iz + 1][ia] : cur;
                const float d = iz > 0 ? BodyMaxR[iz - 1][ia] : cur;
                if (cur <= 0.01f) {
                  cur = FMath::Max(FMath::Max(l, r), FMath::Max(u, d));
                } else {
                  float sum = cur * 2.f, w = 2.f;
                  if (l > 0.01f) {
                    sum += l;
                    w += 1.f;
                  }
                  if (r > 0.01f) {
                    sum += r;
                    w += 1.f;
                  }
                  if (u > 0.01f) {
                    sum += u * 0.5f;
                    w += 0.5f;
                  }
                  if (d > 0.01f) {
                    sum += d * 0.5f;
                    w += 0.5f;
                  }
                  cur = FMath::Max(cur, sum / w);
                }
                Tmp[iz][ia] = cur;
              }
            }
            FMemory::Memcpy(BodyMaxR, Tmp, sizeof(BodyMaxR));
          }

          for (FVector &P : Out->Vertices) {
            const float fZ =
                FMath::Clamp((float)(P.Z - BMin.Z) * InvSpanZ, 0.f, 0.9999f);
            const int32 iz = FMath::Clamp((int32)(fZ * NZ), 0, NZ - 1);
            const double dx = P.X - C.X;
            const double dy = P.Y - C.Y;
            const float r = (float)FMath::Sqrt(dx * dx + dy * dy);
            if (r < 0.25f)
              continue;
            const float ang = (float)FMath::Atan2(dy, dx);
            const int32 iaSafe =
                (((int32)FMath::FloorToInt(((ang + PI) / (2.f * PI)) * NA)) %
                     NA +
                 NA) %
                NA;
            const float BR = BodyMaxR[iz][iaSafe];
            if (BR > 0.5f) {
              const float MinR = BR + ClearLocal;
              if (r < MinR) {
                const float NewR = FMath::Lerp(r, MinR, ConfStr);
                const double Ratio = (double)NewR / (double)r;
                P.X = C.X + dx * Ratio;
                P.Y = C.Y + dy * Ratio;
              }
            }
          }
        }
      }

      FVector NMin(FLT_MAX), NMax(-FLT_MAX);
      for (const FVector &P : Out->Vertices) {
        NMin = NMin.ComponentMin(P);
        NMax = NMax.ComponentMax(P);
      }
      Out->BoundsMin = NMin;
      Out->BoundsMax = NMax;
      return Out;
    };

    UMeshComponent *Comp = nullptr;
    TSharedPtr<FCoHCustomMeshData> CustomData;

    if (bIsRuntimeCustom) {
      CustomData = ApplyLiveConform(FCoHCustomMeshLoader::LoadMesh(CustomFile));
      if (!CustomData.IsValid() || !CustomData->bValid) {
        UE_LOG(LogTemp, Warning, TEXT("CoH custom gear: failed to load %s"),
               *CustomFile);
        continue;
      }
      UCoHRuntimeClothComponent *ClothComp =
          NewObject<UCoHRuntimeClothComponent>(this);
      if (!ClothComp)
        continue;
      ClothComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
      ClothComp->SetGenerateOverlapEvents(false);
      ClothComp->bVisibleInRayTracing = false;
      ClothComp->CastShadow = true;
      ClothComp->SetupAttachment(GearHostComp, BoneName);
      ClothComp->RegisterComponent();
      ClothComp->InitFromCustomMesh(CustomData, S.bSimulateCloth,
                                    S.ClothStiffness);
      Comp = ClothComp;
    } else {
      const FString MeshPath = FString::Printf(
          TEXT("/Game/CoH/HeroCreator/Gear/SM_Gear_%s"), *SafeId);
      UStaticMesh *MeshAsset = LoadObject<UStaticMesh>(nullptr, *MeshPath);
      if (!MeshAsset) {
        UE_LOG(LogTemp, Warning, TEXT("CoH gear: missing %s"), *MeshPath);
        continue;
      }
      const FString LowSafe = SafeId.ToLower();
      if (S.bSimulateCloth || bNeedsConform) {
        TSharedPtr<FCoHCustomMeshData> SMData = ApplyLiveConform(
            FCoHCustomMeshLoader::ExtractFromStaticMesh(MeshAsset));
        if (SMData.IsValid() && SMData->bValid) {
          UCoHRuntimeClothComponent *ClothComp =
              NewObject<UCoHRuntimeClothComponent>(this);
          if (ClothComp) {
            const float PinFrac =
                LowSafe.Contains(TEXT("hood")) ? 0.36f : 0.14f;
            ClothComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            ClothComp->SetGenerateOverlapEvents(false);
            ClothComp->bVisibleInRayTracing = false;
            ClothComp->CastShadow = true;
            ClothComp->SetupAttachment(GearHostComp, BoneName);
            ClothComp->RegisterComponent();
            ClothComp->InitFromCustomMesh(SMData, S.bSimulateCloth,
                                          S.ClothStiffness, PinFrac);
            if (UMaterialInterface *SrcMat = MeshAsset->GetMaterial(0)) {
              ClothComp->SetMaterial(0, SrcMat);
            }
            Comp = ClothComp;
          }
        }
      }
      if (!Comp) {
        UStaticMeshComponent *SMComp = NewObject<UStaticMeshComponent>(this);
        if (!SMComp)
          continue;
        SMComp->SetStaticMesh(MeshAsset);
        SMComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        SMComp->SetGenerateOverlapEvents(false);
        SMComp->bVisibleInRayTracing = false;
        SMComp->CastShadow = true;
        SMComp->SetupAttachment(GearHostComp, BoneName);
        SMComp->RegisterComponent();
        Comp = SMComp;
      }
    }

    Comp->SetRelativeLocation(InvBoneRefRot.RotateVector(DesiredMeshOffset));
    Comp->SetRelativeRotation((InvBoneRefRot * DesiredMeshRot).Rotator());
    Comp->SetRelativeScale3D(FinalGearScale);

    if (bIsRuntimeCustom && CustomData.IsValid() && S.bUseOriginalTexture &&
        CustomData->BaseColorTex.IsValid() && TexMat) {
      if (UMaterialInstanceDynamic *Mid =
              Comp->CreateDynamicMaterialInstance(0, TexMat)) {
        Mid->SetTextureParameterValue(TEXT("Tex1"),
                                      CustomData->BaseColorTex.Get());
        if (WhiteTex)
          Mid->SetTextureParameterValue(TEXT("Tex2"), WhiteTex);
        if (FlatNormTex)
          Mid->SetTextureParameterValue(TEXT("NormalTex"), FlatNormTex);
        if (DefRoughTex)
          Mid->SetTextureParameterValue(TEXT("RoughTex"), DefRoughTex);
        Mid->SetVectorParameterValue(TEXT("Color1"),
                                     CustomData->BaseColorFactor);
        Mid->SetVectorParameterValue(TEXT("Color2"), FLinearColor::White);
        Mid->SetScalarParameterValue(TEXT("Metallic"),
                                     FMath::Clamp(S.Metallic, 0.f, 1.f));
        Mid->SetScalarParameterValue(TEXT("Roughness"), 0.85f);
        Mid->SetScalarParameterValue(TEXT("UseSkin"), 0.f);
        Mid->SetScalarParameterValue(TEXT("FinishType"), 0.f);
      }
    } else {
      UMaterialInterface *ExistingMat0 = Comp->GetMaterial(0);
      const bool bUseTintMat =
          bIsRuntimeCustom || !ExistingMat0 ||
          ExistingMat0->GetName().Contains(TEXT("M_CoHGear"),
                                           ESearchCase::IgnoreCase) ||
          ExistingMat0->GetName().Contains(TEXT("WorldGridMaterial"),
                                           ESearchCase::IgnoreCase);
      if (BaseMat && bUseTintMat) {
        if (UMaterialInstanceDynamic *Mid0 =
                Comp->CreateDynamicMaterialInstance(0, BaseMat)) {
          Mid0->SetVectorParameterValue(TEXT("BaseColor"), S.Color);
          Mid0->SetScalarParameterValue(TEXT("Metallic"),
                                        FMath::Clamp(S.Metallic, 0.f, 1.f));
          Mid0->SetScalarParameterValue(TEXT("Roughness"), 0.34f);
          Mid0->SetVectorParameterValue(TEXT("EmissiveColor"), S.AccentColor);
          Mid0->SetScalarParameterValue(
              TEXT("EmissiveStrength"),
              bIsRuntimeCustom ? FMath::Clamp(S.Emissive * 0.25f, 0.f, 4.f)
                               : 0.f);
        }
        if (Comp->GetNumMaterials() > 1) {
          if (UMaterialInstanceDynamic *Mid1 =
                  Comp->CreateDynamicMaterialInstance(1, BaseMat)) {
            Mid1->SetVectorParameterValue(TEXT("BaseColor"), S.AccentColor);
            Mid1->SetScalarParameterValue(
                TEXT("Metallic"),
                FMath::Max(0.5f, FMath::Clamp(S.Metallic, 0.f, 1.f)));
            Mid1->SetScalarParameterValue(TEXT("Roughness"), 0.24f);
            Mid1->SetVectorParameterValue(TEXT("EmissiveColor"), S.AccentColor);
            Mid1->SetScalarParameterValue(TEXT("EmissiveStrength"),
                                          FMath::Clamp(S.Emissive, 0.f, 10.f));
          }
        }
      } else if (ExistingMat0 &&
                 ExistingMat0->GetName().Contains(TEXT("M_Gear_"),
                                                  ESearchCase::IgnoreCase)) {
        // Upgraded 2K Comic-PBR gear materials support live 2-tone
        // Primary/Accent tinting + metallic/emissive modulation while keeping
        // full 2K Normal & ORM!
        const bool bIsTintAsset =
            SafeId.EndsWith(TEXT("_tint"), ESearchCase::IgnoreCase);
        const float UseTintBlend =
            (bIsTintAsset || !S.bUseOriginalTexture) ? 1.0f : 0.0f;
        const int32 NumGM = Comp->GetNumMaterials();
        for (int32 mi = 0; mi < NumGM; ++mi) {
          UMaterialInterface *MatSlot = Comp->GetMaterial(mi);
          if (!MatSlot)
            continue;
          if (UMaterialInstanceDynamic *Mid =
                  Comp->CreateDynamicMaterialInstance(mi, MatSlot)) {
            Mid->SetVectorParameterValue(TEXT("TintColor"), S.Color);
            Mid->SetVectorParameterValue(TEXT("AccentColor"), S.AccentColor);
            Mid->SetScalarParameterValue(TEXT("TintBlend"), UseTintBlend);
            Mid->SetScalarParameterValue(TEXT("MetallicOverride"),
                                         FMath::Clamp(S.Metallic, 0.f, 1.f));
            Mid->SetScalarParameterValue(
                TEXT("EmissiveStrength"),
                FMath::Clamp(FMath::Max(0.f, S.Emissive - 1.0f) * 0.75f, 0.f,
                             8.f));
          }
        }
      }
    }
    // Apply live normal push-out (GearInflate cm) to ALL gear materials (both
    // tintable M_CoHGear and 2K PBR!)
    const float InflateCm = FMath::Clamp(S.GearInflate, -0.5f, 2.0f);
    if (FMath::Abs(InflateCm) > 0.001f) {
      const int32 NumGM = Comp->GetNumMaterials();
      for (int32 mi = 0; mi < NumGM; ++mi) {
        UMaterialInstanceDynamic *Mid =
            Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(mi));
        if (!Mid && Comp->GetMaterial(mi))
          Mid = Comp->CreateDynamicMaterialInstance(mi, Comp->GetMaterial(mi));
        if (Mid)
          Mid->SetScalarParameterValue(TEXT("GearInflate"), InflateCm);
      }
    }
    GearComps.Add(Comp);
    if (bIsShieldGear) {
      ShieldGearComp = Comp;
      bShieldOnRightArm =
          EffectiveBone.Equals(TEXT("LARMR"), ESearchCase::IgnoreCase);
      ShieldBaseRelLoc = Comp->GetRelativeLocation();
      ShieldBaseRelRot = Comp->GetRelativeRotation();
      if (ShieldState == ECoHShieldState::None) {
        ShieldState =
            bShowcase ? ECoHShieldState::HeldGuard : ECoHShieldState::Stowed;
      }
    } else if (S.Slot.Equals(TEXT("weapon"), ESearchCase::IgnoreCase) ||
               SafeId.StartsWith(TEXT("weapon_"), ESearchCase::IgnoreCase)) {
      WeaponGearComps.Add(Comp);
    }

    if ((S.bHideBodyUnder || S.bTuckBodyUnder) && GearHideVolumes.Num() < 6) {
      FBox LocalBox(ForceInit);
      if (bIsRuntimeCustom && CustomData.IsValid()) {
        LocalBox = FBox(CustomData->BoundsMin, CustomData->BoundsMax);
      } else if (const UStaticMeshComponent *SMC =
                     Cast<UStaticMeshComponent>(Comp)) {
        if (const UStaticMesh *SM = SMC->GetStaticMesh())
          LocalBox = SM->GetBoundingBox();
      }
      if (LocalBox.IsValid) {
        const float H = FMath::Max(1.f, LocalBox.Max.Z - LocalBox.Min.Z);
        // Trim the open top cuff on boots/forearms so shin/arm enters cleanly
        // inside the cuff before disappearing!
        if (S.Slot.Equals(TEXT("boots"), ESearchCase::IgnoreCase) ||
            S.Slot.Equals(TEXT("forearms"), ESearchCase::IgnoreCase)) {
          LocalBox.Max.Z -= H * 0.14f;
        }
        FCoHGearHideVolume HV;
        HV.Comp = Comp;
        HV.BoneName = BoneName;
        HV.LocalCenter = LocalBox.GetCenter();
        HV.LocalHalf = LocalBox.GetExtent();
        if (S.bTuckBodyUnder) {
          HV.Margin =
              1.0f; // Gentle outer boundary around gear for smooth tuck falloff
          HV.TuckCm = FMath::Clamp(S.HideBodyMargin, 0.15f, 3.5f);
        } else {
          HV.Margin = FMath::Clamp(S.HideBodyMargin, -3.f, 8.f);
          HV.TuckCm = 0.0f;
        }
        GearHideVolumes.Add(HV);
      }
    }
  }

  const bool bWantMasked = GearHideVolumes.Num() > 0;
  if (bWantMasked != bUsingMaskedBodyForGear) {
    bUsingMaskedBodyForGear = bWantMasked;
    ApplyCostumeAppearance();
  }
  UpdateGearHideMasks();
  if (MutableInst && MutableComp) {
    CoHSyncMutableParams(MutableInst, Cos);
    MutableComp->UpdateSkeletalMeshAsync(true);
  }
  UE_LOG(
      LogTemp, Log,
      TEXT(
          "CoH hero: attached %d modular gear piece(s) (skel=%s, hideVols=%d)"),
      GearComps.Num(), bIsCoHSkeleton ? TEXT("CoH") : TEXT("UE5"),
      GearHideVolumes.Num());
}

void ACoHHeroCharacter::UpdateGearHideMasks() {
  if (ClassicPartComps.Num() == 0)
    return;
  if (GearHideVolumes.Num() == 0 && !bFullLengthPantsCoverBoots &&
      !bUsingMaskedBodyForGear)
    return;
  const int32 Count = FMath::Min(GearHideVolumes.Num(), 6);
  const FVector ActorLoc = GetActorLocation();
  USkeletalMeshComponent *GearHostComp =
      CustomRetargetMeshComp ? CustomRetargetMeshComp.Get() : GetMesh();

  FLinearColor Rows[6][3];
  float Modes[6] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
  int32 ValidCount = 0;
  for (int32 i = 0; i < Count; ++i) {
    const FCoHGearHideVolume &HV = GearHideVolumes[i];
    const UMeshComponent *C = HV.Comp.Get();
    if (!C)
      continue;
    FTransform Xf = C->GetComponentTransform();
    if (GearHostComp && HV.BoneName != NAME_None) {
      // Exact post-animation bone socket transform so skin tuck & body hide
      // track animated heads/limbs with ZERO 1-frame lag during combat/motion!
      const FTransform SocketWorld =
          GearHostComp->GetSocketTransform(HV.BoneName, RTS_World);
      Xf = C->GetRelativeTransform() * SocketWorld;
    }
    const FVector S = Xf.GetScale3D().GetAbs();
    const FVector UX = Xf.GetUnitAxis(EAxis::X);
    const FVector UY = Xf.GetUnitAxis(EAxis::Y);
    const FVector UZ = Xf.GetUnitAxis(EAxis::Z);
    const float HX = FMath::Max(0.5f, HV.LocalHalf.X * S.X + HV.Margin);
    const float HY = FMath::Max(0.5f, HV.LocalHalf.Y * S.Y + HV.Margin);
    const float HZ = FMath::Max(0.5f, HV.LocalHalf.Z * S.Z + HV.Margin * 0.6f);
    const FVector CenterRel = Xf.TransformPosition(HV.LocalCenter) - ActorLoc;

    const FVector RX = UX / HX;
    const FVector RY = UY / HY;
    const FVector RZ = UZ / HZ;
    Rows[ValidCount][0] =
        FLinearColor(RX.X, RX.Y, RX.Z, -FVector::DotProduct(CenterRel, RX));
    Rows[ValidCount][1] =
        FLinearColor(RY.X, RY.Y, RY.Z, -FVector::DotProduct(CenterRel, RY));
    Rows[ValidCount][2] =
        FLinearColor(RZ.X, RZ.Y, RZ.Z, -FVector::DotProduct(CenterRel, RZ));
    Modes[ValidCount] = HV.TuckCm;
    ++ValidCount;
  }

  static const FName RowNames[6][3] = {
      {FName(TEXT("H0R0")), FName(TEXT("H0R1")), FName(TEXT("H0R2"))},
      {FName(TEXT("H1R0")), FName(TEXT("H1R1")), FName(TEXT("H1R2"))},
      {FName(TEXT("H2R0")), FName(TEXT("H2R1")), FName(TEXT("H2R2"))},
      {FName(TEXT("H3R0")), FName(TEXT("H3R1")), FName(TEXT("H3R2"))},
      {FName(TEXT("H4R0")), FName(TEXT("H4R1")), FName(TEXT("H4R2"))},
      {FName(TEXT("H5R0")), FName(TEXT("H5R1")), FName(TEXT("H5R2"))},
  };

  // Optional auto-cutout for Boots covered by full-length Pants
  // (Baggy/Loose/Jeans): Builds 2 bone-tracked shin OBBs (LLEGL->FOOTL and
  // LLEGR->FOOTR) from just above the ankle up through the knee!
  FLinearColor BootRows[6][3];
  int32 BootCount = ValidCount;
  if (bFullLengthPantsCoverBoots && GetMesh()) {
    for (int32 k = 0; k < ValidCount; ++k) {
      BootRows[k][0] = Rows[k][0];
      BootRows[k][1] = Rows[k][1];
      BootRows[k][2] = Rows[k][2];
    }
    const FName ShinPairs[2][2] = {{TEXT("LLEGL"), TEXT("FOOTL")},
                                   {TEXT("LLEGR"), TEXT("FOOTR")}};
    const float ScaleS = GetMesh()->GetComponentScale().GetAbsMax();
    for (int32 leg = 0; leg < 2 && BootCount < 6; ++leg) {
      if (GetMesh()->GetBoneIndex(ShinPairs[leg][0]) == INDEX_NONE ||
          GetMesh()->GetBoneIndex(ShinPairs[leg][1]) == INDEX_NONE)
        continue;
      const FVector PTop = GetMesh()->GetBoneLocation(ShinPairs[leg][0],
                                                      EBoneSpaces::WorldSpace);
      const FVector PBot = GetMesh()->GetBoneLocation(ShinPairs[leg][1],
                                                      EBoneSpaces::WorldSpace);
      const FVector Diff = PTop - PBot;
      const float Len = Diff.Size();
      if (Len < 10.f)
        continue;
      const FVector AxisZ = Diff / Len;
      FVector AxisX = FVector::CrossProduct(AxisZ, FVector::ForwardVector);
      if (AxisX.SizeSquared() < 1e-4f)
        AxisX = FVector::CrossProduct(AxisZ, FVector::RightVector);
      AxisX.Normalize();
      const FVector AxisY = FVector::CrossProduct(AxisZ, AxisX).GetSafeNormal();
      // Start 2cm above FOOT bone (leaving shoe/toe visible below pant cuff!)
      // and cover up past knee (+10cm)
      const FVector SegStart = PBot + AxisZ * (2.0f * ScaleS);
      const FVector SegEnd = PTop + AxisZ * (10.0f * ScaleS);
      const FVector MidRel = 0.5f * (SegStart + SegEnd) - ActorLoc;
      const float HalfZ = FMath::Max(6.f, 0.5f * (SegEnd - SegStart).Size());
      const float HalfRad = 22.f * ScaleS;
      const FVector RX = AxisX / HalfRad;
      const FVector RY = AxisY / HalfRad;
      const FVector RZ = AxisZ / HalfZ;
      BootRows[BootCount][0] =
          FLinearColor(RX.X, RX.Y, RX.Z, -FVector::DotProduct(MidRel, RX));
      BootRows[BootCount][1] =
          FLinearColor(RY.X, RY.Y, RY.Z, -FVector::DotProduct(MidRel, RY));
      BootRows[BootCount][2] =
          FLinearColor(RZ.X, RZ.Y, RZ.Z, -FVector::DotProduct(MidRel, RZ));
      ++BootCount;
    }
  }

  const FLinearColor Modes0(Modes[0], Modes[1], Modes[2], 0.f);
  const FLinearColor Modes1(Modes[3], Modes[4], Modes[5], 0.f);

  for (int32 pi = 0; pi < ClassicPartComps.Num(); ++pi) {
    USkeletalMeshComponent *PartComp = ClassicPartComps[pi];
    if (!PartComp)
      continue;
    const bool bIsBootPart =
        bFullLengthPantsCoverBoots && ClassicPartSlots.IsValidIndex(pi) &&
        ClassicPartSlots[pi].Equals(TEXT("Boots"), ESearchCase::IgnoreCase);
    const int32 UseCount = bIsBootPart ? BootCount : ValidCount;
    const int32 NumM = PartComp->GetNumMaterials();
    for (int32 mi = 0; mi < NumM; ++mi) {
      if (UMaterialInstanceDynamic *Mid =
              Cast<UMaterialInstanceDynamic>(PartComp->GetMaterial(mi))) {
        Mid->SetScalarParameterValue(TEXT("HideCount"), (float)UseCount);
        Mid->SetVectorParameterValue(TEXT("HideModes0"), Modes0);
        Mid->SetVectorParameterValue(TEXT("HideModes1"), Modes1);
        for (int32 k = 0; k < UseCount; ++k) {
          Mid->SetVectorParameterValue(
              RowNames[k][0], bIsBootPart ? BootRows[k][0] : Rows[k][0]);
          Mid->SetVectorParameterValue(
              RowNames[k][1], bIsBootPart ? BootRows[k][1] : Rows[k][1]);
          Mid->SetVectorParameterValue(
              RowNames[k][2], bIsBootPart ? BootRows[k][2] : Rows[k][2]);
        }
      }
    }
  }
}

void ACoHHeroCharacter::SetupBodyAnim() {
  UCoHBodyAnim *A = BodyAnim();
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  if (!A || !R || CoHBodyType.IsEmpty())
    return;
  FString AnimPreset = BodyPreset;
  if (AnimPreset.IsEmpty() ||
      AnimPreset.StartsWith(TEXT("CoHModular"), ESearchCase::IgnoreCase)) {
    AnimPreset =
        CoHBodyType.Equals(TEXT("fem"), ESearchCase::IgnoreCase)
            ? TEXT("Model_MsLiberty")
            : (CoHBodyType.Equals(TEXT("huge"), ESearchCase::IgnoreCase)
                   ? TEXT("Model_Back_Alley_Brawler")
                   : TEXT("Model_Positron"));
  }
  const FString Folder = R->PresetRoot / CoHBodyType / AnimPreset;
  A->Idle = R->ClipIn(Folder, TEXT("idle"));
  A->CombatIdle = R->ClipIn(Folder, TEXT("combat_idle"));
  A->Run = R->ClipIn(Folder, TEXT("run"));
  // jumps: the player sequencer's jumpPre / jumpUp / jumpApex / jumpFall all
  // play one track, <body>/superjump (frames 3-93, then the fall holds), so
  // one clip carries the whole jump; landing blends back to ready or run
  A->JumpUp = R->ClipIn(R->PlayerAnimRoot / CoHBodyType,
                        CoHBodyType + TEXT("__superjump"));
  A->Fall = A->JumpUp;
  if (!A->JumpUp)
    UE_LOG(LogTemp, Warning, TEXT("CoH hero: no %s__superjump clip for jumps"),
           *CoHBodyType);
  A->RunCycleSpeed = RunSpeed;
  A->bForceGrounded = bShowcase;
  A->bAutoLocomotion = !bShowcase;
  if (bShowcase) {
    ApplyShowcaseBasePose(false);
  }
}

bool ACoHHeroCharacter::PlayMoves(const TArray<FCoHAnimSegment> &Segments,
                                  float Lock) {
  if (bClimbing || Segments.Num() == 0)
    return false;
  if (!BodyAnim() && LocomotionAnimClass == UCoHBodyAnim::StaticClass()) {
    GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
    GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
    SetupBodyAnim();
  }
  UCoHBodyAnim *A = BodyAnim();
  if (!A)
    return false;
  if (bShowcase) {
    ShowcaseOneShotLeft = 0.f;
  }
  A->PlaySegments(Segments);
  A->MarkCombat();
  if (Lock > 0.f) {
    // rooted while the power activates (TimeToActivate, the server rule);
    // in the air the hero keeps the jump arc, as in the original
    PunchTimeLeft = Lock;
    bPunchLanded = true;
    bQueuedPunch = false;
    UCharacterMovementComponent *CM = GetCharacterMovement();
    if (!CM->IsFalling() && !CM->IsFlying()) {
      CM->StopMovementImmediately();
      CM->DisableMovement();
    }
  }
  return true;
}

bool ACoHHeroCharacter::PlayPowerMoves(FName Power, bool bActivation) {
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  const FCoHPowerAnim *PA = R ? R->PowerAnim(Power) : nullptr;
  if (!PA || CoHBodyType.IsEmpty())
    return false;
  TArray<FCoHAnimSegment> Segs;
  const TCHAR *First =
      bActivation ? TEXT("ActivationBits") : TEXT("AttackBits");
  const TCHAR *Second =
      bActivation ? TEXT("AttackBits") : TEXT("ActivationBits");
  if (!R->Segments(*PA, CoHBodyType, First, Segs) &&
      !R->Segments(*PA, CoHBodyType, Second, Segs))
    return false;
  const UCoHPowerDatabase *DB = UCoHPowerDatabase::Get(this);
  const FCoHPowerDef *Def = DB ? DB->FindPower(Power) : nullptr;
  const bool bToggle = Def && Def->Type == TEXT("kToggle");
  return PlayMoves(Segs,
                   bToggle ? 0.f : FMath::Max(0.3f, Def ? Def->Activate : 1.f));
}

bool ACoHHeroCharacter::PlayEmitterPose(uint8 Emitter, float Duration) {
  // original generic moves (anim_list.json), first one the body has; order of
  // ECoHEmitter
  static const TArray<TArray<FString>> Poses = {
      {TEXT("onehand_palmcast"), TEXT("palmcast"),
       TEXT("point")},                                 // right arm out
      {TEXT("magic_l"), TEXT("comb_wristshoot_l")},    // left arm out
      {TEXT("2hand_cast"), TEXT("alt_stopcast")},      // both arms out
      {TEXT("eye")},                                   // eyes
      {TEXT("alt_beatchest"), TEXT("comb_beatchest")}, // chest
      {TEXT("scream"), TEXT("sonic_yell")},            // mouth
      {TEXT("stomp")},                                 // feet
      {TEXT("flight_afterburner"), TEXT("boost")},     // back
      {TEXT("sky_summon"), TEXT("raise_hand")}};       // overhead
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  if (!R || CoHBodyType.IsEmpty() || !Poses.IsValidIndex(Emitter))
    return false;
  for (const FString &Name : Poses[Emitter])
    if (UAnimSequenceBase *Clip = R->ClipIn(R->PlayerAnimRoot / CoHBodyType,
                                            CoHBodyType + TEXT("__") + Name)) {
      FCoHAnimSegment Seg;
      Seg.Clip = Clip;
      Seg.End = Clip->GetPlayLength();
      const bool bOk = PlayMoves({Seg}, FMath::Max(0.4f, Duration));
      // eye beam, breath: the head goes forward with the pose
      if (bOk && (Emitter == 3 || Emitter == 5))
        if (UCoHBodyAnim *B = BodyAnim())
          B->LeanHead(Emitter == 3 ? 22.f : 28.f,
                      FMath::Max(0.4f, Duration) + 0.2f);
      return bOk;
    }
  return false;
}

UAnimSequenceBase *ACoHHeroCharacter::BodyClip(const FString &Name) const {
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  return R && !CoHBodyType.IsEmpty()
             ? R->ClipIn(R->PlayerAnimRoot / CoHBodyType,
                         CoHBodyType + TEXT("__") + Name)
             : nullptr;
}

void ACoHHeroCharacter::PlayClimbMove(const FString &Name) {
  if (UAnimSequenceBase *Clip = BodyClip(Name)) {
    FCoHAnimSegment Seg;
    Seg.Clip = Clip;
    Seg.End = Clip->GetPlayLength();
    if (UCoHBodyAnim *A = BodyAnim())
      A->PlaySegments({Seg});
  }
}

void ACoHHeroCharacter::UpdateClimbAnim() {
  // a CoH body: the original-skeleton clips, looping on the body anim (idle on
  // the wall, up, down, sideways)
  if (UCoHBodyAnim *A = BodyAnim()) {
    // climb clips are retargeted with 180-deg source retarget pose alignment so
    // they face +Y like native CoH clips
    GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
    const bool bMoving = MoveInput.SizeSquared() > 0.09f;
    const bool bPower = ClimbPowerOn();
    // 0 up, 1 down, 2 left, 3 right, 4 holding on
    int32 Want = 4;
    if (bMoving)
      Want = FMath::Abs(MoveInput.Y) >= FMath::Abs(MoveInput.X)
                 ? (MoveInput.Y > 0.f ? 0 : 1)
                 : (MoveInput.X > 0.f ? 3 : 2);
    const int32 State = Want + (bPower ? 8 : 0);
    if (State != ClimbClip) {
      // holding on: the first frame of the climb-up clip, held
      // (Grab_Wall_Midair_Idle is a jump that travels ~90 cm and snaps back on
      // every loop)
      static const TCHAR *Plain[] = {
          TEXT("climbing_up_wall"), TEXT("climbing_down_wall"),
          TEXT("Climb_Left_with_Both_Limbs"),
          TEXT("Climb_Right_with_Both_Limbs"), TEXT("climbing_up_wall")};
      // with Climb on the sideways moves are the hanging shuffle, and the climb
      // itself runs faster
      const TCHAR *Name = Plain[Want];
      if (bPower && Want == 2)
        Name = TEXT("Hang_and_Climb_Left");
      if (bPower && Want == 3)
        Name = TEXT("Hang_and_Climb_Rght");
      if (UAnimSequenceBase *Clip = BodyClip(Name)) {
        A->bAutoLocomotion = false;
        A->SetBase(Clip, true,
                   Want == 4 ? 0.f : (bPower ? ClimbPowerSpeedScale : 1.f));
        ClimbClip = State;
      }
    }
    return;
  }
  // 0 up, 1 down, 2 left, 3 right; hold the last clip still when idle
  int32 Want = ClimbClip < 0 ? 0 : ClimbClip;
  const bool bMoving = MoveInput.SizeSquared() > 0.09f;
  if (bMoving) {
    if (FMath::Abs(MoveInput.Y) >= FMath::Abs(MoveInput.X)) {
      Want = MoveInput.Y > 0.f ? 0 : 1;
    } else {
      Want = MoveInput.X > 0.f ? 3 : 2;
    }
  }
  if (Want != ClimbClip && ClimbAnims.IsValidIndex(Want)) {
    if (UAnimSequenceBase *Anim =
            Cast<UAnimSequenceBase>(ClimbAnims[Want].TryLoad())) {
      GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
      GetMesh()->PlayAnimation(Anim, true);
      ClimbClip = Want;
    }
  }
  GetMesh()->SetPlayRate(bMoving ? 1.f : 0.f);
}

void ACoHHeroCharacter::Zoom(const FInputActionValue &Value) {
  // wheel up = closer; steps scale with distance so close range is fine
  const float Wheel = Value.Get<float>();
  const float Step = FMath::Max(40.f, ZoomTarget * 0.18f);
  ZoomTarget = FMath::Clamp(ZoomTarget - Wheel * Step, 0.f, 1400.f);
  if (ZoomTarget < 60.f) {
    ZoomTarget = 0.f; // snap into first person
  }
}

void ACoHHeroCharacter::UpdateCamera(float DeltaSeconds) {
  Boom->TargetArmLength =
      FMath::FInterpTo(Boom->TargetArmLength, ZoomTarget, DeltaSeconds, 10.f);
  const bool bFP = Boom->TargetArmLength < 40.f && ZoomTarget == 0.f;
  // third person: over-the-shoulder offset; first person: at the eyes
  const FVector Offset =
      bFP ? FVector(0.f, 0.f, 70.f)
          : FVector(0.f, 60.f, 80.f) *
                FMath::Clamp(Boom->TargetArmLength / 450.f, 0.f, 1.f);
  Boom->SocketOffset =
      FMath::VInterpTo(Boom->SocketOffset, Offset, DeltaSeconds, 10.f);
  if (bFP != bFirstPerson) {
    bFirstPerson = bFP;
    GetMesh()->SetOwnerNoSee(bFP);   // don't render the body from inside
    bUseControllerRotationYaw = bFP; // face where you look
    GetCharacterMovement()->bOrientRotationToMovement = !bFP && !bClimbing;
    Boom->bDoCollisionTest = !bFP;
  }
}

void ACoHHeroCharacter::LetGo(const FInputActionValue &) {
  if (bClimbing) {
    // step clear of the wall first (no sweep, so it works even when the
    // capsule has ended up inside the geometry), then hop outwards
    const FVector Away =
        WallNormal.IsNearlyZero() ? -GetActorForwardVector() : WallNormal;
    StopClimb();
    PlayClimbMove(TEXT("Wall_Support_to_Step_Down"));
    SetActorLocation(GetActorLocation() + Away * 50.f, false, nullptr,
                     ETeleportType::TeleportPhysics);
    LaunchCharacter(Away * 300.f + FVector::UpVector * 150.f, true, true);
  }
}

bool ACoHHeroCharacter::TraceWall(FHitResult &Hit, float Height,
                                  float Reach) const {
  const FVector Fwd = bClimbing ? -WallNormal : GetActorForwardVector();
  const FVector Start = GetActorLocation() + FVector(0.f, 0.f, Height);
  FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHClimb), false, this);
  return GetWorld()->LineTraceSingleByChannel(Hit, Start, Start + Fwd * Reach,
                                              ECC_Visibility, Params) &&
         FMath::Abs(Hit.ImpactNormal.Z) < 0.35f; // steep enough to be a wall
}

void ACoHHeroCharacter::StartClimb(const FVector &Normal) {
  bClimbing = true;
  WallNormal = FVector(Normal.X, Normal.Y, 0.f).GetSafeNormal();
  UCharacterMovementComponent *M = GetCharacterMovement();
  M->SetMovementMode(MOVE_Flying);
  M->bOrientRotationToMovement = false;
  M->BrakingDecelerationFlying = 4000.f;
  M->Velocity = FVector::ZeroVector;
  SetActorRotation(FRotator(0.f, (-WallNormal).Rotation().Yaw, 0.f));
  ClimbClip = -1;
  ApplyMovementMode();
  UpdateClimbAnim();
  PlayClimbMove(TEXT("Jump_and_Grab_Wall")); // the mount; the idle on the wall
                                             // resumes after it
  PushTravel();
}

void ACoHHeroCharacter::StopClimb() {
  bClimbing = false;
  if (BodyAnim())
    GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
  ClimbCooldown = 0.4f;
  if (UCoHBodyAnim *A = BodyAnim())
    A->bAutoLocomotion = true;
  UCharacterMovementComponent *M = GetCharacterMovement();
  M->bOrientRotationToMovement = !bFirstPerson;
  M->SetMovementMode(MOVE_Falling);
  ClimbClip = -1;
  if (GetMesh()->GetAnimationMode() == EAnimationMode::AnimationSingleNode)
    GetMesh()->SetPlayRate(1.f);
  RestoreLocomotion();
  PushTravel();
}

void ACoHHeroCharacter::NotifyCombatPowerUsed(FName PowerId) {
  const FString IdStr = PowerId.ToString();
  // Skip pure travel toggles (Sprint / Climb / Fly / SuperJump / SuperSpeed)
  if (IdStr.Contains(TEXT("Sprint"), ESearchCase::IgnoreCase) ||
      IdStr.Contains(TEXT("Climb"), ESearchCase::IgnoreCase) ||
      IdStr.Contains(TEXT("Flight"), ESearchCase::IgnoreCase) ||
      IdStr.Contains(TEXT("Super_Speed"), ESearchCase::IgnoreCase) ||
      IdStr.Contains(TEXT("Super_Jump"), ESearchCase::IgnoreCase)) {
    return;
  }
  CombatDrawTimeLeft = 9.0f;
  if (ShieldGearComp && ShieldState != ECoHShieldState::Throwing) {
    ShieldState =
        IdStr.Contains(TEXT("Active_Defense"), ESearchCase::IgnoreCase) ||
                IdStr.Contains(TEXT("One_with_the_Shield"),
                               ESearchCase::IgnoreCase)
            ? ECoHShieldState::Blocking
            : ECoHShieldState::HeldGuard;
  }
}

void ACoHHeroCharacter::TriggerShieldThrow(AActor *TargetActor,
                                           const FVector &TargetLoc) {
  CombatDrawTimeLeft = 10.0f;
  if (ThrownShieldComp) {
    ThrownShieldComp->DestroyComponent();
    ThrownShieldComp = nullptr;
  }

  UStaticMesh *ThrowMesh = nullptr;
  UMaterialInterface *ThrowMat = nullptr;
  FVector ThrowScale(1.f);
  FVector StartPos = GetActorLocation() + FVector(0.f, 0.f, 42.f) +
                     GetActorForwardVector() * 35.f;
  if (UStaticMeshComponent *SMC =
          Cast<UStaticMeshComponent>(ShieldGearComp.Get())) {
    ThrowMesh = SMC->GetStaticMesh();
    ThrowMat = SMC->GetMaterial(0);
    ThrowScale = SMC->GetComponentScale();
    StartPos = SMC->GetComponentLocation();
  } else if (ShieldGearComp) {
    StartPos = ShieldGearComp->GetComponentLocation();
    ThrowMat = ShieldGearComp->GetMaterial(0);
    ThrowScale = ShieldGearComp->GetComponentScale();
  }
  if (!ThrowMesh) {
    ThrowMesh = LoadObject<UStaticMesh>(
        nullptr,
        TEXT("/Game/CoH/HeroCreator/Gear/SM_Gear_weapon_tripo_hero_shield"));
  }
  if (!ThrowMesh)
    return;

  UStaticMeshComponent *Proj = NewObject<UStaticMeshComponent>(this);
  if (!Proj)
    return;
  Proj->SetStaticMesh(ThrowMesh);
  if (ThrowMat)
    Proj->SetMaterial(0, ThrowMat);
  Proj->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  Proj->SetGenerateOverlapEvents(false);
  Proj->CastShadow = true;
  Proj->SetUsingAbsoluteLocation(true);
  Proj->SetUsingAbsoluteRotation(true);
  Proj->SetUsingAbsoluteScale(true);
  Proj->RegisterComponent();
  Proj->SetWorldLocation(StartPos);
  Proj->SetWorldScale3D(ThrowScale);

  FVector Dest =
      TargetActor ? (TargetActor->GetActorLocation() + FVector(0.f, 0.f, 36.f))
                  : TargetLoc;
  if (Dest.IsNearlyZero() || FVector::DistSquared(StartPos, Dest) < 10000.f) {
    Dest = StartPos + GetActorForwardVector() * 1400.f;
  }
  const float Dist = FMath::Clamp(FVector::Dist(StartPos, Dest), 250.f, 2400.f);
  ThrownShieldComp = Proj;
  ThrownShieldTargetActor = TargetActor;
  ThrownShieldStart = StartPos;
  ThrownShieldApex = Dest;
  ThrownShieldElapsed = 0.f;
  ThrownShieldHalfDur = FMath::Clamp(Dist / 2200.f, 0.24f, 0.65f);
  bThrownShieldActive = true;
  bThrownShieldHitDone = false;
  ShieldState = ECoHShieldState::Throwing;
  if (ShieldGearComp)
    ShieldGearComp->SetVisibility(false, true);
}

void ACoHHeroCharacter::TickShieldAndWeaponSystem(float DeltaSeconds) {
  if (CombatDrawTimeLeft > 0.f)
    CombatDrawTimeLeft = FMath::Max(0.f, CombatDrawTimeLeft - DeltaSeconds);
  if (ShieldCatchTimeLeft > 0.f) {
    ShieldCatchTimeLeft = FMath::Max(0.f, ShieldCatchTimeLeft - DeltaSeconds);
    if (ShieldCatchTimeLeft <= 0.f &&
        ShieldState == ECoHShieldState::Catching) {
      ShieldState = ECoHShieldState::HeldGuard;
    }
  }

  // Check if any Shield_Defense power toggle is currently active on this hero
  bool bShieldDefenseToggleOn = false;
  if (Powers) {
    for (const FName &T : Powers->ActiveToggles) {
      if (T.ToString().Contains(TEXT("Shield_Defense"),
                                ESearchCase::IgnoreCase)) {
        bShieldDefenseToggleOn = true;
        break;
      }
    }
  }

  // If Shield Defense toggle is turned on without a manually equipped shield,
  // summon the Hero Shield automatically!
  if (bShieldDefenseToggleOn && !ShieldGearComp) {
    USkeletalMeshComponent *Host =
        CustomRetargetMeshComp ? CustomRetargetMeshComp.Get() : GetMesh();
    if (Host) {
      if (UStaticMesh *DefShield = LoadObject<UStaticMesh>(
              nullptr, TEXT("/Game/CoH/HeroCreator/Gear/"
                            "SM_Gear_weapon_tripo_hero_shield"))) {
        const FName ForearmBone = CoHResolveGearBone(Host, TEXT("LARML"));
        if (UStaticMeshComponent *SM = NewObject<UStaticMeshComponent>(this)) {
          SM->SetStaticMesh(DefShield);
          SM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
          SM->SetGenerateOverlapEvents(false);
          SM->CastShadow = true;
          SM->SetupAttachment(Host, ForearmBone);
          SM->RegisterComponent();
          SM->SetRelativeLocation(FVector(0.f, 10.f, 0.f));
          SM->SetRelativeRotation(FRotator(0.f, 0.f, 0.f));
          GearComps.Add(SM);
          ShieldGearComp = SM;
          bShieldOnRightArm = false;
          ShieldBaseRelLoc = SM->GetRelativeLocation();
          ShieldBaseRelRot = SM->GetRelativeRotation();
        }
      }
    }
  }

  // 1. Tick active spinning boomerang Throw Shield projectile
  if (bThrownShieldActive && ThrownShieldComp) {
    ThrownShieldElapsed += DeltaSeconds;
    const float HalfD = FMath::Max(0.15f, ThrownShieldHalfDur);
    if (ThrownShieldTargetActor.IsValid() && ThrownShieldElapsed < HalfD) {
      ThrownShieldApex =
          ThrownShieldTargetActor->GetActorLocation() + FVector(0.f, 0.f, 36.f);
    }
    const FVector HandReturnPos =
        ShieldGearComp ? ShieldGearComp->GetComponentLocation()
                       : (GetActorLocation() + FVector(0.f, 0.f, 42.f) +
                          GetActorForwardVector() * 35.f);
    const FVector RightArc =
        FVector::CrossProduct(
            FVector::UpVector,
            (ThrownShieldApex - ThrownShieldStart).GetSafeNormal())
            .GetSafeNormal();

    if (ThrownShieldElapsed < HalfD) {
      const float T = FMath::Clamp(ThrownShieldElapsed / HalfD, 0.f, 1.f);
      const float Curve = FMath::Sin(T * PI) * 85.f;
      const FVector Pos = FMath::Lerp(ThrownShieldStart, ThrownShieldApex, T) +
                          RightArc * Curve;
      ThrownShieldComp->SetWorldLocation(Pos);
      ThrownShieldComp->SetWorldRotation(
          FRotator(90.f, ThrownShieldElapsed * 1440.f, 0.f));
    } else if (ThrownShieldElapsed < HalfD * 2.f) {
      bThrownShieldHitDone = true;
      const float T =
          FMath::Clamp((ThrownShieldElapsed - HalfD) / HalfD, 0.f, 1.f);
      const float Curve = -FMath::Sin(T * PI) * 95.f;
      const FVector Pos =
          FMath::Lerp(ThrownShieldApex, HandReturnPos, T) + RightArc * Curve;
      ThrownShieldComp->SetWorldLocation(Pos);
      ThrownShieldComp->SetWorldRotation(
          FRotator(90.f, ThrownShieldElapsed * 1440.f, 0.f));
    } else {
      ThrownShieldComp->DestroyComponent();
      ThrownShieldComp = nullptr;
      bThrownShieldActive = false;
      ShieldState = ECoHShieldState::Catching;
      ShieldCatchTimeLeft = 0.25f;
      if (ShieldGearComp)
        ShieldGearComp->SetVisibility(true, true);
    }
  }

  // 2. Classic CoH Combat Draw / Auto-Stow (Hero Creator showcase ALWAYS
  // displays equipped weapons/shields!)
  const bool bWeaponsDrawn = bShowcase || bShieldDefenseToggleOn ||
                             CombatDrawTimeLeft > 0.f || bThrownShieldActive ||
                             PunchTimeLeft > 0.f;
  for (UMeshComponent *WC : WeaponGearComps) {
    if (WC && WC->IsVisible() != bWeaponsDrawn) {
      WC->SetVisibility(bWeaponsDrawn, true);
    }
  }

  const bool bHasShield = (ShieldGearComp != nullptr);
  if (!bHasShield) {
    ShieldState = ECoHShieldState::None;
  } else if (!bThrownShieldActive && ShieldState != ECoHShieldState::Catching) {
    if (!bWeaponsDrawn) {
      ShieldState = ECoHShieldState::Stowed;
    } else if (ShieldState == ECoHShieldState::None ||
               ShieldState == ECoHShieldState::Stowed) {
      ShieldState = ECoHShieldState::HeldGuard;
    }
  }

  if (ShieldGearComp && !bThrownShieldActive) {
    const bool bShowShield = (ShieldState != ECoHShieldState::Stowed &&
                              ShieldState != ECoHShieldState::None);
    if (ShieldGearComp->IsVisible() != bShowShield) {
      ShieldGearComp->SetVisibility(bShowShield, true);
    }
  }

  // 3. Target Shield-Arm Guard Lock Alpha:
  //    - HeldGuard: 0.82 (braced up/down-limited guard motion; keeps ~18%
  //    natural breathing/stride bob!)
  //    - Blocking:  0.96 (tight active block stance)
  //    - Throwing/Stowed/None: 0.0 (100% free full-range arm motion for Throw
  //    Shield & peaceful walking!)
  float TargetAlpha = 0.f;
  if (ShieldState == ECoHShieldState::HeldGuard)
    TargetAlpha = 0.82f;
  else if (ShieldState == ECoHShieldState::Blocking)
    TargetAlpha = 0.96f;
  else if (ShieldState == ECoHShieldState::Catching)
    TargetAlpha = 0.55f;
  ShieldArmLockAlpha =
      FMath::FInterpTo(ShieldArmLockAlpha, TargetAlpha, DeltaSeconds, 10.f);

  // 4. Live Body-Capsule Contact-Stop (stops shield inward travel at ~2.5 cm
  // clearance from torso/shoulder/hips!)
  float TargetOutwardDeg = 0.f;
  float TargetRimTiltDeg = 0.f;
  if (ShieldGearComp && ShieldGearComp->IsVisible() &&
      ShieldArmLockAlpha > 0.1f) {
    USkeletalMeshComponent *Host =
        CustomRetargetMeshComp ? CustomRetargetMeshComp.Get() : GetMesh();
    if (Host) {
      const FVector TorsoBot = GetActorLocation() + FVector(0.f, 0.f, -15.f);
      const FVector TorsoTop = GetActorLocation() + FVector(0.f, 0.f, 62.f);
      // Scale torso clearance automatically with physique / bulk sliders
      float TorsoRad = 21.5f;
      if (Progress && Progress->bHasRecord) {
        const FCoHCostume &C = Progress->Hero.Costume;
        const float BulkEst =
            FMath::Max(C.BodyBulk > 0.f ? C.BodyBulk : 1.f,
                       1.f + C.ScalePhysique * 0.25f + C.ScaleChest * 0.18f);
        TorsoRad *= FMath::Clamp(BulkEst, 0.82f, 1.48f);
      }
      const FVector ShieldWorld = ShieldGearComp->GetComponentLocation();
      const FVector ShieldUp = ShieldGearComp->GetUpVector();
      // Sample center + top rim + bottom rim of shield against torso/pelvis
      // capsule
      float MaxPen = 0.f;
      float TopPen = 0.f, BotPen = 0.f;
      const FVector Samples[3] = {ShieldWorld, ShieldWorld + ShieldUp * 26.f,
                                  ShieldWorld - ShieldUp * 26.f};
      for (int32 si = 0; si < 3; ++si) {
        const FVector Closest =
            FMath::ClosestPointOnSegment(Samples[si], TorsoBot, TorsoTop);
        const float Dist = FVector::Dist(Samples[si], Closest);
        const float Pen = (TorsoRad + 3.5f) - Dist;
        if (Pen > MaxPen)
          MaxPen = Pen;
        if (si == 1 && Pen > 0.f)
          TopPen = Pen;
        if (si == 2 && Pen > 0.f)
          BotPen = Pen;
      }
      if (MaxPen > 0.f) {
        TargetOutwardDeg = FMath::Clamp(MaxPen * 2.4f, 0.f, 34.f);
        TargetRimTiltDeg = FMath::Clamp((TopPen - BotPen) * 1.8f, -18.f, 18.f);
      }
    }
  }
  ShieldContactOutwardDeg = FMath::FInterpTo(
      ShieldContactOutwardDeg, TargetOutwardDeg, DeltaSeconds, 14.f);
  ShieldRimTiltDeg =
      FMath::FInterpTo(ShieldRimTiltDeg, TargetRimTiltDeg, DeltaSeconds, 14.f);

  if (ShieldGearComp && ShieldGearComp->IsVisible()) {
    FRotator AdjRot = ShieldBaseRelRot;
    AdjRot.Pitch += ShieldRimTiltDeg;
    ShieldGearComp->SetRelativeRotation(AdjRot);
  }

  // 5. Push live guard lock + outward clearance into both Classic CoH & Mixamo
  // CustomBody/Mutable AnimInstances!
  if (UCoHBodyAnim *BA = BodyAnim()) {
    BA->SetShieldGuard(ShieldArmLockAlpha, bShieldOnRightArm,
                       ShieldContactOutwardDeg);
  }
  if (CustomRetargetMeshComp) {
    if (UCoHMixamoRetargetAnim *MA = Cast<UCoHMixamoRetargetAnim>(
            CustomRetargetMeshComp->GetAnimInstance())) {
      MA->SetShieldGuard(ShieldArmLockAlpha, bShieldOnRightArm,
                         ShieldContactOutwardDeg);
    }
  }
}

void ACoHHeroCharacter::Tick(float DeltaSeconds) {
  Super::Tick(DeltaSeconds);
  if (!bHeroSent && Controller && IsLocallyControlled()) {
    bHeroSent = true;
    SendLocalHero();
    SyncDayNight();
    GetWorldTimerManager().SetTimer(
        DayNightTimer, this, &ACoHHeroCharacter::SyncDayNight, 30.f, true);
  }
  if (HasAuthority() && bGMMode && Powers) {
    Powers->bUntouchable = true;
    Powers->Health = Powers->MaxHealth;
    Powers->Endurance = Powers->MaxEndurance;
  }
  if (!bBodyApplied && Progress && Progress->bHasRecord)
    ApplyCoHBody();
  if (GearHideVolumes.Num() > 0 || bFullLengthPantsCoverBoots)
    UpdateGearHideMasks();
  TickShieldAndWeaponSystem(DeltaSeconds);
  ClimbCooldown = FMath::Max(0.f, ClimbCooldown - DeltaSeconds);
  // the Sprint and Climb toggles change speeds: follow them
  if (SprintPowerOn() != bSprintPowerSeen ||
      ClimbPowerOn() != bClimbPowerSeen) {
    bSprintPowerSeen = SprintPowerOn();
    bClimbPowerSeen = ClimbPowerOn();
    ApplyMovementMode();
  }
  ComboWindow = FMath::Max(0.f, ComboWindow - DeltaSeconds);
  UpdateCamera(DeltaSeconds);
  if (IsLocallyControlled())
    UpdateTargetRing();
  if (PunchTimeLeft > 0.f) {
    PunchHitTimeLeft -= DeltaSeconds;
    if (!bPunchLanded && PunchHitTimeLeft <= 0.f) {
      bPunchLanded = true;
      LandPunch();
    }
    PunchTimeLeft -= DeltaSeconds;
    if (PunchTimeLeft <= 0.f) {
      EndPunch();
    }
    if (bShowcase)
      TickShowcaseAnim(DeltaSeconds);
    return;
  }
  if (bShowcase) {
    TickShowcaseAnim(DeltaSeconds);
    return;
  }
  UCharacterMovementComponent *M = GetCharacterMovement();
  FHitResult Hit;
  if (!bClimbing) {
    // grab a wall when jumping or falling into it while pushing towards it
    // a wall grab needs a little endurance; with Climb on a walk into a wall is
    // enough, else jump or fall into it
    const bool bCanGrab = !Powers || Powers->Endurance >= 3.f;
    if (!bFlight && bCanGrab && ClimbCooldown <= 0.f &&
        (M->IsFalling() || ClimbPowerOn()) && MoveInput.Y > 0.5f &&
        TraceWall(Hit, 40.f, 80.f)) {
      StartClimb(Hit.ImpactNormal);
    }
    return;
  }
  // without the Climb power a wall climb costs Endurance fast; at zero the grip
  // gives out
  if (Powers && !ClimbPowerOn() && HasAuthority()) {
    Powers->Endurance =
        FMath::Max(0.f, Powers->Endurance - ClimbFastDrain * DeltaSeconds);
    if (Powers->Endurance <= 0.f) {
      const FVector Away =
          WallNormal.IsNearlyZero() ? -GetActorForwardVector() : WallNormal;
      StopClimb();
      LaunchCharacter(Away * 250.f + FVector::UpVector * 100.f, true, true);
      Powers->MulticastText(TEXT("Out of Endurance: you lose your grip"),
                            FLinearColor(0.4f, 0.6f, 1.f));
      return;
    }
  }
  if (TraceWall(Hit, 40.f, 90.f)) {
    // follow the wall's surface and stay pressed against it
    WallNormal =
        FVector(Hit.ImpactNormal.X, Hit.ImpactNormal.Y, 0.f).GetSafeNormal();
    SetActorRotation(FRotator(0.f, (-WallNormal).Rotation().Yaw, 0.f));
    const float Gap =
        Hit.Distance - GetCapsuleComponent()->GetScaledCapsuleRadius() - 5.f;
    AddActorWorldOffset(-WallNormal * FMath::Clamp(Gap, -10.f, 10.f), true);
    UpdateClimbAnim();
    return;
  }
  // wall ended above the chest: climbed to the top -> vault onto the ledge
  const FVector Over = -WallNormal;
  StopClimb();
  if (MoveInput.Y > 0.f) {
    LaunchCharacter(Over * 350.f + FVector::UpVector * 550.f, true, true);
  }
}

ACoHGameMode::ACoHGameMode() {
  DefaultPawnClass = ACoHHeroCharacter::StaticClass();
  // zone-to-zone monorail: keep player controllers and ride through the
  // transition level (L_MonorailRide) while the next zone loads
  bUseSeamlessTravel = true;
}

void ACoHGameMode::InitGame(const FString &MapName, const FString &Options,
                            FString &ErrorMessage) {
  Super::InitGame(MapName, Options, ErrorMessage);
  UCoHFrontend *Front = UCoHFrontend::Get(this);
  ServerName = UGameplayStatics::HasOption(Options, TEXT("ServerName"))
                   ? CoHLobby::DecodeOption(UGameplayStatics::ParseOption(
                         Options, TEXT("ServerName")))
               : Front ? Front->HostedName()
                       : FString();
  ServerPassword = UGameplayStatics::HasOption(Options, TEXT("Password"))
                       ? CoHLobby::DecodeOption(UGameplayStatics::ParseOption(
                             Options, TEXT("Password")))
                   : Front ? Front->HostedPassword()
                           : FString();
  if (Front)
    Front->RememberHosted(ServerName, ServerPassword);
}

void ACoHGameMode::PreLogin(const FString &Options, const FString &Address,
                            const FUniqueNetIdRepl &UniqueId,
                            FString &ErrorMessage) {
  Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
  if (!ErrorMessage.IsEmpty() || ServerPassword.IsEmpty())
    return;
  const FString Given = CoHLobby::DecodeOption(
      UGameplayStatics::ParseOption(Options, TEXT("Password")));
  if (Given != ServerPassword) {
    // the lobby turns this code into "Wrong password"
    ErrorMessage = TEXT("WRONG_PASSWORD");
    UE_LOG(LogTemp, Log, TEXT("CoH lobby: turned away %s (wrong password)"),
           *Address);
  }
}

UClass *ACoHGameMode::GetDefaultPawnClassForController_Implementation(
    AController *InController) {
  const UCoHFrontend *Front = UCoHFrontend::Get(this);
  if (Front && Front->IsFrontendMap(GetWorld()))
    return nullptr;
  return Super::GetDefaultPawnClassForController_Implementation(InController);
}

void ACoHGameMode::StartPlay() {
  Super::StartPlay();
  UWorld *W = GetWorld();
  const UCoHFrontend *Front = UCoHFrontend::Get(this);
  if (Front && Front->IsFrontendMap(W))
    return; // the HQ lobby: no villains
  if (W &&
      W->GetMapName().Contains(TEXT("MonorailRide"), ESearchCase::IgnoreCase))
    return; // transit tunnel: no street spawns
  if (W && !TActorIterator<ACoHEnemySpawner>(W)) {
    W->SpawnActor<ACoHEnemySpawner>(ACoHEnemySpawner::StaticClass(),
                                    FTransform::Identity);
    UE_LOG(LogTemp, Log, TEXT("CoH: no enemy spawner on the map, added one"));
  }
  if (W && !ACoHStoryDirector::Get(W)) {
    W->SpawnActor<ACoHStoryDirector>(ACoHStoryDirector::StaticClass(),
                                     FTransform::Identity);
  }
  if (W && !ACoHCivilians::Get(W)) {
    W->SpawnActor<ACoHCivilians>(ACoHCivilians::StaticClass(),
                                 FTransform::Identity);
  }
  // the zone events (fires, raves, invasions): one director per world, the host
  // runs it
  if (W && !ACoHZoneEvents::Get(W))
    W->SpawnActor<ACoHZoneEvents>(ACoHZoneEvents::StaticClass(),
                                  FTransform::Identity);
  // Nemesis & Archvillain director (ambushes, Zigursky breakouts & Showdown
  // lairs)
  if (W && !ACoHNemesisDirector::Get(W))
    W->SpawnActor<ACoHNemesisDirector>(ACoHNemesisDirector::StaticClass(),
                                       FTransform::Identity);
  // Iconic Paragon City Hero Trainers (Ms. Liberty, Back Alley Brawler, Blue
  // Steel...)
  if (W && !ACoHTrainerManager::Get(W))
    W->SpawnActor<ACoHTrainerManager>(ACoHTrainerManager::StaticClass(),
                                      FTransform::Identity);
  // Walkable War Wall Zone Gates (seamless cross-zone warps on L_ParagonCity,
  // ServerTravel standalone)
  if (W && !ACoHZoneGateManager::Get(W))
    W->SpawnActor<ACoHZoneGateManager>(ACoHZoneGateManager::StaticClass(),
                                       FTransform::Identity);
  // Universal Day/Night Director (drives sun/moon, night ambient floor, and
  // MPC_CoH Night on all 19 zones)
  if (W && !ACoHDayNightDirector::Get(W))
    W->SpawnActor<ACoHDayNightDirector>(ACoHDayNightDirector::StaticClass(),
                                        FTransform::Identity);
  // Zone-wide pooled Auto-Streetlights (instanced poles + 22 camera-pooled
  // night spotlights)
  if (W && !ACoHStreetLightManager::Get(W))
    W->SpawnActor<ACoHStreetLightManager>(ACoHStreetLightManager::StaticClass(),
                                          FTransform::Identity);
  // Zero-risk HD Nanite Foliage & Curbside Parked HD Cars across all imported
  // CoH zones
  if (W && !ACoHZonePropUpgrader::Get(W))
    W->SpawnActor<ACoHZonePropUpgrader>(ACoHZonePropUpgrader::StaticClass(),
                                        FTransform::Identity);
}

AActor *ACoHGameMode::ChoosePlayerStart_Implementation(AController *Player) {
  // Arrive=Monorail: inside the waiting train. Otherwise never there: the
  // MonorailArrival starts sit in the closed station room (playtests 1 and 3
  // put the host in it, walled in), so a normal join uses the other starts.
  const FString Arrive =
      UGameplayStatics::ParseOption(OptionsString, TEXT("Arrive"));
  const bool bByMonorail = Arrive == TEXT("Monorail");
  // Arrive=Gate_<zone>_<gate>: the one world's zone-gate starts (tagged
  // Gate_...), never used otherwise
  const bool bByGate = Arrive.StartsWith(TEXT("Gate_"));
  TArray<APlayerStart *> Starts;
  for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It) {
    const FString Tag = It->PlayerStartTag.ToString();
    const bool bGate = Tag.StartsWith(TEXT("Gate_"));
    if (bByGate ? Tag.Equals(Arrive, ESearchCase::IgnoreCase)
                : (!bGate && (It->PlayerStartTag == TEXT("MonorailArrival")) ==
                                 bByMonorail)) {
      Starts.Add(*It);
    }
  }
  if (Starts.Num()) {
    // On the 19-zone open world (L_ParagonCity), always prefer Atlas Park (city_01_01 near origin)
    // instead of picking a random distant zone like Peregrine Island's harbor!
    const bool bOneWorld =
        GetWorld() &&
        GetWorld()->GetMapName().Contains(TEXT("ParagonCity"),
                                          ESearchCase::IgnoreCase);
    if (bOneWorld && !bByMonorail && !bByGate) {
      TArray<APlayerStart *> AtlasStarts;
      for (APlayerStart *S : Starts) {
        const FVector L = S->GetActorLocation();
        if (FVector2D(L.X, L.Y).Size() <= 85000.f)
          AtlasStarts.Add(S);
      }
      if (AtlasStarts.Num() > 0) {
        Starts = MoveTemp(AtlasStarts);
      } else {
        Starts.Sort([](const APlayerStart &A, const APlayerStart &B) {
          return FVector2D(A.GetActorLocation()).SizeSquared() <
                 FVector2D(B.GetActorLocation()).SizeSquared();
        });
        Starts.SetNum(1);
      }
    }
    APlayerStart *Pick = Starts[FMath::RandRange(0, Starts.Num() - 1)];
    UE_LOG(LogTemp, Log, TEXT("CoH start: %s at %s (%d %s starts)"),
           *Pick->GetName(), *Pick->GetActorLocation().ToCompactString(),
           Starts.Num(),
           bByMonorail ? TEXT("monorail")
           : bByGate   ? TEXT("gate")
                       : TEXT("street"));
    return Pick;
  }
  return Super::ChoosePlayerStart_Implementation(Player);
}

void ACoHHeroCharacter::ServerChooseMonorailDestination_Implementation(
    ARebornMonorail *Train, int32 Destination) {
  if (Train) {
    Train->ChooseDestination(Destination, this);
  }
}

void ACoHHeroCharacter::ServerChooseMonorailStop_Implementation(
    ARebornMonorail *Train, int32 StopIndex) {
  if (Train) {
    Train->ChooseStop(StopIndex, this);
  }
}

void ACoHHeroCharacter::LandPunch() {
  TArray<FHitResult> Hits;
  FCollisionObjectQueryParams Objects;
  Objects.AddObjectTypesToQuery(ECC_Pawn);
  FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHBrawl), false, this);
  const FVector Start = GetActorLocation() + GetActorForwardVector() * 40.f;
  GetWorld()->SweepMultiByObjectType(
      Hits, Start, Start + GetActorForwardVector() * 140.f, FQuat::Identity,
      Objects, FCollisionShape::MakeSphere(60.f), Params);
  TSet<AActor *> Damaged;
  for (const FHitResult &Hit : Hits) {
    auto *Enemy = Cast<ACoHCombatEnemy>(Hit.GetActor());
    if (!Enemy || Enemy->IsDead() || Damaged.Contains(Enemy) ||
        (Enemy->Powers && Enemy->Powers->bPlayerSide))
      continue; // not our own pets
    FHitResult Block;
    if (GetWorld()->LineTraceSingleByChannel(
            Block, Start, Enemy->GetActorLocation(), ECC_Visibility, Params) &&
        Block.GetActor() != Enemy)
      continue;
    Damaged.Add(Enemy);
    UGameplayStatics::ApplyDamage(
        Enemy, bUppercutPunch ? UppercutDamage : BrawlDamage, GetController(),
        this, UDamageType::StaticClass());
    if (bUppercutPunch)
      Enemy->LaunchRagdoll(GetActorForwardVector() * 250.f +
                           FVector(0, 0, UppercutLaunchSpeed));
  }
}
float ACoHHeroCharacter::TakeDamage(float Damage, const FDamageEvent &Event,
                                    AController *EventInstigator,
                                    AActor *Causer) {
  // all damage goes through the power component (resistance, numbers, defeat)
  if (Damage <= 0.f || !Powers)
    return 0.f;
  AActor *Who = EventInstigator && EventInstigator->GetPawn()
                    ? EventInstigator->GetPawn()
                    : Causer;
  const float Done = Powers->ApplyDamage(Damage, ECoHDamage::Smashing, Who);
  Health = Powers->Health;
  return Done;
}

void ACoHHeroCharacter::OnDefeatedBy(AActor *Causer) {
  LastDefeatedByName.Empty();
  LastDefeatedNemesisNote.Empty();
  AActor *Credit = ACoHCombatEnemy::CreditFor(Causer);
  if (ACoHCombatEnemy *Killer = Cast<ACoHCombatEnemy>(Credit)) {
    LastDefeatedByName =
        !Killer->RivalDisplayName.IsEmpty()
            ? Killer->RivalDisplayName
            : (Killer->Powers && !Killer->Powers->DisplayName.IsEmpty()
                   ? Killer->Powers->DisplayName
                   : Killer->Villain);
    if (UCoHNemesisSubsystem *NemSub = UCoHNemesisSubsystem::Get(this)) {
      FCoHRivalRecord Rec;
      bool bNewRival = false;
      const FString LastPow = (Powers && !Powers->LastPowerUsed.IsNone())
                                  ? Powers->LastPowerUsed.ToString()
                                  : FString();
      const ECoHDamage DmgType =
          Powers ? Powers->LastDamageTakenType : ECoHDamage::Smashing;
      if (NemSub->RecordHeroDefeatedBy(this, Killer, LastPow, DmgType, Rec,
                                       bNewRival)) {
        LastDefeatedByName = Rec.Name;
        LastDefeatedNemesisNote =
            bNewRival
                ? FString::Printf(
                      TEXT("NEW RIVAL MARKED: %s (%s) — Watch for them to "
                           "attempt an escape next time you clash!"),
                      *Rec.Name, *Rec.Faction)
                : FString::Printf(TEXT("NEMESIS PROMOTED: %s climbed to Stage "
                                       "%d (%s) & adapted to %s damage!"),
                                  *Rec.Name, Rec.Stage,
                                  *FCoHRivalRecord::StageTitle(Rec.Stage),
                                  *Rec.AdaptedDamage);
      }
    }
  } else if (Credit) {
    LastDefeatedByName = Credit->GetName();
  }
  OnDefeated();
}

void ACoHHeroCharacter::OnDefeated() {
  PunchTimeLeft = 0.f;
  bQueuedPunch = false;
  if (bClimbing)
    StopClimb();
  bFlight = false;
  ApplyMovementMode();
  PushTravel();
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->SetMovementMode(MOVE_Walking);
  if (Progress)
    Progress->OnDefeatedByVillains();
  bDowned = true;
  OnRep_Downed();
  Powers->MulticastText(
      TEXT("Defeated! Press H to go to the hospital, or wait for a teammate"),
      FLinearColor(1.f, 0.4f, 0.35f));
}

void ACoHHeroCharacter::OnRep_Downed() {
  // every PC: the body goes limp where it fell, and gets up again when revived
  UCoHActiveRagdoll *Rag = UCoHActiveRagdoll::Of(this);
  if (bDowned) {
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
    if (!bDownedMeshSaved && !(Rag && Rag->IsPhysical())) {
      DownedMeshRel = GetMesh()->GetRelativeTransform();
      bDownedMeshSaved = true;
    }
    if (Rag)
      Rag->StartRagdoll(FVector::ZeroVector, true);
  } else {
    if (Rag && Rag->IsPhysical())
      Rag->StopPhysics();
    GetMesh()->AttachToComponent(
        GetCapsuleComponent(),
        FAttachmentTransformRules::KeepRelativeTransform);
    if (bDownedMeshSaved) {
      GetMesh()->SetRelativeTransform(DownedMeshRel);
      bDownedMeshSaved = false;
    }
    GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    RestoreLocomotion();
  }
}

void ACoHHeroCharacter::OnRevived() {
  bDowned = false;
  OnRep_Downed();
  Health = Powers->Health;
}

void ACoHHeroCharacter::GoHospital() {
  if (bDowned)
    ServerHospital();
}

void ACoHHeroCharacter::ServerHospital_Implementation() {
  if (!bDowned || !Powers)
    return;
  // the original: wake up in the nearest hospital, healed (the debt was taken
  // at the defeat)
  FVector At = RespawnLocation;
  const UCoHStory *S = UCoHStory::Get(this);
  FVector Bed, From = GetActorLocation();
  // defeated inside a mission map: the hospital of the zone its door is in
  if (ACoHStoryDirector *D = ACoHStoryDirector::Get(GetWorld())) {
    FVector Door;
    if (D->LeaveForHospital(this, Door))
      From = Door;
  }
  if (S && S->NearestHospital(this, From, Bed)) {
    // only a bed with ground under it (its tile streamed in); else the start
    // point
    FHitResult Hit;
    FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHHospital), true, this);
    if (GetWorld()->LineTraceSingleByObjectType(
            Hit, Bed + FVector(0, 0, 300.f), Bed - FVector(0, 0, 5000.f),
            FCollisionObjectQueryParams(ECC_WorldStatic), Q))
      At = Hit.ImpactPoint +
           FVector(0, 0,
                   GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 10.f);
  }
  Powers->Reset();
  Health = Powers->Health;
  bDowned = false;
  OnRep_Downed();
  SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
  Powers->MulticastText(TEXT("You wake up in the hospital"),
                        FLinearColor(0.6f, 0.85f, 1.f));
}

void ACoHHeroCharacter::PlayPowerAnimation(int32 Kind, float Duration,
                                           int32 AnimIndex,
                                           const FSoftObjectPath &Clip,
                                           bool bMirror) {
  if (bClimbing)
    return;
  if (!CoHBodyType.IsEmpty()) {
    // Support custom #001-#161 Mixamo power clips retargeted onto CoH
    // male/fem/huge!
    UAnimSequenceBase *CoHCustomClip = nullptr;
    if (Clip.IsValid()) {
      UAnimSequenceBase *Direct = Cast<UAnimSequenceBase>(Clip.TryLoad());
      if (Direct && GetMesh() && GetMesh()->GetSkeletalMeshAsset() &&
          Direct->GetSkeleton() ==
              GetMesh()->GetSkeletalMeshAsset()->GetSkeleton()) {
        CoHCustomClip = Direct;
      } else {
        const FString AssetName = Clip.GetAssetName();
        if (!AssetName.IsEmpty()) {
          const FString CoHPath =
              FString::Printf(TEXT("/Game/CoH/Anims/Powers/CoH/%s/%s.%s"),
                              *CoHBodyType.ToLower(), *AssetName, *AssetName);
          CoHCustomClip = LoadObject<UAnimSequenceBase>(
              nullptr, *CoHPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
        }
      }
    }
    if (CoHCustomClip) {
      FCoHAnimSegment Seg;
      Seg.Clip = CoHCustomClip;
      Seg.End = CoHCustomClip->GetPlayLength();
      const float FullLen = FMath::Max(0.4f, CoHCustomClip->GetPlayLength());
      const float Time = bShowcase ? FullLen : FMath::Max(0.4f, Duration);
      const float Rate =
          bShowcase ? 1.f : FMath::Clamp(FullLen / Time, 0.65f, 2.2f);
      if (UCoHBodyAnim *A = BodyAnim()) {
        if (bShowcase) {
          ShowcaseOneShotLeft = 0.f;
        }
        A->PlaySegments({Seg}, Rate, bMirror);
        A->MarkCombat();
        PunchTimeLeft = Time;
        bPunchLanded = true;
        bQueuedPunch = false;
        UCharacterMovementComponent *CM = GetCharacterMovement();
        if (!CM->IsFalling() && !CM->IsFlying()) {
          CM->StopMovementImmediately();
          CM->DisableMovement();
        }
      }
      return;
    }
    // a CoH body with no original moves for the power (inherents such as Brawl
    // are not in power_anims.json): the preset's attack clip, never a clip of
    // another skeleton (that shows the reference T-pose)
    const UCoHGameRules *R = UCoHGameRules::Get(this);
    FCoHAnimSegment Seg;
    Seg.Clip =
        R ? R->ClipIn(R->PresetRoot / CoHBodyType / BodyPreset, TEXT("attack"))
          : nullptr;
    if (Seg.Clip) {
      Seg.End = Seg.Clip->GetPlayLength();
      PlayMoves({Seg}, FMath::Max(0.4f, Duration));
    } else
      UE_LOG(LogTemp, Warning,
             TEXT("CoH hero: no moves and no attack clip for %s"), *BodyPreset);
    return;
  }
  const TArray<FSoftObjectPath> &Set =
      Kind == 4   ? SelfAnims
      : Kind == 3 ? (ThrowAnims.Num() ? ThrowAnims : RangedAnims)
      : Kind == 2 ? (AreaAnims.Num() ? AreaAnims : PunchAnims)
      : Kind == 1 ? (RangedAnims.Num() ? RangedAnims : PunchAnims)
                  : PunchAnims;
  UAnimSequenceBase *Anim =
      Clip.IsValid() ? Cast<UAnimSequenceBase>(Clip.TryLoad()) : nullptr;

  auto IsMainMeshAnim = [&](const UAnimSequenceBase *A) -> bool {
    return A && GetMesh() && GetMesh()->GetSkeletalMeshAsset() &&
           A->GetSkeleton() &&
           A->GetSkeleton() == GetMesh()->GetSkeletalMeshAsset()->GetSkeleton();
  };

  if (Anim && !IsMainMeshAnim(Anim)) {
    Anim = nullptr; // avoid T-posing if a clip targets a different skeleton
  }
  if (!Anim && Set.Num()) {
    const int32 Pick = AnimIndex >= 0
                           ? AnimIndex % Set.Num()
                           : (Kind == 0 ? ComboStep++ % Set.Num()
                                        : FMath::RandRange(0, Set.Num() - 1));
    Anim = Cast<UAnimSequenceBase>(Set[Pick].TryLoad());
  }
  if (!Anim)
    return;
  if (CustomRetargetMeshComp) {
    if (UCoHMixamoRetargetAnim *MixAnim = Cast<UCoHMixamoRetargetAnim>(
            CustomRetargetMeshComp->GetAnimInstance())) {
      MixAnim->SetMirrorActive(bMirror);
    }
  }
  // Showcase pedestal plays at natural 1x full length; combat fits power
  // Duration
  const float FullLen = FMath::Max(0.4f, Anim->GetPlayLength());
  const float Time = bShowcase ? FullLen : FMath::Max(0.4f, Duration);
  const float Rate =
      bShowcase ? 1.f : FMath::Clamp(FullLen / Time, 0.65f, 2.2f);
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  GetMesh()->PlayAnimation(Anim, false);
  GetMesh()->SetPlayRate(Rate);
  PunchTimeLeft = Time;
  if (bShowcase) {
    ShowcaseOneShotLeft = 0.f;
  }
  bPunchLanded = true; // no brawl hit: the power system applies the effects
  bQueuedPunch = false;
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
}

bool ACoHHeroCharacter::PreviewAnimation(const FString &ClipNameOrPath,
                                         bool bMirror) {
  UAnimSequenceBase *Anim = Cast<UAnimSequenceBase>(
      UCoHPowerComponent::FindClip(ClipNameOrPath).TryLoad());
  if (!Anim || bClimbing)
    return false;
  if (CustomRetargetMeshComp) {
    if (UCoHMixamoRetargetAnim *MixAnim = Cast<UCoHMixamoRetargetAnim>(
            CustomRetargetMeshComp->GetAnimInstance())) {
      MixAnim->SetMirrorActive(bMirror);
    }
  }
  // at its own speed (a power fits a clip to its activation time instead)
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  GetMesh()->PlayAnimation(Anim, false);
  GetMesh()->SetPlayRate(1.f);
  PunchTimeLeft = FMath::Max(0.2f, Anim->GetPlayLength());
  bPunchLanded = true;
  bQueuedPunch = false;
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
  return true;
}

float ACoHHeroCharacter::ReleaseTime(const UAnimSequenceBase *Clip,
                                     bool *bFromNotify) {
  if (bFromNotify)
    *bFromNotify = false;
  if (!Clip)
    return 0.f;
  for (const FAnimNotifyEvent &N : Clip->Notifies) {
    const FString Name = N.NotifyName.ToString();
    if (Name.Contains(TEXT("CoHRelease")) ||
        Name.Equals(TEXT("Release"), ESearchCase::IgnoreCase) ||
        Name.Equals(TEXT("Fire"), ESearchCase::IgnoreCase) ||
        Name.Equals(TEXT("Hit"), ESearchCase::IgnoreCase)) {
      if (bFromNotify)
        *bFromNotify = true;
      return N.GetTriggerTime();
    }
  }
  return Clip->GetPlayLength() * 0.45f;
}

bool ACoHHeroCharacter::AddSkeletonSocket(USkeleton *Skeleton, FName Socket,
                                          FName Bone, FVector Location) {
#if WITH_EDITOR
  if (!Skeleton ||
      Skeleton->GetReferenceSkeleton().FindBoneIndex(Bone) == INDEX_NONE)
    return false;
  USkeletalMeshSocket *S = Skeleton->FindSocket(Socket);
  if (!S) {
    S = NewObject<USkeletalMeshSocket>(Skeleton);
    S->SocketName = Socket;
    Skeleton->Sockets.Add(S);
  }
  S->BoneName = Bone;
  S->RelativeLocation = Location;
  Skeleton->MarkPackageDirty();
  return true;
#else
  return false;
#endif
}

void ACoHHeroCharacter::ToggleAnimBench() {
  if (Hud)
    Hud->ToggleBench();
}

void ACoHHeroCharacter::CycleTarget() {
  if (!Powers)
    return;
  // as in the original: the first Tab takes the nearest foe, each further Tab
  // the next nearest, wrapping round; Shift+Tab goes back. Every living foe
  // within 200 ft counts, in view or not (allies and the defeated never do).
  TArray<TPair<float, AActor *>> Foes;
  for (TActorIterator<ACharacter> It(GetWorld()); It; ++It) {
    const UCoHPowerComponent *C = UCoHPowerComponent::Of(*It);
    if (!C || C->bPlayerSide == Powers->bPlayerSide || C->IsDefeated())
      continue;
    const float D = FVector::Dist(GetActorLocation(), It->GetActorLocation());
    if (D > 200.f * 30.48f)
      continue;
    Foes.Add({D, *It});
  }
  Foes.Sort([](const TPair<float, AActor *> &A,
               const TPair<float, AActor *> &B) { return A.Key < B.Key; });
  const double Now = GetWorld()->GetTimeSeconds();
  const APlayerController *PC = Cast<APlayerController>(GetController());
  const bool bBack = PC && (PC->IsInputKeyDown(EKeys::LeftShift) ||
                            PC->IsInputKeyDown(EKeys::RightShift));
  // a fresh press (2 s since the last) or a lost target starts at the nearest
  int32 Current = INDEX_NONE;
  for (int32 i = 0; i < Foes.Num(); ++i)
    if (Foes[i].Value == Powers->Target.Get()) {
      Current = i;
      break;
    }
  const bool bCycling = Now - LastTabTime < 2.0 && Current != INDEX_NONE;
  LastTabTime = Now;
  if (Foes.Num() == 0) {
    Powers->Target = nullptr;
    UE_LOG(LogTemp, Log, TEXT("CoH key: Tab -> no foe within 200 ft"));
    return;
  }
  const int32 Next =
      bCycling ? (Current + (bBack ? Foes.Num() - 1 : 1)) % Foes.Num() : 0;
  Powers->Target = Foes[Next].Value;
  UE_LOG(LogTemp, Log, TEXT("CoH key: %sTab -> target %s at %.0f m (%d of %d)"),
         bBack ? TEXT("Shift+") : TEXT(""), *GetNameSafe(Foes[Next].Value),
         Foes[Next].Key / 100.f, Next + 1, Foes.Num());
}

void ACoHHeroCharacter::UpdateTargetRing() {
  if (!Powers || GetNetMode() == NM_DedicatedServer)
    return;
  AActor *T = Powers->Target.Get();
  if (!TargetRing && T) {
    FActorSpawnParameters SP;
    SP.Owner = this;
    SP.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TargetRing = GetWorld()->SpawnActor<ACoHTargetRing>(
        T->GetActorLocation(), FRotator::ZeroRotator, SP);
  }
  if (TargetRing)
    TargetRing->Follow(T, this);
}

void ACoHHeroCharacter::SelectTarget(const FInputActionValue &) {
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!PC || !Powers)
    return;
  // the aim ray: through the cursor when it shows, else the screen centre
  FVector Origin, Dir;
  bool bRay = false;
  if (PC->bShowMouseCursor)
    bRay = PC->DeprojectMousePositionToWorld(Origin, Dir);
  if (!bRay) {
    int32 W = 0, H = 0;
    PC->GetViewportSize(W, H);
    bRay = PC->DeprojectScreenPositionToWorld(W * 0.5f, H * 0.5f, Origin, Dir);
  }
  if (!bRay)
    return;
  if (Hud && Hud->TryPickPoint(Origin, Dir))
    return; // the customize panel's pick of a cast point
  // whoever the ray passes closest to: the whole body counts (feet to head,
  // a generous capsule, looser further out), and only real geometry in front
  // of them blocks the pick (complex collision: the original tiles' simple
  // collision boxes take in the air above the streets)
  const FVector RayEnd = Origin + Dir * 10000.f;
  AActor *Best = nullptr;
  float BestScore = TNumericLimits<float>::Max();
  for (TActorIterator<ACharacter> It(GetWorld()); It; ++It) {
    if (*It == this)
      continue;
    const UCoHPowerComponent *C = UCoHPowerComponent::Of(*It);
    if (!C || C->IsDefeated())
      continue;
    const FVector P = It->GetActorLocation();
    const float Half =
        It->GetCapsuleComponent()
            ? It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()
            : 90.f;
    FVector OnRay, OnBody;
    FMath::SegmentDistToSegmentSafe(Origin, RayEnd, P - FVector(0, 0, Half),
                                    P + FVector(0, 0, Half), OnRay, OnBody);
    const float Along = FVector::DotProduct(OnRay - Origin, Dir);
    if (Along < 0.f)
      continue;
    const float Off = FVector::Dist(OnRay, OnBody);
    const float Tol = 70.f + Along * 0.02f;
    if (Off > Tol)
      continue;
    FHitResult Block;
    FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHPick), true, this);
    Q.AddIgnoredActor(*It);
    if (GetWorld()->LineTraceSingleByObjectType(
            Block, Origin, OnBody, FCollisionObjectQueryParams(ECC_WorldStatic),
            Q) &&
        !Cast<AVolume>(Block.GetActor()) &&
        Block.Distance < FVector::Dist(Origin, OnBody) - 60.f)
      continue;
    const float Score = Off / Tol + Along / 10000.f;
    if (Score < BestScore) {
      BestScore = Score;
      Best = *It;
    }
  }
  // contacts, story people, hostages and this hero's mission markers are not
  // combat characters: a click on one talks to it / uses it, as in the original
  AActor *StoryPick = nullptr;
  auto ConsiderStory = [&](AActor *A, float Height) {
    const FVector Feet = A->GetActorLocation();
    FVector OnRay, OnBody;
    FMath::SegmentDistToSegmentSafe(Origin, RayEnd, Feet - FVector(0, 0, 20.f),
                                    Feet + FVector(0, 0, Height), OnRay,
                                    OnBody);
    const float Along = FVector::DotProduct(OnRay - Origin, Dir);
    if (Along < 0.f)
      return;
    const float Tol = 70.f + Along * 0.02f;
    const float Off = FVector::Dist(OnRay, OnBody);
    if (Off > Tol)
      return;
    FHitResult Block;
    FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHPick), true, this);
    Q.AddIgnoredActor(A);
    if (GetWorld()->LineTraceSingleByObjectType(
            Block, Origin, OnBody, FCollisionObjectQueryParams(ECC_WorldStatic),
            Q) &&
        !Cast<AVolume>(Block.GetActor()) &&
        Block.Distance < FVector::Dist(Origin, OnBody) - 60.f)
      return;
    const float Score = Off / Tol + Along / 10000.f;
    if (Score < BestScore) {
      BestScore = Score;
      StoryPick = A;
    }
  };
  for (TActorIterator<ACoHStoryNPC> It(GetWorld()); It; ++It)
    ConsiderStory(*It, 190.f);
  for (TActorIterator<ACoHMissionMarker> It(GetWorld()); It; ++It)
    if (It->ForHero.Get() == this ||
        UCoHSocial::SameTeam(It->ForHero.Get(), this))
      ConsiderStory(*It, 220.f);
  if (StoryPick) {
    UE_LOG(LogTemp, Log, TEXT("CoH key: Left mouse -> interact %s"),
           *GetNameSafe(StoryPick));
    // a contact or story person becomes the selection too (its ring shows), as
    // in the original; mission markers are only used
    if (Cast<ACoHStoryNPC>(StoryPick))
      Powers->Target = StoryPick;
    if (Story)
      Story->InteractWith(StoryPick);
    return;
  }
  // a click on empty ground clears the target, as in the original
  UE_LOG(LogTemp, Log, TEXT("CoH key: Left mouse -> select %s"),
         Best ? *GetNameSafe(Best) : TEXT("nothing (target cleared)"));
  Powers->Target = Best;
}

void ACoHHeroCharacter::PlayHitReaction(float Amount) {
  // never cut a power animation, a climb or flight; at most every 0.6 s
  if (bClimbing || bFlight || PunchTimeLeft > 0.f)
    return;
  const double Now = GetWorld()->GetTimeSeconds();
  if (Now < NextHitReact)
    return;
  if (!CoHBodyType.IsEmpty()) {
    // C_HitQuick on the original body
    const UCoHGameRules *R = UCoHGameRules::Get(this);
    FCoHAnimSegment Hit;
    Hit.Clip =
        R ? R->ClipIn(R->PresetRoot / CoHBodyType / BodyPreset, TEXT("hit"))
          : nullptr;
    if (Hit.Clip) {
      NextHitReact = Now + 0.6;
      Hit.End = Hit.Clip->GetPlayLength();
      PlayMoves({Hit}, 0.f);
    }
    return;
  }
  if (HitReactAnims.Num() == 0)
    return;
  NextHitReact = Now + 0.6;
  const bool bHeavy = Powers && Amount > Powers->MaxHealth * 0.12f;
  const int32 Pick = bHeavy || HitReactAnims.Num() == 1
                         ? 0
                         : FMath::RandRange(1, HitReactAnims.Num() - 1);
  UAnimSequenceBase *Anim =
      Cast<UAnimSequenceBase>(HitReactAnims[Pick].TryLoad());
  if (!Anim)
    return;
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  GetMesh()->PlayAnimation(Anim, false);
  GetMesh()->SetPlayRate(1.f);
  // a short stagger: movement pauses, then locomotion takes over again
  PunchTimeLeft = FMath::Min(Anim->GetPlayLength(), bHeavy ? 0.8f : 0.45f);
  bPunchLanded = true;
  bQueuedPunch = false;
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
}

void ACoHHeroCharacter::Interact() {
  if (bDowned)
    return;
  if (UWorld *W = GetWorld()) {
    // 1. Hero Trainers (Ms. Liberty, Back Alley Brawler, Blue Steel,
    // Positron...)
    if (ACoHTrainerNPC *Trainer = ACoHTrainerManager::FindNearestTrainer(
            W, GetActorLocation(), 420.f)) {
      if (TrainerDialogWidget.IsValid())
        CloseTrainerDialog();
      else
        OpenTrainerDialog(Trainer);
      return;
    }
    // 2. Crimson Nemesis Showdown Lair Doors (or Exit doors inside a Showdown
    // lair)
    for (TActorIterator<ACoHNemesisDoor> It(W); It; ++It) {
      if (FVector::Dist(It->GetActorLocation(), GetActorLocation()) <= 420.f) {
        ServerInteractNemesisDoor();
        return;
      }
    }
  }
  if (Story)
    Story->Interact();
}

void ACoHHeroCharacter::OpenTrainerDialog(ACoHTrainerNPC *Trainer) {
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!PC || !PC->IsLocalController() || !GEngine || !GEngine->GameViewport)
    return;
  CloseTrainerDialog();
  TrainerDialogWidget = SNew(SCoHTrainerDialog)
                            .PlayerController(PC)
                            .Trainer(Trainer)
                            .OnClose(FSimpleDelegate::CreateUObject(
                                this, &ACoHHeroCharacter::CloseTrainerDialog));
  GEngine->GameViewport->AddViewportWidgetContent(
      TrainerDialogWidget.ToSharedRef(), 45);
}

void ACoHHeroCharacter::CloseTrainerDialog() {
  if (TrainerDialogWidget.IsValid() && GEngine && GEngine->GameViewport) {
    GEngine->GameViewport->RemoveViewportWidgetContent(
        TrainerDialogWidget.ToSharedRef());
  }
  TrainerDialogWidget.Reset();
}

void ACoHHeroCharacter::ToggleLocationHud() {
  if (LocationHudWidget.IsValid())
    LocationHudWidget->ToggleVisible();
}

void ACoHHeroCharacter::OpenIssueTagModal() {
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!PC || !PC->IsLocalController() || !GEngine || !GEngine->GameViewport)
    return;
  CloseIssueListModal();
  CloseIssueTagModal();
  IssueTagModalWidget = SNew(SCoHIssueTagModal)
                            .PlayerController(PC)
                            .OnClose(FSimpleDelegate::CreateUObject(
                                this, &ACoHHeroCharacter::CloseIssueTagModal));
  GEngine->GameViewport->AddViewportWidgetContent(
      IssueTagModalWidget.ToSharedRef(), 48);
  FInputModeGameAndUI Mode;
  Mode.SetWidgetToFocus(IssueTagModalWidget);
  Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
  PC->SetInputMode(Mode);
  PC->bShowMouseCursor = true;
}

void ACoHHeroCharacter::CloseIssueTagModal() {
  if (IssueTagModalWidget.IsValid() && GEngine && GEngine->GameViewport) {
    GEngine->GameViewport->RemoveViewportWidgetContent(
        IssueTagModalWidget.ToSharedRef());
  }
  IssueTagModalWidget.Reset();
  if (APlayerController *PC = Cast<APlayerController>(GetController()))
    RestoreGameInput(PC);
}

void ACoHHeroCharacter::OpenIssueListModal() {
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!PC || !PC->IsLocalController() || !GEngine || !GEngine->GameViewport)
    return;
  CloseIssueTagModal();
  CloseIssueListModal();
  IssueListModalWidget =
      SNew(SCoHIssueListModal)
          .PlayerController(PC)
          .OnClose(FSimpleDelegate::CreateUObject(
              this, &ACoHHeroCharacter::CloseIssueListModal));
  GEngine->GameViewport->AddViewportWidgetContent(
      IssueListModalWidget.ToSharedRef(), 48);
}

void ACoHHeroCharacter::CloseIssueListModal() {
  if (IssueListModalWidget.IsValid() && GEngine && GEngine->GameViewport) {
    GEngine->GameViewport->RemoveViewportWidgetContent(
        IssueListModalWidget.ToSharedRef());
  }
  IssueListModalWidget.Reset();
}

void ACoHHeroCharacter::ServerReportIssuePin_Implementation(
    const FString &Reporter, const FString &Category, const FString &Note,
    FVector LocCm, FRotator CamRot) {
  if (UCoHLocationTagSubsystem *Sub = UCoHLocationTagSubsystem::Get(this)) {
    Sub->AddRemotePin(GetWorld(), Reporter, Category, Note, LocCm, CamRot);
  }
}

void ACoHHeroCharacter::ToggleGMMode() {
  if (!HasAuthority()) {
    if (GEngine && IsLocallyControlled())
      GEngine->AddOnScreenDebugMessage(
          7199, 3.5f, FColor(255, 110, 110),
          TEXT("GM Mode is only available to the hosting player."));
    return;
  }
  ServerSetGMMode(!bGMMode);
}

void ACoHHeroCharacter::ServerSetGMMode_Implementation(bool bEnable) {
  if (!IsLocallyControlled()) {
    UE_LOG(LogTemp, Warning, TEXT("CoH GM Mode rejected for non-host player %s"),
           *GetName());
    return;
  }
  bGMMode = bEnable;
  if (Powers) {
    Powers->bUntouchable = bGMMode;
    static const FName GMTravelIds[] = {
        FName(TEXT("Pool.Flight.Fly")),
        FName(TEXT("Pool.Speed.Super_Speed")),
        FName(TEXT("Pool.Leaping.Long_Jump")),
        FName(TEXT("Pool.Teleportation.Teleport")),
        FName(TEXT("Inherent.Inherent.Climb")),
    };
    if (bGMMode) {
      if (bDowned)
        Powers->Revive(1.f, this);
      Powers->Health = Powers->MaxHealth;
      Powers->Endurance = Powers->MaxEndurance;

      // Grant all CoH travel powers onto the hotbar while GM Mode is active
      if (SavedPreGMTray.Num() == 0)
        SavedPreGMTray = Powers->Tray;
      if (Powers->Tray.Num() < 10)
        Powers->Tray.SetNum(10);
      for (const FName &Pid : GMTravelIds) {
        if (!Powers->Owned.Contains(Pid)) {
          Powers->Owned.Add(Pid);
          GMGrantedPowers.AddUnique(Pid);
        }
      }
      // Put Fly, Super Speed, Long Jump, Teleport into slots 6..9 (keys 7,8,9,0) if not already on the tray
      for (int32 ti = 0; ti < 4; ++ti) {
        const FName Pid = GMTravelIds[ti];
        if (!Powers->Tray.Contains(Pid)) {
          int32 TargetSlot = 6 + ti;
          for (int32 s = 0; s < 10; ++s) {
            if (Powers->Tray[s].IsNone()) {
              TargetSlot = s;
              break;
            }
          }
          Powers->Tray[TargetSlot] = Pid;
        }
      }
    } else {
      // Restore pre-GM tray and remove temporary GM travel grants
      if (SavedPreGMTray.Num() > 0) {
        Powers->Tray = SavedPreGMTray;
        SavedPreGMTray.Reset();
      }
      for (const FName &Pid : GMGrantedPowers) {
        Powers->Owned.Remove(Pid);
      }
      GMGrantedPowers.Reset();
    }
  }
  // Immediately clear enemy aggro so NPCs drop target the instant GM stealth
  // activates
  if (bGMMode && GetWorld()) {
    for (TActorIterator<ACoHCombatEnemy> It(GetWorld()); It; ++It) {
      if (!It->bPet)
        It->DropInvisibleTarget(this);
    }
  }
  OnRep_GMMode();
  UE_LOG(LogTemp, Log, TEXT("CoH GM Mode -> %s for %s"),
         bGMMode ? TEXT("ON (Invisible to NPCs + All Travel Powers)")
                 : TEXT("OFF"),
         *GetName());
}

void ACoHHeroCharacter::OnRep_GMMode() {
  ApplyMovementMode();
  if (GEngine && IsLocallyControlled()) {
    GEngine->AddOnScreenDebugMessage(
        7199, 5.f, bGMMode ? FColor(80, 240, 255) : FColor(255, 200, 100),
        bGMMode
            ? TEXT("GM MODE ON: Travel Powers Added to Tray | Fly: Aim+W / "
                   "Space Up / X-Z-C Down | G Fly, R Speed, F Jump, T Teleport "
                   "| F6 Off")
            : TEXT("GM MODE OFF: Visible to NPCs & normal tray restored"));
  }
}

static FAutoConsoleCommandWithWorldAndArgs
    GCoHGMCmd(TEXT("coh.GM"),
              TEXT("Toggle GM Mode (invisible to NPCs + all travel powers "
                   "boosted). Optional: 0 or 1."),
              FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
                  [](const TArray<FString> &Args, UWorld *World) {
                    APlayerController *PC =
                        World ? World->GetFirstPlayerController() : nullptr;
                    ACoHHeroCharacter *Hero =
                        PC ? Cast<ACoHHeroCharacter>(PC->GetPawn()) : nullptr;
                    if (!Hero)
                      return;
                    if (Args.Num() > 0)
                      Hero->ServerSetGMMode(FCString::Atoi(*Args[0]) != 0);
                    else
                      Hero->ToggleGMMode();
                  }));

void ACoHHeroCharacter::ServerInteractNemesisDoor_Implementation() {
  if (bDowned)
    return;
  if (ACoHNemesisDirector *Dir = ACoHNemesisDirector::Get(GetWorld()))
    Dir->TryInteractDoor(this);
}

void ACoHHeroCharacter::ServerCommandPets_Implementation(uint8 Cmd,
                                                         uint8 Stance,
                                                         bool bChangeCmd,
                                                         bool bChangeStance,
                                                         AActor *TargetActor) {
  ACoHCombatEnemy::CommandPets(this, (ECoHPetCommand)Cmd, (ECoHPetStance)Stance,
                               bChangeCmd, bChangeStance, TargetActor);
}

void ACoHHeroCharacter::PerformTeleport() {
  if (bDowned || !IsLocallyControlled())
    return;
  UWorld *W = GetWorld();
  APlayerController *PC = Cast<APlayerController>(GetController());
  if (!W || !PC || !PC->PlayerCameraManager)
    return;
  const double Now = W->GetTimeSeconds();
  if (Now < NextTeleportAllowedAt)
    return;
  NextTeleportAllowedAt = Now + (bGMMode ? 0.20 : 1.1);

  const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
  const FVector CamDir = PC->PlayerCameraManager->GetCameraRotation().Vector();
  const float MaxRange =
      bGMMode ? 30000.f
              : 12000.f; // 300 m GM teleport, 120 m normal CoH Teleport
  const FVector TraceEnd = CamLoc + CamDir * MaxRange;

  FHitResult Hit;
  FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHTeleport), true, this);
  FVector Dest = TraceEnd;
  if (W->LineTraceSingleByChannel(Hit, CamLoc, TraceEnd, ECC_Visibility, Q)) {
    Dest = Hit.ImpactPoint + Hit.ImpactNormal * 55.f;
  } else {
    // Trace down at mid/max range to land smoothly if aiming horizontally
    FHitResult DownHit;
    if (W->LineTraceSingleByObjectType(
            DownHit, TraceEnd + FVector(0, 0, 500.f),
            TraceEnd - FVector(0, 0, 4000.f),
            FCollisionObjectQueryParams(ECC_WorldStatic), Q)) {
      Dest = DownHit.ImpactPoint + FVector(0, 0, 100.f);
    }
  }
  // Ensure capsule clearance above floor
  FHitResult FloorHit;
  if (W->LineTraceSingleByObjectType(
          FloorHit, Dest + FVector(0, 0, 140.f), Dest - FVector(0, 0, 260.f),
          FCollisionObjectQueryParams(ECC_WorldStatic), Q)) {
    const float HalfH = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    if (Dest.Z < FloorHit.ImpactPoint.Z + HalfH + 8.f)
      Dest.Z = FloorHit.ImpactPoint.Z + HalfH + 8.f;
  }

  ServerTeleportTo(Dest);
}

void ACoHHeroCharacter::ServerTeleportTo_Implementation(
    FVector_NetQuantize Dest) {
  if (bDowned)
    return;
  const FVector From = GetActorLocation();
  if (FVector::Dist(From, Dest) > (bGMMode ? 35000.f : 13500.f))
    return;
  if (Powers && !bGMMode) {
    if (Powers->Endurance < 8.f) {
      Powers->MulticastText(TEXT("Not enough endurance for Teleport"),
                            FLinearColor(0.4f, 0.7f, 1.f));
      return;
    }
    Powers->Endurance = FMath::Max(0.f, Powers->Endurance - 8.f);
  }
  if (bClimbing)
    StopClimb();
  GetCharacterMovement()->StopMovementImmediately();
  SetActorLocation(Dest, false, nullptr, ETeleportType::TeleportPhysics);
  MulticastTeleportFx(From, Dest);
}

void ACoHHeroCharacter::MulticastTeleportFx_Implementation(
    FVector_NetQuantize From, FVector_NetQuantize To) {
  UWorld *W = GetWorld();
  if (!W || W->GetNetMode() == NM_DedicatedServer)
    return;
  CoHWorldAudio::PlayCue(this, ECoHAudioCue::Teleport);
  auto SpawnFlash = [&](const FVector &At) {
    if (AActor *Fx = W->SpawnActor<AActor>(AActor::StaticClass(), At,
                                           FRotator::ZeroRotator)) {
      UStaticMeshComponent *Orb = NewObject<UStaticMeshComponent>(Fx);
      Fx->SetRootComponent(Orb);
      if (UStaticMesh *Sphere = LoadObject<UStaticMesh>(
              nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
        Orb->SetStaticMesh(Sphere);
      Orb->SetCollisionEnabled(ECollisionEnabled::NoCollision);
      Orb->SetCanEverAffectNavigation(false);
      Orb->SetWorldScale3D(FVector(1.8f, 1.8f, 2.4f));
      Orb->RegisterComponent();
      if (UMaterialInterface *Base = LoadObject<UMaterialInterface>(
              nullptr,
              TEXT(
                  "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
        if (UMaterialInstanceDynamic *M =
                Orb->CreateAndSetMaterialInstanceDynamicFromMaterial(0, Base))
          M->SetVectorParameterValue(TEXT("Color"),
                                     FLinearColor(0.18f, 0.82f, 1.f));
      Fx->SetLifeSpan(0.32f);
    }
  };
  SpawnFlash(From);
  SpawnFlash(To);
}

void ACoHHeroCharacter::TogglePowerBrowser() {
  if (Hud)
    Hud->ToggleBrowser();
}

void ACoHHeroCharacter::SetFlightEnabled(bool bEnabled) {
  if (bEnabled && bDowned)
    return;
  if (bFlight == bEnabled)
    return;
  if (bClimbing)
    StopClimb();
  bFlight = bEnabled;
  StopJumping();
  ApplyMovementMode();
  if (PunchTimeLeft <= 0.f)
    GetCharacterMovement()->SetMovementMode(bFlight ? MOVE_Flying
                                                    : MOVE_Falling);
  PushTravel();
  if (GEngine && IsLocallyControlled())
    GEngine->AddOnScreenDebugMessage(
        7121, 2.f, FColor::Cyan,
        bFlight ? TEXT("Flight ON: Space rises, X descends")
                : TEXT("Flight OFF"));
}
void ACoHHeroCharacter::SetSuperSpeedEnabled(bool bEnabled) {
  bSuperSpeed = bEnabled;
  ApplyMovementMode();
  PushTravel();
  if (GEngine && IsLocallyControlled())
    GEngine->AddOnScreenDebugMessage(7122, 2.f, FColor::Cyan,
                                     bSuperSpeed ? TEXT("Super Speed ON")
                                                 : TEXT("Super Speed OFF"));
}
void ACoHHeroCharacter::ToggleFlight(const FInputActionValue &) {
  if (!bDowned)
    SetFlightEnabled(!bFlight);
}
void ACoHHeroCharacter::ToggleSuperSpeed(const FInputActionValue &) {
  if (!bDowned)
    SetSuperSpeedEnabled(!bSuperSpeed);
}
void ACoHHeroCharacter::FlyUp(const FInputActionValue &) {
  if (!bDowned && bFlight)
    AddMovementInput(FVector::UpVector);
}
void ACoHHeroCharacter::FlyDown(const FInputActionValue &) {
  if (!bDowned && bFlight)
    AddMovementInput(-FVector::UpVector);
}

void ACoHHeroCharacter::PerformBrawl() { Punch(FInputActionValue()); }

void ACoHHeroCharacter::UppercutInput(const FInputActionValue &) {
  PerformUppercut();
}
void ACoHHeroCharacter::PerformUppercut() {
  if (bDowned || bClimbing || PunchTimeLeft > 0 ||
      GetWorld()->GetTimeSeconds() < NextUppercutTime)
    return;
  Punch(FInputActionValue());
  if (PunchTimeLeft > 0) {
    bUppercutPunch = true;
    NextUppercutTime = GetWorld()->GetTimeSeconds() + 3.f;
  }
}

// ------------------------------------------------------------------
// multiplayer
void ACoHHeroCharacter::GetLifetimeReplicatedProps(
    TArray<FLifetimeProperty> &OutLifetimeProps) const {
  Super::GetLifetimeReplicatedProps(OutLifetimeProps);
  DOREPLIFETIME(ACoHHeroCharacter, NetTravel);
  DOREPLIFETIME(ACoHHeroCharacter, bDowned);
  DOREPLIFETIME(ACoHHeroCharacter, LastDefeatedByName);
  DOREPLIFETIME(ACoHHeroCharacter, LastDefeatedNemesisNote);
  DOREPLIFETIME(ACoHHeroCharacter, bGMMode);
}

void ACoHHeroCharacter::SendLocalHero() {
  if (!Progress)
    return;
  // which hero: -Hero=<name> on the command line (tests: play_two.cmd gives
  // each copy its own), else the hero picked in the HQ lobby, else the
  // starter's name (+ _P<n> for extra PIE players)
  FString Name;
  if (!FParse::Value(FCommandLine::Get(), TEXT("Hero="), Name))
    Name.Reset();
  if (Name.IsEmpty())
    if (const UCoHFrontend *Front = UCoHFrontend::Get(this))
      Name = Front->ChosenHero();
  if (Name.IsEmpty()) {
    Name = HeroFile.IsEmpty() ? FString(TEXT("Hero"))
                              : FPaths::GetBaseFilename(HeroFile);
    const FWorldContext *WC =
        GEngine ? GEngine->GetWorldContextFromWorld(GetWorld()) : nullptr;
    if (WC && WC->PIEInstance > 0)
      Name += FString::Printf(TEXT("_P%d"), WC->PIEInstance);
  }
  FString SaveAs;
  const FString Json = ReadHeroJson(Name, SaveAs);
  Progress->SaveFile = SaveAs;
  if (!Json.IsEmpty())
    ServerSubmitHero(Json, FPaths::GetBaseFilename(SaveAs));
}

FString ACoHHeroCharacter::ReadHeroJson(const FString &HeroName,
                                        FString &OutSaveFile) const {
  const FString Name = FPaths::MakeValidFileName(HeroName);
  OutSaveFile = Name + TEXT(".json");
  const FString Mine = UCoHHeroProgress::LocalHeroDir() / OutSaveFile;
  FString Json;
  if (FFileHelper::LoadFileToString(Json, *Mine)) {
    UE_LOG(LogTemp, Log, TEXT("CoH hero: read %s"), *Mine);
  } else if (const UCoHGameRules *R = UCoHGameRules::Get(this);
             R && !HeroFile.IsEmpty()) {
    // first time: an old host-side save of this hero, else the starter hero
    const FString Base = FPaths::GetBaseFilename(HeroFile);
    const FString OldSave = R->HeroesDir / Base + TEXT("_save.json");
    if (!(bResumeSave && Name == Base &&
          FFileHelper::LoadFileToString(Json, *OldSave)))
      FFileHelper::LoadFileToString(Json, *(R->HeroesDir / HeroFile));
    UE_LOG(LogTemp, Log, TEXT("CoH hero: no %s yet, starting from %s"), *Mine,
           Json.IsEmpty() ? TEXT("the test hero") : *HeroFile);
  }
  return Json;
}

bool ACoHHeroCharacter::ShowcaseHero(const FString &HeroName) {
  // a display hero: never sends a file to a host, never moves
  bHeroSent = true;
  bShowcase = true;
  ShowcaseOrigin = GetActorLocation();
  bHasShowcaseOrigin = true;
  ActiveShowcaseAnim = TEXT("Auto");
  ShowcaseBaseMode = TEXT("Auto");
  ShowcaseCycleTimer = 0.f;
  ShowcaseCycleStep = 0;
  ShowcaseOneShotLeft = 0.f;
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  if (!Progress || !R || !R->HasHeroRules() || !HasAuthority())
    return false;
  const FString Name =
      HeroName.IsEmpty()
          ? (HeroFile.IsEmpty() ? FString(TEXT("Hero"))
                                : FPaths::GetBaseFilename(HeroFile))
          : HeroName;
  FString SaveAs;
  const FString Json = ReadHeroJson(Name, SaveAs);
  FCoHHeroRecord H;
  if (Json.IsEmpty() || !R->HeroFromJson(Json, H)) {
    UE_LOG(LogTemp, Warning, TEXT("CoH terminal: hero %s could not be read"),
           *Name);
    return false;
  }
  Progress->SaveFile = SaveAs;
  Progress->LoadHeroRecord(H);
  ApplyCoHBody();
  ResetShowcasePose();
  return true;
}

void ACoHHeroCharacter::ApplyShowcaseBasePose(bool bResetCycle) {
  if (!bShowcase || !GetMesh())
    return;
  if (bResetCycle) {
    ShowcaseCycleTimer = 0.f;
    ShowcaseCycleStep = 0;
  }
  const FName Mode =
      ActiveShowcaseAnim.IsNone() ? FName(TEXT("Auto")) : ActiveShowcaseAnim;

  if (CustomRetargetMeshComp) {
    if (UCoHMixamoRetargetAnim *MixAnim = Cast<UCoHMixamoRetargetAnim>(
            CustomRetargetMeshComp->GetAnimInstance())) {
      MixAnim->SetMirrorActive(false);
    }
  }

  if (!CoHBodyType.IsEmpty()) {
    if (!BodyAnim() && LocomotionAnimClass == UCoHBodyAnim::StaticClass()) {
      GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
      GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
      // Load clips directly without recursing back into ApplyShowcaseBasePose
      if (UCoHBodyAnim *NewA = BodyAnim()) {
        if (const UCoHGameRules *R = UCoHGameRules::Get(this)) {
          FString AnimPreset = BodyPreset;
          if (AnimPreset.IsEmpty() ||
              AnimPreset.StartsWith(TEXT("CoHModular"),
                                    ESearchCase::IgnoreCase)) {
            AnimPreset =
                CoHBodyType.Equals(TEXT("fem"), ESearchCase::IgnoreCase)
                    ? TEXT("Model_MsLiberty")
                    : (CoHBodyType.Equals(TEXT("huge"), ESearchCase::IgnoreCase)
                           ? TEXT("Model_Back_Alley_Brawler")
                           : TEXT("Model_Positron"));
          }
          const FString Folder = R->PresetRoot / CoHBodyType / AnimPreset;
          NewA->Idle = R->ClipIn(Folder, TEXT("idle"));
          NewA->CombatIdle = R->ClipIn(Folder, TEXT("combat_idle"));
          NewA->Run = R->ClipIn(Folder, TEXT("run"));
          NewA->JumpUp = R->ClipIn(R->PlayerAnimRoot / CoHBodyType,
                                   CoHBodyType + TEXT("__superjump"));
          NewA->Fall = NewA->JumpUp;
          NewA->RunCycleSpeed = RunSpeed;
        }
      }
    }
    if (UCoHBodyAnim *A = BodyAnim()) {
      A->bForceGrounded = true;
      A->bAutoLocomotion = false;
      A->ClearCombat();
      A->StopSegments();
      if (Mode == TEXT("TPose")) {
        A->SetRefPose(true);
        return;
      }
      A->SetRefPose(false);
      UAnimSequenceBase *BaseClip = A->Idle;
      if (Mode == TEXT("Combat")) {
        BaseClip = A->CombatIdle ? A->CombatIdle : A->Idle;
      } else if (Mode == TEXT("Run")) {
        BaseClip = A->Run ? A->Run : A->Idle;
      } else if (Mode == TEXT("Auto") && ShowcaseCycleStep == 1 &&
                 A->CombatIdle) {
        BaseClip = A->CombatIdle;
      }
      if (!BaseClip)
        BaseClip = A->CombatIdle;
      if (BaseClip) {
        A->SetBase(BaseClip, true, 1.f);
      }
    }
    return;
  }

  // UE5 / CustomBody / Mixamo / MetaHuman showcase poses (never let ABP_Unarmed
  // enter Fall_Loop when DisableMovement() is active on the pedestal)
  GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
  GetMesh()->SetPlayRate(1.f);
  if (Mode == TEXT("TPose")) {
    GetMesh()->PlayAnimation(nullptr, false);
    return;
  }
  const TCHAR *ClipPath =
      TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle");
  if (Mode == TEXT("Run")) {
    ClipPath = TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/"
                    "MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd");
  } else if (Mode == TEXT("Combat")) {
    ClipPath = TEXT("/Game/CoH/Anims/Powers/PUNCH/"
                    "A_003_PUNCH_Boxing.A_003_PUNCH_Boxing");
  }
  UAnimSequenceBase *Seq = LoadObject<UAnimSequenceBase>(
      nullptr, ClipPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  if (!Seq) {
    Seq = LoadObject<UAnimSequenceBase>(
        nullptr,
        TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"),
        nullptr, LOAD_NoWarn | LOAD_Quiet);
  }
  if (Seq) {
    GetMesh()->PlayAnimation(Seq, true);
  }
}

void ACoHHeroCharacter::ResetShowcasePose() {
  if (!bShowcase)
    return;
  PunchTimeLeft = 0.f;
  PunchHitTimeLeft = 0.f;
  bPunchLanded = true;
  bQueuedPunch = false;
  ShowcaseOneShotLeft = 0.f;
  ActiveShowcaseAnim = TEXT("Auto");
  ShowcaseBaseMode = TEXT("Auto");
  ShowcaseCycleTimer = 0.f;
  ShowcaseCycleStep = 0;

  if (UCharacterMovementComponent *CM = GetCharacterMovement()) {
    CM->StopMovementImmediately();
    CM->DisableMovement();
  }
  if (bHasShowcaseOrigin) {
    SetActorLocation(ShowcaseOrigin, false, nullptr,
                     ETeleportType::TeleportPhysics);
  }
  ApplyShowcaseBasePose(true);
}

void ACoHHeroCharacter::PlayShowcaseAnim(FName AnimKey) {
  if (!bShowcase)
    return;
  if (AnimKey == TEXT("Reset")) {
    ResetShowcasePose();
    return;
  }

  // Always keep pedestal showcase hero grounded and stationary
  if (UCharacterMovementComponent *CM = GetCharacterMovement()) {
    CM->StopMovementImmediately();
    CM->DisableMovement();
  }
  if (bHasShowcaseOrigin) {
    SetActorLocation(ShowcaseOrigin, false, nullptr,
                     ETeleportType::TeleportPhysics);
  }

  // Looping / static inspection modes
  if (AnimKey == TEXT("Auto") || AnimKey == TEXT("Idle") ||
      AnimKey == TEXT("Combat") || AnimKey == TEXT("Run") ||
      AnimKey == TEXT("TPose")) {
    PunchTimeLeft = 0.f;
    ShowcaseOneShotLeft = 0.f;
    ActiveShowcaseAnim = AnimKey;
    ShowcaseBaseMode =
        (AnimKey == TEXT("TPose")) ? FName(TEXT("Auto")) : AnimKey;
    ApplyShowcaseBasePose(true);
    return;
  }

  // One-shot basic mesh-test animations: play cleanly and auto-return to
  // grounded ShowcaseBaseMode (never stuck mid-air!)
  PunchTimeLeft = 0.f;
  if (!CoHBodyType.IsEmpty()) {
    // Ensure UCoHBodyAnim is active and grounded
    ApplyShowcaseBasePose(false);
    UCoHBodyAnim *A = BodyAnim();
    const UCoHGameRules *R = UCoHGameRules::Get(this);
    if (!A || !R)
      return;
    A->SetRefPose(false);

    auto LoadCoHMove =
        [&](std::initializer_list<const TCHAR *> Names) -> UAnimSequenceBase * {
      const FString Dir = R->PlayerAnimRoot / CoHBodyType;
      for (const TCHAR *N : Names) {
        if (UAnimSequenceBase *C = R->ClipIn(Dir, CoHBodyType + TEXT("__") + N))
          return C;
      }
      return nullptr;
    };

    UAnimSequenceBase *Clip = nullptr;
    float MaxLen = 0.f;
    if (AnimKey == TEXT("Jump")) {
      // superjump holds mid-air after ~frame 60-93; cap cleanly at 1.9s so
      // the hero plays the leap arc and drops straight back to grounded idle!
      Clip = LoadCoHMove({TEXT("superjump")});
      MaxLen = 1.90f;
    } else if (AnimKey == TEXT("Punch")) {
      Clip = LoadCoHMove({TEXT("1_2punch"), TEXT("brawling_initial_strike"),
                          TEXT("gut_punch")});
    } else if (AnimKey == TEXT("Kick")) {
      Clip = LoadCoHMove(
          {TEXT("ma_kick"), TEXT("ma_ironkick"), TEXT("doorsmash_kick")});
    } else if (AnimKey == TEXT("Flex")) {
      Clip = LoadCoHMove(
          {TEXT("fireaura_pose"), TEXT("alt_beatchest"), TEXT("ma_taunt")});
    }

    if (Clip) {
      FCoHAnimSegment Seg;
      Seg.Clip = Clip;
      Seg.Start = 0.f;
      Seg.End = (MaxLen > 0.f) ? FMath::Min(Clip->GetPlayLength(), MaxLen)
                               : Clip->GetPlayLength();
      ActiveShowcaseAnim = AnimKey;
      ShowcaseOneShotLeft = FMath::Max(0.25f, Seg.Length()) + 0.08f;
      A->PlaySegments({Seg}, 1.f, false);
    }
    return;
  }

  // UE5 / CustomBody / Mixamo / MetaHuman one-shot test animations
  auto LoadUE5Clip =
      [](std::initializer_list<const TCHAR *> Paths) -> UAnimSequenceBase * {
    for (const TCHAR *P : Paths) {
      if (UAnimSequenceBase *C = LoadObject<UAnimSequenceBase>(
              nullptr, P, nullptr, LOAD_NoWarn | LOAD_Quiet))
        return C;
    }
    return nullptr;
  };
  UAnimSequenceBase *Clip = nullptr;
  if (AnimKey == TEXT("Jump")) {
    Clip = LoadUE5Clip({TEXT(
        "/Game/Characters/Mannequins/Anims/Unarmed/Jump/MM_Jump.MM_Jump")});
  } else if (AnimKey == TEXT("Punch")) {
    Clip =
        LoadUE5Clip({TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/"
                          "MM_Attack_01.MM_Attack_01"),
                     TEXT("/Game/CoH/Anims/Powers/PUNCH/"
                          "A_005_PUNCH_Combo_Punch.A_005_PUNCH_Combo_Punch")});
  } else if (AnimKey == TEXT("Kick")) {
    Clip = LoadUE5Clip({TEXT("/Game/CoH/Anims/Powers/KICK/"
                             "A_081_KICK_Kicking.A_081_KICK_Kicking"),
                        TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/"
                             "MM_Attack_02.MM_Attack_02")});
  } else if (AnimKey == TEXT("Flex")) {
    Clip = LoadUE5Clip({TEXT("/Game/CoH/Anims/Powers/PUNCH/"
                             "A_010_PUNCH_Fist_Pump.A_010_PUNCH_Fist_Pump"),
                        TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/"
                             "MM_ChargedAttack.MM_ChargedAttack")});
  }
  if (Clip) {
    if (CustomRetargetMeshComp) {
      if (UCoHMixamoRetargetAnim *MixAnim = Cast<UCoHMixamoRetargetAnim>(
              CustomRetargetMeshComp->GetAnimInstance())) {
        MixAnim->SetMirrorActive(false);
      }
    }
    GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
    GetMesh()->PlayAnimation(Clip, false);
    GetMesh()->SetPlayRate(1.f);
    ActiveShowcaseAnim = AnimKey;
    ShowcaseOneShotLeft = FMath::Max(0.25f, Clip->GetPlayLength());
  }
}

void ACoHHeroCharacter::TickShowcaseAnim(float DeltaSeconds) {
  if (!bShowcase)
    return;

  // Never allow gravity/falling or positional drift on the Hero Creator
  // pedestal
  if (UCharacterMovementComponent *CM = GetCharacterMovement()) {
    if (CM->MovementMode != MOVE_None || !CM->Velocity.IsNearlyZero()) {
      CM->StopMovementImmediately();
      CM->DisableMovement();
    }
  }
  if (bHasShowcaseOrigin &&
      FVector::DistSquared(GetActorLocation(), ShowcaseOrigin) > 0.25f) {
    SetActorLocation(ShowcaseOrigin, false, nullptr,
                     ETeleportType::TeleportPhysics);
  }

  // Wait while a power preview ("Play on hero") is running
  if (PunchTimeLeft > 0.f) {
    ShowcaseCycleTimer = 0.f;
    return;
  }

  // Auto-return cleanly to grounded ShowcaseBaseMode when a one-shot test
  // finishes
  if (ShowcaseOneShotLeft > 0.f) {
    ShowcaseOneShotLeft -= DeltaSeconds;
    if (ShowcaseOneShotLeft <= 0.f) {
      ShowcaseOneShotLeft = 0.f;
      ActiveShowcaseAnim =
          ShowcaseBaseMode.IsNone() ? FName(TEXT("Auto")) : ShowcaseBaseMode;
      ApplyShowcaseBasePose(false);
    }
    return;
  }

  // Gentle grounded idle cycling in "Auto" mode while fitting costume pieces
  if (ActiveShowcaseAnim != TEXT("Auto"))
    return;

  if (!CoHBodyType.IsEmpty()) {
    UCoHBodyAnim *A = BodyAnim();
    if (!A || A->IsPlayingSegments() || A->IsRefPose())
      return;
    ShowcaseCycleTimer += DeltaSeconds;
    const float StepDuration = (ShowcaseCycleStep == 1) ? 5.0f : 6.5f;
    if (ShowcaseCycleTimer < StepDuration)
      return;
    ShowcaseCycleTimer = 0.f;
    ShowcaseCycleStep = (ShowcaseCycleStep + 1) % 4;
    if (ShowcaseCycleStep == 0 || ShowcaseCycleStep == 2) {
      if (A->Idle)
        A->SetBase(A->Idle, true, 1.f);
    } else if (ShowcaseCycleStep == 1) {
      if (A->CombatIdle)
        A->SetBase(A->CombatIdle, true, 1.f);
    } else if (ShowcaseCycleStep == 3) {
      // Grounded heroic stance flourish, then smooth crossfade back to Idle
      if (A->Idle)
        A->SetBase(A->Idle, true, 1.f);
      if (const UCoHGameRules *R = UCoHGameRules::Get(this)) {
        static const TCHAR *Flourishes[] = {
            TEXT("combat_comeon"), TEXT("leadership"), TEXT("ma_taunt")};
        static int32 FlourishIdx = 0;
        const TCHAR *Pick = Flourishes[(FlourishIdx++) % 3];
        if (UAnimSequenceBase *Clip =
                R->ClipIn(R->PlayerAnimRoot / CoHBodyType,
                          CoHBodyType + TEXT("__") + Pick)) {
          FCoHAnimSegment Seg;
          Seg.Clip = Clip;
          Seg.Start = 0.f;
          Seg.End = Clip->GetPlayLength();
          A->PlaySegments({Seg}, 1.f, false);
        }
      }
    }
  }
}

void ACoHHeroCharacter::ServerSubmitHero_Implementation(
    const FString &Json, const FString &HeroFileName) {
  // one hero per visit; the record then lives on the host until the player
  // leaves
  if (!Progress || Progress->bHasRecord)
    return;
  const UCoHGameRules *R = UCoHGameRules::Get(this);
  FCoHHeroRecord H;
  if (!R || !R->HasHeroRules() || !R->HeroFromJson(Json, H)) {
    UE_LOG(LogTemp, Warning,
           TEXT("CoH hero: a player's hero file could not be read; they keep "
                "the test hero"));
    return;
  }
  Progress->LoadHeroRecord(H);
  Progress->BackupName = FPaths::MakeValidFileName(HeroFileName);
  ApplyCoHBody();
  // the lobby's server list shows who is on by hero name
  if (APlayerState *PS = GetPlayerState(); PS && !H.Name.IsEmpty())
    PS->SetPlayerName(H.Name);
  // saved at once (the player's PC and the host's backup), then every minute
  Progress->Save();
  GetWorldTimerManager().SetTimer(AutoSaveTimer, this,
                                  &ACoHHeroCharacter::AutoSaveHero, 60.f, true);
}

void ACoHHeroCharacter::AutoSaveHero() {
  if (HasAuthority() && !bShowcase && Progress && Progress->bHasRecord)
    Progress->Save();
}

void ACoHHeroCharacter::SyncDayNight() {
  // The day/night cycle is a looping Level Sequence placed in the map. Each
  // copy of the game plays its own, so put every copy at the host's clock: the
  // GameState's server time is the same on every PC, so the cycle position is
  // server time mod its length. Late joiners land on the same hour; small drift
  // is fixed on the next pass.
  const UWorld *W = GetWorld();
  const AGameStateBase *GS = W ? W->GetGameState() : nullptr;
  if (!GS)
    return;
  const double Now = GS->GetServerWorldTimeSeconds();
  for (TActorIterator<ALevelSequenceActor> It(GetWorld()); It; ++It) {
    ULevelSequencePlayer *P = It->GetSequencePlayer();
    if (!P || !It->GetSequence() ||
        !It->GetSequence()->GetName().Contains(TEXT("DayNight")))
      continue;
    const double Length = P->GetDuration().AsSeconds();
    const double Rate = FMath::Max(0.01, (double)P->GetPlayRate());
    if (Length <= 1.0)
      continue;
    const FFrameRate Fps = P->GetFrameRate();
    const FFrameTime Start = P->GetStartTime().Time;
    const double Want = FMath::Fmod(Now * Rate, Length);
    const double Have = Fps.AsSeconds(P->GetCurrentTime().Time - Start);
    double Off = FMath::Abs(Want - Have);
    Off = FMath::Min(Off, Length - Off);
    if (Off < 2.0 && P->IsPlaying())
      continue;
    P->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(
        Start + Fps.AsFrameTime(Want), EUpdatePositionMethod::Jump));
    if (!P->IsPlaying())
      P->Play();
    UE_LOG(LogTemp, Log,
           TEXT("CoH day/night: %s set to %.0f s of %.0f (host clock)"),
           *It->GetSequence()->GetName(), Want, Length);
  }
}

FCoHTravelState ACoHHeroCharacter::TravelState() const {
  FCoHTravelState S;
  S.bFlight = bFlight;
  S.bSuperSpeed = bSuperSpeed;
  S.bSuperJump = bSuperJump;
  S.bSprint = bSprint;
  S.bClimbing = bClimbing;
  S.WallNormal = WallNormal;
  return S;
}

void ACoHHeroCharacter::PushTravel() {
  if (bApplyingTravel)
    return;
  const FCoHTravelState S = TravelState();
  if (HasAuthority())
    NetTravel = S;
  else if (IsLocallyControlled())
    ServerSetTravel(S);
}

void ACoHHeroCharacter::ServerSetTravel_Implementation(
    const FCoHTravelState &State) {
  if (bDowned)
    return;
  ApplyTravel(State);
  NetTravel = State;
}

void ACoHHeroCharacter::OnRep_Travel() {
  // the owner already moves this way unless the host changed it (out of
  // endurance on a wall, defeated); everyone else follows the host
  if (!NetTravel.SameAs(TravelState()))
    ApplyTravel(NetTravel);
}

void ACoHHeroCharacter::ApplyTravel(const FCoHTravelState &State) {
  TGuardValue<bool> Guard(bApplyingTravel, true);
  bSuperJump = State.bSuperJump;
  bSprint = State.bSprint;
  bSuperSpeed = State.bSuperSpeed;
  if (State.bClimbing && !bClimbing)
    StartClimb(State.WallNormal);
  else if (!State.bClimbing && bClimbing)
    StopClimb();
  if (bFlight != State.bFlight)
    SetFlightEnabled(State.bFlight);
  else
    ApplyMovementMode();
}

bool ACoHHeroCharacter::IsNetRelevantFor(const AActor *RealViewer,
                                         const AActor *ViewTarget,
                                         const FVector &SrcLocation) const {
  if (UCoHSocial::SameTeam(this, ViewTarget) ||
      UCoHSocial::SameTeam(this, RealViewer ? RealViewer->GetOwner() : nullptr))
    return true;
  return Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}
