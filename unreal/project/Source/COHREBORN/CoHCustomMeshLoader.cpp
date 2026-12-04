#include "CoHCustomMeshLoader.h"

#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Character.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if WITH_EDITOR
#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#endif

namespace
{
	TMap<FString, TSharedPtr<FCoHCustomMeshData>> GCustomMeshCache;
	FVector GStageWindAccel = FVector::ZeroVector;
	float GStageWindTurbulence = 0.f;

	/** Convert glTF right-handed Y-up (meters) -> UE left-handed Z-up (cm, facing +Y). */
	FORCEINLINE FVector GltfPosToUE(float X, float Y, float Z)
	{
		return FVector(X, -Z, Y);
	}

	FORCEINLINE FVector GltfDirToUE(float X, float Y, float Z)
	{
		return FVector(X, -Z, Y);
	}
} // namespace

// =================================================================== live cloth component
UCoHRuntimeClothComponent::UCoHRuntimeClothComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	bUseAsyncCooking = false;
}

void UCoHRuntimeClothComponent::SetStageWind(const FVector& InWindAccel, float InTurbulence)
{
	GStageWindAccel = InWindAccel;
	GStageWindTurbulence = FMath::Max(0.f, InTurbulence);
}

FVector UCoHRuntimeClothComponent::GetStageWind(float& OutTurbulence)
{
	OutTurbulence = GStageWindTurbulence;
	return GStageWindAccel;
}

void UCoHRuntimeClothComponent::InitFromCustomMesh(const TSharedPtr<FCoHCustomMeshData>& InData, bool bInSimulateCloth, float InStiffness, float InPinTopFraction)
{
	SourceData = InData;
	bClothEnabled = bInSimulateCloth;
	Stiffness = FMath::Clamp(InStiffness, 0.1f, 0.95f);
	PinTopFraction = FMath::Clamp(InPinTopFraction, 0.05f, 0.60f);
	bSimInitialized = false;
	SimTime = 0.f;

	if (!SourceData.IsValid() || !SourceData->bValid || SourceData->Vertices.Num() == 0 || SourceData->Triangles.Num() == 0)
	{
		ClearAllMeshSections();
		SetComponentTickEnabled(false);
		return;
	}

	LocalVerts = SourceData->Vertices;
	LocalNormals = SourceData->Normals;
	DummyColors.Reset();
	DummyTangents.Reset();

	CreateMeshSection_LinearColor(
		0,
		LocalVerts,
		SourceData->Triangles,
		LocalNormals,
		SourceData->UVs,
		DummyColors,
		DummyTangents,
		false);

	if (bClothEnabled)
	{
		BuildClothState();
		SetComponentTickEnabled(true);
	}
	else
	{
		SetComponentTickEnabled(false);
	}
}

void UCoHRuntimeClothComponent::BuildClothState()
{
	if (!SourceData.IsValid()) return;
	const int32 NumV = SourceData->Vertices.Num();
	const float MinZ = SourceData->BoundsMin.Z;
	const float MaxZ = SourceData->BoundsMax.Z;
	const float Height = FMath::Max(1.f, MaxZ - MinZ);

	PinWeights.SetNum(NumV);
	const float PinEnd = PinTopFraction;
	const float BlendEnd = FMath::Min(0.85f, PinEnd + 0.22f);
	for (int32 i = 0; i < NumV; ++i)
	{
		// Top PinTopFraction pinned tightly to attach bone (0.14 = standard cape collar, 0.36 = hooded cape hood+shoulders!)
		const float FromTop = (MaxZ - SourceData->Vertices[i].Z) / Height;
		if (FromTop <= PinEnd)
			PinWeights[i] = 1.f;
		else if (FromTop >= BlendEnd)
			PinWeights[i] = 0.f;
		else
		{
			const float T = (FromTop - PinEnd) / FMath::Max(0.01f, BlendEnd - PinEnd);
			PinWeights[i] = 1.f - (T * T * (3.f - 2.f * T));
		}
	}

	// Full per-vertex XPBD/Verlet solver for <= 5500 verts (all 5 flowing quad capes & medium cloth meshes).
	// Real 8x10 XPBD Proxy-Cage solver for dense > 5500 vert Tripo capes (replaces fake sine waves + adds full-body collision!).
	bUseVerlet = (NumV <= 5500);
	Edges.Reset();
	ProxyRestLocal.Reset();
	ProxyWorldPos.Reset();
	ProxyPrevWorldPos.Reset();
	ProxyPinWeights.Reset();
	ProxyEdges.Reset();

	if (bUseVerlet)
	{
		TSet<uint64> Seen;
		const TArray<int32>& Tris = SourceData->Triangles;
		const TArray<FVector>& V = SourceData->Vertices;
		Seen.Reserve(Tris.Num());
		Edges.Reserve(Tris.Num());
		auto AddEdge = [&](int32 A, int32 B)
		{
			if (A == B || !V.IsValidIndex(A) || !V.IsValidIndex(B)) return;
			const int32 Lo = FMath::Min(A, B);
			const int32 Hi = FMath::Max(A, B);
			const uint64 Key = (static_cast<uint64>(Lo) << 32) | static_cast<uint64>(Hi);
			if (Seen.Contains(Key)) return;
			Seen.Add(Key);
			const float Len = FVector::Dist(V[Lo], V[Hi]);
			if (Len > 0.01f) Edges.Add({ Lo, Hi, Len });
		};
		for (int32 t = 0; t + 2 < Tris.Num(); t += 3)
		{
			AddEdge(Tris[t], Tris[t + 1]);
			AddEdge(Tris[t + 1], Tris[t + 2]);
			AddEdge(Tris[t + 2], Tris[t]);
		}
		WorldPos.SetNum(NumV);
		PrevWorldPos.SetNum(NumV);
	}
	else
	{
		// Build an 8x10 real physics proxy cloth sheet spanning the dense cape's X/Z footprint
		const FVector BMin = SourceData->BoundsMin;
		const FVector BMax = SourceData->BoundsMax;
		const float MidY = 0.5f * (BMin.Y + BMax.Y);
		const int32 TotalP = ProxyNX * ProxyNZ;
		ProxyRestLocal.SetNum(TotalP);
		ProxyWorldPos.SetNum(TotalP);
		ProxyPrevWorldPos.SetNum(TotalP);
		ProxyPinWeights.SetNum(TotalP);
		for (int32 iz = 0; iz < ProxyNZ; ++iz)
		{
			const float VFrac = (float)iz / (float)(ProxyNZ - 1); // 0 = top, 1 = bottom
			const float Z = FMath::Lerp(BMax.Z, BMin.Z, VFrac);
			float Pin = 0.f;
			if (VFrac <= PinEnd) Pin = 1.f;
			else if (VFrac < BlendEnd)
			{
				const float T = (VFrac - PinEnd) / FMath::Max(0.01f, BlendEnd - PinEnd);
				Pin = 1.f - (T * T * (3.f - 2.f * T));
			}
			for (int32 ix = 0; ix < ProxyNX; ++ix)
			{
				const float UFrac = (float)ix / (float)(ProxyNX - 1);
				const float X = FMath::Lerp(BMin.X, BMax.X, UFrac);
				const int32 Idx = iz * ProxyNX + ix;
				ProxyRestLocal[Idx] = FVector(X, MidY, Z);
				ProxyPinWeights[Idx] = Pin;
			}
		}
		auto AddPE = [&](int32 A, int32 B)
		{
			const float L = FVector::Dist(ProxyRestLocal[A], ProxyRestLocal[B]);
			if (L > 0.01f) ProxyEdges.Add({ A, B, L });
		};
		for (int32 iz = 0; iz < ProxyNZ; ++iz)
		{
			for (int32 ix = 0; ix < ProxyNX; ++ix)
			{
				const int32 C = iz * ProxyNX + ix;
				if (ix + 1 < ProxyNX) AddPE(C, C + 1);
				if (iz + 1 < ProxyNZ) AddPE(C, C + ProxyNX);
				if (ix + 1 < ProxyNX && iz + 1 < ProxyNZ) { AddPE(C, C + ProxyNX + 1); AddPE(C + 1, C + ProxyNX); }
				if (ix + 2 < ProxyNX) AddPE(C, C + 2);
				if (iz + 2 < ProxyNZ) AddPE(C, C + ProxyNX * 2);
			}
		}
	}
	bSimInitialized = false;
}

