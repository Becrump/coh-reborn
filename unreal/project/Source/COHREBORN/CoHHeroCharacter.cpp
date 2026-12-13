#include "CoHHeroCharacter.h"
#include "CoHStory.h"
#include "CoHItems.h"
#include "CoHSocial.h"
#include "CoHActiveRagdoll.h"
#include "Net/UnrealNetwork.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"
#include "CoHPowers.h"
#include "CoHBodyAnim.h"
#include "CoHGameRules.h"
#include "CoHHeroProgress.h"
#include "CoHZoneEvents.h"
#include "CoHCivilians.h"
#include "CoHPowerUI.h"
#include "CoHTargetRing.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Commands/InputChord.h"
#include "CoHCombat.h"
#include "CoHGraphicsMenu.h"
#include "CoHFrontend.h"
#include "RebornMonorail.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"
#include "GameFramework/Volume.h"
#include "NavigationInvokerComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Engine.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "LevelSequence.h"
#include "GameFramework/GameStateBase.h"
#include "TimerManager.h"

#include "Animation/AnimSequenceBase.h"
#include "CoHLifeManager.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/SpringArmComponent.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"

ACoHHeroCharacter::ACoHHeroCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.f);
	bUseControllerRotationYaw = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* MoveComp = GetCharacterMovement();
	MoveComp->bOrientRotationToMovement = true;
	MoveComp->RotationRate = FRotator(0.f, 540.f, 0.f);
	MoveComp->MaxWalkSpeed = RunSpeed;
	MoveComp->JumpZVelocity = 900.f;       // heroic hop; Super Jump comes later
	MoveComp->AirControl = 0.4f;

	// the mesh's feet sit at the capsule bottom, facing +X
	GetMesh()->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -96.f), FRotator(0.f, -90.f, 0.f));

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

void ACoHHeroCharacter::BeginPlay()
{
	if (USkeletalMesh* HeroAsset = Cast<USkeletalMesh>(HeroMesh.TryLoad()))
	{
		GetMesh()->SetSkeletalMeshAsset(HeroAsset);
		GetMesh()->SetRelativeRotation(FRotator(0.f, MeshYaw, 0.f));
		if (UClass* Anim = HeroAnimClass.TryLoadClass<UAnimInstance>())
		{
			GetMesh()->SetAnimInstanceClass(Anim);
			LocomotionAnimClass = Anim;
		}
	}
	// the test hero until the player's own hero arrives from their PC (SendLocalHero)
	if (HasAuthority())
	{
		Powers->ClassName = TestArchetype;
		Powers->Level = FMath::Clamp(TestLevel, 1, 50);
		Powers->DisplayName = TEXT("Test Hero");
		Powers->Tray.SetNum(10);
		for (int32 i = 0; i < StartTray.Num() && i < 10; ++i) Powers->Tray[i] = StartTray[i];
	}
	Super::BeginPlay();
	// the original civilians and traffic: one per PC, cosmetic, not replicated
	if (GetNetMode() != NM_DedicatedServer && GetWorld() && !ACoHCivilians::Get(GetWorld()))
	{
		const UCoHFrontend* Front = UCoHFrontend::Get(this);
		if (!Front || !Front->IsFrontendMap(GetWorld())) GetWorld()->SpawnActor<ACoHCivilians>(ACoHCivilians::StaticClass(), FTransform::Identity);
	}
 Health = MaxHealth;
 RespawnLocation = GetActorLocation();
 auto* Invoker = NewObject<UNavigationInvokerComponent>(this);
 Invoker->SetGenerationRadii(3500.f, 5000.f);
 Invoker->RegisterComponent();
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		if (UEnhancedInputLocalPlayerSubsystem* Sub =
				ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
		{
			if (Mapping)
			{
				Sub->AddMappingContext(Mapping, 0);
			}
		}
		if (PC->IsLocalController())
		{
			Hud = CreateWidget<UCoHHudWidget>(PC, UCoHHudWidget::StaticClass());
			if (Hud) Hud->AddToViewport(5);
			RestoreGameInput(PC);
			UCoHGraphicsMenu::ApplyComic(this, UCoHGraphicsMenu::SavedComic());
		}
	}
}

void ACoHHeroCharacter::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::F10, IE_Pressed, this, &ACoHHeroCharacter::ToggleGraphicsMenu);
	// Esc: back to the HQ lobby (in the editor's Play-In-Editor, Esc stops play first)
	Input->BindKey(EKeys::Escape, IE_Pressed, this, &ACoHHeroCharacter::ToggleLeaveMenu);
	// power tray: 1..0 fire the slot once; Ctrl + 1..0 locks that power as
	// the auto attack (Ctrl + the same number again unlocks). Each press is
	// logged ("CoH key ...") so a test shows which key did what.
	const FKey SlotKeys[10] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero };
	for (int32 i = 0; i < 10; ++i)
	{
		FInputKeyBinding KB(FInputChord(SlotKeys[i]), IE_Pressed);
		KB.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i]
		{
			const APlayerController* PC = Cast<APlayerController>(GetController());
			if (!Powers || (PC && (PC->IsInputKeyDown(EKeys::LeftControl) || PC->IsInputKeyDown(EKeys::RightControl)
				|| PC->IsInputKeyDown(EKeys::LeftAlt) || PC->IsInputKeyDown(EKeys::RightAlt)))) return;
			UE_LOG(LogTemp, Log, TEXT("CoH key: %d -> fire slot %d once%s"), (i + 1) % 10, i + 1,
				PC && (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift)) ? TEXT(" (Shift held: no effect)") : TEXT(""));
			// an open contact window takes 1..9 as its options
			if (i < 9) if (UCoHStoryComponent* St = UCoHStoryComponent::Of(this)) if (St->PickOption(i)) return;
			Powers->ActivateSlot(i);
		});
		Input->KeyBindings.Add(KB);
		FInputKeyBinding Lock(FInputChord(SlotKeys[i], false, true, false, false), IE_Pressed);
		Lock.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i]
		{
			UE_LOG(LogTemp, Log, TEXT("CoH key: Ctrl+%d -> auto lock toggle on slot %d"), (i + 1) % 10, i + 1);
			if (Powers) Powers->ToggleAutoSlot(i);
		});
		Input->KeyBindings.Add(Lock);
		// Alt + number: use that inspiration
		FInputKeyBinding Insp(FInputChord(SlotKeys[i], false, false, true, false), IE_Pressed);
		Insp.KeyDelegate.GetDelegateForManualSet().BindLambda([this, i] { if (Progress) Progress->UseInspiration(i); });
		Input->KeyBindings.Add(Insp);
	}
	Input->BindKey(EKeys::Tab, IE_Pressed, this, &ACoHHeroCharacter::CycleTarget);
	Input->BindKey(EKeys::P, IE_Pressed, this, &ACoHHeroCharacter::TogglePowerBrowser);
	Input->BindKey(EKeys::E, IE_Pressed, this, &ACoHHeroCharacter::Interact);     // talk to a contact, use a mission door or objective
	Input->BindKey(EKeys::V, IE_Pressed, this, &ACoHHeroCharacter::ToggleClimbPower);
	Input->BindKey(EKeys::F8, IE_Pressed, this, &ACoHHeroCharacter::ToggleAnimBench);
	// N: the Enhancements window
	{
		FInputKeyBinding Enh(FInputChord(EKeys::N), IE_Pressed);
		Enh.KeyDelegate.GetDelegateForManualSet().BindLambda([this] { if (Enhancements) Enhancements->TogglePanel(); });
		Input->KeyBindings.Add(Enh);
	}
	// H: to the hospital while defeated
	Input->BindKey(EKeys::H, IE_Pressed, this, &ACoHHeroCharacter::GoHospital);
	// Enter: the chat line
	{
		FInputKeyBinding Chat(FInputChord(EKeys::Enter), IE_Pressed);
		Chat.KeyDelegate.GetDelegateForManualSet().BindLambda([this] { if (Social) Social->FocusChat(); });
		Input->KeyBindings.Add(Chat);
	}
	// L: train to the next level (the original trainer step)
	{
		FInputKeyBinding Train(FInputChord(EKeys::L), IE_Pressed);
		Train.KeyDelegate.GetDelegateForManualSet().BindLambda([this] { if (Progress) Progress->Train(); });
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
	auto MapKey = [this](const FKey& Key, bool bSwizzle, bool bNegate)
	{
		FEnhancedActionKeyMapping& M = Mapping->MapKey(MoveAction, Key);
		if (bSwizzle)
		{
			M.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Mapping));
		}
		if (bNegate)
		{
			M.Modifiers.Add(NewObject<UInputModifierNegate>(Mapping));
		}
	};
	MapKey(EKeys::W, true, false);
	MapKey(EKeys::S, true, true);
	MapKey(EKeys::D, false, false);
	MapKey(EKeys::A, false, true);
	FEnhancedActionKeyMapping& Mouse = Mapping->MapKey(LookAction, EKeys::Mouse2D);
	UInputModifierNegate* InvertY = NewObject<UInputModifierNegate>(Mapping);
	InvertY->bX = false;
	InvertY->bZ = false;
	Mouse.Modifiers.Add(InvertY);
	Mapping->MapKey(JumpAction, EKeys::SpaceBar);
	Mapping->MapKey(SprintAction, EKeys::LeftShift);
	Mapping->MapKey(SuperJumpAction, EKeys::F);
 Mapping->MapKey(FlightAction, EKeys::G);
 Mapping->MapKey(SuperSpeedAction, EKeys::R);
 Mapping->MapKey(FlyDownAction, EKeys::X);     // as in the original game; Ctrl is the auto-attack lock
	Mapping->MapKey(LetGoAction, EKeys::C);
	Mapping->MapKey(SelectAction, EKeys::LeftMouseButton);     // select, never attack
	Mapping->MapKey(CameraDragAction, EKeys::RightMouseButton); // hold to turn the camera
	Mapping->MapKey(ZoomAction, EKeys::MouseWheelAxis);

	if (UEnhancedInputComponent* EI = Cast<UEnhancedInputComponent>(Input))
	{
		EI->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ACoHHeroCharacter::Move);
		EI->BindAction(LookAction, ETriggerEvent::Triggered, this, &ACoHHeroCharacter::Look);
		EI->BindAction(JumpAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::Jump);
 EI->BindAction(JumpAction, ETriggerEvent::Triggered, this, &ACoHHeroCharacter::FlyUp);
 EI->BindAction(FlyDownAction, ETriggerEvent::Triggered, this, &ACoHHeroCharacter::FlyDown);
 EI->BindAction(FlightAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::ToggleFlight);
 EI->BindAction(SuperSpeedAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::ToggleSuperSpeed);
		EI->BindAction(JumpAction, ETriggerEvent::Completed, this, &ACharacter::StopJumping);
		EI->BindAction(SprintAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::SprintOn);
		EI->BindAction(SprintAction, ETriggerEvent::Completed, this, &ACoHHeroCharacter::SprintOff);
		EI->BindAction(SuperJumpAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::ToggleSuperJump);
		EI->BindAction(LetGoAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::LetGo);
		EI->BindAction(SelectAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::SelectTarget);
		EI->BindAction(CameraDragAction, ETriggerEvent::Started, this, &ACoHHeroCharacter::CameraDragOn);
		EI->BindAction(CameraDragAction, ETriggerEvent::Completed, this, &ACoHHeroCharacter::CameraDragOff);
		EI->BindAction(ZoomAction, ETriggerEvent::Triggered, this, &ACoHHeroCharacter::Zoom);
		EI->BindAction(MoveAction, ETriggerEvent::Completed, this, &ACoHHeroCharacter::Move);
	}
}

