#include "CoHBodyAnim.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimationPoseData.h"
#include "AnimationRuntime.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/ScopeExit.h"

float FCoHAnimSegment::Length() const
{
	if (!Clip) return 0.f;
	const float L = Clip->GetPlayLength();
	const float S = FMath::Clamp(Start, 0.f, L);
	const float E = End > Start ? FMath::Min(End, L) : L;
	return FMath::Max(0.f, E - S);
}

// ------------------------------------------------------------------ proxy
void FCoHBodyAnimProxy::RebuildMirrorTables(const FBoneContainer& BoneContainer)
{
	const int32 NumBones = BoneContainer.GetCompactPoseNumBones();
	CompactPoseMirrorBones.Reset(NumBones);
	ComponentSpaceRefRotations.Reset();
	if (NumBones <= 0 || !BoneContainer.IsValid()) return;

	const FReferenceSkeleton& RefSkel = BoneContainer.GetReferenceSkeleton();
	CompactPoseMirrorBones.SetNumUninitialized(NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		const FCompactPoseBoneIndex CPIdx(i);
		CompactPoseMirrorBones[i] = CPIdx; // center bones self-mirror across EAxis::X

		const int32 MeshIdx = BoneContainer.MakeMeshPoseIndex(CPIdx).GetInt();
		if (!RefSkel.IsValidIndex(MeshIdx)) continue;
		const FString Name = RefSkel.GetBoneName(MeshIdx).ToString();
		FString Mirrored;
		if (Name.EndsWith(TEXT("_L"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(2) + TEXT("_R");
		else if (Name.EndsWith(TEXT("_R"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(2) + TEXT("_L");
		else if (Name.EndsWith(TEXT("_l"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(2) + TEXT("_r");
		else if (Name.EndsWith(TEXT("_r"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(2) + TEXT("_l");
		else if (Name.Len() >= 3 && Name.EndsWith(TEXT("L"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(1) + TEXT("R");
		else if (Name.Len() >= 3 && Name.EndsWith(TEXT("R"), ESearchCase::CaseSensitive)) Mirrored = Name.LeftChop(1) + TEXT("L");
		else if (Name.Contains(TEXT("Left"), ESearchCase::CaseSensitive)) Mirrored = Name.Replace(TEXT("Left"), TEXT("Right"), ESearchCase::CaseSensitive);
		else if (Name.Contains(TEXT("Right"), ESearchCase::CaseSensitive)) Mirrored = Name.Replace(TEXT("Right"), TEXT("Left"), ESearchCase::CaseSensitive);

		if (!Mirrored.IsEmpty() && Mirrored != Name)
		{
			const int32 MirrorMeshIdx = RefSkel.FindBoneIndex(FName(*Mirrored));
			if (MirrorMeshIdx != INDEX_NONE)
			{
				const FCompactPoseBoneIndex MirrorCPIdx = BoneContainer.MakeCompactPoseIndex(FMeshPoseBoneIndex(MirrorMeshIdx));
				if (MirrorCPIdx.IsValid()) CompactPoseMirrorBones[i] = MirrorCPIdx;
			}
		}
	}

	ComponentSpaceRefRotations.SetNumUninitialized(NumBones);
	if (BoneContainer.GetRefPoseArray().Num() > 0)
	{
		ComponentSpaceRefRotations[FCompactPoseBoneIndex(0)] = BoneContainer.GetRefPoseTransform(FCompactPoseBoneIndex(0)).GetRotation();
		for (FCompactPoseBoneIndex BoneIndex(1); BoneIndex < NumBones; ++BoneIndex)
		{
			const FCompactPoseBoneIndex ParentIdx = BoneContainer.GetParentBoneIndex(BoneIndex);
			ComponentSpaceRefRotations[BoneIndex] = ComponentSpaceRefRotations[ParentIdx] * BoneContainer.GetRefPoseTransform(BoneIndex).GetRotation();
		}
	}
}

void FCoHBodyAnimProxy::CacheBones()
{
	FAnimInstanceProxy::CacheBones();
	RebuildMirrorTables(GetRequiredBones());
}

void FCoHBodyAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	if (const UCoHBodyAnim* B = Cast<UCoHBodyAnim>(InAnimInstance)) Pose = B->Current();
}

static void Sample(const UAnimSequenceBase* Clip, float Time, FAnimationPoseData& Out)
{
	const float L = Clip->GetPlayLength();
	Clip->GetAnimationPose(Out, FAnimExtractContext((double)FMath::Clamp(Time, 0.f, L), false));
}

/** Tilts NECK and HEAD forward by Degrees. The meshes face +Y in component space (mesh yaw -90), so
 *  forward is a turn about -X; the neck takes 55 %, the head the rest, and what hangs off them follows. */
static void LeanHead(FPoseContext& Output, float Degrees)
{
	const FBoneContainer& BC = Output.Pose.GetBoneContainer();
	const int32 NeckMesh = BC.GetPoseBoneIndexForBoneName(TEXT("NECK")), HeadMesh = BC.GetPoseBoneIndexForBoneName(TEXT("HEAD"));
	if (NeckMesh == INDEX_NONE || HeadMesh == INDEX_NONE) return;
	const FCompactPoseBoneIndex Neck = BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(NeckMesh)), Head = BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(HeadMesh));
	if (Neck == INDEX_NONE || Head == INDEX_NONE) return;
	FCSPose<FCompactPose> CS;
	CS.InitPose(Output.Pose);
	const FVector Axis(-1, 0, 0);
	const FQuat QNeck(Axis, FMath::DegreesToRadians(Degrees * 0.55f)), QHead(Axis, FMath::DegreesToRadians(Degrees));
	auto Rot = [&](FCompactPoseBoneIndex I) { return CS.GetComponentSpaceTransform(I).GetRotation(); };
	// the neck turns about its own origin; the head carries the neck's turn plus its own
	const FCompactPoseBoneIndex NeckParent = BC.GetParentBoneIndex(Neck);
	const FQuat NeckParentRot = NeckParent != INDEX_NONE ? Rot(NeckParent) : FQuat::Identity;
	const FQuat NeckNew = QNeck * Rot(Neck), HeadNew = QHead * Rot(Head);
	Output.Pose[Neck].SetRotation((NeckParentRot.Inverse() * NeckNew).GetNormalized());
	const FCompactPoseBoneIndex HeadParent = BC.GetParentBoneIndex(Head);
	const FQuat HeadParentNew = HeadParent == Neck ? NeckNew : (HeadParent != INDEX_NONE ? Rot(HeadParent) : FQuat::Identity);
	Output.Pose[Head].SetRotation((HeadParentNew.Inverse() * HeadNew).GetNormalized());
}

/** Blends a held pose (bone-local, by mesh bone index) over the result by Alpha. */
static void BlendFrom(FPoseContext& Output, const TArray<FTransform>& From, float Alpha)
{
	const FBoneContainer& BC = Output.Pose.GetBoneContainer();
	for (const FCompactPoseBoneIndex I : Output.Pose.ForEachBoneIndex())
	{
		const int32 Mesh = BC.MakeMeshPoseIndex(I).GetInt();
		if (!From.IsValidIndex(Mesh)) continue;
		FTransform& T = Output.Pose[I];
		T.BlendWith(From[Mesh], Alpha);
		T.NormalizeRotation();
	}
}

static void ApplyBodyScales(FPoseContext& Output, const FCoHBodyScales& S)
{
	// Zero-shear hierarchical proportion scaling:
	// Uniform scale (s, s, s) commutes with every 3D bone rotation (zero shear!),
	// and cancelling (1/s) on immediate children prevents parent scales from compounding
	// or elongating downstream limbs/spine!
	const FBoneContainer& BC = Output.Pose.GetBoneContainer();
	auto MulUniform = [&](const TCHAR* Name, float Mult)
	{
		if (FMath::IsNearlyEqual(Mult, 1.f, 0.001f)) return;
		const int32 MeshIdx = BC.GetPoseBoneIndexForBoneName(Name);
		if (MeshIdx == INDEX_NONE) return;
		const FCompactPoseBoneIndex Idx = BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
		if (Idx == INDEX_NONE) return;
		const FVector Cur = Output.Pose[Idx].GetScale3D();
		Output.Pose[Idx].SetScale3D(FVector(
			FMath::Clamp(Cur.X * Mult, 0.70f, 1.38f),
			FMath::Clamp(Cur.Y * Mult, 0.70f, 1.38f),
			FMath::Clamp(Cur.Z * Mult, 0.70f, 1.38f)));
	};
	auto ApplyIsolated = [&](const TCHAR* ParentName, float Scale, std::initializer_list<const TCHAR*> Children)
	{
		const float Clamped = FMath::Clamp(Scale, 0.80f, 1.24f);
		if (FMath::IsNearlyEqual(Clamped, 1.f, 0.001f)) return;
		MulUniform(ParentName, Clamped);
		const float Inv = 1.f / Clamped;
		for (const TCHAR* Child : Children) MulUniform(Child, Inv);
	};

	const float P = FMath::Clamp(S.Physique, -1.f, 1.f);
	const float HeadS = 1.f + FMath::Clamp(S.Head, -1.f, 1.f) * 0.18f;
	const float ChestS = 1.f + FMath::Clamp(S.Chest * 0.16f + P * 0.10f, -0.18f, 0.22f);
	const float ShldS = 1.f + FMath::Clamp(S.Shoulders * 0.16f + P * 0.08f, -0.18f, 0.20f);
	const float WaistS = 1.f + FMath::Clamp(S.Waist * 0.15f - P * 0.04f, -0.18f, 0.20f);
	const float HipsS = 1.f + FMath::Clamp(S.Hips * 0.15f + P * 0.05f, -0.18f, 0.20f);
	const float ArmsS = 1.f + FMath::Clamp(S.Arms * 0.15f + P * 0.08f, -0.18f, 0.20f);
	const float LegsS = 1.f + FMath::Clamp(S.Legs * 0.15f + P * 0.07f, -0.18f, 0.20f);

	// Apply isolated uniform scales from root outward, cancelling 1/s on immediate children
	ApplyIsolated(TEXT("HIPS"), HipsS, { TEXT("WAIST"), TEXT("ULEGL"), TEXT("ULEGR") });
	ApplyIsolated(TEXT("WAIST"), WaistS, { TEXT("CHEST") });
	ApplyIsolated(TEXT("CHEST"), ChestS, { TEXT("NECK"), TEXT("COL_L"), TEXT("COL_R") });
	ApplyIsolated(TEXT("COL_L"), ShldS, { TEXT("UARML") });
	ApplyIsolated(TEXT("COL_R"), ShldS, { TEXT("UARMR") });
	ApplyIsolated(TEXT("UARML"), ArmsS, { TEXT("HANDL") });
	ApplyIsolated(TEXT("UARMR"), ArmsS, { TEXT("HANDR") });
	ApplyIsolated(TEXT("ULEGL"), LegsS, { TEXT("FOOTL") });
	ApplyIsolated(TEXT("ULEGR"), LegsS, { TEXT("FOOTR") });
	MulUniform(TEXT("HEAD"), HeadS);
}

static void ApplyShieldGuard(FPoseContext& Output, float Alpha, bool bRightArm, float OutwardDeg)
{
	if (Alpha <= 0.005f) return;
	const FBoneContainer& BC = Output.Pose.GetBoneContainer();
	const FReferenceSkeleton& Ref = BC.GetReferenceSkeleton();
	const float Side = bRightArm ? 1.f : -1.f;

	auto GuardBone = [&](const TCHAR* Name, const FRotator& TargetDelta)
	{
		const int32 MeshIdx = Ref.FindBoneIndex(Name);
		if (MeshIdx == INDEX_NONE) return;
		const FCompactPoseBoneIndex Idx = BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
		if (!Idx.IsValid()) return;
		const FQuat RefQ = BC.GetRefPoseTransform(Idx).GetRotation();
		const FQuat TargetQ = (RefQ * TargetDelta.Quaternion()).GetNormalized();
		const FQuat CurQ = Output.Pose[Idx].GetRotation();
		// Slerp ~Alpha toward braced guard pose, leaving (1 - Alpha) of live up/down breathing/stride bob!
		Output.Pose[Idx].SetRotation(FQuat::Slerp(CurQ, TargetQ, Alpha).GetNormalized());
	};

	// Upper arm held cleanly out & slightly forward (never swings back across ribs/hip); forearm braced ~35 deg
	GuardBone(bRightArm ? TEXT("UARMR") : TEXT("UARML"),
		FRotator(-16.f, Side * (18.f + OutwardDeg), Side * (-22.f - OutwardDeg * 0.45f)));
	GuardBone(bRightArm ? TEXT("LARMR") : TEXT("LARML"),
		FRotator(0.f, Side * 34.f, Side * 12.f));
}

bool FCoHBodyAnimProxy::Evaluate(FPoseContext& Output)
{
	if (Pose.bRefPose || !Pose.A)
	{
		Output.ResetToRefPose();
	}
	else if (!Pose.B || Pose.Alpha >= 0.999f)
	{
		FAnimationPoseData Out(Output);
		Sample(Pose.A, Pose.TimeA, Out);
		if (FMath::Abs(Pose.Lean) > 0.01f) LeanHead(Output, Pose.Lean);
	}
	else
	{
		FAnimationPoseData Out(Output);
		FPoseContext PA(Output), PB(Output);
		FAnimationPoseData DA(PA), DB(PB);
		Sample(Pose.A, Pose.TimeA, DA);
		Sample(Pose.B, Pose.TimeB, DB);
		FAnimationRuntime::BlendTwoPosesTogether(DA, DB, Pose.Alpha, Out);
		if (FMath::Abs(Pose.Lean) > 0.01f) LeanHead(Output, Pose.Lean);
	}
	if (!Pose.bRefPose && Pose.bMirror)
	{
		const FBoneContainer& BC = Output.Pose.GetBoneContainer();
		if (CompactPoseMirrorBones.Num() != BC.GetCompactPoseNumBones()) RebuildMirrorTables(BC);
		if (CompactPoseMirrorBones.Num() == BC.GetCompactPoseNumBones() &&
			ComponentSpaceRefRotations.Num() == BC.GetCompactPoseNumBones())
		{
			FAnimationRuntime::MirrorPose(Output.Pose, EAxis::X, CompactPoseMirrorBones, ComponentSpaceRefRotations);
		}
	}
	if (!Pose.bRefPose && Pose.From.IsValid() && Pose.FromAlpha > 0.001f) BlendFrom(Output, *Pose.From, Pose.FromAlpha);
	if (!Pose.bRefPose && Pose.ShieldGuardAlpha > 0.005f) ApplyShieldGuard(Output, Pose.ShieldGuardAlpha, Pose.bShieldRightArm, Pose.ShieldOutwardDeg);
	if (!Pose.Scales.IsIdentity()) ApplyBodyScales(Output, Pose.Scales);
	return true;
}

// ------------------------------------------------------------------ instance
FCoHBodyPose UCoHBodyAnim::Current() const
{
	FCoHBodyPose P;
	P.A = Playing; P.TimeA = Time;
	P.B = Blend < 1.f ? Previous.Get() : nullptr; P.TimeB = PrevTime;
	P.Alpha = FMath::Clamp(Blend, 0.f, 1.f);
	P.Lean = LeanNow;
	P.Scales = BodyScales;
	P.bMirror = (Seg != INDEX_NONE && bMirrorSegments);
	P.bRefPose = bRefPose;
	P.ShieldGuardAlpha = ShieldGuardAlpha;
	P.bShieldRightArm = bShieldRightArm;
	P.ShieldOutwardDeg = ShieldOutwardDeg;
	if (FromPose.IsValid() && FromTotal > 0.f)
	{
		P.From = FromPose;
		P.FromAlpha = FMath::SmoothStep(0.f, 1.f, FMath::Clamp(FromLeft / FromTotal, 0.f, 1.f));
	}
	if (!P.A && P.B) { P.A = P.B; P.TimeA = P.TimeB; P.B = nullptr; P.Alpha = 1.f; }
	return P;
}

void UCoHBodyAnim::Switch(UAnimSequenceBase* Clip, float StartTime)
{
	if (Clip == Playing && FMath::Abs(StartTime - Time) < 0.05f) return;    // a chain that runs on
	Previous = Playing; PrevTime = Time;
	Playing = Clip; Time = StartTime;
	Blend = Previous && BlendTime > 0.f ? 0.f : 1.f;
}

void UCoHBodyAnim::BlendFromPose(TArray<FTransform>&& MeshLocal, float Seconds)
{
	if (Seconds <= 0.f || MeshLocal.Num() == 0) { FromPose.Reset(); return; }
	FromPose = MakeShared<TArray<FTransform>>(MoveTemp(MeshLocal));
	FromLeft = FromTotal = Seconds;
}

void UCoHBodyAnim::SetBase(UAnimSequenceBase* Clip, bool bInLoop, float InRate)
{
	bFrozen = false;
	bRefPose = false;
	if (Clip == Base && bInLoop == bBaseLoop && Seg == INDEX_NONE && Playing == Clip) { BaseRate = InRate; Rate = InRate; return; }
	Base = Clip; bBaseLoop = bInLoop; BaseRate = InRate;
	if (Seg == INDEX_NONE && !bAutoLocomotion)
	{
		Switch(Clip, 0.f);
		bLoop = bInLoop; Rate = InRate;
	}
}

void UCoHBodyAnim::PlaySegments(const TArray<FCoHAnimSegment>& In, float InRate, bool bInMirror)
{
	bFrozen = false;
	bRefPose = false;
	Segments.Reset();
	for (const FCoHAnimSegment& S : In) if (S.Clip && S.Length() > 0.f) Segments.Add(S);
	if (Segments.Num() == 0) { Seg = INDEX_NONE; bMirrorSegments = false; return; }
	Seg = 0;
	SegRate = FMath::Max(0.05f, InRate);
	bMirrorSegments = bInMirror;
	Switch(Segments[0].Clip, Segments[0].Start);
	bLoop = false; Rate = SegRate;
}

void UCoHBodyAnim::StopSegments()
{
	if (Seg == INDEX_NONE) return;
	Seg = INDEX_NONE;
	bMirrorSegments = false;
	Segments.Reset();
	float R = 1.f;
	UAnimSequenceBase* Next = bAutoLocomotion ? PickLocomotion(R) : Base.Get();
	Switch(Next, 0.f);
	bLoop = bAutoLocomotion || bBaseLoop; Rate = bAutoLocomotion ? R : BaseRate;
}

float UCoHBodyAnim::SegmentsLeft() const
{
	if (Seg == INDEX_NONE || !Segments.IsValidIndex(Seg)) return 0.f;
	const FCoHAnimSegment& S = Segments[Seg];
	const float End = S.Start + S.Length();
	float Left = FMath::Max(0.f, End - Time);
	for (int32 i = Seg + 1; i < Segments.Num(); ++i) Left += Segments[i].Length();
	return Left / SegRate;
}

void UCoHBodyAnim::MarkCombat(float Seconds)
{
	if (const UWorld* W = GetWorld()) CombatUntil = FMath::Max(CombatUntil, W->GetTimeSeconds() + Seconds);
}

UAnimSequenceBase* UCoHBodyAnim::PickLocomotion(float& OutRate) const
{
	OutRate = 1.f;
	const ACharacter* C = Cast<ACharacter>(TryGetPawnOwner());
	const UCharacterMovementComponent* M = C ? C->GetCharacterMovement() : nullptr;
	const UWorld* W = GetWorld();
	const bool bCombat = W && W->GetTimeSeconds() < CombatUntil;
	UAnimSequenceBase* Ready = bCombat && CombatIdle ? CombatIdle.Get() : Idle.Get();
	if (!M || bForceGrounded) return Ready;
	const float Speed = M->Velocity.Size2D();
	if (M->IsFlying()) return Fly ? Fly.Get() : (Speed > 50.f && Run ? Run.Get() : Ready);
	if (M->IsFalling())
	{
		if (M->Velocity.Z > 100.f && JumpUp) return JumpUp;
		return Fall ? Fall.Get() : (JumpUp ? JumpUp.Get() : Ready);
	}
	if (LandLeft > 0.f && Land && Speed < 50.f) return Land;
	if (Speed > 30.f && Run)
	{
		OutRate = FMath::Clamp(Speed / FMath::Max(100.f, RunCycleSpeed), 0.5f, 2.f);
		return Run;
	}
	return Ready;
}

void UCoHBodyAnim::NativeUpdateAnimation(float Dt)
{
	Super::NativeUpdateAnimation(Dt);
	ON_SCOPE_EXIT
	{
		GetProxyOnGameThread<FCoHBodyAnimProxy>().Pose = Current();
	};
	// head lean: hold its target for the move, then ease back to straight
	if (LeanHold > 0.f) LeanHold -= Dt; else LeanTarget = 0.f;
	LeanNow = FMath::FInterpTo(LeanNow, LeanTarget, Dt, 9.f);
	if (FromPose.IsValid() && (FromLeft -= Dt) <= 0.f) { FromPose.Reset(); FromLeft = FromTotal = 0.f; }
	if (bFrozen || bRefPose) return;
	if (Blend < 1.f) { Blend = FMath::Min(1.f, Blend + Dt / FMath::Max(0.01f, BlendTime)); PrevTime += Dt; }
	// landing: a short land move when touching down from a fall (disabled on showcase pedestal)
	if (bForceGrounded)
	{
		bWasFalling = false;
		LandLeft = 0.f;
	}
	else if (const ACharacter* C = Cast<ACharacter>(TryGetPawnOwner()))
	{
		if (const UCharacterMovementComponent* M = C->GetCharacterMovement())
		{
			const bool bFalling = M->IsFalling();
			if (bWasFalling && !bFalling && Land) LandLeft = FMath::Min(Land->GetPlayLength(), 0.35f);
			bWasFalling = bFalling;
		}
	}
	LandLeft = FMath::Max(0.f, LandLeft - Dt);

	if (Seg != INDEX_NONE)
	{
		Time += Dt * SegRate;
		while (Seg != INDEX_NONE)
		{
			const FCoHAnimSegment& S = Segments[Seg];
			const float End = S.Start + S.Length();
			if (Time < End) break;
			const float Over = Time - End;
			if (++Seg >= Segments.Num()) { StopSegments(); return; }
			const FCoHAnimSegment& N = Segments[Seg];
			// the next move of the chain: same clip running on, or a new one
			if (N.Clip == Playing && FMath::Abs(N.Start - End) < 0.05f) Time = N.Start + Over;
			else { Switch(N.Clip, N.Start + Over); }
		}
		return;
	}
	if (bAutoLocomotion)
	{
		float R = 1.f;
		UAnimSequenceBase* Want = PickLocomotion(R);
		if (Want != Playing) Switch(Want, 0.f);
		bLoop = Want != Land && Want != JumpUp;
		Rate = R;
	}
	if (!Playing) return;
	Time += Dt * Rate;
	const float L = Playing->GetPlayLength();
	if (L <= 0.f) { Time = 0.f; return; }
	if (bLoop) Time = FMath::Fmod(Time, L);
	else Time = FMath::Min(Time, L);
}