void UCoHRuntimeClothComponent::GatherBodyCapsules(TArray<FBodyCapsule>& OutCapsules, FVector& OutBackDir, FVector& OutChestPlanePt) const
{
	OutCapsules.Reset();
	const AActor* Owner = GetOwner();
	if (!Owner) return;

	// Default back direction (-Forward in actor space)
	const FVector ActorFwd = Owner->GetActorForwardVector();
	OutBackDir = -ActorFwd;
	OutChestPlanePt = Owner->GetActorLocation();

	const USkeletalMeshComponent* Skel = Cast<USkeletalMeshComponent>(GetAttachParent());
	if (!Skel)
	{
		if (const ACharacter* Char = Cast<ACharacter>(Owner))
			Skel = Char->GetMesh();
	}

	auto FindBoneWorld = [&](std::initializer_list<const TCHAR*> Names, FVector& OutPos) -> bool
	{
		if (!Skel) return false;
		for (const TCHAR* N : Names)
		{
			const int32 Idx = Skel->GetBoneIndex(FName(N));
			if (Idx != INDEX_NONE)
			{
				OutPos = Skel->GetBoneLocation(FName(N), EBoneSpaces::WorldSpace);
				return true;
			}
		}
		return false;
	};

	const float ScaleEst = Skel ? FMath::Clamp(Skel->GetComponentScale().GetAbsMax(), 0.7f, 1.8f) : 1.f;
	FVector PelvisW, ChestW, NeckW, LShldW, RShldW, LElbowW, RElbowW, LHandW, RHandW, LThighW, RThighW, LKneeW, RKneeW, LFootW, RFootW;

	const bool bPelvis = FindBoneWorld({ TEXT("PELVIS"), TEXT("Hips"), TEXT("mixamorig:Hips"), TEXT("pelvis") }, PelvisW);
	const bool bChest  = FindBoneWorld({ TEXT("CHEST"), TEXT("Spine2"), TEXT("Spine1"), TEXT("mixamorig:Spine2"), TEXT("spine_03"), TEXT("spine_02") }, ChestW);
	const bool bNeck   = FindBoneWorld({ TEXT("NECK"), TEXT("Neck"), TEXT("mixamorig:Neck"), TEXT("neck_01") }, NeckW);
	const bool bLUarm  = FindBoneWorld({ TEXT("UARML"), TEXT("LeftArm"), TEXT("mixamorig:LeftArm"), TEXT("upperarm_l") }, LShldW);
	const bool bRUarm  = FindBoneWorld({ TEXT("UARMR"), TEXT("RightArm"), TEXT("mixamorig:RightArm"), TEXT("upperarm_r") }, RShldW);
	const bool bLLarm  = FindBoneWorld({ TEXT("LARML"), TEXT("LeftForeArm"), TEXT("mixamorig:LeftForeArm"), TEXT("lowerarm_l") }, LElbowW);
	const bool bRLarm  = FindBoneWorld({ TEXT("LARMR"), TEXT("RightForeArm"), TEXT("mixamorig:RightForeArm"), TEXT("lowerarm_r") }, RElbowW);
	const bool bLHand  = FindBoneWorld({ TEXT("LWRIST"), TEXT("LeftHand"), TEXT("mixamorig:LeftHand"), TEXT("hand_l") }, LHandW);
	const bool bRHand  = FindBoneWorld({ TEXT("RWRIST"), TEXT("RightHand"), TEXT("mixamorig:RightHand"), TEXT("hand_r") }, RHandW);
	const bool bLThigh = FindBoneWorld({ TEXT("ULEGL"), TEXT("LeftUpLeg"), TEXT("mixamorig:LeftUpLeg"), TEXT("thigh_l") }, LThighW);
	const bool bRThigh = FindBoneWorld({ TEXT("ULEGR"), TEXT("RightUpLeg"), TEXT("mixamorig:RightUpLeg"), TEXT("thigh_r") }, RThighW);
	const bool bLKnee  = FindBoneWorld({ TEXT("LLEGL"), TEXT("LeftLeg"), TEXT("mixamorig:LeftLeg"), TEXT("calf_l") }, LKneeW);
	const bool bRKnee  = FindBoneWorld({ TEXT("LLEGR"), TEXT("RightLeg"), TEXT("mixamorig:RightLeg"), TEXT("calf_r") }, RKneeW);
	const bool bLFoot  = FindBoneWorld({ TEXT("FOOTL"), TEXT("LeftFoot"), TEXT("mixamorig:LeftFoot"), TEXT("foot_l") }, LFootW);
	const bool bRFoot  = FindBoneWorld({ TEXT("FOOTR"), TEXT("RightFoot"), TEXT("mixamorig:RightFoot"), TEXT("foot_r") }, RFootW);

	if (bChest && bPelvis)
	{
		// Derive true back direction from shoulder line x spine up so it follows hero twist accurately!
		if (bLUarm && bRUarm)
		{
			const FVector RVec = (RShldW - LShldW).GetSafeNormal();
			const FVector UpVec = (ChestW - PelvisW).GetSafeNormal();
			const FVector Fwd = FVector::CrossProduct(UpVec, RVec).GetSafeNormal();
			if (!Fwd.IsNearlyZero())
			{
				// Pick sign matching ActorFwd
				const FVector TrueFwd = (FVector::DotProduct(Fwd, ActorFwd) >= 0.f) ? Fwd : -Fwd;
				OutBackDir = -TrueFwd;
			}
		}
		OutChestPlanePt = ChestW + OutBackDir * (10.5f * ScaleEst);

		// 1. Upper torso & ribs capsule (pushes cape smoothly behind back & shoulders)
		OutCapsules.Add({ PelvisW + FVector(0.f, 0.f, 8.f * ScaleEst), (bNeck ? NeckW : ChestW + FVector(0.f, 0.f, 18.f * ScaleEst)), 19.5f * ScaleEst, true });
		// 2. Pelvis & glutes capsule
		OutCapsules.Add({ PelvisW - FVector(0.f, 0.f, 10.f * ScaleEst), PelvisW + FVector(0.f, 0.f, 12.f * ScaleEst), 18.5f * ScaleEst, true });
		// 3-4. Shoulders & Upper Arms (pushes front-draping cloak panels cleanly BACK behind lifted arms!)
		if (bLUarm && bLLarm) OutCapsules.Add({ LShldW, LElbowW, 10.5f * ScaleEst, true });
		if (bRUarm && bRLarm) OutCapsules.Add({ RShldW, RElbowW, 10.5f * ScaleEst, true });
		// 5-6. Forearms
		if (bLLarm && bLHand) OutCapsules.Add({ LElbowW, LHandW, 7.8f * ScaleEst, true });
		if (bRLarm && bRHand) OutCapsules.Add({ RElbowW, RHandW, 7.8f * ScaleEst, true });
		// 7-8. Thighs (parts cape cleanly around sprinting / kicking legs!)
		if (bLThigh && bLKnee) OutCapsules.Add({ LThighW, LKneeW, 11.8f * ScaleEst, true });
		if (bRThigh && bRKnee) OutCapsules.Add({ RThighW, RKneeW, 11.8f * ScaleEst, true });
		// 9-10. Calves
		if (bLKnee && bLFoot) OutCapsules.Add({ LKneeW, LFootW, 8.5f * ScaleEst, true });
		if (bRKnee && bRFoot) OutCapsules.Add({ RKneeW, RFootW, 8.5f * ScaleEst, true });
	}
	else
	{
		// Fallback single torso capsule if skeleton bones weren't available
		const FVector Loc = Owner->GetActorLocation();
		OutChestPlanePt = Loc + OutBackDir * 9.f;
		OutCapsules.Add({ Loc + FVector(0.f, 0.f, -72.f), Loc + FVector(0.f, 0.f, 56.f), 22.f, true });
	}
}

void UCoHRuntimeClothComponent::ResolveBodyCollisions(
	FVector& InOutPosW, float PinWeight,
	const TArray<FBodyCapsule>& Capsules,
	const FVector& BackDir, const FVector& ChestPlanePt) const
{
	if (PinWeight >= 0.92f) return;

	// First push out of every bone capsule (torso, shoulders, arms, thighs, calves).
	// When a vertex penetrates an arm or torso from the front, bias the escape vector slightly toward BackDir
	// so cloak panels slide BACK behind lifted arms/shoulders instead of wrapping in front of the chest!
	for (const FBodyCapsule& Cap : Capsules)
	{
		const FVector Closest = FMath::ClosestPointOnSegment(InOutPosW, Cap.A, Cap.B);
		FVector Out = InOutPosW - Closest;
		const float Dist = Out.Size();
		if (Dist < Cap.Radius)
		{
			FVector Dir = (Dist > 0.01f) ? (Out / Dist) : BackDir;
			if (Cap.bPushBehindBack && FVector::DotProduct(Dir, BackDir) < 0.15f)
			{
				Dir = (Dir + BackDir * 0.85f).GetSafeNormal();
			}
			InOutPosW = Closest + Dir * Cap.Radius;
		}
	}

	// Soft torso backstop for free-hanging cape body (Pin < 0.55): keep cape trailing behind back plane!
	if (PinWeight < 0.55f)
	{
		const float BackDepth = FVector::DotProduct(InOutPosW - ChestPlanePt, BackDir);
		if (BackDepth < 0.f)
		{
			const float PushWeight = 1.f - (PinWeight / 0.55f);
			InOutPosW += BackDir * (-BackDepth * PushWeight * 0.85f);
		}
	}
}