void ACoHHeroCharacter::ToggleGraphicsMenu()
{
    if (!GraphicsMenu) GraphicsMenu = NewObject<UCoHGraphicsMenu>(this);
    GraphicsMenu->Toggle(Cast<APlayerController>(GetController()));
}

void ACoHHeroCharacter::ToggleLeaveMenu()
{
	if (UCoHFrontend* Front = UCoHFrontend::Get(this))
		Front->ToggleLeaveMenu(Cast<APlayerController>(GetController()));
}

void ACoHHeroCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
    // leaving or quitting: one last save (the host's backup always gets it)
    // (a player who leaves has no PlayerState by now: the backup is named by their hero file)
    if (HasAuthority() && !bShowcase && Progress && Progress->bHasRecord) Progress->Save();
    // a player's own PC writes its file too: the host's last save can't reach a PC that left
    else if (!HasAuthority() && IsLocallyControlled() && Progress && Progress->bHasRecord) Progress->SaveLocal();
    if (UWorld* W = GetWorld()) { W->GetTimerManager().ClearTimer(AutoSaveTimer); W->GetTimerManager().ClearTimer(DayNightTimer); }
    if (GraphicsMenu) GraphicsMenu->Close();
    if (Hud) { Hud->RemoveFromParent(); Hud = nullptr; }
    Super::EndPlay(Reason);
}

void ACoHHeroCharacter::Move(const FInputActionValue& Value)
{
	const FVector2D V = Value.Get<FVector2D>();
	MoveInput = V;
	if (!Controller)
	{
		return;
	}
	if (bClimbing)
	{
		// on a wall: forward/back = up/down, left/right = along the wall
		const FVector Right = FVector::CrossProduct(FVector::UpVector, WallNormal).GetSafeNormal();
		AddMovementInput(FVector::UpVector, V.Y);
		AddMovementInput(-Right, V.X);
		return;
	}
	const FRotator Yaw(0.f, Controller->GetControlRotation().Yaw, 0.f);
	AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::X), V.Y);
	AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y), V.X);
}

void ACoHHeroCharacter::RestoreGameInput(APlayerController* PC)
{
	if (!PC) return;
	PC->SetShowMouseCursor(true);
	FInputModeGameAndUI Mode;
	Mode.SetHideCursorDuringCapture(false);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(Mode);
}

void ACoHHeroCharacter::CameraDragOn(const FInputActionValue&)
{
	bCameraDrag = true;
	if (APlayerController* PC = Cast<APlayerController>(GetController())) PC->SetShowMouseCursor(false);
}

void ACoHHeroCharacter::CameraDragOff(const FInputActionValue&)
{
	bCameraDrag = false;
	if (APlayerController* PC = Cast<APlayerController>(GetController())) PC->SetShowMouseCursor(true);
}

void ACoHHeroCharacter::Look(const FInputActionValue& Value)
{
	// the camera turns only while the right button is held (first person
	// keeps free mouse-look)
	if (!bCameraDrag && !bFirstPerson) return;
	const FVector2D V = Value.Get<FVector2D>();
	AddControllerYawInput(V.X);
	AddControllerPitchInput(V.Y);
}

bool ACoHHeroCharacter::ClimbPowerOn() const { return Powers && Powers->IsToggleOn(CoHTravel::Climb); }
bool ACoHHeroCharacter::SprintPowerOn() const { return Powers && Powers->IsToggleOn(CoHTravel::Sprint); }

void ACoHHeroCharacter::ToggleClimbPower()
{
	if (Powers) Powers->ActivatePower(CoHTravel::Climb);
}

void ACoHHeroCharacter::SprintOn(const FInputActionValue&)
{
	bSprint = true;
	ApplyMovementMode();
	PushTravel();
}

void ACoHHeroCharacter::SprintOff(const FInputActionValue&)
{
	bSprint = false;
	ApplyMovementMode();
	PushTravel();
}

void ACoHHeroCharacter::ToggleSuperJump(const FInputActionValue&)
{
	bSuperJump = !bSuperJump;
	ApplyMovementMode();
	PushTravel();
	UE_LOG(LogTemp, Log, TEXT("Super Jump %s"), bSuperJump ? TEXT("on") : TEXT("off"));
}

void ACoHHeroCharacter::ApplyMovementMode()
{
	UCharacterMovementComponent* M = GetCharacterMovement();
	const float Run = bSuperSpeed ? SuperSpeedRunSpeed : (bSuperJump ? SuperJumpRunSpeed : RunSpeed);
	M->MaxWalkSpeed = (bSprint || SprintPowerOn()) ? FMath::Max(Run, SprintSpeed) : Run;
	M->JumpZVelocity = bSuperJump ? SuperJumpVelocity : 900.f;
	M->AirControl = bSuperJump ? 0.9f : 0.4f;
	M->GravityScale = bSuperJump ? 1.5f : 1.f;
	M->MaxFlySpeed = bClimbing ? ClimbSpeed * (ClimbPowerOn() ? ClimbPowerSpeedScale : 1.f) : (bSuperSpeed ? SuperSpeedRunSpeed : FlightSpeed);
 M->MaxAcceleration = bSuperSpeed ? 6000.f : 2048.f;
 M->BrakingDecelerationFlying = bClimbing ? 4000.f : 1800.f;
}

void ACoHHeroCharacter::Jump()
{
 if (bFlight) return;
	if (bClimbing)
	{
		// kick off the wall
		const FVector Off = WallNormal * 600.f + FVector::UpVector * (bSuperJump ? 1200.f : 650.f);
		StopClimb();
		LaunchCharacter(Off, true, true);
		return;
	}
	Super::Jump();
}

void ACoHHeroCharacter::Punch(const FInputActionValue&)
{
	if (bClimbing || PunchAnims.Num() == 0)
	{
		return;
	}
	if (!CoHBodyType.IsEmpty()) { if (PunchTimeLeft <= 0.f) PlayPowerAnimation(0, 0.8f, -1); return; }
	if (PunchTimeLeft > 0.f)
	{
		bQueuedPunch = true;     // chain into the next punch when this one lands
		return;
	}
	if (ComboWindow <= 0.f)
	{
		ComboStep = 0;
	}
	UAnimSequenceBase* Anim = Cast<UAnimSequenceBase>(PunchAnims[ComboStep % PunchAnims.Num()].TryLoad());
	if (!Anim)
	{
		return;
	}
	// play the punch straight on the mesh (the locomotion blueprint has no
	// attack slot), then hand back to locomotion in EndPunch
	GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	GetMesh()->PlayAnimation(Anim, false);
	PunchTimeLeft = Anim->GetPlayLength() * 0.8f;
 PunchHitTimeLeft = Anim->GetPlayLength() * 0.35f;
 bPunchLanded = false;
 if (Controller) SetActorRotation(FRotator(0.f, Controller->GetControlRotation().Yaw, 0.f));
	ComboStep = (ComboStep + 1) % PunchAnims.Num();
	GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->DisableMovement();
	// a fight breaks out: civilians nearby run, traffic stops
	ACoHLifeManager::ReportDanger(this, GetActorLocation(), 1500.f, 4.f);
}

void ACoHHeroCharacter::EndPunch()
{
	PunchTimeLeft = 0.f;
 bUppercutPunch=false;
	ComboWindow = 0.6f;
	GetCharacterMovement()->SetMovementMode(bFlight ? MOVE_Flying : MOVE_Falling);
	if (bQueuedPunch)
	{
		bQueuedPunch = false;
		Punch(FInputActionValue());
		if (PunchTimeLeft > 0.f)
		{
			return;
		}
	}
	RestoreLocomotion();
}

