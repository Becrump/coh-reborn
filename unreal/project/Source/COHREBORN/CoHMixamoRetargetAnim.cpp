#include "CoHMixamoRetargetAnim.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "BoneContainer.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Retargeter/IKRetargeter.h"

void UCoHMixamoRetargetAnim::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	FString MeshName;
	if (const USkeletalMeshComponent* Comp = GetOwningComponent())
	{
		if (const USkeletalMesh* Mesh = Comp->GetSkeletalMeshAsset())
		{
			MeshName = Mesh->GetName();
		}
	}
	if (!MeshName.IsEmpty())
	{
		const FString PerBodyPath = FString::Printf(
			TEXT("/Game/CoH/HeroCreator/Bodies/Retarget/RTG_Manny_to_%s.RTG_Manny_to_%s"),
			*MeshName, *MeshName);
		if (UIKRetargeter* PerBodyRtg = LoadObject<UIKRetargeter>(nullptr, *PerBodyPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			RetargeterAsset = PerBodyRtg;
		}
	}
	if (!RetargeterAsset)
	{
		RetargeterAsset = LoadObject<UIKRetargeter>(
			nullptr, TEXT("/Game/CoH/HeroCreator/Bodies/Retarget/RTG_Manny_to_Mixamo.RTG_Manny_to_Mixamo"));
	}
}

void FCoHMixamoRetargetAnimProxy::Initialize(UAnimInstance* InAnimInstance)
{
	FAnimInstanceProxy::Initialize(InAnimInstance);
	RetargetNode.RetargetFrom = ERetargetSourceMode::ParentSkeletalMeshComponent;
	RetargetNode.bSuppressWarnings = false;
	if (const UCoHMixamoRetargetAnim* Inst = Cast<UCoHMixamoRetargetAnim>(InAnimInstance))
	{
		RetargetNode.IKRetargeterAsset = Inst->RetargeterAsset;
		bMirrorPose = Inst->bMirrorActive;
	}
	FAnimationInitializeContext InitCtx(this);
	RetargetNode.Initialize_AnyThread(InitCtx);
}