void UCoHRuntimeClothComponent::RecomputeSmoothNormals()
{
	if (!SourceData.IsValid()) return;
	const int32 NumV = LocalVerts.Num();
	if (LocalNormals.Num() != NumV) LocalNormals.SetNum(NumV);
	for (int32 i = 0; i < NumV; ++i) LocalNormals[i] = FVector::ZeroVector;

	const TArray<int32>& Tris = SourceData->Triangles;
	for (int32 t = 0; t + 2 < Tris.Num(); t += 3)
	{
		const int32 i0 = Tris[t], i1 = Tris[t + 1], i2 = Tris[t + 2];
		if (!LocalVerts.IsValidIndex(i0) || !LocalVerts.IsValidIndex(i1) || !LocalVerts.IsValidIndex(i2)) continue;
		const FVector N = FVector::CrossProduct(LocalVerts[i2] - LocalVerts[i0], LocalVerts[i1] - LocalVerts[i0]);
		LocalNormals[i0] += N;
		LocalNormals[i1] += N;
		LocalNormals[i2] += N;
	}
	for (int32 i = 0; i < NumV; ++i)
	{
		LocalNormals[i] = LocalNormals[i].IsNearlyZero() ? SourceData->Normals[i] : LocalNormals[i].GetSafeNormal();
	}
}

void UCoHRuntimeClothComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bClothEnabled || !SourceData.IsValid() || !SourceData->bValid) return;
	const float Dt = FMath::Clamp(DeltaTime, 0.001f, 0.033f);
	SimTime += Dt;
	if (bUseVerlet) StepVerletCloth(Dt);
	else StepProxyCageCloth(Dt);
}

void UCoHRuntimeClothComponent::StepVerletCloth(float Dt)
{
	const FTransform CompXform = GetComponentTransform();
	const FTransform InvXform = CompXform.Inverse();
	const float ScaleMag = FMath::Max(0.1f, CompXform.GetScale3D().GetAbsMax());
	const TArray<FVector>& RestVerts = SourceData->Vertices;
	const int32 NumV = RestVerts.Num();

	if (!bSimInitialized)
	{
		for (int32 i = 0; i < NumV; ++i)
		{
			WorldPos[i] = CompXform.TransformPosition(RestVerts[i]);
			PrevWorldPos[i] = WorldPos[i];
		}
		PrevCompLoc = CompXform.GetLocation();
		SmoothedVel = FVector::ZeroVector;
		bSimInitialized = true;
	}

	// Track real hero world velocity so running / flying creates heroic aerodynamic air drag!
	const FVector CurLoc = CompXform.GetLocation();
	const FVector RawVel = (CurLoc - PrevCompLoc) / FMath::Max(0.001f, Dt);
	SmoothedVel = FMath::VInterpTo(SmoothedVel, RawVel.GetClampedToMaxSize(1800.f), Dt, 8.f);
	PrevCompLoc = CurLoc;

	float Turb = 0.f;
	const FVector StageWind = GetStageWind(Turb);
	// Real gravity (-920 cm/s^2) + aerodynamic air drag opposite hero movement!
	const FVector Gravity(0.f, 0.f, -920.f);
	const FVector AirFlow = StageWind - SmoothedVel * 2.15f;
	const float Damping = FMath::Lerp(0.982f, 0.945f, Stiffness);
	// Very subtle drape memory (0.003..0.022) instead of stiff cardboard pull!
	const float RestPull = FMath::Lerp(0.003f, 0.022f, Stiffness);

	TArray<FBodyCapsule> Capsules;
	FVector BackDir, ChestPlanePt;
	GatherBodyCapsules(Capsules, BackDir, ChestPlanePt);

	// 2 substeps for rock-solid high-flow superhero cloth without stretching or jitter
	constexpr int32 SubSteps = 2;
	const float SubDt = Dt / (float)SubSteps;
	const float SubDt2 = SubDt * SubDt;
	const float EdgeStiff = FMath::Lerp(0.65f, 0.92f, Stiffness);

	for (int32 Sub = 0; Sub < SubSteps; ++Sub)
	{
		for (int32 i = 0; i < NumV; ++i)
		{
			const FVector TargetW = CompXform.TransformPosition(RestVerts[i]);
			const float Pin = PinWeights[i];
			if (Pin >= 0.999f)
			{
				WorldPos[i] = TargetW;
				PrevWorldPos[i] = TargetW;
				continue;
			}
			const FVector Cur = WorldPos[i];
			if (FVector::DistSquared(Cur, TargetW) > 160000.f)
			{
				WorldPos[i] = TargetW;
				PrevWorldPos[i] = TargetW;
				continue;
			}
			const FVector Vel = (Cur - PrevWorldPos[i]) * Damping;
			PrevWorldPos[i] = Cur;

			// Organic spatially varying gust + gentle ambient breeze behind hero
			const float Phase = SimTime * 3.4f + RestVerts[i].Z * 0.08f + RestVerts[i].X * 0.12f;
			const float Gust = 1.f + 0.35f * FMath::Sin(Phase) + 0.18f * FMath::Cos(Phase * 1.67f);
			const FVector AmbientBreeze = BackDir * (45.f + 35.f * FMath::Sin(Phase * 0.7f));
			const FVector Accel = Gravity + AirFlow * Gust + AmbientBreeze + FVector(0.f, FMath::Sin(Phase * 1.2f) * (Turb * 90.f + 20.f), 0.f);

			FVector Next = Cur + Vel + Accel * SubDt2;
			if (Pin > 0.001f || RestPull > 0.001f)
			{
				Next = FMath::Lerp(Next, TargetW, FMath::Max(Pin * 0.65f, RestPull));
			}
			WorldPos[i] = Next;
		}

		// 3 distance constraint relaxation passes per substep (= 6 total passes/frame -> zero rubbery stretch!)
		for (int32 Iter = 0; Iter < 3; ++Iter)
		{
			for (const FClothEdge& E : Edges)
			{
				const float W0 = 1.f - PinWeights[E.A];
				const float W1 = 1.f - PinWeights[E.B];
				const float WSum = W0 + W1;
				if (WSum <= 0.001f) continue;

				const FVector Delta = WorldPos[E.B] - WorldPos[E.A];
				const float Dist = Delta.Size();
				if (Dist < 0.001f) continue;
				const float TargetLen = E.RestLen * ScaleMag;
				const FVector Corr = Delta * ((Dist - TargetLen) / Dist) * EdgeStiff;
				WorldPos[E.A] += Corr * (W0 / WSum);
				WorldPos[E.B] -= Corr * (W1 / WSum);
			}
		}

		// Full-body 10-capsule + backstop collision resolution!
		for (int32 i = 0; i < NumV; ++i)
		{
			ResolveBodyCollisions(WorldPos[i], PinWeights[i], Capsules, BackDir, ChestPlanePt);
		}
	}

	for (int32 i = 0; i < NumV; ++i)
	{
		LocalVerts[i] = InvXform.TransformPosition(WorldPos[i]);
	}
	RecomputeSmoothNormals();
	UpdateMeshSection_LinearColor(0, LocalVerts, LocalNormals, SourceData->UVs, DummyColors, DummyTangents);
}