void ACoHHeroCharacter::RestoreLocomotion()
{
	GetMesh()->SetPlayRate(1.f);
	if (LocomotionAnimClass)
	{
		// a CoH body keeps its anim instance: moves end back in locomotion by themselves
		if (BodyAnim()) return;
		GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
		SetupBodyAnim();
	}
}

UCoHBodyAnim* ACoHHeroCharacter::BodyAnim() const
{
	return GetMesh()->GetAnimationMode() == EAnimationMode::AnimationBlueprint ? Cast<UCoHBodyAnim>(GetMesh()->GetAnimInstance()) : nullptr;
}

void ACoHHeroCharacter::ApplyCoHBody()
{
	// the preset the hero file names: an original player body on its skeleton
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!bCoHBody || !R || !Progress || !Progress->bHasRecord || bBodyApplied) return;
	FString Body;
	const FString Preset = Progress->Hero.Preset.IsEmpty() ? TEXT("Model_Positron") : Progress->Hero.Preset;
	USkeletalMesh* BodyMesh = R->PresetMesh(Preset, Body);
	bBodyApplied = true;
	if (!BodyMesh) { UE_LOG(LogTemp, Warning, TEXT("CoH hero: preset %s is not imported (/Game/CoH/Player/Presets)"), *Preset); return; }
	BodyPreset = Preset;
	CoHBodyType = Body;
	Powers->Body = Body;
	GetMesh()->SetSkeletalMeshAsset(BodyMesh);
	GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
	LocomotionAnimClass = UCoHBodyAnim::StaticClass();
	GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
	GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
	SetupBodyAnim();
	UE_LOG(LogTemp, Log, TEXT("CoH hero: body %s (%s)"), *Preset, *Body);
}

void ACoHHeroCharacter::SetupBodyAnim()
{
	UCoHBodyAnim* A = BodyAnim();
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!A || !R || CoHBodyType.IsEmpty()) return;
	const FString Folder = R->PresetRoot / CoHBodyType / BodyPreset;
	A->Idle = R->ClipIn(Folder, TEXT("idle"));
	A->CombatIdle = R->ClipIn(Folder, TEXT("combat_idle"));
	A->Run = R->ClipIn(Folder, TEXT("run"));
	// jumps: the player sequencer's jumpPre / jumpUp / jumpApex / jumpFall all
	// play one track, <body>/superjump (frames 3-93, then the fall holds), so
	// one clip carries the whole jump; landing blends back to ready or run
	A->JumpUp = R->ClipIn(R->PlayerAnimRoot / CoHBodyType, CoHBodyType + TEXT("__superjump"));
	A->Fall = A->JumpUp;
	if (!A->JumpUp) UE_LOG(LogTemp, Warning, TEXT("CoH hero: no %s__superjump clip for jumps"), *CoHBodyType);
	A->RunCycleSpeed = RunSpeed;
	A->bAutoLocomotion = true;
}

bool ACoHHeroCharacter::PlayMoves(const TArray<FCoHAnimSegment>& Segments, float Lock)
{
	if (bClimbing || Segments.Num() == 0) return false;
	if (!BodyAnim() && LocomotionAnimClass == UCoHBodyAnim::StaticClass())
	{
		GetMesh()->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		GetMesh()->SetAnimInstanceClass(LocomotionAnimClass);
		SetupBodyAnim();
	}
	UCoHBodyAnim* A = BodyAnim();
	if (!A) return false;
	A->PlaySegments(Segments);
	A->MarkCombat();
	if (Lock > 0.f)
	{
		// rooted while the power activates (TimeToActivate, the server rule);
		// in the air the hero keeps the jump arc, as in the original
		PunchTimeLeft = Lock;
		bPunchLanded = true; bQueuedPunch = false;
		UCharacterMovementComponent* CM = GetCharacterMovement();
		if (!CM->IsFalling() && !CM->IsFlying())
		{
			CM->StopMovementImmediately();
			CM->DisableMovement();
		}
	}
	return true;
}

bool ACoHHeroCharacter::PlayPowerMoves(FName Power, bool bActivation)
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	const FCoHPowerAnim* PA = R ? R->PowerAnim(Power) : nullptr;
	if (!PA || CoHBodyType.IsEmpty()) return false;
	TArray<FCoHAnimSegment> Segs;
	const TCHAR* First = bActivation ? TEXT("ActivationBits") : TEXT("AttackBits");
	const TCHAR* Second = bActivation ? TEXT("AttackBits") : TEXT("ActivationBits");
	if (!R->Segments(*PA, CoHBodyType, First, Segs) && !R->Segments(*PA, CoHBodyType, Second, Segs)) return false;
	const UCoHPowerDatabase* DB = UCoHPowerDatabase::Get(this);
	const FCoHPowerDef* Def = DB ? DB->FindPower(Power) : nullptr;
	const bool bToggle = Def && Def->Type == TEXT("kToggle");
	return PlayMoves(Segs, bToggle ? 0.f : FMath::Max(0.3f, Def ? Def->Activate : 1.f));
}

bool ACoHHeroCharacter::PlayEmitterPose(uint8 Emitter, float Duration)
{
	// original generic moves (anim_list.json), first one the body has; order of ECoHEmitter
	static const TArray<TArray<FString>> Poses = {
		{ TEXT("onehand_palmcast"), TEXT("palmcast"), TEXT("point") },            // right arm out
		{ TEXT("magic_l"), TEXT("comb_wristshoot_l") },                            // left arm out
		{ TEXT("2hand_cast"), TEXT("alt_stopcast") },                              // both arms out
		{ TEXT("eye") },                                                           // eyes
		{ TEXT("alt_beatchest"), TEXT("comb_beatchest") },                         // chest
		{ TEXT("scream"), TEXT("sonic_yell") },                                    // mouth
		{ TEXT("stomp") },                                                         // feet
		{ TEXT("flight_afterburner"), TEXT("boost") },                             // back
		{ TEXT("sky_summon"), TEXT("raise_hand") } };                              // overhead
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!R || CoHBodyType.IsEmpty() || !Poses.IsValidIndex(Emitter)) return false;
	for (const FString& Name : Poses[Emitter])
		if (UAnimSequenceBase* Clip = R->ClipIn(R->PlayerAnimRoot / CoHBodyType, CoHBodyType + TEXT("__") + Name))
		{
			FCoHAnimSegment Seg;
			Seg.Clip = Clip; Seg.End = Clip->GetPlayLength();
			const bool bOk = PlayMoves({ Seg }, FMath::Max(0.4f, Duration));
			// eye beam, breath: the head goes forward with the pose
			if (bOk && (Emitter == 3 || Emitter == 5)) if (UCoHBodyAnim* B = BodyAnim()) B->LeanHead(Emitter == 3 ? 22.f : 28.f, FMath::Max(0.4f, Duration) + 0.2f);
			return bOk;
		}
	return false;
}

UAnimSequenceBase* ACoHHeroCharacter::BodyClip(const FString& Name) const
{
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	return R && !CoHBodyType.IsEmpty() ? R->ClipIn(R->PlayerAnimRoot / CoHBodyType, CoHBodyType + TEXT("__") + Name) : nullptr;
}

void ACoHHeroCharacter::PlayClimbMove(const FString& Name)
{
	if (UAnimSequenceBase* Clip = BodyClip(Name))
	{
		FCoHAnimSegment Seg;
		Seg.Clip = Clip; Seg.End = Clip->GetPlayLength();
		if (UCoHBodyAnim* A = BodyAnim()) A->PlaySegments({ Seg });
	}
}

void ACoHHeroCharacter::UpdateClimbAnim()
{
	// a CoH body: the original-skeleton clips, looping on the body anim (idle on the wall, up, down, sideways)
	if (UCoHBodyAnim* A = BodyAnim())
	{
		// measured on the mesh: in the original wall clips the chest points away from the wall, so
		// the body is turned round while climbing (put back in StopClimb)
		GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw + 180.f, 0.f));
		const bool bMoving = MoveInput.SizeSquared() > 0.09f;
		const bool bPower = ClimbPowerOn();
		// 0 up, 1 down, 2 left, 3 right, 4 holding on
		int32 Want = 4;
		if (bMoving) Want = FMath::Abs(MoveInput.Y) >= FMath::Abs(MoveInput.X) ? (MoveInput.Y > 0.f ? 0 : 1) : (MoveInput.X > 0.f ? 3 : 2);
		const int32 State = Want + (bPower ? 8 : 0);
		if (State != ClimbClip)
		{
			// holding on: the first frame of the climb-up clip, held (Grab_Wall_Midair_Idle is a jump that
			// travels ~90 cm and snaps back on every loop)
			static const TCHAR* Plain[] = { TEXT("climbing_up_wall"), TEXT("climbing_down_wall"), TEXT("Climb_Left_with_Both_Limbs"), TEXT("Climb_Right_with_Both_Limbs"), TEXT("climbing_up_wall") };
			// with Climb on the sideways moves are the hanging shuffle, and the climb itself runs faster
			const TCHAR* Name = Plain[Want];
			if (bPower && Want == 2) Name = TEXT("Hang_and_Climb_Left");
			if (bPower && Want == 3) Name = TEXT("Hang_and_Climb_Rght");
			if (UAnimSequenceBase* Clip = BodyClip(Name))
			{
				A->bAutoLocomotion = false;
				A->SetBase(Clip, true, Want == 4 ? 0.f : (bPower ? ClimbPowerSpeedScale : 1.f));
				ClimbClip = State;
			}
		}
		return;
	}
	// 0 up, 1 down, 2 left, 3 right; hold the last clip still when idle
	int32 Want = ClimbClip < 0 ? 0 : ClimbClip;
	const bool bMoving = MoveInput.SizeSquared() > 0.09f;
	if (bMoving)
	{
		if (FMath::Abs(MoveInput.Y) >= FMath::Abs(MoveInput.X))
		{
			Want = MoveInput.Y > 0.f ? 0 : 1;
		}
		else
		{
			Want = MoveInput.X > 0.f ? 3 : 2;
		}
	}
	if (Want != ClimbClip && ClimbAnims.IsValidIndex(Want))
	{
		if (UAnimSequenceBase* Anim = Cast<UAnimSequenceBase>(ClimbAnims[Want].TryLoad()))
		{
			GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			GetMesh()->PlayAnimation(Anim, true);
			ClimbClip = Want;
		}
	}
	GetMesh()->SetPlayRate(bMoving ? 1.f : 0.f);
}

