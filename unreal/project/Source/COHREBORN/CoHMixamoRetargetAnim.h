// Native UE 5.8 runtime IK Retarget AnimInstance for Mixamo-rigged custom hero bodies.
// Retargets live poses from the parent hidden SKM_Manny_Simple driver (ABP_Unarmed + all 161
// retargeted Mixamo power animations) onto any untouched native Mixamo skeleton via per-body
// RTG_Manny_to_<Body> with zero deformation, PLUS optional runtime Left<->Right pose mirroring!
#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "AnimNodes/AnimNode_RetargetPoseFromMesh.h"
#include "CustomBoneIndexArray.h"
#include "CoHMixamoRetargetAnim.generated.h"

class UIKRetargeter;

struct FCoHMixamoRetargetAnimProxy : public FAnimInstanceProxy
{
	FCoHMixamoRetargetAnimProxy() = default;
	explicit FCoHMixamoRetargetAnimProxy(UAnimInstance* InAnimInstance) : FAnimInstanceProxy(InAnimInstance) {}

	virtual void Initialize(UAnimInstance* InAnimInstance) override;
	virtual void CacheBones() override;
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual void Update(float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	void RebuildMirrorTables(const FBoneContainer& BoneContainer);

	FAnimNode_RetargetPoseFromMesh RetargetNode;
	bool bMirrorPose = false;
	float ShieldGuardAlpha = 0.f;
	bool bShieldRightArm = false;
	float ShieldOutwardDeg = 0.f;

	// Cached Left<->Right mirror bone lookup and ref-pose CS rotations for FAnimationRuntime::MirrorPose
	TArray<FCompactPoseBoneIndex> CompactPoseMirrorBones;
	TCustomBoneIndexArray<FQuat, FCompactPoseBoneIndex> ComponentSpaceRefRotations;
};

UCLASS(Transient, NotBlueprintable)
class COHREBORN_API UCoHMixamoRetargetAnim : public UAnimInstance
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TObjectPtr<UIKRetargeter> RetargeterAsset;

	bool bMirrorActive = false;
	float ShieldGuardAlpha = 0.f;
	bool bShieldRightArm = false;
	float ShieldOutwardDeg = 0.f;

	void SetMirrorActive(bool bInMirror) { bMirrorActive = bInMirror; }
	void SetShieldGuard(float Alpha, bool bRightArm, float OutwardDeg = 0.f)
	{
		ShieldGuardAlpha = FMath::Clamp(Alpha, 0.f, 1.f);
		bShieldRightArm = bRightArm;
		ShieldOutwardDeg = FMath::Clamp(OutwardDeg, 0.f, 38.f);
	}

	virtual void NativeInitializeAnimation() override;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FCoHMixamoRetargetAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }
};