void UCoHRuntimeClothComponent::StepProxyCageCloth(float Dt)
{
	// Real 8x10 XPBD cloth proxy sheet with full-body 10-capsule collision driving dense >5500 vert Tripo capes!
	const FTransform CompXform = GetComponentTransform();
	const FTransform InvXform = CompXform.Inverse();
	const float ScaleMag = FMath::Max(0.1f, CompXform.GetScale3D().GetAbsMax());
	const int32 TotalP = ProxyRestLocal.Num();
	if (TotalP != ProxyNX * ProxyNZ) return;

	if (!bSimInitialized)
	{
		for (int32 i = 0; i < TotalP; ++i)
		{
			ProxyWorldPos[i] = CompXform.TransformPosition(ProxyRestLocal[i]);
			ProxyPrevWorldPos[i] = ProxyWorldPos[i];
		}
		PrevCompLoc = CompXform.GetLocation();
		SmoothedVel = FVector::ZeroVector;
		bSimInitialized = true;
	}

	const FVector CurLoc = CompXform.GetLocation();
	const FVector RawVel = (CurLoc - PrevCompLoc) / FMath::Max(0.001f, Dt);
	SmoothedVel = FMath::VInterpTo(SmoothedVel, RawVel.GetClampedToMaxSize(1800.f), Dt, 8.f);
	PrevCompLoc = CurLoc;

	float Turb = 0.f;
	const FVector StageWind = GetStageWind(Turb);
	const FVector Gravity(0.f, 0.f, -880.f);
	const FVector AirFlow = StageWind - SmoothedVel * 2.0f;
	const float Damping = FMath::Lerp(0.975f, 0.93f, Stiffness);
	const float RestPull = FMath::Lerp(0.015f, 0.055f, Stiffness);

	TArray<FBodyCapsule> Capsules;
	FVector BackDir, ChestPlanePt;
	GatherBodyCapsules(Capsules, BackDir, ChestPlanePt);

	const float Dt2 = Dt * Dt;
	for (int32 i = 0; i < TotalP; ++i)
	{
		const FVector TargetW = CompXform.TransformPosition(ProxyRestLocal[i]);
		const float Pin = ProxyPinWeights[i];
		if (Pin >= 0.999f)
		{
			ProxyWorldPos[i] = TargetW;
			ProxyPrevWorldPos[i] = TargetW;
			continue;
		}
		const FVector Cur = ProxyWorldPos[i];
		if (FVector::DistSquared(Cur, TargetW) > 160000.f)
		{
			ProxyWorldPos[i] = TargetW;
			ProxyPrevWorldPos[i] = TargetW;
			continue;
		}
		const FVector Vel = (Cur - ProxyPrevWorldPos[i]) * Damping;
		ProxyPrevWorldPos[i] = Cur;

		const float Phase = SimTime * 3.5f + ProxyRestLocal[i].Z * 0.09f + ProxyRestLocal[i].X * 0.13f;
		const float Gust = 1.f + 0.35f * FMath::Sin(Phase);
		const FVector Accel = Gravity + AirFlow * Gust + BackDir * 60.f;
		FVector Next = Cur + Vel + Accel * Dt2;
		Next = FMath::Lerp(Next, TargetW, FMath::Max(Pin * 0.7f, RestPull));
		ProxyWorldPos[i] = Next;
	}

	const float EdgeStiff = FMath::Lerp(0.60f, 0.88f, Stiffness);
	for (int32 Iter = 0; Iter < 5; ++Iter)
	{
		for (const FClothEdge& E : ProxyEdges)
		{
			const float W0 = 1.f - ProxyPinWeights[E.A];
			const float W1 = 1.f - ProxyPinWeights[E.B];
			const float WSum = W0 + W1;
			if (WSum <= 0.001f) continue;
			const FVector Delta = ProxyWorldPos[E.B] - ProxyWorldPos[E.A];
			const float Dist = Delta.Size();
			if (Dist < 0.001f) continue;
			const float TargetLen = E.RestLen * ScaleMag;
			const FVector Corr = Delta * ((Dist - TargetLen) / Dist) * EdgeStiff;
			ProxyWorldPos[E.A] += Corr * (W0 / WSum);
			ProxyWorldPos[E.B] -= Corr * (W1 / WSum);
		}
	}

	TArray<FVector> ProxyDispLocal;
	ProxyDispLocal.SetNum(TotalP);
	for (int32 i = 0; i < TotalP; ++i)
	{
		ResolveBodyCollisions(ProxyWorldPos[i], ProxyPinWeights[i], Capsules, BackDir, ChestPlanePt);
		ProxyDispLocal[i] = InvXform.TransformPosition(ProxyWorldPos[i]) - ProxyRestLocal[i];
	}

	// Bilinearly skin all dense cape vertices from the 8x10 proxy cloth sheet + enforce per-vertex arm/torso pushout!
	const FVector BMin = SourceData->BoundsMin;
	const FVector BMax = SourceData->BoundsMax;
	const float InvSpanX = 1.f / FMath::Max(1.f, (float)(BMax.X - BMin.X));
	const float InvSpanZ = 1.f / FMath::Max(1.f, (float)(BMax.Z - BMin.Z));
	const TArray<FVector>& RestVerts = SourceData->Vertices;
	const int32 NumV = RestVerts.Num();
	for (int32 i = 0; i < NumV; ++i)
	{
		const float Pin = PinWeights[i];
		if (Pin >= 0.999f)
		{
			LocalVerts[i] = RestVerts[i];
			continue;
		}
		const float u = FMath::Clamp((float)(RestVerts[i].X - BMin.X) * InvSpanX, 0.f, 0.9999f) * (ProxyNX - 1);
		const float v = FMath::Clamp((float)(BMax.Z - RestVerts[i].Z) * InvSpanZ, 0.f, 0.9999f) * (ProxyNZ - 1);
		const int32 x0 = (int32)u, z0 = (int32)v;
		const int32 x1 = FMath::Min(x0 + 1, ProxyNX - 1), z1 = FMath::Min(z0 + 1, ProxyNZ - 1);
		const float tx = u - x0, tz = v - z0;
		const FVector D00 = ProxyDispLocal[z0 * ProxyNX + x0];
		const FVector D10 = ProxyDispLocal[z0 * ProxyNX + x1];
		const FVector D01 = ProxyDispLocal[z1 * ProxyNX + x0];
		const FVector D11 = ProxyDispLocal[z1 * ProxyNX + x1];
		const FVector Disp = FMath::Lerp(FMath::Lerp(D00, D10, tx), FMath::Lerp(D01, D11, tx), tz);

		FVector PosW = CompXform.TransformPosition(RestVerts[i] + Disp * (1.f - Pin));
		ResolveBodyCollisions(PosW, Pin, Capsules, BackDir, ChestPlanePt);
		LocalVerts[i] = InvXform.TransformPosition(PosW);
	}

	UpdateMeshSection_LinearColor(0, LocalVerts, LocalNormals, SourceData->UVs, DummyColors, DummyTangents);
}

// =================================================================== file & mesh loader
FString FCoHCustomMeshLoader::CustomGearDir()
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CustomGear"));
}

bool FCoHCustomMeshLoader::Open3DFileDialog(FString& OutSelectedFile)
{
	OutSelectedFile.Reset();
#if PLATFORM_WINDOWS
	TCHAR FileBuf[4096] = { 0 };
	OPENFILENAMEW Ofn;
	FMemory::Memzero(&Ofn, sizeof(Ofn));
	Ofn.lStructSize = sizeof(Ofn);
	Ofn.hwndOwner = nullptr;
	Ofn.lpstrFile = FileBuf;
	Ofn.nMaxFile = UE_ARRAY_COUNT(FileBuf);
	Ofn.lpstrFilter =
		L"3D Objects (*.glb;*.gltf;*.obj;*.fbx)\0*.glb;*.gltf;*.obj;*.fbx\0"
		L"glTF Binary (*.glb)\0*.glb\0"
		L"Wavefront OBJ (*.obj)\0*.obj\0"
		L"FBX Models (*.fbx)\0*.fbx\0"
		L"All Files (*.*)\0*.*\0";
	Ofn.nFilterIndex = 1;
	Ofn.lpstrTitle = L"Import 3D Object into Hero Creator";
	Ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (::GetOpenFileNameW(&Ofn))
	{
		OutSelectedFile = FString(FileBuf);
		return !OutSelectedFile.IsEmpty();
	}
#endif
	return false;
}

void FCoHCustomMeshLoader::ScanCustomGearFiles(TArray<FString>& OutFiles)
{
	const FString Dir = CustomGearDir();
	if (!FPaths::DirectoryExists(Dir)) return;
	TArray<FString> Found;
	IFileManager::Get().FindFiles(Found, *(Dir / TEXT("*.*")), true, false);
	for (const FString& F : Found)
	{
		const FString Ext = FPaths::GetExtension(F).ToLower();
		if (Ext == TEXT("glb") || Ext == TEXT("gltf") || Ext == TEXT("obj"))
		{
			OutFiles.AddUnique(F);
		}
	}
	OutFiles.Sort();
}

FString FCoHCustomMeshLoader::SlotForCustomFile(const FString& FileName)
{
	const FString Low = FPaths::GetBaseFilename(FileName).ToLower();
	if (Low.StartsWith(TEXT("head_"))) return TEXT("head");
	if (Low.StartsWith(TEXT("shoulders_"))) return TEXT("shoulders");
	if (Low.StartsWith(TEXT("chest_"))) return TEXT("chest");
	if (Low.StartsWith(TEXT("belt_"))) return TEXT("belt");
	if (Low.StartsWith(TEXT("back_"))) return TEXT("back");
	if (Low.StartsWith(TEXT("forearms_")) || Low.StartsWith(TEXT("gloves_"))) return TEXT("forearms");
	if (Low.StartsWith(TEXT("boots_"))) return TEXT("boots");
	if (Low.StartsWith(TEXT("weapon_"))) return TEXT("weapon");
	if (Low.StartsWith(TEXT("accessory_"))) return TEXT("accessory");
	return TEXT("accessory");
}

FString FCoHCustomMeshLoader::PrettyLabelForCustomFile(const FString& FileName)
{
	FString Base = FPaths::GetBaseFilename(FileName);
	static const TCHAR* Prefixes[] = {
		TEXT("head_"), TEXT("shoulders_"), TEXT("chest_"), TEXT("belt_"),
		TEXT("back_"), TEXT("forearms_"), TEXT("gloves_"), TEXT("boots_"),
		TEXT("weapon_"), TEXT("accessory_")
	};
	for (const TCHAR* P : Prefixes)
	{
		if (Base.StartsWith(P, ESearchCase::IgnoreCase))
		{
			Base = Base.Mid(FCString::Strlen(P));
			break;
		}
	}
	return Base.Replace(TEXT("_"), TEXT(" ")).ToUpper() + TEXT(" [3D]");
}