void ACoHHeroCharacter::Zoom(const FInputActionValue& Value)
{
	// wheel up = closer; steps scale with distance so close range is fine
	const float Wheel = Value.Get<float>();
	const float Step = FMath::Max(40.f, ZoomTarget * 0.18f);
	ZoomTarget = FMath::Clamp(ZoomTarget - Wheel * Step, 0.f, 1400.f);
	if (ZoomTarget < 60.f)
	{
		ZoomTarget = 0.f;       // snap into first person
	}
}

void ACoHHeroCharacter::UpdateCamera(float DeltaSeconds)
{
	Boom->TargetArmLength = FMath::FInterpTo(Boom->TargetArmLength, ZoomTarget, DeltaSeconds, 10.f);
	const bool bFP = Boom->TargetArmLength < 40.f && ZoomTarget == 0.f;
	// third person: over-the-shoulder offset; first person: at the eyes
	const FVector Offset = bFP ? FVector(0.f, 0.f, 70.f)
		: FVector(0.f, 60.f, 80.f) * FMath::Clamp(Boom->TargetArmLength / 450.f, 0.f, 1.f);
	Boom->SocketOffset = FMath::VInterpTo(Boom->SocketOffset, Offset, DeltaSeconds, 10.f);
	if (bFP != bFirstPerson)
	{
		bFirstPerson = bFP;
		GetMesh()->SetOwnerNoSee(bFP);          // don't render the body from inside
		bUseControllerRotationYaw = bFP;        // face where you look
		GetCharacterMovement()->bOrientRotationToMovement = !bFP && !bClimbing;
		Boom->bDoCollisionTest = !bFP;
	}
}

void ACoHHeroCharacter::LetGo(const FInputActionValue&)
{
	if (bClimbing)
	{
		// step clear of the wall first (no sweep, so it works even when the
		// capsule has ended up inside the geometry), then hop outwards
		const FVector Away = WallNormal.IsNearlyZero() ? -GetActorForwardVector() : WallNormal;
		StopClimb();
		PlayClimbMove(TEXT("Wall_Support_to_Step_Down"));
		SetActorLocation(GetActorLocation() + Away * 50.f, false, nullptr, ETeleportType::TeleportPhysics);
		LaunchCharacter(Away * 300.f + FVector::UpVector * 150.f, true, true);
	}
}

bool ACoHHeroCharacter::TraceWall(FHitResult& Hit, float Height, float Reach) const
{
	const FVector Fwd = bClimbing ? -WallNormal : GetActorForwardVector();
	const FVector Start = GetActorLocation() + FVector(0.f, 0.f, Height);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHClimb), false, this);
	return GetWorld()->LineTraceSingleByChannel(Hit, Start, Start + Fwd * Reach, ECC_Visibility, Params)
		&& FMath::Abs(Hit.ImpactNormal.Z) < 0.35f;      // steep enough to be a wall
}

void ACoHHeroCharacter::StartClimb(const FVector& Normal)
{
	bClimbing = true;
	WallNormal = FVector(Normal.X, Normal.Y, 0.f).GetSafeNormal();
	UCharacterMovementComponent* M = GetCharacterMovement();
	M->SetMovementMode(MOVE_Flying);
	M->bOrientRotationToMovement = false;
	M->BrakingDecelerationFlying = 4000.f;
	M->Velocity = FVector::ZeroVector;
	SetActorRotation(FRotator(0.f, (-WallNormal).Rotation().Yaw, 0.f));
	ClimbClip = -1;
 ApplyMovementMode();
	UpdateClimbAnim();
	PlayClimbMove(TEXT("Jump_and_Grab_Wall"));      // the mount; the idle on the wall resumes after it
	PushTravel();
}

void ACoHHeroCharacter::StopClimb()
{
	bClimbing = false;
	if (BodyAnim()) GetMesh()->SetRelativeRotation(FRotator(0.f, CoHMeshYaw, 0.f));
	ClimbCooldown = 0.4f;
	if (UCoHBodyAnim* A = BodyAnim()) A->bAutoLocomotion = true;
	UCharacterMovementComponent* M = GetCharacterMovement();
	M->bOrientRotationToMovement = !bFirstPerson;
	M->SetMovementMode(MOVE_Falling);
	ClimbClip = -1;
	GetMesh()->SetPlayRate(1.f);
	RestoreLocomotion();
	PushTravel();
}

void ACoHHeroCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bHeroSent && Controller && IsLocallyControlled())
	{
		bHeroSent = true; SendLocalHero();
		SyncDayNight();
		GetWorldTimerManager().SetTimer(DayNightTimer, this, &ACoHHeroCharacter::SyncDayNight, 30.f, true);
	}
	if (!bBodyApplied && Progress && Progress->bHasRecord) ApplyCoHBody();
	ClimbCooldown = FMath::Max(0.f, ClimbCooldown - DeltaSeconds);
	// the Sprint and Climb toggles change speeds: follow them
	if (SprintPowerOn() != bSprintPowerSeen || ClimbPowerOn() != bClimbPowerSeen)
	{
		bSprintPowerSeen = SprintPowerOn(); bClimbPowerSeen = ClimbPowerOn();
		ApplyMovementMode();
	}
	ComboWindow = FMath::Max(0.f, ComboWindow - DeltaSeconds);
	UpdateCamera(DeltaSeconds);
	if (IsLocallyControlled()) UpdateTargetRing();
	if (PunchTimeLeft > 0.f)
	{
		PunchHitTimeLeft -= DeltaSeconds;
  if (!bPunchLanded && PunchHitTimeLeft <= 0.f) { bPunchLanded = true; LandPunch(); }
  PunchTimeLeft -= DeltaSeconds;
		if (PunchTimeLeft <= 0.f)
		{
			EndPunch();
		}
		return;
	}
	UCharacterMovementComponent* M = GetCharacterMovement();
	FHitResult Hit;
	if (!bClimbing)
	{
		// grab a wall when jumping or falling into it while pushing towards it
		// a wall grab needs a little endurance; with Climb on a walk into a wall is enough, else jump or fall into it
		const bool bCanGrab = !Powers || Powers->Endurance >= 3.f;
		if (!bFlight && bCanGrab && ClimbCooldown <= 0.f && (M->IsFalling() || ClimbPowerOn()) && MoveInput.Y > 0.5f && TraceWall(Hit, 40.f, 80.f))
		{
			StartClimb(Hit.ImpactNormal);
		}
		return;
	}
	// without the Climb power a wall climb costs Endurance fast; at zero the grip gives out
	if (Powers && !ClimbPowerOn() && HasAuthority())
	{
		Powers->Endurance = FMath::Max(0.f, Powers->Endurance - ClimbFastDrain * DeltaSeconds);
		if (Powers->Endurance <= 0.f)
		{
			const FVector Away = WallNormal.IsNearlyZero() ? -GetActorForwardVector() : WallNormal;
			StopClimb();
			LaunchCharacter(Away * 250.f + FVector::UpVector * 100.f, true, true);
			Powers->MulticastText(TEXT("Out of Endurance: you lose your grip"), FLinearColor(0.4f, 0.6f, 1.f));
			return;
		}
	}
	if (TraceWall(Hit, 40.f, 90.f))
	{
		// follow the wall's surface and stay pressed against it
		WallNormal = FVector(Hit.ImpactNormal.X, Hit.ImpactNormal.Y, 0.f).GetSafeNormal();
		SetActorRotation(FRotator(0.f, (-WallNormal).Rotation().Yaw, 0.f));
		const float Gap = Hit.Distance - GetCapsuleComponent()->GetScaledCapsuleRadius() - 5.f;
		AddActorWorldOffset(-WallNormal * FMath::Clamp(Gap, -10.f, 10.f), true);
		UpdateClimbAnim();
		return;
	}
	// wall ended above the chest: climbed to the top -> vault onto the ledge
	const FVector Over = -WallNormal;
	StopClimb();
	if (MoveInput.Y > 0.f)
	{
		LaunchCharacter(Over * 350.f + FVector::UpVector * 550.f, true, true);
	}
}

ACoHGameMode::ACoHGameMode()
{
	DefaultPawnClass = ACoHHeroCharacter::StaticClass();
	// zone-to-zone monorail: keep player controllers and ride through the
	// transition level (L_MonorailRide) while the next zone loads
	bUseSeamlessTravel = true;
}

void ACoHGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	UCoHFrontend* Front = UCoHFrontend::Get(this);
	ServerName = UGameplayStatics::HasOption(Options, TEXT("ServerName"))
		? CoHLobby::DecodeOption(UGameplayStatics::ParseOption(Options, TEXT("ServerName")))
		: Front ? Front->HostedName() : FString();
	ServerPassword = UGameplayStatics::HasOption(Options, TEXT("Password"))
		? CoHLobby::DecodeOption(UGameplayStatics::ParseOption(Options, TEXT("Password")))
		: Front ? Front->HostedPassword() : FString();
	if (Front) Front->RememberHosted(ServerName, ServerPassword);
}