void FCoHMixamoRetargetAnimProxy::RebuildMirrorTables(const FBoneContainer& BoneContainer)
{
	const int32 NumBones = BoneContainer.GetCompactPoseNumBones();
	CompactPoseMirrorBones.Reset(NumBones);
	ComponentSpaceRefRotations.Reset();
	if (NumBones <= 0 || !BoneContainer.IsValid())
	{
		return;
	}

	const FReferenceSkeleton& RefSkel = BoneContainer.GetReferenceSkeleton();
	CompactPoseMirrorBones.SetNumUninitialized(NumBones);
	for (int32 i = 0; i < NumBones; ++i)
	{
		const FCompactPoseBoneIndex CPIdx(i);
		CompactPoseMirrorBones[i] = CPIdx; // center bones self-mirror across EAxis::X

		const int32 MeshBoneIdx = BoneContainer.MakeMeshPoseIndex(CPIdx).GetInt();
		if (!RefSkel.IsValidIndex(MeshBoneIdx))
		{
			continue;
		}
		const FString Name = RefSkel.GetBoneName(MeshBoneIdx).ToString();
		FString Mirrored;
		if (Name.Contains(TEXT("Left"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.Replace(TEXT("Left"), TEXT("Right"), ESearchCase::CaseSensitive);
		}
		else if (Name.Contains(TEXT("Right"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.Replace(TEXT("Right"), TEXT("Left"), ESearchCase::CaseSensitive);
		}
		else if (Name.EndsWith(TEXT("_l"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.LeftChop(2) + TEXT("_r");
		}
		else if (Name.EndsWith(TEXT("_r"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.LeftChop(2) + TEXT("_l");
		}
		else if (Name.EndsWith(TEXT("_L"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.LeftChop(2) + TEXT("_R");
		}
		else if (Name.EndsWith(TEXT("_R"), ESearchCase::CaseSensitive))
		{
			Mirrored = Name.LeftChop(2) + TEXT("_L");
		}

		if (!Mirrored.IsEmpty())
		{
			const int32 MirrorMeshIdx = RefSkel.FindBoneIndex(FName(*Mirrored));
			if (MirrorMeshIdx != INDEX_NONE)
			{
				const FCompactPoseBoneIndex MirrorCPIdx =
					BoneContainer.MakeCompactPoseIndex(FMeshPoseBoneIndex(MirrorMeshIdx));
				if (MirrorCPIdx.IsValid())
				{
					CompactPoseMirrorBones[i] = MirrorCPIdx;
				}
			}
		}
	}

	ComponentSpaceRefRotations.SetNumUninitialized(NumBones);
	if (BoneContainer.GetRefPoseArray().Num() > 0)
	{
		ComponentSpaceRefRotations[FCompactPoseBoneIndex(0)] =
			BoneContainer.GetRefPoseTransform(FCompactPoseBoneIndex(0)).GetRotation();
		for (FCompactPoseBoneIndex BoneIndex(1); BoneIndex < NumBones; ++BoneIndex)
		{
			const FCompactPoseBoneIndex ParentIdx = BoneContainer.GetParentBoneIndex(BoneIndex);
			ComponentSpaceRefRotations[BoneIndex] =
				ComponentSpaceRefRotations[ParentIdx] * BoneContainer.GetRefPoseTransform(BoneIndex).GetRotation();
		}
	}
}

void FCoHMixamoRetargetAnimProxy::CacheBones()
{
	FAnimInstanceProxy::CacheBones();
	FAnimationCacheBonesContext CacheCtx(this);
	RetargetNode.CacheBones_AnyThread(CacheCtx);
	RebuildMirrorTables(GetRequiredBones());
}

void FCoHMixamoRetargetAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	if (const UCoHMixamoRetargetAnim* Inst = Cast<UCoHMixamoRetargetAnim>(InAnimInstance))
	{
		if (Inst->RetargeterAsset && RetargetNode.IKRetargeterAsset != Inst->RetargeterAsset)
		{
			RetargetNode.IKRetargeterAsset = Inst->RetargeterAsset;
		}
		bMirrorPose = Inst->bMirrorActive;
		ShieldGuardAlpha = Inst->ShieldGuardAlpha;
		bShieldRightArm = Inst->bShieldRightArm;
		ShieldOutwardDeg = Inst->ShieldOutwardDeg;
	}
	RetargetNode.PreUpdate(InAnimInstance);
}

void FCoHMixamoRetargetAnimProxy::Update(float DeltaSeconds)
{
	FAnimInstanceProxy::Update(DeltaSeconds);
	FAnimationUpdateContext UpdateCtx(this, DeltaSeconds);
	RetargetNode.Update_AnyThread(UpdateCtx);
}

bool FCoHMixamoRetargetAnimProxy::Evaluate(FPoseContext& Output)
{
	if (!RetargetNode.IKRetargeterAsset)
	{
		Output.ResetToRefPose();
		return true;
	}
	RetargetNode.Evaluate_AnyThread(Output);
	if (bMirrorPose)
	{
		const FBoneContainer& BoneContainer = Output.Pose.GetBoneContainer();
		if (CompactPoseMirrorBones.Num() != BoneContainer.GetCompactPoseNumBones())
		{
			RebuildMirrorTables(BoneContainer);
		}
		if (CompactPoseMirrorBones.Num() == BoneContainer.GetCompactPoseNumBones() &&
			ComponentSpaceRefRotations.Num() == BoneContainer.GetCompactPoseNumBones())
		{
			FAnimationRuntime::MirrorPose(Output.Pose, EAxis::X, CompactPoseMirrorBones, ComponentSpaceRefRotations);
		}
	}
	if (ShieldGuardAlpha > 0.005f)
	{
		const FBoneContainer& BC = Output.Pose.GetBoneContainer();
		const FReferenceSkeleton& Ref = BC.GetReferenceSkeleton();
		const float Side = bShieldRightArm ? 1.f : -1.f;
		auto GuardMixBone = [&](std::initializer_list<const TCHAR*> Names, const FRotator& TargetDelta)
		{
			for (const TCHAR* N : Names)
			{
				const int32 MeshIdx = Ref.FindBoneIndex(N);
				if (MeshIdx == INDEX_NONE) continue;
				const FCompactPoseBoneIndex Idx = BC.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
				if (!Idx.IsValid()) continue;
				const FQuat RefQ = BC.GetRefPoseTransform(Idx).GetRotation();
				const FQuat TargetQ = (RefQ * TargetDelta.Quaternion()).GetNormalized();
				const FQuat CurQ = Output.Pose[Idx].GetRotation();
				Output.Pose[Idx].SetRotation(FQuat::Slerp(CurQ, TargetQ, ShieldGuardAlpha).GetNormalized());
				break;
			}
		};
		// Mixamo T-pose reference: lower arm slightly to natural shield-guard height & abduct outward by OutwardDeg
		if (bShieldRightArm)
		{
			GuardMixBone({ TEXT("RightArm"), TEXT("mixamorig:RightArm"), TEXT("upperarm_r") },
				FRotator(18.f, -20.f - ShieldOutwardDeg, 46.f - ShieldOutwardDeg * 0.65f));
			GuardMixBone({ TEXT("RightForeArm"), TEXT("mixamorig:RightForeArm"), TEXT("lowerarm_r") },
				FRotator(0.f, -38.f, 8.f));
		}
		else
		{
			GuardMixBone({ TEXT("LeftArm"), TEXT("mixamorig:LeftArm"), TEXT("upperarm_l") },
				FRotator(18.f, 20.f + ShieldOutwardDeg, -46.f + ShieldOutwardDeg * 0.65f));
			GuardMixBone({ TEXT("LeftForeArm"), TEXT("mixamorig:LeftForeArm"), TEXT("lowerarm_l") },
				FRotator(0.f, 38.f, -8.f));
		}
	}
	return true;
}