bool FCoHCustomMeshLoader::ImportCustomGearFile(
	const FString& SourceFilePath,
	const FString& TargetSlot,
	FString& OutGearId,
	FString& OutCustomFile,
	FString& OutError)
{
	OutGearId.Reset();
	OutCustomFile.Reset();
	OutError.Reset();

	if (SourceFilePath.IsEmpty() || !FPaths::FileExists(SourceFilePath))
	{
		OutError = TEXT("Selected file does not exist.");
		return false;
	}

	const FString Ext = FPaths::GetExtension(SourceFilePath).ToLower();
	FString CleanSlot = TargetSlot.ToLower();
	if (CleanSlot.IsEmpty()) CleanSlot = TEXT("accessory");
	FString BaseName = FPaths::MakeValidFileName(FPaths::GetBaseFilename(SourceFilePath), TEXT('_'));
	BaseName.ReplaceInline(TEXT(" "), TEXT("_"));
	if (BaseName.IsEmpty()) BaseName = TEXT("custom_item");

	// Avoid double-prefixing if filename already starts with slot_
	const FString Prefix = CleanSlot + TEXT("_");
	const FString Stem = BaseName.StartsWith(Prefix, ESearchCase::IgnoreCase) ? BaseName : (Prefix + BaseName);

	if (Ext == TEXT("glb") || Ext == TEXT("gltf") || Ext == TEXT("obj"))
	{
		const FString Dir = CustomGearDir();
		IFileManager::Get().MakeDirectory(*Dir, true);
		const FString DestFileName = Stem + TEXT(".") + Ext;
		const FString DestFull = Dir / DestFileName;

		if (IFileManager::Get().Copy(*DestFull, *SourceFilePath, true, true) != COPY_OK)
		{
			OutError = TEXT("Could not copy file into Saved/CustomGear.");
			return false;
		}

		// Copy sidecar .bin / .png / .jpg for .gltf or .obj if in the same folder
		const FString SrcDir = FPaths::GetPath(SourceFilePath);
		const FString RawBase = FPaths::GetBaseFilename(SourceFilePath);
		for (const TCHAR* SideExt : { TEXT(".bin"), TEXT(".png"), TEXT(".jpg"), TEXT(".jpeg") })
		{
			const FString SideSrc = SrcDir / (RawBase + SideExt);
			if (FPaths::FileExists(SideSrc))
			{
				const FString SideDest = Dir / (Ext == TEXT("gltf") ? (RawBase + SideExt) : (Stem + SideExt));
				IFileManager::Get().Copy(*SideDest, *SideSrc, true, true);
			}
		}

		// Validate that we can actually parse vertices from the copied file
		GCustomMeshCache.Remove(DestFileName);
		TSharedPtr<FCoHCustomMeshData> TestLoad = LoadMesh(DestFileName);
		if (!TestLoad.IsValid() || !TestLoad->bValid || TestLoad->Vertices.Num() == 0)
		{
			OutError = TEXT("Could not read mesh triangles from ") + DestFileName;
			return false;
		}

		OutGearId = TEXT("custom:") + DestFileName;
		OutCustomFile = DestFileName;
		UE_LOG(LogTemp, Log, TEXT("CoH custom gear: imported %s (%d verts, %d tris, tex=%s)"),
			*DestFileName, TestLoad->Vertices.Num(), TestLoad->Triangles.Num() / 3,
			TestLoad->BaseColorTex.IsValid() ? TEXT("yes") : TEXT("none"));
		return true;
	}

	if (Ext == TEXT("fbx"))
	{
#if WITH_EDITOR
		UAssetImportTask* Task = NewObject<UAssetImportTask>();
		Task->Filename = SourceFilePath;
		Task->DestinationPath = TEXT("/Game/CoH/HeroCreator/Gear");
		Task->DestinationName = TEXT("SM_Gear_") + Stem;
		Task->bAutomated = true;
		Task->bReplaceExisting = true;
		Task->bSave = true;

		FAssetToolsModule& AssetToolsMod = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
		AssetToolsMod.Get().ImportAssetTasks({ Task });

		if (Task->ImportedObjectPaths.Num() > 0)
		{
			OutGearId = Stem;
			OutCustomFile.Reset();
			UE_LOG(LogTemp, Log, TEXT("CoH custom gear: imported FBX as %s"), *Task->ImportedObjectPaths[0]);
			return true;
		}
		OutError = TEXT("FBX import failed. Try exporting as .GLB or .OBJ.");
		return false;
#else
		OutError = TEXT("FBX import requires Editor; export as .GLB or .OBJ for instant runtime import.");
		return false;
#endif
	}

	OutError = TEXT("Unsupported file format. Use .glb, .gltf, .obj, or .fbx.");
	return false;
}

void FCoHCustomMeshLoader::ClearCache()
{
	GCustomMeshCache.Empty();
}

TSharedPtr<FCoHCustomMeshData> FCoHCustomMeshLoader::LoadMesh(const FString& CustomFileOrPath)
{
	if (CustomFileOrPath.IsEmpty()) return nullptr;
	if (TSharedPtr<FCoHCustomMeshData>* Found = GCustomMeshCache.Find(CustomFileOrPath))
	{
		return *Found;
	}

	FString FullPath = CustomFileOrPath;
	if (FPaths::IsRelative(FullPath) || !FPaths::FileExists(FullPath))
	{
		const FString Candidate = CustomGearDir() / FPaths::GetCleanFilename(CustomFileOrPath);
		if (FPaths::FileExists(Candidate)) FullPath = Candidate;
	}
	if (!FPaths::FileExists(FullPath))
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH custom gear: missing file %s"), *FullPath);
		return nullptr;
	}

	TSharedPtr<FCoHCustomMeshData> Data = MakeShared<FCoHCustomMeshData>();
	const FString Ext = FPaths::GetExtension(FullPath).ToLower();
	bool bOk = false;
	if (Ext == TEXT("glb") || Ext == TEXT("gltf"))
	{
		bOk = ParseGLBOrGLTF(FullPath, *Data);
	}
	else if (Ext == TEXT("obj"))
	{
		bOk = ParseOBJ(FullPath, *Data);
	}

	if (bOk && Data->Vertices.Num() > 0 && Data->Triangles.Num() >= 3)
	{
		NormalizeAndFinalize(*Data, 28.f);
		Data->bValid = true;
		GCustomMeshCache.Add(CustomFileOrPath, Data);
		return Data;
	}
	return nullptr;
}

// =================================================================== image decode helpers
UTexture2D* FCoHCustomMeshLoader::DecodeImageBytesToTexture(const uint8* Bytes, int32 NumBytes)
{
	if (!Bytes || NumBytes < 16) return nullptr;
	IImageWrapperModule& ImgMod = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	EImageFormat Fmt = ImgMod.DetectImageFormat(Bytes, NumBytes);
	if (Fmt == EImageFormat::Invalid) return nullptr;
	TSharedPtr<IImageWrapper> Wrapper = ImgMod.CreateImageWrapper(Fmt);
	if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes, NumBytes)) return nullptr;

	TArray<uint8> RawBGRA;
	if (!Wrapper->GetRaw(ERGBFormat::BGRA, 8, RawBGRA)) return nullptr;
	const int32 W = Wrapper->GetWidth();
	const int32 H = Wrapper->GetHeight();
	if (W <= 0 || H <= 0 || RawBGRA.Num() != W * H * 4) return nullptr;

	UTexture2D* Tex = UTexture2D::CreateTransient(W, H, PF_B8G8R8A8);
	if (!Tex) return nullptr;
	Tex->SRGB = true;
	Tex->Filter = TF_Bilinear;
	if (FTexturePlatformData* PD = Tex->GetPlatformData(); PD && PD->Mips.Num() > 0)
	{
		void* Dst = PD->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Dst, RawBGRA.GetData(), RawBGRA.Num());
		PD->Mips[0].BulkData.Unlock();
		Tex->UpdateResource();
	}
	return Tex;
}

UTexture2D* FCoHCustomMeshLoader::LoadImageFileToTexture(const FString& ImagePath)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *ImagePath)) return nullptr;
	return DecodeImageBytesToTexture(Bytes.GetData(), Bytes.Num());
}