void ACoHGameMode::PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage)
{
	Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
	if (!ErrorMessage.IsEmpty() || ServerPassword.IsEmpty()) return;
	const FString Given = CoHLobby::DecodeOption(UGameplayStatics::ParseOption(Options, TEXT("Password")));
	if (Given != ServerPassword)
	{
		// the lobby turns this code into "Wrong password"
		ErrorMessage = TEXT("WRONG_PASSWORD");
		UE_LOG(LogTemp, Log, TEXT("CoH lobby: turned away %s (wrong password)"), *Address);
	}
}

UClass* ACoHGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	const UCoHFrontend* Front = UCoHFrontend::Get(this);
	if (Front && Front->IsFrontendMap(GetWorld())) return nullptr;
	return Super::GetDefaultPawnClassForController_Implementation(InController);
}

void ACoHGameMode::StartPlay()
{
	Super::StartPlay();
	UWorld* W = GetWorld();
	const UCoHFrontend* Front = UCoHFrontend::Get(this);
	if (Front && Front->IsFrontendMap(W)) return;   // the HQ lobby: no villains
	if (W && !TActorIterator<ACoHEnemySpawner>(W))
	{
		W->SpawnActor<ACoHEnemySpawner>(ACoHEnemySpawner::StaticClass(), FTransform::Identity);
		UE_LOG(LogTemp, Log, TEXT("CoH: no enemy spawner on the map, added one"));
	}
	// the zone events (fires, raves, invasions): one director per world, the host runs it
	if (W && !ACoHZoneEvents::Get(W)) W->SpawnActor<ACoHZoneEvents>(ACoHZoneEvents::StaticClass(), FTransform::Identity);
}

AActor* ACoHGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	// Arrive=Monorail: inside the waiting train. Otherwise never there: the
	// MonorailArrival starts sit in the closed station room (playtests 1 and 3
	// put the host in it, walled in), so a normal join uses the other starts.
	const FString Arrive = UGameplayStatics::ParseOption(OptionsString, TEXT("Arrive"));
	const bool bByMonorail = Arrive == TEXT("Monorail");
	// Arrive=Gate_<zone>_<gate>: the one world's zone-gate starts (tagged Gate_...), never used otherwise
	const bool bByGate = Arrive.StartsWith(TEXT("Gate_"));
	TArray<APlayerStart*> Starts;
	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		const FString Tag = It->PlayerStartTag.ToString();
		const bool bGate = Tag.StartsWith(TEXT("Gate_"));
		if (bByGate ? Tag.Equals(Arrive, ESearchCase::IgnoreCase)
		            : (!bGate && (It->PlayerStartTag == TEXT("MonorailArrival")) == bByMonorail))
		{
			Starts.Add(*It);
		}
	}
	if (Starts.Num())
	{
		APlayerStart* Pick = Starts[FMath::RandRange(0, Starts.Num() - 1)];
		UE_LOG(LogTemp, Log, TEXT("CoH start: %s at %s (%d %s starts)"), *Pick->GetName(), *Pick->GetActorLocation().ToCompactString(),
			Starts.Num(), bByMonorail ? TEXT("monorail") : bByGate ? TEXT("gate") : TEXT("street"));
		return Pick;
	}
	return Super::ChoosePlayerStart_Implementation(Player);
}

APawn* ACoHGameMode::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
	UWorld* World = GetWorld();
	UClass* PawnClass = GetDefaultPawnClassForController(NewPlayer);
	if (!World || !StartSpot || !PawnClass) return Super::SpawnDefaultPawnFor_Implementation(NewPlayer, StartSpot);
	float Radius = 42.f, HalfHeight = 96.f;
	if (const ACharacter* Def = Cast<ACharacter>(PawnClass->GetDefaultObject()); Def && Def->GetCapsuleComponent())
		Def->GetCapsuleComponent()->GetUnscaledCapsuleSize(Radius, HalfHeight);
	const FVector Origin = StartSpot->GetActorLocation();
	// players already standing near this start
	int32 Near = 0;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		if (const APawn* P = It->Get() ? It->Get()->GetPawn() : nullptr; P && FVector::Dist2D(P->GetActorLocation(), Origin) < 1200.f) ++Near;
	FTransform Where = StartSpot->GetActorTransform();
	Where.SetScale3D(FVector::OneVector);
	if (Near > 0)
	{
		FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHSpawnSpread), false, StartSpot);
		const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Radius, HalfHeight);
		// rings of 6, 8, 10 spots at 2.5, 4 and 5.5 m: the first open one (spots taken by a hero fail the overlap test)
		bool bPlaced = false;
		for (int32 Ring = 0; Ring < 3 && !bPlaced; ++Ring)
		{
			const int32 Spots = 6 + Ring * 2;
			const float Dist = 250.f + Ring * 150.f;
			for (int32 i = 0; i < Spots && !bPlaced; ++i)
			{
				const float Angle = (2.f * UE_PI * i) / Spots + Ring * 0.4f;
				const FVector Flat = Origin + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f) * Dist;
				FHitResult Floor, Wall;
				if (World->LineTraceSingleByChannel(Wall, Origin, Flat, ECC_Visibility, Q)) continue;          // behind a wall
				if (!World->LineTraceSingleByChannel(Floor, Flat + FVector(0, 0, 150.f), Flat - FVector(0, 0, 400.f), ECC_Visibility, Q)) continue; // no floor
				const FVector Stand = Floor.ImpactPoint + FVector(0, 0, HalfHeight + 5.f);
				if (World->OverlapBlockingTestByChannel(Stand, FQuat::Identity, ECC_Pawn, Capsule, Q)) continue; // someone or something there
				Where.SetLocation(Stand);
				bPlaced = true;
			}
		}
		UE_LOG(LogTemp, Log, TEXT("CoH start: player %d at this start, %s"), Near + 1, bPlaced ? *Where.GetLocation().ToCompactString() : TEXT("no open spot, on the start itself"));
	}
	FActorSpawnParameters Params;
	Params.Instigator = GetInstigator();
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	return World->SpawnActor<APawn>(PawnClass, Where, Params);
}

void ACoHHeroCharacter::ServerChooseMonorailDestination_Implementation(ARebornMonorail* Train, int32 Destination)
{
	if (Train)
	{
		Train->ChooseDestination(Destination, this);
	}
}

void ACoHHeroCharacter::LandPunch()
{
 TArray<FHitResult> Hits;
 FCollisionObjectQueryParams Objects; Objects.AddObjectTypesToQuery(ECC_Pawn);
 FCollisionQueryParams Params(SCENE_QUERY_STAT(CoHBrawl), false, this);
 const FVector Start = GetActorLocation() + GetActorForwardVector()*40.f;
 GetWorld()->SweepMultiByObjectType(Hits, Start, Start+GetActorForwardVector()*140.f, FQuat::Identity, Objects, FCollisionShape::MakeSphere(60.f), Params);
 TSet<AActor*> Damaged;
 for (const FHitResult& Hit : Hits)
 {
  auto* Enemy = Cast<ACoHCombatEnemy>(Hit.GetActor());
  if (!Enemy || Enemy->IsDead() || Damaged.Contains(Enemy) || (Enemy->Powers && Enemy->Powers->bPlayerSide)) continue;   // not our own pets
  FHitResult Block;
  if (GetWorld()->LineTraceSingleByChannel(Block, Start, Enemy->GetActorLocation(), ECC_Visibility, Params) && Block.GetActor()!=Enemy) continue;
  Damaged.Add(Enemy);
  UGameplayStatics::ApplyDamage(Enemy, bUppercutPunch ? UppercutDamage : BrawlDamage, GetController(), this, UDamageType::StaticClass());
  if (bUppercutPunch) Enemy->LaunchRagdoll(GetActorForwardVector()*250.f+FVector(0,0,UppercutLaunchSpeed));
 }
}
float ACoHHeroCharacter::TakeDamage(float Damage, const FDamageEvent& Event, AController* EventInstigator, AActor* Causer)
{
 // all damage goes through the power component (resistance, numbers, defeat)
 if (Damage<=0.f || !Powers) return 0.f;
 AActor* Who = EventInstigator && EventInstigator->GetPawn() ? EventInstigator->GetPawn() : Causer;
 const float Done = Powers->ApplyDamage(Damage, ECoHDamage::Smashing, Who);
 Health = Powers->Health;
 return Done;
}

void ACoHHeroCharacter::OnDefeated()
{
 PunchTimeLeft=0.f; bQueuedPunch=false;
 if (bClimbing) StopClimb();
 bFlight = false;
 ApplyMovementMode();
 PushTravel();
 GetCharacterMovement()->StopMovementImmediately();
 GetCharacterMovement()->SetMovementMode(MOVE_Walking);
 if (Progress) Progress->OnDefeatedByVillains();
 bDowned = true;
 OnRep_Downed();
 Powers->MulticastText(TEXT("Defeated! Press H to go to the hospital, or wait for a teammate"), FLinearColor(1.f, 0.4f, 0.35f));
}

void ACoHHeroCharacter::OnRep_Downed()
{
 // every PC: the body goes limp where it fell, and gets up again when revived
 UCoHActiveRagdoll* Rag = UCoHActiveRagdoll::Of(this);
 if (bDowned)
 {
  GetCharacterMovement()->StopMovementImmediately();
  GetCharacterMovement()->DisableMovement();
  if (!bDownedMeshSaved && !(Rag && Rag->IsPhysical())) { DownedMeshRel = GetMesh()->GetRelativeTransform(); bDownedMeshSaved = true; }
  if (Rag) Rag->StartRagdoll(FVector::ZeroVector, true);
  // no ragdoll (a CoH preset body has no physics asset): fall with the body's death clip and hold its last frame
  if (!(Rag && Rag->IsPhysical()))
   if (UCoHBodyAnim* A = BodyAnim())
   {
    const UCoHGameRules* R = UCoHGameRules::Get(this);
    UAnimSequenceBase* Death = R ? R->ClipIn(R->PresetRoot / CoHBodyType / BodyPreset, TEXT("death")) : nullptr;
    if (!Death && R) Death = R->ClipIn(R->PlayerAnimRoot / CoHBodyType, CoHBodyType + TEXT("__death_front"));
    if (Death)
    {
     A->StopSegments();
     A->bAutoLocomotion = false;
     A->SetBase(Death, false);
    }
    else UE_LOG(LogTemp, Warning, TEXT("CoH hero: no death clip for %s (%s): the body stays standing"), *BodyPreset, *CoHBodyType);
   }
 }
 else
 {
  if (Rag && Rag->IsPhysical()) Rag->StopPhysics();
  if (UCoHBodyAnim* A = BodyAnim()) { A->Freeze(false); A->StopSegments(); A->bAutoLocomotion = true; }
  GetMesh()->AttachToComponent(GetCapsuleComponent(), FAttachmentTransformRules::KeepRelativeTransform);
  if (bDownedMeshSaved) { GetMesh()->SetRelativeTransform(DownedMeshRel); bDownedMeshSaved = false; }
  GetCharacterMovement()->SetMovementMode(MOVE_Walking);
  RestoreLocomotion();
 }
}

void ACoHHeroCharacter::OnRevived()
{
 bDowned = false;
 OnRep_Downed();
 Health = Powers->Health;
}

void ACoHHeroCharacter::GoHospital()
{
 if (bDowned) ServerHospital();
}

void ACoHHeroCharacter::ServerHospital_Implementation()
{
 if (!bDowned || !Powers) return;
 // the original: wake up in the nearest hospital, healed (the debt was taken at the defeat)
 FVector At = RespawnLocation;
 const UCoHStory* S = UCoHStory::Get(this);
 FVector Bed, From = GetActorLocation();
 // defeated inside a mission map: the hospital of the zone its door is in
 if (ACoHStoryDirector* D = ACoHStoryDirector::Get(GetWorld())) { FVector Door; if (D->LeaveForHospital(this, Door)) From = Door; }
 const float Half = GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 10.f;
 FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHHospital), true, this);
 bool bBed = false;
 if (S && S->NearestHospital(this, From, Bed))
 {
  FHitResult Hit;
  if (S->NoHospitalZones.Contains(S->ZoneAt(this, Bed)))
  {
   // rebuilt zone (Atlas Park): the original beds sit inside the new buildings; wake on the lowest open
   // ground near them (the street by the hospital), nearest first
   float Best = TNumericLimits<float>::Max();
   for (float R : { 0.f, 1500.f, 3000.f, 4500.f, 6000.f })
    for (int32 a = 0; a < (R > 0.f ? 16 : 1); ++a)
    {
     const FVector P = Bed + FVector(FMath::Cos(a * PI / 8.f), FMath::Sin(a * PI / 8.f), 0.f) * R;
     if (!GetWorld()->LineTraceSingleByObjectType(Hit, FVector(P.X, P.Y, 60000.f), FVector(P.X, P.Y, -30000.f), FCollisionObjectQueryParams(ECC_WorldStatic), Q)) continue;
     const float Score = Hit.ImpactPoint.Z * 4.f + R;
     if (Score < Best) { Best = Score; At = Hit.ImpactPoint + FVector(0, 0, Half); bBed = true; }
    }
  }
  // only a bed with ground under it (its tile streamed in)
  else if (GetWorld()->LineTraceSingleByObjectType(Hit, Bed + FVector(0, 0, 300.f), Bed - FVector(0, 0, 5000.f), FCollisionObjectQueryParams(ECC_WorldStatic), Q))
  {
   At = Hit.ImpactPoint + FVector(0, 0, Half);
   bBed = true;
  }
 }
 if (!bBed) UE_LOG(LogTemp, Warning, TEXT("CoH hospital: no hospital bed found near %s (zone %s): waking at the start point"),
  *From.ToCompactString(), S ? *S->ZoneAt(this, From) : TEXT("?"));
 Powers->Reset();
 Health = Powers->Health;
 bDowned = false;
 OnRep_Downed();
 SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
 Powers->MulticastText(bBed ? TEXT("You wake up in the hospital") : TEXT("You wake up at the start point (no hospital here yet)"), FLinearColor(0.6f, 0.85f, 1.f));
}

void ACoHHeroCharacter::PlayPowerAnimation(int32 Kind, float Duration, int32 AnimIndex, const FSoftObjectPath& Clip)
{
 if (bClimbing) return;
 if (!CoHBodyType.IsEmpty())
 {
  // a CoH body with no original moves for the power (inherents such as Brawl
  // are not in power_anims.json): the preset's attack clip, never a clip of
  // another skeleton (that shows the reference T-pose)
  const UCoHGameRules* R = UCoHGameRules::Get(this);
  FCoHAnimSegment Seg;
  Seg.Clip = R ? R->ClipIn(R->PresetRoot / CoHBodyType / BodyPreset, TEXT("attack")) : nullptr;
  if (Seg.Clip) { Seg.End = Seg.Clip->GetPlayLength(); PlayMoves({ Seg }, FMath::Max(0.4f, Duration)); }
  else UE_LOG(LogTemp, Warning, TEXT("CoH hero: no moves and no attack clip for %s"), *BodyPreset);
  return;
 }
 const TArray<FSoftObjectPath>& Set =
  Kind == 4 ? SelfAnims :
  Kind == 3 ? (ThrowAnims.Num() ? ThrowAnims : RangedAnims) :
  Kind == 2 ? (AreaAnims.Num() ? AreaAnims : PunchAnims) :
  Kind == 1 ? (RangedAnims.Num() ? RangedAnims : PunchAnims) : PunchAnims;
 UAnimSequenceBase* Anim = Clip.IsValid() ? Cast<UAnimSequenceBase>(Clip.TryLoad()) : nullptr;
 if (!Anim && Set.Num())
 {
  const int32 Pick = AnimIndex >= 0 ? AnimIndex % Set.Num() : (Kind == 0 ? ComboStep++ % Set.Num() : FMath::RandRange(0, Set.Num() - 1));
  Anim = Cast<UAnimSequenceBase>(Set[Pick].TryLoad());
 }
 if (!Anim) return;
 // the power's own activation time rules; the clip is fitted to it
 const float Time = FMath::Max(0.4f, Duration);
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 GetMesh()->PlayAnimation(Anim, false);
 GetMesh()->SetPlayRate(FMath::Clamp(Anim->GetPlayLength() / Time, 0.5f, 2.5f));
 PunchTimeLeft = Time;
 bPunchLanded = true;          // no brawl hit: the power system applies the effects
 bQueuedPunch = false;
 GetCharacterMovement()->StopMovementImmediately();
 GetCharacterMovement()->DisableMovement();
}

bool ACoHHeroCharacter::PreviewAnimation(const FString& ClipNameOrPath)
{
 UAnimSequenceBase* Anim = Cast<UAnimSequenceBase>(UCoHPowerComponent::FindClip(ClipNameOrPath).TryLoad());
 if (!Anim || bClimbing) return false;
 // at its own speed (a power fits a clip to its activation time instead)
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 GetMesh()->PlayAnimation(Anim, false);
 GetMesh()->SetPlayRate(1.f);
 PunchTimeLeft = FMath::Max(0.2f, Anim->GetPlayLength());
 bPunchLanded = true; bQueuedPunch = false;
 GetCharacterMovement()->StopMovementImmediately();
 GetCharacterMovement()->DisableMovement();
 return true;
}