// =================================================================== normalize + normals
void FCoHCustomMeshLoader::NormalizeAndFinalize(FCoHCustomMeshData& Data, float TargetExtentCm)
{
	if (Data.Vertices.Num() == 0) return;

	FVector MinP(FLT_MAX), MaxP(-FLT_MAX);
	for (const FVector& V : Data.Vertices)
	{
		MinP = MinP.ComponentMin(V);
		MaxP = MaxP.ComponentMax(V);
	}
	const FVector Center = 0.5f * (MinP + MaxP);
	const FVector Size = MaxP - MinP;
	const float MaxAxis = FMath::Max3(Size.X, Size.Y, Size.Z);
	const float Scale = MaxAxis > 1e-5f ? (TargetExtentCm / MaxAxis) : 1.f;

	for (FVector& V : Data.Vertices)
	{
		V = (V - Center) * Scale;
	}
	Data.BoundsMin = (MinP - Center) * Scale;
	Data.BoundsMax = (MaxP - Center) * Scale;

	// Recompute smooth vertex normals if missing or zero
	bool bNeedNormals = (Data.Normals.Num() != Data.Vertices.Num());
	if (!bNeedNormals)
	{
		for (const FVector& N : Data.Normals)
		{
			if (N.SizeSquared() < 0.01f) { bNeedNormals = true; break; }
		}
	}
	if (bNeedNormals)
	{
		Data.Normals.Init(FVector::ZeroVector, Data.Vertices.Num());
		for (int32 t = 0; t + 2 < Data.Triangles.Num(); t += 3)
		{
			const int32 I0 = Data.Triangles[t];
			const int32 I1 = Data.Triangles[t + 1];
			const int32 I2 = Data.Triangles[t + 2];
			if (!Data.Vertices.IsValidIndex(I0) || !Data.Vertices.IsValidIndex(I1) || !Data.Vertices.IsValidIndex(I2)) continue;
			const FVector E1 = Data.Vertices[I1] - Data.Vertices[I0];
			const FVector E2 = Data.Vertices[I2] - Data.Vertices[I0];
			const FVector FN = FVector::CrossProduct(E2, E1);
			Data.Normals[I0] += FN;
			Data.Normals[I1] += FN;
			Data.Normals[I2] += FN;
		}
		for (FVector& N : Data.Normals)
		{
			N = N.GetSafeNormal();
			if (N.IsNearlyZero()) N = FVector::UpVector;
		}
	}
	if (Data.UVs.Num() != Data.Vertices.Num())
	{
		Data.UVs.Init(FVector2D::ZeroVector, Data.Vertices.Num());
	}
}