float ACoHHeroCharacter::ReleaseTime(const UAnimSequenceBase* Clip, bool* bFromNotify)
{
 if (bFromNotify) *bFromNotify = false;
 if (!Clip) return 0.f;
 for (const FAnimNotifyEvent& N : Clip->Notifies)
 {
  const FString Name = N.NotifyName.ToString();
  if (Name.Contains(TEXT("CoHRelease")) || Name.Equals(TEXT("Release"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("Fire"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("Hit"), ESearchCase::IgnoreCase))
  {
   if (bFromNotify) *bFromNotify = true;
   return N.GetTriggerTime();
  }
 }
 return Clip->GetPlayLength() * 0.45f;
}

bool ACoHHeroCharacter::AddSkeletonSocket(USkeleton* Skeleton, FName Socket, FName Bone, FVector Location)
{
#if WITH_EDITOR
 if (!Skeleton || Skeleton->GetReferenceSkeleton().FindBoneIndex(Bone) == INDEX_NONE) return false;
 USkeletalMeshSocket* S = Skeleton->FindSocket(Socket);
 if (!S)
 {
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

void ACoHHeroCharacter::ToggleAnimBench()
{
 if (Hud) Hud->ToggleBench();
}

void ACoHHeroCharacter::CycleTarget()
{
 if (!Powers) return;
 // as in the original: the first Tab takes the nearest foe, each further Tab
 // the next nearest, wrapping round; Shift+Tab goes back. Every living foe
 // within 200 ft counts, in view or not (allies and the defeated never do).
 TArray<TPair<float, AActor*>> Foes;
 for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
 {
  const UCoHPowerComponent* C = UCoHPowerComponent::Of(*It);
  if (!C || C->bPlayerSide == Powers->bPlayerSide || C->IsDefeated()) continue;
  const float D = FVector::Dist(GetActorLocation(), It->GetActorLocation());
  if (D > 200.f * 30.48f) continue;
  Foes.Add({ D, *It });
 }
 Foes.Sort([](const TPair<float, AActor*>& A, const TPair<float, AActor*>& B) { return A.Key < B.Key; });
 const double Now = GetWorld()->GetTimeSeconds();
 const APlayerController* PC = Cast<APlayerController>(GetController());
 const bool bBack = PC && (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift));
 // a fresh press (2 s since the last) or a lost target starts at the nearest
 int32 Current = INDEX_NONE;
 for (int32 i = 0; i < Foes.Num(); ++i) if (Foes[i].Value == Powers->Target.Get()) { Current = i; break; }
 const bool bCycling = Now - LastTabTime < 2.0 && Current != INDEX_NONE;
 LastTabTime = Now;
 if (Foes.Num() == 0) { Powers->Target = nullptr; UE_LOG(LogTemp, Log, TEXT("CoH key: Tab -> no foe within 200 ft")); return; }
 const int32 Next = bCycling ? (Current + (bBack ? Foes.Num() - 1 : 1)) % Foes.Num() : 0;
 Powers->Target = Foes[Next].Value;
 UE_LOG(LogTemp, Log, TEXT("CoH key: %sTab -> target %s at %.0f m (%d of %d)"), bBack ? TEXT("Shift+") : TEXT(""), *GetNameSafe(Foes[Next].Value),
  Foes[Next].Key / 100.f, Next + 1, Foes.Num());
}

void ACoHHeroCharacter::UpdateTargetRing()
{
 if (!Powers || GetNetMode() == NM_DedicatedServer) return;
 AActor* T = Powers->Target.Get();
 if (!TargetRing && T)
 {
  FActorSpawnParameters SP;
  SP.Owner = this;
  SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  TargetRing = GetWorld()->SpawnActor<ACoHTargetRing>(T->GetActorLocation(), FRotator::ZeroRotator, SP);
 }
 if (TargetRing) TargetRing->Follow(T, this);
}

void ACoHHeroCharacter::SelectTarget(const FInputActionValue&)
{
 APlayerController* PC = Cast<APlayerController>(GetController());
 if (!PC || !Powers) return;
 // the aim ray: through the cursor when it shows, else the screen centre
 FVector Origin, Dir;
 bool bRay = false;
 if (PC->bShowMouseCursor) bRay = PC->DeprojectMousePositionToWorld(Origin, Dir);
 if (!bRay)
 {
  int32 W = 0, H = 0; PC->GetViewportSize(W, H);
  bRay = PC->DeprojectScreenPositionToWorld(W * 0.5f, H * 0.5f, Origin, Dir);
 }
 if (!bRay) return;
 if (Hud && Hud->TryPickPoint(Origin, Dir)) return;      // the customize panel's pick of a cast point
 // whoever the ray passes closest to: the whole body counts (feet to head,
 // a generous capsule, looser further out), and only real geometry in front
 // of them blocks the pick (complex collision: the original tiles' simple
 // collision boxes take in the air above the streets)
 const FVector RayEnd = Origin + Dir * 10000.f;
 AActor* Best = nullptr; float BestScore = TNumericLimits<float>::Max();
 for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
 {
  if (*It == this) continue;
  const UCoHPowerComponent* C = UCoHPowerComponent::Of(*It);
  if (!C || C->IsDefeated()) continue;
  const FVector P = It->GetActorLocation();
  const float Half = It->GetCapsuleComponent() ? It->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
  FVector OnRay, OnBody;
  FMath::SegmentDistToSegmentSafe(Origin, RayEnd, P - FVector(0, 0, Half), P + FVector(0, 0, Half), OnRay, OnBody);
  const float Along = FVector::DotProduct(OnRay - Origin, Dir);
  if (Along < 0.f) continue;
  const float Off = FVector::Dist(OnRay, OnBody);
  const float Tol = 70.f + Along * 0.02f;
  if (Off > Tol) continue;
  FHitResult Block;
  FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHPick), true, this); Q.AddIgnoredActor(*It);
  if (GetWorld()->LineTraceSingleByObjectType(Block, Origin, OnBody, FCollisionObjectQueryParams(ECC_WorldStatic), Q)
   && !Cast<AVolume>(Block.GetActor()) && Block.Distance < FVector::Dist(Origin, OnBody) - 60.f) continue;
  const float Score = Off / Tol + Along / 10000.f;
  if (Score < BestScore) { BestScore = Score; Best = *It; }
 }
 // contacts, story people, hostages and this hero's mission markers are not
 // combat characters: a click on one talks to it / uses it, as in the original
 AActor* StoryPick = nullptr;
 auto ConsiderStory = [&](AActor* A, float Height)
 {
  const FVector Feet = A->GetActorLocation();
  FVector OnRay, OnBody;
  FMath::SegmentDistToSegmentSafe(Origin, RayEnd, Feet - FVector(0, 0, 20.f), Feet + FVector(0, 0, Height), OnRay, OnBody);
  const float Along = FVector::DotProduct(OnRay - Origin, Dir);
  if (Along < 0.f) return;
  const float Tol = 70.f + Along * 0.02f;
  const float Off = FVector::Dist(OnRay, OnBody);
  if (Off > Tol) return;
  FHitResult Block;
  FCollisionQueryParams Q(SCENE_QUERY_STAT(CoHPick), true, this); Q.AddIgnoredActor(A);
  if (GetWorld()->LineTraceSingleByObjectType(Block, Origin, OnBody, FCollisionObjectQueryParams(ECC_WorldStatic), Q)
   && !Cast<AVolume>(Block.GetActor()) && Block.Distance < FVector::Dist(Origin, OnBody) - 60.f) return;
  const float Score = Off / Tol + Along / 10000.f;
  if (Score < BestScore) { BestScore = Score; StoryPick = A; }
 };
 for (TActorIterator<ACoHStoryNPC> It(GetWorld()); It; ++It) ConsiderStory(*It, 190.f);
 for (TActorIterator<ACoHMissionMarker> It(GetWorld()); It; ++It)
  if (It->ForHero.Get() == this || UCoHSocial::SameTeam(It->ForHero.Get(), this)) ConsiderStory(*It, 220.f);
 if (StoryPick)
 {
  UE_LOG(LogTemp, Log, TEXT("CoH key: Left mouse -> interact %s"), *GetNameSafe(StoryPick));
  // a contact or story person becomes the selection too (its ring shows), as in
  // the original; mission markers are only used
  if (Cast<ACoHStoryNPC>(StoryPick)) Powers->Target = StoryPick;
  if (Story) Story->InteractWith(StoryPick);
  return;
 }
 // a click on empty ground clears the target, as in the original
 UE_LOG(LogTemp, Log, TEXT("CoH key: Left mouse -> select %s"), Best ? *GetNameSafe(Best) : TEXT("nothing (target cleared)"));
 Powers->Target = Best;
}

void ACoHHeroCharacter::PlayHitReaction(float Amount)
{
 // never cut a power animation, a climb or flight; at most every 0.6 s
 if (bClimbing || bFlight || PunchTimeLeft > 0.f) return;
 const double Now = GetWorld()->GetTimeSeconds();
 if (Now < NextHitReact) return;
 if (!CoHBodyType.IsEmpty())
 {
  // C_HitQuick on the original body
  const UCoHGameRules* R = UCoHGameRules::Get(this);
  FCoHAnimSegment Hit;
  Hit.Clip = R ? R->ClipIn(R->PresetRoot / CoHBodyType / BodyPreset, TEXT("hit")) : nullptr;
  if (Hit.Clip) { NextHitReact = Now + 0.6; Hit.End = Hit.Clip->GetPlayLength(); PlayMoves({ Hit }, 0.f); }
  return;
 }
 if (HitReactAnims.Num() == 0) return;
 NextHitReact = Now + 0.6;
 const bool bHeavy = Powers && Amount > Powers->MaxHealth * 0.12f;
 const int32 Pick = bHeavy || HitReactAnims.Num() == 1 ? 0 : FMath::RandRange(1, HitReactAnims.Num() - 1);
 UAnimSequenceBase* Anim = Cast<UAnimSequenceBase>(HitReactAnims[Pick].TryLoad());
 if (!Anim) return;
 GetMesh()->SetAnimationMode(EAnimationMode::AnimationSingleNode);
 GetMesh()->PlayAnimation(Anim, false);
 GetMesh()->SetPlayRate(1.f);
 // a short stagger: movement pauses, then locomotion takes over again
 PunchTimeLeft = FMath::Min(Anim->GetPlayLength(), bHeavy ? 0.8f : 0.45f);
 bPunchLanded = true; bQueuedPunch = false;
 GetCharacterMovement()->StopMovementImmediately();
 GetCharacterMovement()->DisableMovement();
}

void ACoHHeroCharacter::Interact()
{
	if (Story) Story->Interact();
}

void ACoHHeroCharacter::TogglePowerBrowser()
{
 if (Hud) Hud->ToggleBrowser();
}

void ACoHHeroCharacter::SetFlightEnabled(bool bEnabled)
{
 if (bFlight == bEnabled) return;
 if (bClimbing) StopClimb();
 bFlight = bEnabled;
 StopJumping();
 ApplyMovementMode();
 if (PunchTimeLeft <= 0.f) GetCharacterMovement()->SetMovementMode(bFlight ? MOVE_Flying : MOVE_Falling);
 PushTravel();
 if (GEngine && IsLocallyControlled()) GEngine->AddOnScreenDebugMessage(7121, 2.f, FColor::Cyan, bFlight ? TEXT("Flight ON: Space rises, X descends") : TEXT("Flight OFF"));
}
void ACoHHeroCharacter::SetSuperSpeedEnabled(bool bEnabled)
{
 bSuperSpeed = bEnabled;
 ApplyMovementMode();
 PushTravel();
 if (GEngine && IsLocallyControlled()) GEngine->AddOnScreenDebugMessage(7122, 2.f, FColor::Cyan, bSuperSpeed ? TEXT("Super Speed ON") : TEXT("Super Speed OFF"));
}
void ACoHHeroCharacter::ToggleFlight(const FInputActionValue&) { SetFlightEnabled(!bFlight); }
void ACoHHeroCharacter::ToggleSuperSpeed(const FInputActionValue&) { SetSuperSpeedEnabled(!bSuperSpeed); }
void ACoHHeroCharacter::FlyUp(const FInputActionValue&) { if (bFlight) AddMovementInput(FVector::UpVector); }
void ACoHHeroCharacter::FlyDown(const FInputActionValue&) { if (bFlight) AddMovementInput(-FVector::UpVector); }

void ACoHHeroCharacter::PerformBrawl() { Punch(FInputActionValue()); }

void ACoHHeroCharacter::UppercutInput(const FInputActionValue&) { PerformUppercut(); }
void ACoHHeroCharacter::PerformUppercut()
{
 if (bClimbing || PunchTimeLeft>0 || GetWorld()->GetTimeSeconds()<NextUppercutTime) return;
 Punch(FInputActionValue());
 if (PunchTimeLeft>0) { bUppercutPunch=true; NextUppercutTime=GetWorld()->GetTimeSeconds()+3.f; }
}

// ------------------------------------------------------------------ multiplayer
void ACoHHeroCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ACoHHeroCharacter, NetTravel);
	DOREPLIFETIME(ACoHHeroCharacter, bDowned);
}