// =================================================================== glTF 2.0 / GLB parser
bool FCoHCustomMeshLoader::ParseGLBOrGLTF(const FString& FullPath, FCoHCustomMeshData& OutData)
{
	TArray<uint8> RawFile;
	if (!FFileHelper::LoadFileToArray(RawFile, *FullPath) || RawFile.Num() < 12) return false;

	FString JsonStr;
	TArray<uint8> BinChunk;
	const FString BaseDir = FPaths::GetPath(FullPath);

	const bool bIsGLB = (RawFile[0] == 'g' && RawFile[1] == 'l' && RawFile[2] == 'T' && RawFile[3] == 'F');
	if (bIsGLB)
	{
		int32 Offset = 12;
		while (Offset + 8 <= RawFile.Num())
		{
			uint32 ChunkLen = 0, ChunkType = 0;
			FMemory::Memcpy(&ChunkLen, RawFile.GetData() + Offset, 4);
			FMemory::Memcpy(&ChunkType, RawFile.GetData() + Offset + 4, 4);
			Offset += 8;
			if (Offset + static_cast<int32>(ChunkLen) > RawFile.Num()) break;
			if (ChunkType == 0x4E4F534Au) // "JSON"
			{
				FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(RawFile.GetData() + Offset), ChunkLen);
				JsonStr = FString(Conv.Length(), Conv.Get());
			}
			else if (ChunkType == 0x004E4942u) // "BIN\0"
			{
				BinChunk.Append(RawFile.GetData() + Offset, ChunkLen);
			}
			Offset += ChunkLen;
		}
	}
	else
	{
		FFileHelper::LoadFileToString(JsonStr, *FullPath);
	}

	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonStr), Root) || !Root.IsValid()) return false;

	// Resolve buffers
	TArray<TArray<uint8>> Buffers;
	const TArray<TSharedPtr<FJsonValue>>* BuffersArr = nullptr;
	if (Root->TryGetArrayField(TEXT("buffers"), BuffersArr))
	{
		for (int32 bi = 0; bi < BuffersArr->Num(); ++bi)
		{
			TArray<uint8> Buf;
			const TSharedPtr<FJsonObject> BO = (*BuffersArr)[bi]->AsObject();
			FString Uri;
			if (BO.IsValid() && BO->TryGetStringField(TEXT("uri"), Uri) && !Uri.IsEmpty())
			{
				if (Uri.StartsWith(TEXT("data:")))
				{
					int32 Comma = INDEX_NONE;
					if (Uri.FindChar(TEXT(','), Comma)) FBase64::Decode(Uri.Mid(Comma + 1), Buf);
				}
				else
				{
					FFileHelper::LoadFileToArray(Buf, *(BaseDir / Uri));
				}
			}
			else if (bi == 0 && BinChunk.Num() > 0)
			{
				Buf = BinChunk;
			}
			Buffers.Add(MoveTemp(Buf));
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* BufferViews = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Accessors = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
	Root->TryGetArrayField(TEXT("bufferViews"), BufferViews);
	Root->TryGetArrayField(TEXT("accessors"), Accessors);
	Root->TryGetArrayField(TEXT("meshes"), Meshes);
	if (!BufferViews || !Accessors || !Meshes) return false;

	struct FAccView
	{
		const uint8* Ptr = nullptr;
		int32 Count = 0;
		int32 CompType = 0;
		int32 Stride = 0;
		int32 NumComps = 0;
	};
	auto GetAccessor = [&](int32 AccIdx, FAccView& Out) -> bool
	{
		if (!Accessors->IsValidIndex(AccIdx)) return false;
		const TSharedPtr<FJsonObject> AO = (*Accessors)[AccIdx]->AsObject();
		if (!AO.IsValid()) return false;
		const int32 BVIdx = static_cast<int32>(AO->GetNumberField(TEXT("bufferView")));
		if (!BufferViews->IsValidIndex(BVIdx)) return false;
		const TSharedPtr<FJsonObject> BV = (*BufferViews)[BVIdx]->AsObject();
		if (!BV.IsValid()) return false;
		const int32 BufIdx = static_cast<int32>(BV->GetNumberField(TEXT("buffer")));
		if (!Buffers.IsValidIndex(BufIdx)) return false;

		const int32 BVOff = BV->HasField(TEXT("byteOffset")) ? static_cast<int32>(BV->GetNumberField(TEXT("byteOffset"))) : 0;
		const int32 AccOff = AO->HasField(TEXT("byteOffset")) ? static_cast<int32>(AO->GetNumberField(TEXT("byteOffset"))) : 0;
		Out.Count = static_cast<int32>(AO->GetNumberField(TEXT("count")));
		Out.CompType = static_cast<int32>(AO->GetNumberField(TEXT("componentType")));
		const FString TypeStr = AO->GetStringField(TEXT("type"));
		Out.NumComps = (TypeStr == TEXT("VEC3")) ? 3 : (TypeStr == TEXT("VEC2")) ? 2 : (TypeStr == TEXT("VEC4")) ? 4 : 1;
		const int32 CompSize = (Out.CompType == 5126 || Out.CompType == 5125) ? 4 : (Out.CompType == 5123 || Out.CompType == 5122) ? 2 : 1;
		const int32 Packed = Out.NumComps * CompSize;
		Out.Stride = BV->HasField(TEXT("byteStride")) ? FMath::Max(Packed, static_cast<int32>(BV->GetNumberField(TEXT("byteStride")))) : Packed;
		const int32 Start = BVOff + AccOff;
		if (Start < 0 || Out.Count <= 0 || Start + (Out.Count - 1) * Out.Stride + Packed > Buffers[BufIdx].Num()) return false;
		Out.Ptr = Buffers[BufIdx].GetData() + Start;
		return true;
	};

	// Build node transforms (walking hierarchy cleanly)
	TArray<FMatrix> MeshMatrices;
	TArray<int32> MeshIndices;
	const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
	if (Root->TryGetArrayField(TEXT("nodes"), Nodes) && Nodes->Num() > 0)
	{
		TArray<bool> HasParent;
		HasParent.Init(false, Nodes->Num());
		for (int32 i = 0; i < Nodes->Num(); ++i)
		{
			const TSharedPtr<FJsonObject> NO = (*Nodes)[i]->AsObject();
			const TArray<TSharedPtr<FJsonValue>>* Kids = nullptr;
			if (NO.IsValid() && NO->TryGetArrayField(TEXT("children"), Kids))
			{
				for (const auto& KV : *Kids)
				{
					const int32 CI = static_cast<int32>(KV->AsNumber());
					if (HasParent.IsValidIndex(CI)) HasParent[CI] = true;
				}
			}
		}

		TFunction<void(int32, const FMatrix&)> WalkNode = [&](int32 NodeIdx, const FMatrix& ParentM)
		{
			if (!Nodes->IsValidIndex(NodeIdx)) return;
			const TSharedPtr<FJsonObject> NO = (*Nodes)[NodeIdx]->AsObject();
			if (!NO.IsValid()) return;
			FMatrix LocalM = FMatrix::Identity;
			const TArray<TSharedPtr<FJsonValue>>* MatArr = nullptr;
			if (NO->TryGetArrayField(TEXT("matrix"), MatArr) && MatArr->Num() == 16)
			{
				// glTF stores column-major; FMatrix is row-vector (v * M)
				for (int32 c = 0; c < 4; ++c)
					for (int32 r = 0; r < 4; ++r)
						LocalM.M[c][r] = static_cast<float>((*MatArr)[c * 4 + r]->AsNumber());
			}
			else
			{
				FVector T = FVector::ZeroVector;
				FQuat R = FQuat::Identity;
				FVector S = FVector::OneVector;
				const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
				if (NO->TryGetArrayField(TEXT("translation"), Arr) && Arr->Num() == 3)
					T = FVector((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber());
				if (NO->TryGetArrayField(TEXT("rotation"), Arr) && Arr->Num() == 4)
					R = FQuat((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber(), (*Arr)[3]->AsNumber()).GetNormalized();
				if (NO->TryGetArrayField(TEXT("scale"), Arr) && Arr->Num() == 3)
					S = FVector((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber());
				LocalM = FScaleMatrix(S) * FQuatRotationMatrix(R) * FTranslationMatrix(T);
			}
			const FMatrix WorldM = LocalM * ParentM;
			if (NO->HasField(TEXT("mesh")))
			{
				MeshIndices.Add(static_cast<int32>(NO->GetNumberField(TEXT("mesh"))));
				MeshMatrices.Add(WorldM);
			}
			const TArray<TSharedPtr<FJsonValue>>* Kids = nullptr;
			if (NO->TryGetArrayField(TEXT("children"), Kids))
			{
				for (const auto& KV : *Kids) WalkNode(static_cast<int32>(KV->AsNumber()), WorldM);
			}
		};

		for (int32 i = 0; i < Nodes->Num(); ++i)
		{
			if (!HasParent[i]) WalkNode(i, FMatrix::Identity);
		}
	}
	if (MeshIndices.Num() == 0)
	{
		for (int32 mi = 0; mi < Meshes->Num(); ++mi)
		{
			MeshIndices.Add(mi);
			MeshMatrices.Add(FMatrix::Identity);
		}
	}

	// Read all mesh primitives
	int32 FirstMatIdx = INDEX_NONE;
	for (int32 k = 0; k < MeshIndices.Num(); ++k)
	{
		const int32 MIdx = MeshIndices[k];
		if (!Meshes->IsValidIndex(MIdx)) continue;
		const FMatrix& M = MeshMatrices[k];
		const TSharedPtr<FJsonObject> MO = (*Meshes)[MIdx]->AsObject();
		const TArray<TSharedPtr<FJsonValue>>* Prims = nullptr;
		if (!MO.IsValid() || !MO->TryGetArrayField(TEXT("primitives"), Prims)) continue;

		for (const auto& PV : *Prims)
		{
			const TSharedPtr<FJsonObject> PO = PV->AsObject();
			const TSharedPtr<FJsonObject>* AttrsPtr = nullptr;
			if (!PO.IsValid() || !PO->TryGetObjectField(TEXT("attributes"), AttrsPtr) || !AttrsPtr || !(*AttrsPtr).IsValid()) continue;
			const auto& Attrs = *AttrsPtr;
			if (!Attrs->HasField(TEXT("POSITION"))) continue;

			if (FirstMatIdx == INDEX_NONE && PO->HasField(TEXT("material")))
				FirstMatIdx = static_cast<int32>(PO->GetNumberField(TEXT("material")));

			FAccView PosV, NormV, UVV;
			if (!GetAccessor(static_cast<int32>(Attrs->GetNumberField(TEXT("POSITION"))), PosV) || PosV.CompType != 5126 || PosV.NumComps != 3)
				continue;
			const bool bHasNorm = Attrs->HasField(TEXT("NORMAL")) && GetAccessor(static_cast<int32>(Attrs->GetNumberField(TEXT("NORMAL"))), NormV) && NormV.CompType == 5126 && NormV.NumComps == 3 && NormV.Count == PosV.Count;
			const bool bHasUV = Attrs->HasField(TEXT("TEXCOORD_0")) && GetAccessor(static_cast<int32>(Attrs->GetNumberField(TEXT("TEXCOORD_0"))), UVV) && UVV.CompType == 5126 && UVV.NumComps == 2 && UVV.Count == PosV.Count;

			const int32 BaseVert = OutData.Vertices.Num();
			OutData.Vertices.Reserve(BaseVert + PosV.Count);
			OutData.Normals.Reserve(BaseVert + PosV.Count);
			OutData.UVs.Reserve(BaseVert + PosV.Count);

			for (int32 vi = 0; vi < PosV.Count; ++vi)
			{
				const float* P = reinterpret_cast<const float*>(PosV.Ptr + vi * PosV.Stride);
				const FVector WP = M.TransformPosition(FVector(P[0], P[1], P[2]));
				OutData.Vertices.Add(GltfPosToUE(WP.X, WP.Y, WP.Z));

				if (bHasNorm)
				{
					const float* N = reinterpret_cast<const float*>(NormV.Ptr + vi * NormV.Stride);
					const FVector WN = M.TransformVector(FVector(N[0], N[1], N[2])).GetSafeNormal();
					OutData.Normals.Add(GltfDirToUE(WN.X, WN.Y, WN.Z).GetSafeNormal());
				}
				else
				{
					OutData.Normals.Add(FVector::ZeroVector);
				}

				if (bHasUV)
				{
					const float* UV = reinterpret_cast<const float*>(UVV.Ptr + vi * UVV.Stride);
					OutData.UVs.Add(FVector2D(UV[0], UV[1]));
				}
				else
				{
					OutData.UVs.Add(FVector2D::ZeroVector);
				}
			}

			// Winding flips under right-handed -> left-handed axis map (swap I1, I2)
			const bool bFlipWinding = (M.Determinant() < 0.f);
			auto PushTri = [&](int32 A, int32 B, int32 C)
			{
				if (bFlipWinding)
				{
					OutData.Triangles.Add(BaseVert + A);
					OutData.Triangles.Add(BaseVert + B);
					OutData.Triangles.Add(BaseVert + C);
				}
				else
				{
					OutData.Triangles.Add(BaseVert + A);
					OutData.Triangles.Add(BaseVert + C);
					OutData.Triangles.Add(BaseVert + B);
				}
			};

			if (PO->HasField(TEXT("indices")))
			{
				FAccView IdxV;
				if (GetAccessor(static_cast<int32>(PO->GetNumberField(TEXT("indices"))), IdxV))
				{
					auto ReadIdx = [&](int32 j) -> int32
					{
						const uint8* Ptr = IdxV.Ptr + j * IdxV.Stride;
						if (IdxV.CompType == 5123) { uint16 V; FMemory::Memcpy(&V, Ptr, 2); return static_cast<int32>(V); }
						if (IdxV.CompType == 5125) { uint32 V; FMemory::Memcpy(&V, Ptr, 4); return static_cast<int32>(V); }
						if (IdxV.CompType == 5121) { return static_cast<int32>(*Ptr); }
						return 0;
					};
					for (int32 t = 0; t + 2 < IdxV.Count; t += 3)
					{
						PushTri(ReadIdx(t), ReadIdx(t + 1), ReadIdx(t + 2));
					}
				}
			}
			else
			{
				for (int32 t = 0; t + 2 < PosV.Count; t += 3)
				{
					PushTri(t, t + 1, t + 2);
				}
			}
		}
	}

	// Decode baseColorTexture if present
	const TArray<TSharedPtr<FJsonValue>>* Materials = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Textures = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
	Root->TryGetArrayField(TEXT("materials"), Materials);
	Root->TryGetArrayField(TEXT("textures"), Textures);
	Root->TryGetArrayField(TEXT("images"), Images);

	int32 ImgIdx = INDEX_NONE;
	if (Materials && Materials->IsValidIndex(FirstMatIdx))
	{
		const TSharedPtr<FJsonObject> MatO = (*Materials)[FirstMatIdx]->AsObject();
		const TSharedPtr<FJsonObject>* Pbr = nullptr;
		if (MatO.IsValid() && MatO->TryGetObjectField(TEXT("pbrMetallicRoughness"), Pbr) && Pbr && (*Pbr).IsValid())
		{
			const TArray<TSharedPtr<FJsonValue>>* Factor = nullptr;
			if ((*Pbr)->TryGetArrayField(TEXT("baseColorFactor"), Factor) && Factor->Num() >= 3)
			{
				OutData.BaseColorFactor = FLinearColor(
					(*Factor)[0]->AsNumber(), (*Factor)[1]->AsNumber(), (*Factor)[2]->AsNumber(), 1.f);
			}
			const TSharedPtr<FJsonObject>* BCT = nullptr;
			if ((*Pbr)->TryGetObjectField(TEXT("baseColorTexture"), BCT) && BCT && (*BCT).IsValid())
			{
				const int32 TexIdx = static_cast<int32>((*BCT)->GetNumberField(TEXT("index")));
				if (Textures && Textures->IsValidIndex(TexIdx))
				{
					const TSharedPtr<FJsonObject> TO = (*Textures)[TexIdx]->AsObject();
					if (TO.IsValid() && TO->HasField(TEXT("source")))
						ImgIdx = static_cast<int32>(TO->GetNumberField(TEXT("source")));
				}
			}
		}
	}
	if (ImgIdx == INDEX_NONE && Images && Images->Num() > 0) ImgIdx = 0;

	if (Images && Images->IsValidIndex(ImgIdx))
	{
		const TSharedPtr<FJsonObject> IO = (*Images)[ImgIdx]->AsObject();
		if (IO.IsValid())
		{
			FString Uri;
			if (IO->TryGetStringField(TEXT("uri"), Uri) && !Uri.IsEmpty())
			{
				if (Uri.StartsWith(TEXT("data:")))
				{
					int32 Comma = INDEX_NONE;
					TArray<uint8> Bytes;
					if (Uri.FindChar(TEXT(','), Comma) && FBase64::Decode(Uri.Mid(Comma + 1), Bytes))
						OutData.BaseColorTex.Reset(DecodeImageBytesToTexture(Bytes.GetData(), Bytes.Num()));
				}
				else
				{
					OutData.BaseColorTex.Reset(LoadImageFileToTexture(BaseDir / Uri));
				}
			}
			else if (IO->HasField(TEXT("bufferView")))
			{
				const int32 BVIdx = static_cast<int32>(IO->GetNumberField(TEXT("bufferView")));
				if (BufferViews->IsValidIndex(BVIdx))
				{
					const TSharedPtr<FJsonObject> BV = (*BufferViews)[BVIdx]->AsObject();
					if (BV.IsValid())
					{
						const int32 BufIdx = static_cast<int32>(BV->GetNumberField(TEXT("buffer")));
						const int32 Off = BV->HasField(TEXT("byteOffset")) ? static_cast<int32>(BV->GetNumberField(TEXT("byteOffset"))) : 0;
						const int32 Len = static_cast<int32>(BV->GetNumberField(TEXT("byteLength")));
						if (Buffers.IsValidIndex(BufIdx) && Off >= 0 && Off + Len <= Buffers[BufIdx].Num())
						{
							OutData.BaseColorTex.Reset(DecodeImageBytesToTexture(Buffers[BufIdx].GetData() + Off, Len));
						}
					}
				}
			}
		}
	}

	return OutData.Vertices.Num() > 0 && OutData.Triangles.Num() >= 3;
}

// =================================================================== Wavefront OBJ parser
bool FCoHCustomMeshLoader::ParseOBJ(const FString& FullPath, FCoHCustomMeshData& OutData)
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *FullPath)) return false;

	TArray<FVector> RawV, RawN;
	TArray<FVector2D> RawUV;
	TMap<FString, int32> Dedupe;

	auto ResolveIdx = [](int32 Raw, int32 Count) -> int32
	{
		if (Raw > 0) return Raw - 1;
		if (Raw < 0) return Count + Raw;
		return INDEX_NONE;
	};

	for (const FString& RawLine : Lines)
	{
		FString Line = RawLine.TrimStartAndEnd();
		if (Line.IsEmpty() || Line[0] == TEXT('#')) continue;
		TArray<FString> Toks;
		Line.ParseIntoArrayWS(Toks);
		if (Toks.Num() < 2) continue;

		if (Toks[0] == TEXT("v") && Toks.Num() >= 4)
		{
			// OBJ is typically Y-up -> map to UE Z-up matching glTF convention
			RawV.Add(GltfPosToUE(FCString::Atof(*Toks[1]), FCString::Atof(*Toks[2]), FCString::Atof(*Toks[3])));
		}
		else if (Toks[0] == TEXT("vn") && Toks.Num() >= 4)
		{
			RawN.Add(GltfDirToUE(FCString::Atof(*Toks[1]), FCString::Atof(*Toks[2]), FCString::Atof(*Toks[3])).GetSafeNormal());
		}
		else if (Toks[0] == TEXT("vt") && Toks.Num() >= 3)
		{
			RawUV.Add(FVector2D(FCString::Atof(*Toks[1]), 1.f - FCString::Atof(*Toks[2])));
		}
		else if (Toks[0] == TEXT("f") && Toks.Num() >= 4)
		{
			TArray<int32> Poly;
			Poly.Reserve(Toks.Num() - 1);
			for (int32 i = 1; i < Toks.Num(); ++i)
			{
				const FString& Key = Toks[i];
				if (const int32* Existing = Dedupe.Find(Key))
				{
					Poly.Add(*Existing);
					continue;
				}
				TArray<FString> Parts;
				Key.ParseIntoArray(Parts, TEXT("/"), false);
				const int32 VI = Parts.Num() >= 1 && !Parts[0].IsEmpty() ? ResolveIdx(FCString::Atoi(*Parts[0]), RawV.Num()) : INDEX_NONE;
				const int32 TI = Parts.Num() >= 2 && !Parts[1].IsEmpty() ? ResolveIdx(FCString::Atoi(*Parts[1]), RawUV.Num()) : INDEX_NONE;
				const int32 NI = Parts.Num() >= 3 && !Parts[2].IsEmpty() ? ResolveIdx(FCString::Atoi(*Parts[2]), RawN.Num()) : INDEX_NONE;
				if (!RawV.IsValidIndex(VI)) continue;

				const int32 OutIdx = OutData.Vertices.Add(RawV[VI]);
				OutData.Normals.Add(RawN.IsValidIndex(NI) ? RawN[NI] : FVector::ZeroVector);
				OutData.UVs.Add(RawUV.IsValidIndex(TI) ? RawUV[TI] : FVector2D::ZeroVector);
				Dedupe.Add(Key, OutIdx);
				Poly.Add(OutIdx);
			}
			for (int32 k = 1; k + 1 < Poly.Num(); ++k)
			{
				OutData.Triangles.Add(Poly[0]);
				OutData.Triangles.Add(Poly[k + 1]);
				OutData.Triangles.Add(Poly[k]);
			}
		}
	}

	// Check for sidecar texture <basename>.png or .jpg
	const FString BaseNoExt = FPaths::GetPath(FullPath) / FPaths::GetBaseFilename(FullPath);
	for (const TCHAR* Ext : { TEXT(".png"), TEXT(".jpg"), TEXT(".jpeg") })
	{
		const FString TexPath = BaseNoExt + Ext;
		if (FPaths::FileExists(TexPath))
		{
			OutData.BaseColorTex.Reset(LoadImageFileToTexture(TexPath));
			break;
		}
	}

	return OutData.Vertices.Num() > 0 && OutData.Triangles.Num() >= 3;
}

TSharedPtr<FCoHCustomMeshData> FCoHCustomMeshLoader::ExtractFromStaticMesh(UStaticMesh* MeshAsset)
{
	if (!MeshAsset) return nullptr;
	const FString Key = TEXT("SM:") + MeshAsset->GetPathName();
	if (const TSharedPtr<FCoHCustomMeshData>* Cached = GCustomMeshCache.Find(Key))
	{
		return *Cached;
	}
	const FStaticMeshRenderData* RD = MeshAsset->GetRenderData();
	if (!RD || RD->LODResources.Num() == 0) return nullptr;
	const FStaticMeshLODResources& LOD = RD->LODResources[0];
	const FPositionVertexBuffer& PosVB = LOD.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& SMVB = LOD.VertexBuffers.StaticMeshVertexBuffer;
	const int32 NumV = PosVB.GetNumVertices();
	if (NumV == 0) return nullptr;

	TSharedPtr<FCoHCustomMeshData> Data = MakeShared<FCoHCustomMeshData>();
	Data->Vertices.SetNum(NumV);
	Data->Normals.SetNum(NumV);
	Data->UVs.SetNum(NumV);
	FVector BMin(FLT_MAX), BMax(-FLT_MAX);
	const bool bHasUV = SMVB.GetNumTexCoords() > 0;
	for (int32 i = 0; i < NumV; ++i)
	{
		const FVector P(PosVB.VertexPosition(i));
		Data->Vertices[i] = P;
		Data->Normals[i] = FVector(SMVB.VertexTangentZ(i)).GetSafeNormal();
		Data->UVs[i] = bHasUV ? FVector2D(SMVB.GetVertexUV(i, 0)) : FVector2D::ZeroVector;
		BMin = BMin.ComponentMin(P);
		BMax = BMax.ComponentMax(P);
	}
	FIndexArrayView Idx = LOD.IndexBuffer.GetArrayView();
	const int32 NumIdx = Idx.Num();
	Data->Triangles.SetNum(NumIdx);
	for (int32 i = 0; i < NumIdx; ++i)
	{
		Data->Triangles[i] = static_cast<int32>(Idx[i]);
	}
	Data->BoundsMin = BMin;
	Data->BoundsMax = BMax;
	Data->bValid = (Data->Vertices.Num() > 0 && Data->Triangles.Num() >= 3);
	GCustomMeshCache.Add(Key, Data);
	return Data;
}