void ACoHHeroCharacter::SendLocalHero()
{
	if (!Progress) return;
	// which hero: -Hero=<name> on the command line (tests: play_two.cmd gives each copy its own),
	// else the hero picked in the HQ lobby, else the starter's name (+ _P<n> for extra PIE players)
	FString Name;
	if (!FParse::Value(FCommandLine::Get(), TEXT("Hero="), Name)) Name.Reset();
	if (Name.IsEmpty()) if (const UCoHFrontend* Front = UCoHFrontend::Get(this)) Name = Front->ChosenHero();
	if (Name.IsEmpty())
	{
		Name = HeroFile.IsEmpty() ? FString(TEXT("Hero")) : FPaths::GetBaseFilename(HeroFile);
		const FWorldContext* WC = GEngine ? GEngine->GetWorldContextFromWorld(GetWorld()) : nullptr;
		if (WC && WC->PIEInstance > 0) Name += FString::Printf(TEXT("_P%d"), WC->PIEInstance);
	}
	FString SaveAs;
	const FString Json = ReadHeroJson(Name, SaveAs);
	Progress->SaveFile = SaveAs;
	if (!Json.IsEmpty()) ServerSubmitHero(Json, FPaths::GetBaseFilename(SaveAs));
}

FString ACoHHeroCharacter::ReadHeroJson(const FString& HeroName, FString& OutSaveFile) const
{
	const FString Name = FPaths::MakeValidFileName(HeroName);
	OutSaveFile = Name + TEXT(".json");
	const FString Mine = UCoHHeroProgress::LocalHeroDir() / OutSaveFile;
	FString Json;
	if (FFileHelper::LoadFileToString(Json, *Mine))
	{
		UE_LOG(LogTemp, Log, TEXT("CoH hero: read %s"), *Mine);
	}
	else if (const UCoHGameRules* R = UCoHGameRules::Get(this); R && !HeroFile.IsEmpty())
	{
		// first time: an old host-side save of this hero, else the starter hero
		const FString Base = FPaths::GetBaseFilename(HeroFile);
		const FString OldSave = R->HeroesDir / Base + TEXT("_save.json");
		if (!(bResumeSave && Name == Base && FFileHelper::LoadFileToString(Json, *OldSave)))
			FFileHelper::LoadFileToString(Json, *(R->HeroesDir / HeroFile));
		UE_LOG(LogTemp, Log, TEXT("CoH hero: no %s yet, starting from %s"), *Mine, Json.IsEmpty() ? TEXT("the test hero") : *HeroFile);
	}
	return Json;
}

bool ACoHHeroCharacter::ShowcaseHero(const FString& HeroName)
{
	// a display hero: never sends a file to a host, never moves
	bHeroSent = true;
	bShowcase = true;
	GetCharacterMovement()->DisableMovement();
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	if (!Progress || !R || !R->HasHeroRules() || !HasAuthority()) return false;
	const FString Name = HeroName.IsEmpty() ? (HeroFile.IsEmpty() ? FString(TEXT("Hero")) : FPaths::GetBaseFilename(HeroFile)) : HeroName;
	FString SaveAs;
	const FString Json = ReadHeroJson(Name, SaveAs);
	FCoHHeroRecord H;
	if (Json.IsEmpty() || !R->HeroFromJson(Json, H))
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH terminal: hero %s could not be read"), *Name);
		return false;
	}
	Progress->SaveFile = SaveAs;
	Progress->LoadHeroRecord(H);
	ApplyCoHBody();
	return true;
}

void ACoHHeroCharacter::ServerSubmitHero_Implementation(const FString& Json, const FString& HeroFileName)
{
	// one hero per visit; the record then lives on the host until the player leaves
	if (!Progress || Progress->bHasRecord) return;
	const UCoHGameRules* R = UCoHGameRules::Get(this);
	FCoHHeroRecord H;
	if (!R || !R->HasHeroRules() || !R->HeroFromJson(Json, H))
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH hero: a player's hero file could not be read; they keep the test hero"));
		return;
	}
	Progress->LoadHeroRecord(H);
	Progress->BackupName = FPaths::MakeValidFileName(HeroFileName);
	ApplyCoHBody();
	// the lobby's server list shows who is on by hero name
	if (APlayerState* PS = GetPlayerState(); PS && !H.Name.IsEmpty()) PS->SetPlayerName(H.Name);
	// saved at once (the player's PC and the host's backup), then every minute
	Progress->Save();
	GetWorldTimerManager().SetTimer(AutoSaveTimer, this, &ACoHHeroCharacter::AutoSaveHero, 60.f, true);
}

void ACoHHeroCharacter::AutoSaveHero()
{
	if (HasAuthority() && !bShowcase && Progress && Progress->bHasRecord) Progress->Save();
}

void ACoHHeroCharacter::SyncDayNight()
{
	// The day/night cycle is a looping Level Sequence placed in the map. Each copy of the
	// game plays its own, so put every copy at the host's clock: the GameState's server
	// time is the same on every PC, so the cycle position is server time mod its length.
	// Late joiners land on the same hour; small drift is fixed on the next pass.
	const UWorld* W = GetWorld();
	const AGameStateBase* GS = W ? W->GetGameState() : nullptr;
	if (!GS) return;
	const double Now = GS->GetServerWorldTimeSeconds();
	for (TActorIterator<ALevelSequenceActor> It(GetWorld()); It; ++It)
	{
		ULevelSequencePlayer* P = It->GetSequencePlayer();
		if (!P || !It->GetSequence() || !It->GetSequence()->GetName().Contains(TEXT("DayNight"))) continue;
		const double Length = P->GetDuration().AsSeconds();
		const double Rate = FMath::Max(0.01, (double)P->GetPlayRate());
		if (Length <= 1.0) continue;
		const FFrameRate Fps = P->GetFrameRate();
		const FFrameTime Start = P->GetStartTime().Time;
		const double Want = FMath::Fmod(Now * Rate, Length);
		const double Have = Fps.AsSeconds(P->GetCurrentTime().Time - Start);
		double Off = FMath::Abs(Want - Have);
		Off = FMath::Min(Off, Length - Off);
		if (Off < 2.0 && P->IsPlaying()) continue;
		P->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(Start + Fps.AsFrameTime(Want), EUpdatePositionMethod::Jump));
		if (!P->IsPlaying()) P->Play();
		UE_LOG(LogTemp, Log, TEXT("CoH day/night: %s set to %.0f s of %.0f (host clock)"), *It->GetSequence()->GetName(), Want, Length);
	}
}

FCoHTravelState ACoHHeroCharacter::TravelState() const
{
	FCoHTravelState S;
	S.bFlight = bFlight; S.bSuperSpeed = bSuperSpeed; S.bSuperJump = bSuperJump; S.bSprint = bSprint;
	S.bClimbing = bClimbing; S.WallNormal = WallNormal;
	return S;
}

void ACoHHeroCharacter::PushTravel()
{
	if (bApplyingTravel) return;
	const FCoHTravelState S = TravelState();
	if (HasAuthority()) NetTravel = S;
	else if (IsLocallyControlled()) ServerSetTravel(S);
}

void ACoHHeroCharacter::ServerSetTravel_Implementation(const FCoHTravelState& State)
{
	ApplyTravel(State);
	NetTravel = State;
}

void ACoHHeroCharacter::OnRep_Travel()
{
	// the owner already moves this way unless the host changed it (out of
	// endurance on a wall, defeated); everyone else follows the host
	if (!NetTravel.SameAs(TravelState())) ApplyTravel(NetTravel);
}

void ACoHHeroCharacter::ApplyTravel(const FCoHTravelState& State)
{
	TGuardValue<bool> Guard(bApplyingTravel, true);
	bSuperJump = State.bSuperJump; bSprint = State.bSprint; bSuperSpeed = State.bSuperSpeed;
	if (State.bClimbing && !bClimbing) StartClimb(State.WallNormal);
	else if (!State.bClimbing && bClimbing) StopClimb();
	if (bFlight != State.bFlight) SetFlightEnabled(State.bFlight);
	else ApplyMovementMode();
}

bool ACoHHeroCharacter::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	if (UCoHSocial::SameTeam(this, ViewTarget) || UCoHSocial::SameTeam(this, RealViewer ? RealViewer->GetOwner() : nullptr)) return true;
	return Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}
