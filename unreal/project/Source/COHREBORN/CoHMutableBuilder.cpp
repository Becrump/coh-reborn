#include "CoHMutableBuilder.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/MorphTarget.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Engine/AssetUserData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "GroomAsset.h"
#include "ImageCoreUtils.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Misc/PackageName.h"
#include "MuCO/CustomizableObject.h"
#include "MuCOE/CustomizableObjectEditorFunctionLibrary.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshAttributes.h"
#include "StaticMeshAttributes.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace
{
	UClass* FindMutableClass(const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Script/CustomizableObjectEditor.%s"), Name);
		return LoadObject<UClass>(nullptr, *Path);
	}

	UEdGraphNode* SpawnMutableNode(UEdGraph* Graph, UClass* NodeClass, int32 PosX, int32 PosY)
	{
		if (!Graph || !NodeClass) return nullptr;
		UEdGraphNode* Node = NewObject<UEdGraphNode>(Graph, NodeClass, NAME_None, RF_Transactional);
		if (!Node) return nullptr;
		Graph->AddNode(Node, false, false);
		Node->CreateNewGuid();
		Node->PostPlacedNewNode();
		if (UFunction* BeginFn = Node->FindFunction(TEXT("BeginConstruct")))
		{
			Node->ProcessEvent(BeginFn, nullptr);
		}
		Node->ReconstructNode();
		Node->NodePosX = PosX;
		Node->NodePosY = PosY;
		return Node;
	}

	UEdGraphPin* FindPinMatching(UEdGraphNode* Node, EEdGraphPinDirection Dir, const FString& ContainsName, FName CategoryFilter = NAME_None)
	{
		if (!Node) return nullptr;
		// Prefer exact match on PinName or PinFriendlyName first
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin || Pin->bOrphanedPin || Pin->Direction != Dir) continue;
			if (!CategoryFilter.IsNone() && Pin->PinType.PinCategory != CategoryFilter) continue;
			if (Pin->PinName.ToString().Equals(ContainsName, ESearchCase::IgnoreCase)
				|| Pin->PinFriendlyName.ToString().Equals(ContainsName, ESearchCase::IgnoreCase))
			{
				return Pin;
			}
		}
		// Fallback: substring match or first matching category if ContainsName empty
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin || Pin->bOrphanedPin || Pin->Direction != Dir) continue;
			if (!CategoryFilter.IsNone() && Pin->PinType.PinCategory != CategoryFilter) continue;
			if (ContainsName.IsEmpty()
				|| Pin->PinName.ToString().Contains(ContainsName, ESearchCase::IgnoreCase)
				|| Pin->PinFriendlyName.ToString().Contains(ContainsName, ESearchCase::IgnoreCase))
			{
				return Pin;
			}
		}
		return nullptr;
	}

	template <typename T>
	bool SetPropValue(UObject* Obj, const TCHAR* PropName, const T& Val)
	{
		if (!Obj) return false;
		if (FProperty* P = Obj->GetClass()->FindPropertyByName(PropName))
		{
			void* Ptr = P->ContainerPtrToValuePtr<void>(Obj);
			*static_cast<T*>(Ptr) = Val;
			return true;
		}
		return false;
	}

	bool SetObjProp(UObject* Obj, const TCHAR* PropName, UObject* Val)
	{
		if (!Obj) return false;
		if (FObjectPropertyBase* P = CastField<FObjectPropertyBase>(Obj->GetClass()->FindPropertyByName(PropName)))
		{
			P->SetObjectPropertyValue_InContainer(Obj, Val);
			return true;
		}
		return false;
	}

	bool SetSoftObjProp(UObject* Obj, const TCHAR* PropName, const TSoftObjectPtr<USkeletalMesh>& Val)
	{
		if (!Obj) return false;
		if (FSoftObjectProperty* P = CastField<FSoftObjectProperty>(Obj->GetClass()->FindPropertyByName(PropName)))
		{
			P->SetPropertyValue_InContainer(Obj, FSoftObjectPtr(Val.ToSoftObjectPath()));
			return true;
		}
		return false;
	}
}
#endif

bool UCoHMutableBuilder::BuildAndCompileDefaultHeroCO()
{
#if WITH_EDITOR
	const FString CoPath = TEXT("/Game/CoH/HeroCreator/CO_CoHHero");
	UCustomizableObject* CO = LoadObject<UCustomizableObject>(nullptr, *CoPath);
	if (!CO)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable: missing %s"), *CoPath);
		return false;
	}

	USkeletalMesh* RefSkel = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/CoH/HeroCreator/Bodies/SKM_Body_Heroic_Male.SKM_Body_Heroic_Male"));
	if (!RefSkel)
	{
		RefSkel = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
	}
	UMaterialInterface* SuitMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHSuit"));
	if (!RefSkel || !SuitMat)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable: missing RefSkel (%d) or SuitMat (%d)"), RefSkel != nullptr, SuitMat != nullptr);
		return false;
	}
	UE_LOG(LogTemp, Log, TEXT("CoH Mutable: building CO_CoHHero using RefSkel=%s"), *RefSkel->GetName());

	UObject* PrivateObj = nullptr;
	if (FObjectPropertyBase* PrivProp = CastField<FObjectPropertyBase>(UCustomizableObject::StaticClass()->FindPropertyByName(TEXT("Private"))))
	{
		PrivateObj = PrivProp->GetObjectPropertyValue_InContainer(CO);
	}
	UEdGraph* Source = nullptr;
	if (PrivateObj)
	{
		if (FObjectPropertyBase* SrcProp = CastField<FObjectPropertyBase>(PrivateObj->GetClass()->FindPropertyByName(TEXT("Source"))))
		{
			Source = Cast<UEdGraph>(SrcProp->GetObjectPropertyValue_InContainer(PrivateObj));
		}
	}
	if (!Source)
	{
		// Fallback: check CO direct or outer graph
		for (TObjectIterator<UEdGraph> It; It; ++It)
		{
			if (It->GetOuter() == CO) { Source = *It; break; }
		}
	}
	if (!Source)
	{
		UClass* GraphClass = FindMutableClass(TEXT("CustomizableObjectGraph"));
		Source = NewObject<UEdGraph>(CO, GraphClass ? GraphClass : UEdGraph::StaticClass(), NAME_None, RF_Transactional);
		if (PrivateObj)
		{
			if (FObjectPropertyBase* SrcProp = CastField<FObjectPropertyBase>(PrivateObj->GetClass()->FindPropertyByName(TEXT("Source"))))
			{
				SrcProp->SetObjectPropertyValue_InContainer(PrivateObj, Source);
			}
		}
		if (FObjectPropertyBase* CoSrcProp = CastField<FObjectPropertyBase>(UCustomizableObject::StaticClass()->FindPropertyByName(TEXT("Source"))))
		{
			CoSrcProp->SetObjectPropertyValue_InContainer(CO, Source);
		}
	}
	if (!Source)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable: could not acquire Source UEdGraph"));
		return false;
	}

	UClass* ObjCls = FindMutableClass(TEXT("CustomizableObjectNodeObject"));
	UClass* CompCls = FindMutableClass(TEXT("CONodeComponentSkeletalMesh"));
	UClass* ObjMakeCls = FindMutableClass(TEXT("CONodeSkeletalMeshObjectMake"));
	UClass* MeshMakeCls = FindMutableClass(TEXT("CONodeSkeletalMeshMake_V2"));
	UClass* SkelCls = FindMutableClass(TEXT("CustomizableObjectNodeSkeletalMesh"));
	UClass* SecCls = FindMutableClass(TEXT("CONodeSkeletalMeshSection"));
	UClass* ColCls = FindMutableClass(TEXT("CustomizableObjectNodeColorParameter"));
	UClass* FltCls = FindMutableClass(TEXT("CustomizableObjectNodeFloatParameter"));
	if (!ObjCls || !CompCls || !ObjMakeCls || !MeshMakeCls || !SkelCls || !SecCls || !ColCls || !FltCls)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable: failed to resolve one or more Mutable editor node UClasses"));
		return false;
	}

	CO->Modify();
	Source->Modify();

	// Find or create Base Object node, and remove stale nodes
	UEdGraphNode* BaseNode = nullptr;
	TArray<UEdGraphNode*> OldNodes = Source->Nodes;
	for (UEdGraphNode* N : OldNodes)
	{
		if (N && N->IsA(ObjCls))
		{
			bool bIsBase = false;
			if (FBoolProperty* BP = CastField<FBoolProperty>(N->GetClass()->FindPropertyByName(TEXT("bIsBase"))))
			{
				bIsBase = BP->GetPropertyValue_InContainer(N);
			}
			if (bIsBase && !BaseNode) { BaseNode = N; continue; }
		}
		if (N) Source->RemoveNode(N);
	}
	if (!BaseNode)
	{
		BaseNode = SpawnMutableNode(Source, ObjCls, 600, 0);
	}
	if (!BaseNode) return false;
	SetPropValue<FString>(BaseNode, TEXT("ObjectName"), TEXT("CoH Hero"));
	for (UEdGraphPin* P : BaseNode->Pins) if (P) P->BreakAllPinLinks();
	BaseNode->ReconstructNode();

	// 1. Skeletal Mesh Component ("Body")
	UEdGraphNode* CompNode = SpawnMutableNode(Source, CompCls, 260, 0);
	SetPropValue<FName>(CompNode, TEXT("ComponentName"), FName(TEXT("Body")));
	SetObjProp(CompNode, TEXT("ReferenceSkeletalMesh"), RefSkel);
	CompNode->ReconstructNode();

	if (UEdGraphPin* CompOut = FindPinMatching(CompNode, EGPD_Output, TEXT("Component"), FName(TEXT("component"))))
	if (UEdGraphPin* BaseComps = FindPinMatching(BaseNode, EGPD_Input, TEXT("Components"), FName(TEXT("component"))))
	{
		CompOut->MakeLinkTo(BaseComps);
	}

	// 2. Skeletal Mesh Object Make -> Component
	UEdGraphNode* ObjMakeNode = SpawnMutableNode(Source, ObjMakeCls, -40, 0);
	SetPropValue<FString>(ObjMakeNode, TEXT("SkeletalMeshName"), TEXT("Body"));
	ObjMakeNode->ReconstructNode();
	if (UEdGraphPin* OutPin = FindPinMatching(ObjMakeNode, EGPD_Output, TEXT(""), FName(TEXT("passThroughSkeletalMesh"))))
	if (UEdGraphPin* InPin = FindPinMatching(CompNode, EGPD_Input, TEXT(""), FName(TEXT("passThroughSkeletalMesh"))))
	{
		OutPin->MakeLinkTo(InPin);
	}

	// 3. Skeletal Mesh Make -> Object Make
	UEdGraphNode* MeshMakeNode = SpawnMutableNode(Source, MeshMakeCls, -340, 0);
	if (UEdGraphPin* OutPin = FindPinMatching(MeshMakeNode, EGPD_Output, TEXT(""), FName(TEXT("skeletalMesh"))))
	if (UEdGraphPin* InPin = FindPinMatching(ObjMakeNode, EGPD_Input, TEXT(""), FName(TEXT("skeletalMesh"))))
	{
		OutPin->MakeLinkTo(InPin);
	}

	// 4. Reference Skeletal Mesh Node (exposes LOD 0 Section pins)
	UEdGraphNode* SkelNode = SpawnMutableNode(Source, SkelCls, -980, -80);
	SetSoftObjProp(SkelNode, TEXT("SkeletalMesh"), TSoftObjectPtr<USkeletalMesh>(RefSkel));
	SkelNode->ReconstructNode();

	// 5. Color & Scalar Parameters for Suit Customization
	auto MakeColorParam = [&](const FString& ParamName, const FLinearColor& DefaultCol, int32 Y) -> UEdGraphPin*
	{
		UEdGraphNode* PNode = SpawnMutableNode(Source, ColCls, -980, Y);
		SetPropValue<FString>(PNode, TEXT("ParameterName"), ParamName);
		SetPropValue<FLinearColor>(PNode, TEXT("DefaultValue"), DefaultCol);
		PNode->ReconstructNode();
		return FindPinMatching(PNode, EGPD_Output, TEXT(""), FName(TEXT("color")));
	};
	auto MakeFloatParam = [&](const FString& ParamName, float DefaultVal, int32 Y) -> UEdGraphPin*
	{
		UEdGraphNode* PNode = SpawnMutableNode(Source, FltCls, -980, Y);
		SetPropValue<FString>(PNode, TEXT("ParameterName"), ParamName);
		SetPropValue<float>(PNode, TEXT("DefaultValue"), DefaultVal);
		PNode->ReconstructNode();
		return FindPinMatching(PNode, EGPD_Output, TEXT(""), FName(TEXT("float")));
	};

	UEdGraphPin* PinPrim = MakeColorParam(TEXT("PrimaryColor"),   FLinearColor(0.12f, 0.30f, 0.80f, 1.f), 220);
	UEdGraphPin* PinSec  = MakeColorParam(TEXT("SecondaryColor"), FLinearColor(0.85f, 0.18f, 0.18f, 1.f), 320);
	UEdGraphPin* PinAcc  = MakeColorParam(TEXT("AccentColor"),    FLinearColor(0.95f, 0.80f, 0.20f, 1.f), 420);
	UEdGraphPin* PinSkin = MakeColorParam(TEXT("SkinColor"),      FLinearColor(0.76f, 0.54f, 0.41f, 1.f), 520);
	UEdGraphPin* PinPat  = MakeFloatParam(TEXT("SuitPattern"),      1.0f, 620);
	UEdGraphPin* PinFin  = MakeFloatParam(TEXT("FinishType"),       0.0f, 660);
	UEdGraphPin* PinBare = MakeFloatParam(TEXT("BareArms"),         0.0f, 700);
	UEdGraphPin* PinSep  = MakeFloatParam(TEXT("IsSeparateFace"),   0.0f, 740);
	UEdGraphPin* PinFsgn = MakeFloatParam(TEXT("FrontSign"),        1.0f, 760);
	UEdGraphPin* PinSB   = MakeFloatParam(TEXT("SuitBoots"),        0.0f, 780);
	UEdGraphPin* PinSG   = MakeFloatParam(TEXT("SuitGloves"),       0.0f, 800);
	UEdGraphPin* PinMet  = MakeFloatParam(TEXT("Metallic"),         0.04f, 840);
	UEdGraphPin* PinRgh  = MakeFloatParam(TEXT("Roughness"),        0.44f, 900);
	UEdGraphPin* PinEms  = MakeFloatParam(TEXT("EmissiveStrength"), 1.0f, 960);
	UEdGraphPin* PinMusc = MakeFloatParam(TEXT("MuscleDepth"),      0.85f, 1020);
	// Measure exact neck bone Z from RefSkel so collar, halter, waist & leotard cuts land accurately
	float RefNeckZ = 152.8f;
	{
		const FReferenceSkeleton& RSkel = RefSkel->GetRefSkeleton();
		int32 NIdx = RSkel.FindBoneIndex(TEXT("neck_01"));
		if (NIdx == INDEX_NONE) NIdx = RSkel.FindBoneIndex(TEXT("Neck"));
		if (NIdx != INDEX_NONE)
		{
			FVector Loc = FVector::ZeroVector;
			int32 P = NIdx;
			while (P >= 0) { Loc = RSkel.GetRefBonePose()[P].TransformPosition(Loc); P = RSkel.GetParentIndex(P); }
			if (Loc.Z > 80.f && Loc.Z < 240.f) RefNeckZ = (float)Loc.Z;
		}
	}
	UEdGraphPin* PinNeck = MakeFloatParam(TEXT("NeckZ"), RefNeckZ, 1100);

	// 6. Wire each LOD 0 Mesh output pin through a CONodeSkeletalMeshSection(M_CoHSuit)
	UEdGraphPin* LOD0Pin = FindPinMatching(MeshMakeNode, EGPD_Input, TEXT("LOD 0"), FName(TEXT("material")));
	int32 SectionIdx = 0;
	for (UEdGraphPin* MeshOutPin : SkelNode->Pins)
	{
		if (!MeshOutPin || MeshOutPin->Direction != EGPD_Output || MeshOutPin->PinType.PinCategory != FName(TEXT("mesh"))) continue;
		if (!MeshOutPin->PinName.ToString().StartsWith(TEXT("LOD 0"))) continue;

		UEdGraphNode* SecNode = SpawnMutableNode(Source, SecCls, -640, SectionIdx * 240);
		SetObjProp(SecNode, TEXT("Material"), SuitMat);
		SetPropValue<TArray<FString>>(SecNode, TEXT("Tags"), TArray<FString>{ TEXT("HeroBody"), TEXT("HeroHead") });
		SecNode->ReconstructNode();

		if (UEdGraphPin* InMesh = FindPinMatching(SecNode, EGPD_Input, TEXT("Mesh"), FName(TEXT("mesh"))))
		{
			MeshOutPin->MakeLinkTo(InMesh);
		}
		auto WireParam = [&](UEdGraphPin* OutParam, const FString& Name, const FName Cat)
		{
			if (!OutParam) return;
			if (UEdGraphPin* InP = FindPinMatching(SecNode, EGPD_Input, Name, Cat))
			{
				OutParam->MakeLinkTo(InP);
			}
		};
		WireParam(PinPrim, TEXT("PrimaryColor"),   FName(TEXT("color")));
		WireParam(PinSec,  TEXT("SecondaryColor"), FName(TEXT("color")));
		WireParam(PinAcc,  TEXT("AccentColor"),    FName(TEXT("color")));
		WireParam(PinSkin, TEXT("SkinColor"),      FName(TEXT("color")));
		WireParam(PinPat,  TEXT("SuitPattern"),      FName(TEXT("float")));
		WireParam(PinFin,  TEXT("FinishType"),       FName(TEXT("float")));
		WireParam(PinBare, TEXT("BareArms"),         FName(TEXT("float")));
		WireParam(PinSep,  TEXT("IsSeparateFace"),   FName(TEXT("float")));
		WireParam(PinFsgn, TEXT("FrontSign"),        FName(TEXT("float")));
		WireParam(PinSB,   TEXT("SuitBoots"),        FName(TEXT("float")));
		WireParam(PinSG,   TEXT("SuitGloves"),       FName(TEXT("float")));
		WireParam(PinMet,  TEXT("Metallic"),         FName(TEXT("float")));
		WireParam(PinRgh,  TEXT("Roughness"),        FName(TEXT("float")));
		WireParam(PinEms,  TEXT("EmissiveStrength"), FName(TEXT("float")));
		WireParam(PinMusc, TEXT("MuscleDepth"),      FName(TEXT("float")));
		WireParam(PinNeck, TEXT("NeckZ"),            FName(TEXT("float")));

		if (UEdGraphPin* SecOut = FindPinMatching(SecNode, EGPD_Output, TEXT("Mesh Section"), FName(TEXT("material"))))
		if (LOD0Pin)
		{
			SecOut->MakeLinkTo(LOD0Pin);
		}
		++SectionIdx;
	}

	// 7. Wire Mutable Anti-Clip Zones (ClipMorph modifiers that genuinely delete & taper hidden body
	//    triangles inside boots, bracers, gauntlets, and closed helmets — ZERO skin poking out!)
	UClass* GroupCls = FindMutableClass(TEXT("CustomizableObjectNodeObjectGroup"));
	UClass* ChildCls = FindMutableClass(TEXT("CustomizableObjectNodeObjectChild"));
	UClass* ClipCls  = FindMutableClass(TEXT("CustomizableObjectNodeModifierClipMorph"));
	if (GroupCls && ChildCls && ClipCls)
	{
		const FReferenceSkeleton& RSkel = RefSkel->GetRefSkeleton();
		auto FindFirstBone = [&](std::initializer_list<const TCHAR*> Candidates) -> FName
		{
			for (const TCHAR* C : Candidates)
			{
				const FName N(C);
				if (RSkel.FindBoneIndex(N) != INDEX_NONE) return N;
			}
			return NAME_None;
		};
		auto ComputeBoneOriginNormal = [&](FName Bone, FVector& OutOrigin, FVector& OutNormal) -> bool
		{
			const int32 BIdx = RSkel.FindBoneIndex(Bone);
			if (BIdx == INDEX_NONE) return false;
			const TArray<FTransform>& RefPose = RSkel.GetRefBonePose();
			FVector Loc = FVector::ZeroVector;
			FVector ChildLoc = FVector(0.f, 0.f, 10.f);
			bool bFoundChild = false;
			for (int32 i = 0; i < RSkel.GetRawBoneNum(); ++i)
			{
				if (RSkel.GetParentIndex(i) == BIdx)
				{
					ChildLoc = RefPose[i].TransformPosition(FVector::ZeroVector);
					bFoundChild = true;
					break;
				}
			}
			int32 P = BIdx;
			while (P >= 0)
			{
				Loc = RefPose[P].TransformPosition(Loc);
				if (bFoundChild) ChildLoc = RefPose[P].TransformPosition(ChildLoc);
				P = RSkel.GetParentIndex(P);
			}
			OutOrigin = Loc;
			OutNormal = bFoundChild ? (ChildLoc - Loc).GetSafeNormal() : FVector(0.f, 0.f, 1.f);
			if (OutNormal.IsNearlyZero()) OutNormal = FVector(0.f, 0.f, 1.f);
			return true;
		};

		UEdGraphNode* ClipGroup = SpawnMutableNode(Source, GroupCls, 260, 360);
		// ECustomizableObjectGroupType::COGT_TOGGLE = 0
		if (FByteProperty* BP = CastField<FByteProperty>(ClipGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			BP->SetPropertyValue_InContainer(ClipGroup, 0);
		else if (FEnumProperty* EP = CastField<FEnumProperty>(ClipGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			EP->GetUnderlyingProperty()->SetIntPropertyValue(EP->ContainerPtrToValuePtr<void>(ClipGroup), (int64)0);
		SetPropValue<FString>(ClipGroup, TEXT("GroupName"), TEXT("AntiClipZones"));
		ClipGroup->ReconstructNode();

		if (UEdGraphPin* GrpOut = FindPinMatching(ClipGroup, EGPD_Output, TEXT("Group")))
		if (UEdGraphPin* BaseKids = FindPinMatching(BaseNode, EGPD_Input, TEXT("Children")))
		{
			GrpOut->MakeLinkTo(BaseKids);
		}
		UEdGraphPin* GrpObjsPin = FindPinMatching(ClipGroup, EGPD_Input, TEXT("Objects"));

		struct FClipZoneSpec
		{
			const TCHAR* Name;
			FName BoneA;
			FName BoneB;
			FVector StartOff;
			float MorphLen;
			float Rad1;
			float Rad2;
			float MaxRad;
		};
		const FName HeadB  = FindFirstBone({ TEXT("head"), TEXT("Head"), TEXT("mixamorig:Head"), TEXT("HEAD") });
		const FName CalfL  = FindFirstBone({ TEXT("calf_l"), TEXT("LeftLeg"), TEXT("mixamorig:LeftLeg"), TEXT("CALFL") });
		const FName CalfR  = FindFirstBone({ TEXT("calf_r"), TEXT("RightLeg"), TEXT("mixamorig:RightLeg"), TEXT("CALFR") });
		const FName ForeL  = FindFirstBone({ TEXT("lowerarm_l"), TEXT("LeftForeArm"), TEXT("mixamorig:LeftForeArm"), TEXT("LARML") });
		const FName ForeR  = FindFirstBone({ TEXT("lowerarm_r"), TEXT("RightForeArm"), TEXT("mixamorig:RightForeArm"), TEXT("LARMR") });
		const FName HandL  = FindFirstBone({ TEXT("hand_l"), TEXT("LeftHand"), TEXT("mixamorig:LeftHand"), TEXT("HANDL") });
		const FName HandR  = FindFirstBone({ TEXT("hand_r"), TEXT("RightHand"), TEXT("mixamorig:RightHand"), TEXT("HANDR") });

		const FClipZoneSpec Zones[] = {
			{ TEXT("ClipBoots"),    CalfL, CalfR, FVector(0.f, 0.f, 15.f), 8.f, 3.5f, 3.5f, 24.f },
			{ TEXT("ClipForearms"), ForeL, ForeR, FVector(0.f, 0.f, 10.f), 6.f, 2.8f, 2.5f, 16.f },
			{ TEXT("ClipHands"),    HandL, HandR, FVector(0.f, 0.f,  1.f), 3.f, 2.0f, 1.8f, 15.f },
			{ TEXT("ClipHead"),     HeadB, NAME_None, FVector(0.f, 0.f, 3.5f), 5.f, 5.2f, 5.5f, 22.f },
		};

		int32 ZoneIdx = 0;
		for (const FClipZoneSpec& Z : Zones)
		{
			if (Z.BoneA.IsNone() && Z.BoneB.IsNone()) continue;
			UEdGraphNode* ChildNode = SpawnMutableNode(Source, ChildCls, -40, 320 + ZoneIdx * 240);
			SetPropValue<FString>(ChildNode, TEXT("ObjectName"), FString(Z.Name));
			ChildNode->ReconstructNode();
			if (UEdGraphPin* ChildOut = FindPinMatching(ChildNode, EGPD_Output, TEXT("Object")))
			if (GrpObjsPin)
			{
				ChildOut->MakeLinkTo(GrpObjsPin);
			}
			UEdGraphPin* ModsPin = FindPinMatching(ChildNode, EGPD_Input, TEXT("Modifiers"));

			int32 SubIdx = 0;
			for (FName BN : { Z.BoneA, Z.BoneB })
			{
				if (BN.IsNone()) continue;
				FVector Orig, Norm;
				if (!ComputeBoneOriginNormal(BN, Orig, Norm)) continue;

				UEdGraphNode* ClipNode = SpawnMutableNode(Source, ClipCls, -380, 320 + ZoneIdx * 240 + SubIdx * 100);
				SetPropValue<TArray<FString>>(ClipNode, TEXT("RequiredTags"), TArray<FString>{ TEXT("HeroBody") });
				SetPropValue<FName>(ClipNode, TEXT("ReferenceSkeletonComponent"), FName(TEXT("Body")));
				SetPropValue<FName>(ClipNode, TEXT("BoneName"), BN);
				SetPropValue<bool>(ClipNode, TEXT("bLocalStartOffset"), true);
				SetPropValue<bool>(ClipNode, TEXT("bInvertNormal"), false);
				SetPropValue<FVector>(ClipNode, TEXT("StartOffset"), Z.StartOff);
				SetPropValue<float>(ClipNode, TEXT("B"), Z.MorphLen);
				SetPropValue<float>(ClipNode, TEXT("Radius"), Z.Rad1);
				SetPropValue<float>(ClipNode, TEXT("Radius2"), Z.Rad2);
				SetPropValue<float>(ClipNode, TEXT("Exponent"), 1.0f);
				SetPropValue<float>(ClipNode, TEXT("MaxEffectRadius"), Z.MaxRad);
				SetPropValue<FVector>(ClipNode, TEXT("Origin"), Orig);
				SetPropValue<FVector>(ClipNode, TEXT("Normal"), Norm);
				ClipNode->ReconstructNode();

				if (UEdGraphPin* ClipOut = FindPinMatching(ClipNode, EGPD_Output, TEXT("Modifier")))
				if (ModsPin)
				{
					ClipOut->MakeLinkTo(ModsPin);
				}
				UE_LOG(LogTemp, Log, TEXT("CoH Mutable: wired ClipMorph %s on bone %s orig=(%.1f,%.1f,%.1f) norm=(%.2f,%.2f,%.2f)"),
					Z.Name, *BN.ToString(), Orig.X, Orig.Y, Orig.Z, Norm.X, Norm.Y, Norm.Z);
				++SubIdx;
			}
			++ZoneIdx;
		}
	}

	UE_LOG(LogTemp, Log, TEXT("CoH Mutable: wired %d LOD0 section(s), compiling..."), SectionIdx);
	const ECustomizableObjectCompilationState State = UCustomizableObjectEditorFunctionLibrary::CompileCustomizableObjectSynchronously(
		CO, ECustomizableObjectOptimizationLevel::None, ECustomizableObjectTextureCompression::Fast, false);

	CO->MarkPackageDirty();
	UPackage* Pkg = CO->GetOutermost();
	const FString Filename = FPackageName::LongPackageNameToFilename(Pkg->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	UPackage::SavePackage(Pkg, CO, *Filename, SaveArgs);

	UE_LOG(LogTemp, Log, TEXT("CoH Mutable: compileState=%d isCompiled=%d comps=%d params=%d"),
		(int32)State, CO->IsCompiled() ? 1 : 0, CO->GetComponentCount(), CO->GetParameterCount());
	return CO->IsCompiled();
#else
	return false;
#endif
}

bool UCoHMutableBuilder::BuildAndCompileCoHBodyCO(const FString& RawBodyKey)
{
#if WITH_EDITOR
	FString Body = RawBodyKey.ToLower();
	if (Body != TEXT("fem") && Body != TEXT("huge")) Body = TEXT("male");
	const FString AssetName = (Body == TEXT("fem")) ? TEXT("CO_CoHFem")
		: (Body == TEXT("huge")) ? TEXT("CO_CoHHuge") : TEXT("CO_CoHMale");
	const FString CoPath = FString::Printf(TEXT("/Game/CoH/HeroCreator/%s"), *AssetName);

	const FString ChestPath  = FString::Printf(TEXT("/Game/CoH/Costume/Parts/%s/Chest/Chest_Tight_Detailed_01/Chest_Tight_Detailed_01.Chest_Tight_Detailed_01"), *Body);
	const FString PantsPath  = FString::Printf(TEXT("/Game/CoH/Costume/Parts/%s/Pants/Pants_Tight_Detailed_01/Pants_Tight_Detailed_01.Pants_Tight_Detailed_01"), *Body);
	const FString BootsPath  = FString::Printf(TEXT("/Game/CoH/Costume/Parts/%s/Boots/Boots_Smooth_Detailed_01/Boots_Smooth_Detailed_01.Boots_Smooth_Detailed_01"), *Body);
	const FString GlovesPath = FString::Printf(TEXT("/Game/CoH/Costume/Parts/%s/Gloves/Gloves_Smooth_Detailed_01/Gloves_Smooth_Detailed_01.Gloves_Smooth_Detailed_01"), *Body);

	USkeletalMesh* ChestSkel  = LoadObject<USkeletalMesh>(nullptr, *ChestPath);
	USkeletalMesh* PantsSkel  = LoadObject<USkeletalMesh>(nullptr, *PantsPath);
	USkeletalMesh* BootsSkel  = LoadObject<USkeletalMesh>(nullptr, *BootsPath);
	USkeletalMesh* GlovesSkel = LoadObject<USkeletalMesh>(nullptr, *GlovesPath);
	UMaterialInterface* SuitMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/CoH/HeroCreator/M_CoHSuit"));
	if (!ChestSkel || !SuitMat)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable (%s): missing ChestSkel (%s) or M_CoHSuit"), *Body, *ChestPath);
		return false;
	}

	UCustomizableObject* CO = LoadObject<UCustomizableObject>(nullptr, *CoPath);
	if (!CO)
	{
		UPackage* NewPkg = CreatePackage(*CoPath);
		CO = NewObject<UCustomizableObject>(NewPkg, *AssetName, RF_Public | RF_Standalone);
		if (!CO) return false;
		FAssetRegistryModule::AssetCreated(CO);
	}

	UObject* PrivateObj = nullptr;
	if (FObjectPropertyBase* PrivProp = CastField<FObjectPropertyBase>(UCustomizableObject::StaticClass()->FindPropertyByName(TEXT("Private"))))
		PrivateObj = PrivProp->GetObjectPropertyValue_InContainer(CO);
	UEdGraph* Source = nullptr;
	if (PrivateObj)
	{
		if (FObjectPropertyBase* SrcProp = CastField<FObjectPropertyBase>(PrivateObj->GetClass()->FindPropertyByName(TEXT("Source"))))
			Source = Cast<UEdGraph>(SrcProp->GetObjectPropertyValue_InContainer(PrivateObj));
	}
	if (!Source)
	{
		for (TObjectIterator<UEdGraph> It; It; ++It)
		{
			if (It->GetOuter() == CO) { Source = *It; break; }
		}
	}
	if (!Source)
	{
		UClass* GraphClass = FindMutableClass(TEXT("CustomizableObjectGraph"));
		Source = NewObject<UEdGraph>(CO, GraphClass ? GraphClass : UEdGraph::StaticClass(), NAME_None, RF_Transactional);
		if (PrivateObj)
		{
			if (FObjectPropertyBase* SrcProp = CastField<FObjectPropertyBase>(PrivateObj->GetClass()->FindPropertyByName(TEXT("Source"))))
				SrcProp->SetObjectPropertyValue_InContainer(PrivateObj, Source);
		}
		if (FObjectPropertyBase* CoSrcProp = CastField<FObjectPropertyBase>(UCustomizableObject::StaticClass()->FindPropertyByName(TEXT("Source"))))
			CoSrcProp->SetObjectPropertyValue_InContainer(CO, Source);
	}
	if (!Source) return false;

	UClass* ObjCls     = FindMutableClass(TEXT("CustomizableObjectNodeObject"));
	UClass* CompCls    = FindMutableClass(TEXT("CONodeComponentSkeletalMesh"));
	UClass* ObjMakeCls = FindMutableClass(TEXT("CONodeSkeletalMeshObjectMake"));
	UClass* MeshMakeCls= FindMutableClass(TEXT("CONodeSkeletalMeshMake_V2"));
	UClass* SkelCls    = FindMutableClass(TEXT("CustomizableObjectNodeSkeletalMesh"));
	UClass* SecCls     = FindMutableClass(TEXT("CONodeSkeletalMeshSection"));
	UClass* ColCls     = FindMutableClass(TEXT("CustomizableObjectNodeColorParameter"));
	UClass* FltCls     = FindMutableClass(TEXT("CustomizableObjectNodeFloatParameter"));
	UClass* GroupCls   = FindMutableClass(TEXT("CustomizableObjectNodeObjectGroup"));
	UClass* ChildCls   = FindMutableClass(TEXT("CustomizableObjectNodeObjectChild"));
	UClass* ClipCls    = FindMutableClass(TEXT("CustomizableObjectNodeModifierClipMorph"));
	UClass* MergeCls   = FindMutableClass(TEXT("CONodeModifierMutableSkeletalMeshMerge"));
	if (!ObjCls || !CompCls || !ObjMakeCls || !MeshMakeCls || !SkelCls || !SecCls || !ColCls || !FltCls)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH Mutable (%s): missing Mutable editor node classes"), *Body);
		return false;
	}

	CO->Modify();
	Source->Modify();

	UEdGraphNode* BaseNode = nullptr;
	TArray<UEdGraphNode*> OldNodes = Source->Nodes;
	for (UEdGraphNode* N : OldNodes)
	{
		if (N && N->IsA(ObjCls))
		{
			bool bIsBase = false;
			if (FBoolProperty* BP = CastField<FBoolProperty>(N->GetClass()->FindPropertyByName(TEXT("bIsBase"))))
				bIsBase = BP->GetPropertyValue_InContainer(N);
			if (bIsBase && !BaseNode) { BaseNode = N; continue; }
		}
		if (N) Source->RemoveNode(N);
	}
	if (!BaseNode) BaseNode = SpawnMutableNode(Source, ObjCls, 700, 0);
	if (!BaseNode) return false;
	SetPropValue<FString>(BaseNode, TEXT("ObjectName"), FString::Printf(TEXT("CoH Mutable %s"), *Body.ToUpper()));
	for (UEdGraphPin* P : BaseNode->Pins) if (P) P->BreakAllPinLinks();
	BaseNode->ReconstructNode();

	// 1. Skeletal Mesh Component ("Body") on the native CoH Skeleton!
	UEdGraphNode* CompNode = SpawnMutableNode(Source, CompCls, 340, 0);
	SetPropValue<FName>(CompNode, TEXT("ComponentName"), FName(TEXT("Body")));
	SetObjProp(CompNode, TEXT("ReferenceSkeletalMesh"), ChestSkel);
	CompNode->ReconstructNode();
	if (UEdGraphPin* CompOut = FindPinMatching(CompNode, EGPD_Output, TEXT("Component"), FName(TEXT("component"))))
	if (UEdGraphPin* BaseComps = FindPinMatching(BaseNode, EGPD_Input, TEXT("Components"), FName(TEXT("component"))))
		CompOut->MakeLinkTo(BaseComps);

	// 2. Skeletal Mesh Object Make ("Body") -> Component
	UEdGraphNode* ObjMakeNode = SpawnMutableNode(Source, ObjMakeCls, 40, 0);
	SetPropValue<FString>(ObjMakeNode, TEXT("SkeletalMeshName"), TEXT("Body"));
	ObjMakeNode->ReconstructNode();
	if (UEdGraphPin* OutPin = FindPinMatching(ObjMakeNode, EGPD_Output, TEXT(""), FName(TEXT("passThroughSkeletalMesh"))))
	if (UEdGraphPin* InPin = FindPinMatching(CompNode, EGPD_Input, TEXT(""), FName(TEXT("passThroughSkeletalMesh"))))
		OutPin->MakeLinkTo(InPin);

	// 3. Skeletal Mesh Make -> Object Make
	UEdGraphNode* MeshMakeNode = SpawnMutableNode(Source, MeshMakeCls, -260, 0);
	if (UEdGraphPin* OutPin = FindPinMatching(MeshMakeNode, EGPD_Output, TEXT(""), FName(TEXT("skeletalMesh"))))
	if (UEdGraphPin* InPin = FindPinMatching(ObjMakeNode, EGPD_Input, TEXT(""), FName(TEXT("skeletalMesh"))))
		OutPin->MakeLinkTo(InPin);

	// 4. Suit & Tights Parameters (FrontSign=-1.0 for CoH -Y forward, IsSeparateFace=1.0 for welded HD Head!)
	auto MakeColorParam = [&](const FString& ParamName, const FLinearColor& DefaultCol, int32 Y) -> UEdGraphPin*
	{
		UEdGraphNode* PNode = SpawnMutableNode(Source, ColCls, -1100, Y);
		SetPropValue<FString>(PNode, TEXT("ParameterName"), ParamName);
		SetPropValue<FLinearColor>(PNode, TEXT("DefaultValue"), DefaultCol);
		PNode->ReconstructNode();
		return FindPinMatching(PNode, EGPD_Output, TEXT(""), FName(TEXT("color")));
	};
	auto MakeFloatParam = [&](const FString& ParamName, float DefaultVal, int32 Y) -> UEdGraphPin*
	{
		UEdGraphNode* PNode = SpawnMutableNode(Source, FltCls, -1100, Y);
		SetPropValue<FString>(PNode, TEXT("ParameterName"), ParamName);
		SetPropValue<float>(PNode, TEXT("DefaultValue"), DefaultVal);
		PNode->ReconstructNode();
		return FindPinMatching(PNode, EGPD_Output, TEXT(""), FName(TEXT("float")));
	};

	const FLinearColor DefSkin = (Body == TEXT("fem"))
		? FLinearColor(0.723f, 0.348f, 0.205f, 1.f)
		: FLinearColor(0.403f, 0.156f, 0.070f, 1.f);
	float RefNeckZ = (Body == TEXT("fem")) ? 142.f : ((Body == TEXT("huge")) ? 168.f : 156.f);
	{
		const FReferenceSkeleton& RSkel = ChestSkel->GetRefSkeleton();
		int32 NIdx = RSkel.FindBoneIndex(TEXT("NECK"));
		if (NIdx == INDEX_NONE) NIdx = RSkel.FindBoneIndex(TEXT("neck_01"));
		if (NIdx != INDEX_NONE)
		{
			FVector Loc = FVector::ZeroVector;
			int32 P = NIdx;
			while (P >= 0) { Loc = RSkel.GetRefBonePose()[P].TransformPosition(Loc); P = RSkel.GetParentIndex(P); }
			if (Loc.Z > 80.f && Loc.Z < 240.f) RefNeckZ = (float)Loc.Z;
		}
	}

	UEdGraphPin* PinPrim = MakeColorParam(TEXT("PrimaryColor"),   FLinearColor(0.10f, 0.32f, 0.85f, 1.f), 220);
	UEdGraphPin* PinSec  = MakeColorParam(TEXT("SecondaryColor"), FLinearColor(0.85f, 0.16f, 0.18f, 1.f), 300);
	UEdGraphPin* PinAcc  = MakeColorParam(TEXT("AccentColor"),    FLinearColor(0.95f, 0.80f, 0.20f, 1.f), 380);
	UEdGraphPin* PinSkin = MakeColorParam(TEXT("SkinColor"),      DefSkin,                                460);
	UEdGraphPin* PinPat  = MakeFloatParam(TEXT("SuitPattern"),      1.0f,  540);
	UEdGraphPin* PinFin  = MakeFloatParam(TEXT("FinishType"),       0.0f,  600);
	UEdGraphPin* PinBare = MakeFloatParam(TEXT("BareArms"),         0.0f,  660);
	UEdGraphPin* PinSep  = MakeFloatParam(TEXT("IsSeparateFace"),   1.0f,  720);
	UEdGraphPin* PinFsgn = MakeFloatParam(TEXT("FrontSign"),       -1.0f,  780);
	UEdGraphPin* PinSB   = MakeFloatParam(TEXT("SuitBoots"),        0.0f,  840);
	UEdGraphPin* PinSG   = MakeFloatParam(TEXT("SuitGloves"),       0.0f,  900);
	UEdGraphPin* PinMet  = MakeFloatParam(TEXT("Metallic"),         0.04f, 960);
	UEdGraphPin* PinRgh  = MakeFloatParam(TEXT("Roughness"),        0.44f, 1020);
	UEdGraphPin* PinEms  = MakeFloatParam(TEXT("EmissiveStrength"), 1.0f,  1080);
	UEdGraphPin* PinMusc = MakeFloatParam(TEXT("MuscleDepth"),      0.85f, 1140);
	UEdGraphPin* PinNeck = MakeFloatParam(TEXT("NeckZ"),            RefNeckZ, 1200);

	// 5. Wire all 4 welded CoH tight body parts (Chest + Pants + Boots + Gloves) into LOD 0 with M_CoHSuit!
	UEdGraphPin* LOD0Pin = FindPinMatching(MeshMakeNode, EGPD_Input, TEXT("LOD 0"), FName(TEXT("material")));
	TArray<USkeletalMesh*> BodyParts = { ChestSkel, PantsSkel, BootsSkel, GlovesSkel };
	int32 SectionIdx = 0;
	for (USkeletalMesh* PartMesh : BodyParts)
	{
		if (!PartMesh) continue;
		UEdGraphNode* PartSkelNode = SpawnMutableNode(Source, SkelCls, -980, -320 + SectionIdx * 240);
		SetSoftObjProp(PartSkelNode, TEXT("SkeletalMesh"), TSoftObjectPtr<USkeletalMesh>(PartMesh));
		PartSkelNode->ReconstructNode();

		for (UEdGraphPin* MeshOutPin : PartSkelNode->Pins)
		{
			if (!MeshOutPin || MeshOutPin->Direction != EGPD_Output || MeshOutPin->PinType.PinCategory != FName(TEXT("mesh"))) continue;
			if (!MeshOutPin->PinName.ToString().StartsWith(TEXT("LOD 0"))) continue;

			UEdGraphNode* SecNode = SpawnMutableNode(Source, SecCls, -640, -320 + SectionIdx * 240);
			SetObjProp(SecNode, TEXT("Material"), SuitMat);
			SetPropValue<TArray<FString>>(SecNode, TEXT("Tags"), TArray<FString>{ TEXT("HeroBody") });
			SecNode->ReconstructNode();

			if (UEdGraphPin* InMesh = FindPinMatching(SecNode, EGPD_Input, TEXT("Mesh"), FName(TEXT("mesh"))))
				MeshOutPin->MakeLinkTo(InMesh);

			auto WireParam = [&](UEdGraphPin* OutParam, const FString& Name, const FName Cat)
			{
				if (!OutParam) return;
				if (UEdGraphPin* InP = FindPinMatching(SecNode, EGPD_Input, Name, Cat))
					OutParam->MakeLinkTo(InP);
			};
			WireParam(PinPrim, TEXT("PrimaryColor"),   FName(TEXT("color")));
			WireParam(PinSec,  TEXT("SecondaryColor"), FName(TEXT("color")));
			WireParam(PinAcc,  TEXT("AccentColor"),    FName(TEXT("color")));
			WireParam(PinSkin, TEXT("SkinColor"),      FName(TEXT("color")));
			WireParam(PinPat,  TEXT("SuitPattern"),      FName(TEXT("float")));
			WireParam(PinFin,  TEXT("FinishType"),       FName(TEXT("float")));
			WireParam(PinBare, TEXT("BareArms"),         FName(TEXT("float")));
			WireParam(PinSep,  TEXT("IsSeparateFace"),   FName(TEXT("float")));
			WireParam(PinFsgn, TEXT("FrontSign"),        FName(TEXT("float")));
			WireParam(PinSB,   TEXT("SuitBoots"),        FName(TEXT("float")));
			WireParam(PinSG,   TEXT("SuitGloves"),       FName(TEXT("float")));
			WireParam(PinMet,  TEXT("Metallic"),         FName(TEXT("float")));
			WireParam(PinRgh,  TEXT("Roughness"),        FName(TEXT("float")));
			WireParam(PinEms,  TEXT("EmissiveStrength"), FName(TEXT("float")));
			WireParam(PinMusc, TEXT("MuscleDepth"),      FName(TEXT("float")));
			WireParam(PinNeck, TEXT("NeckZ"),            FName(TEXT("float")));

			if (UEdGraphPin* SecOut = FindPinMatching(SecNode, EGPD_Output, TEXT("Mesh Section"), FName(TEXT("material"))))
			if (LOD0Pin)
				SecOut->MakeLinkTo(LOD0Pin);
			++SectionIdx;
		}
	}

	// 6. Wire Swappable Welded HD Heads Group ("Head", COGT_ONE = 1) preserving each head's own 2K photoreal material!
	if (GroupCls && ChildCls && MergeCls)
	{
		struct FHeadSpec { const TCHAR* Name; const TCHAR* Path; };
		TArray<FHeadSpec> Heads;
		if (Body == TEXT("fem"))
		{
			Heads.Add({ TEXT("Classic"),  TEXT("/Game/CoH/Costume/Parts/fem/Head/Head_Fem_Detailed_02/Head_Fem_Detailed_02.Head_Fem_Detailed_02") });
			Heads.Add({ TEXT("Detailed"), TEXT("/Game/CoH/Costume/Parts/fem/Head/Head_Fem_Detailed_01/Head_Fem_Detailed_01.Head_Fem_Detailed_01") });
		}
		else if (Body == TEXT("huge"))
		{
			Heads.Add({ TEXT("Heroic"),  TEXT("/Game/CoH/Costume/Parts/huge/Head/Head_Huge_Detailed_01/Head_Huge_Detailed_01.Head_Huge_Detailed_01") });
			Heads.Add({ TEXT("Classic"), TEXT("/Game/CoH/Costume/Parts/huge/Head/Head_Huge_Detailed_02/Head_Huge_Detailed_02.Head_Huge_Detailed_02") });
		}
		else
		{
			Heads.Add({ TEXT("Caucasian"), TEXT("/Game/CoH/Costume/Parts/male/Head/Head_Male_Detailed_01/Head_Male_Detailed_01.Head_Male_Detailed_01") });
			Heads.Add({ TEXT("African"),   TEXT("/Game/CoH/Costume/Parts/male/Head/Head_Male_African/Head_Male_African.Head_Male_African") });
			Heads.Add({ TEXT("Asian"),     TEXT("/Game/CoH/Costume/Parts/male/Head/Head_Male_Asian/Head_Male_Asian.Head_Male_Asian") });
		}

		UEdGraphNode* HeadGroup = SpawnMutableNode(Source, GroupCls, 340, -340);
		// ECustomizableObjectGroupType::COGT_ONE = 1 (exactly one HD Head always active!)
		if (FByteProperty* BP = CastField<FByteProperty>(HeadGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			BP->SetPropertyValue_InContainer(HeadGroup, 1);
		else if (FEnumProperty* EP = CastField<FEnumProperty>(HeadGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			EP->GetUnderlyingProperty()->SetIntPropertyValue(EP->ContainerPtrToValuePtr<void>(HeadGroup), (int64)1);
		SetPropValue<FString>(HeadGroup, TEXT("GroupName"), TEXT("Head"));
		HeadGroup->ReconstructNode();

		if (UEdGraphPin* GrpOut = FindPinMatching(HeadGroup, EGPD_Output, TEXT("Group")))
		if (UEdGraphPin* BaseKids = FindPinMatching(BaseNode, EGPD_Input, TEXT("Children")))
			GrpOut->MakeLinkTo(BaseKids);
		UEdGraphPin* HeadObjsPin = FindPinMatching(HeadGroup, EGPD_Input, TEXT("Objects"));

		int32 HeadIdx = 0;
		for (const FHeadSpec& H : Heads)
		{
			USkeletalMesh* HeadSkel = LoadObject<USkeletalMesh>(nullptr, H.Path);
			if (!HeadSkel) continue;
			UMaterialInterface* HeadMat = (HeadSkel->GetMaterials().Num() > 0 && HeadSkel->GetMaterials()[0].MaterialInterface)
				? HeadSkel->GetMaterials()[0].MaterialInterface.Get() : SuitMat;

			const int32 BaseY = -560 - HeadIdx * 240;
			UEdGraphNode* ChildNode = SpawnMutableNode(Source, ChildCls, 40, BaseY);
			SetPropValue<FString>(ChildNode, TEXT("ObjectName"), FString(H.Name));
			ChildNode->ReconstructNode();
			if (UEdGraphPin* ChildOut = FindPinMatching(ChildNode, EGPD_Output, TEXT("Object")))
			if (HeadObjsPin)
				ChildOut->MakeLinkTo(HeadObjsPin);

			UEdGraphNode* MergeNode = SpawnMutableNode(Source, MergeCls, -220, BaseY);
			SetPropValue<FName>(MergeNode, TEXT("ParentSkeletalMeshName"), FName(TEXT("Body")));
			MergeNode->ReconstructNode();
			if (UEdGraphPin* MergeOut = FindPinMatching(MergeNode, EGPD_Output, TEXT(""), FName(TEXT("modifier"))))
			if (UEdGraphPin* ModsPin = FindPinMatching(ChildNode, EGPD_Input, TEXT("Modifiers")))
				MergeOut->MakeLinkTo(ModsPin);

			UEdGraphNode* HMakeNode = SpawnMutableNode(Source, MeshMakeCls, -480, BaseY);
			if (UEdGraphPin* HMOut = FindPinMatching(HMakeNode, EGPD_Output, TEXT(""), FName(TEXT("skeletalMesh"))))
			if (UEdGraphPin* AddedPin = FindPinMatching(MergeNode, EGPD_Input, TEXT("Added"), FName(TEXT("skeletalMesh"))))
				HMOut->MakeLinkTo(AddedPin);

			UEdGraphNode* HSkelNode = SpawnMutableNode(Source, SkelCls, -1040, BaseY);
			SetSoftObjProp(HSkelNode, TEXT("SkeletalMesh"), TSoftObjectPtr<USkeletalMesh>(HeadSkel));
			HSkelNode->ReconstructNode();

			UEdGraphPin* HLOD0 = FindPinMatching(HMakeNode, EGPD_Input, TEXT("LOD 0"), FName(TEXT("material")));
			for (UEdGraphPin* HMeshOut : HSkelNode->Pins)
			{
				if (!HMeshOut || HMeshOut->Direction != EGPD_Output || HMeshOut->PinType.PinCategory != FName(TEXT("mesh"))) continue;
				if (!HMeshOut->PinName.ToString().StartsWith(TEXT("LOD 0"))) continue;
				UEdGraphNode* HSecNode = SpawnMutableNode(Source, SecCls, -760, BaseY);
				SetObjProp(HSecNode, TEXT("Material"), HeadMat);
				SetPropValue<TArray<FString>>(HSecNode, TEXT("Tags"), TArray<FString>{ TEXT("HeroHead") });
				HSecNode->ReconstructNode();
				if (UEdGraphPin* InMesh = FindPinMatching(HSecNode, EGPD_Input, TEXT("Mesh"), FName(TEXT("mesh"))))
					HMeshOut->MakeLinkTo(InMesh);
				if (UEdGraphPin* SecOut = FindPinMatching(HSecNode, EGPD_Output, TEXT("Mesh Section"), FName(TEXT("material"))))
				if (HLOD0)
					SecOut->MakeLinkTo(HLOD0);
				break;
			}
			++HeadIdx;
		}
	}

	// 7. Wire CoH-Skeleton Anti-Clip Zones (ClipBoots, ClipForearms, ClipHands, ClipHead)
	if (GroupCls && ChildCls && ClipCls)
	{
		const FReferenceSkeleton& RSkel = ChestSkel->GetRefSkeleton();
		auto FindFirstBone = [&](std::initializer_list<const TCHAR*> Candidates) -> FName
		{
			for (const TCHAR* C : Candidates)
			{
				const FName N(C);
				if (RSkel.FindBoneIndex(N) != INDEX_NONE) return N;
			}
			return NAME_None;
		};
		auto ComputeBoneOriginNormal = [&](FName Bone, FVector& OutOrigin, FVector& OutNormal) -> bool
		{
			const int32 BIdx = RSkel.FindBoneIndex(Bone);
			if (BIdx == INDEX_NONE) return false;
			const TArray<FTransform>& RefPose = RSkel.GetRefBonePose();
			FVector Loc = FVector::ZeroVector;
			FVector ChildLoc = FVector(0.f, 0.f, 10.f);
			bool bFoundChild = false;
			for (int32 i = 0; i < RSkel.GetRawBoneNum(); ++i)
			{
				if (RSkel.GetParentIndex(i) == BIdx)
				{
					ChildLoc = RefPose[i].TransformPosition(FVector::ZeroVector);
					bFoundChild = true;
					break;
				}
			}
			int32 P = BIdx;
			while (P >= 0)
			{
				Loc = RefPose[P].TransformPosition(Loc);
				if (bFoundChild) ChildLoc = RefPose[P].TransformPosition(ChildLoc);
				P = RSkel.GetParentIndex(P);
			}
			OutOrigin = Loc;
			OutNormal = bFoundChild ? (ChildLoc - Loc).GetSafeNormal() : FVector(0.f, 0.f, 1.f);
			if (OutNormal.IsNearlyZero()) OutNormal = FVector(0.f, 0.f, 1.f);
			return true;
		};

		UEdGraphNode* ClipGroup = SpawnMutableNode(Source, GroupCls, 340, 380);
		if (FByteProperty* BP = CastField<FByteProperty>(ClipGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			BP->SetPropertyValue_InContainer(ClipGroup, 0);
		else if (FEnumProperty* EP = CastField<FEnumProperty>(ClipGroup->GetClass()->FindPropertyByName(TEXT("GroupType"))))
			EP->GetUnderlyingProperty()->SetIntPropertyValue(EP->ContainerPtrToValuePtr<void>(ClipGroup), (int64)0);
		SetPropValue<FString>(ClipGroup, TEXT("GroupName"), TEXT("AntiClipZones"));
		ClipGroup->ReconstructNode();

		if (UEdGraphPin* GrpOut = FindPinMatching(ClipGroup, EGPD_Output, TEXT("Group")))
		if (UEdGraphPin* BaseKids = FindPinMatching(BaseNode, EGPD_Input, TEXT("Children")))
			GrpOut->MakeLinkTo(BaseKids);
		UEdGraphPin* GrpObjsPin = FindPinMatching(ClipGroup, EGPD_Input, TEXT("Objects"));

		struct FClipZoneSpec
		{
			const TCHAR* Name;
			const TCHAR* Tag;
			FName BoneA;
			FName BoneB;
			FVector StartOff;
			float MorphLen;
			float Rad1;
			float Rad2;
			float MaxRad;
		};
		const FName HeadB = FindFirstBone({ TEXT("HEAD"), TEXT("head") });
		const FName CalfL = FindFirstBone({ TEXT("LLEGL"), TEXT("CALFL"), TEXT("calf_l") });
		const FName CalfR = FindFirstBone({ TEXT("LLEGR"), TEXT("CALFR"), TEXT("calf_r") });
		const FName ForeL = FindFirstBone({ TEXT("LARML"), TEXT("lowerarm_l") });
		const FName ForeR = FindFirstBone({ TEXT("LARMR"), TEXT("lowerarm_r") });
		const FName HandL = FindFirstBone({ TEXT("LWRIST"), TEXT("HANDL"), TEXT("hand_l") });
		const FName HandR = FindFirstBone({ TEXT("RWRIST"), TEXT("HANDR"), TEXT("hand_r") });

		const FClipZoneSpec Zones[] = {
			{ TEXT("ClipBoots"),    TEXT("HeroBody"), CalfL, CalfR, FVector(0.f, 0.f, 12.f), 8.f, 3.5f, 3.5f, 24.f },
			{ TEXT("ClipForearms"), TEXT("HeroBody"), ForeL, ForeR, FVector(0.f, 0.f,  8.f), 6.f, 2.8f, 2.5f, 16.f },
			{ TEXT("ClipHands"),    TEXT("HeroBody"), HandL, HandR, FVector(0.f, 0.f,  1.f), 3.f, 2.0f, 1.8f, 15.f },
			{ TEXT("ClipHead"),     TEXT("HeroHead"), HeadB, NAME_None, FVector(0.f, 0.f, 2.5f), 5.f, 5.2f, 5.5f, 22.f },
		};

		int32 ZoneIdx = 0;
		for (const FClipZoneSpec& Z : Zones)
		{
			if (Z.BoneA.IsNone() && Z.BoneB.IsNone()) continue;
			UEdGraphNode* ChildNode = SpawnMutableNode(Source, ChildCls, 40, 360 + ZoneIdx * 220);
			SetPropValue<FString>(ChildNode, TEXT("ObjectName"), FString(Z.Name));
			ChildNode->ReconstructNode();
			if (UEdGraphPin* ChildOut = FindPinMatching(ChildNode, EGPD_Output, TEXT("Object")))
			if (GrpObjsPin)
				ChildOut->MakeLinkTo(GrpObjsPin);
			UEdGraphPin* ModsPin = FindPinMatching(ChildNode, EGPD_Input, TEXT("Modifiers"));

			int32 SubIdx = 0;
			for (FName BN : { Z.BoneA, Z.BoneB })
			{
				if (BN.IsNone()) continue;
				FVector Orig, Norm;
				if (!ComputeBoneOriginNormal(BN, Orig, Norm)) continue;

				UEdGraphNode* ClipNode = SpawnMutableNode(Source, ClipCls, -300, 360 + ZoneIdx * 220 + SubIdx * 95);
				SetPropValue<TArray<FString>>(ClipNode, TEXT("RequiredTags"), TArray<FString>{ FString(Z.Tag) });
				SetPropValue<FName>(ClipNode, TEXT("ReferenceSkeletonComponent"), FName(TEXT("Body")));
				SetPropValue<FName>(ClipNode, TEXT("BoneName"), BN);
				SetPropValue<bool>(ClipNode, TEXT("bLocalStartOffset"), true);
				SetPropValue<bool>(ClipNode, TEXT("bInvertNormal"), false);
				SetPropValue<FVector>(ClipNode, TEXT("StartOffset"), Z.StartOff);
				SetPropValue<float>(ClipNode, TEXT("B"), Z.MorphLen);
				SetPropValue<float>(ClipNode, TEXT("Radius"), Z.Rad1);
				SetPropValue<float>(ClipNode, TEXT("Radius2"), Z.Rad2);
				SetPropValue<float>(ClipNode, TEXT("Exponent"), 1.0f);
				SetPropValue<float>(ClipNode, TEXT("MaxEffectRadius"), Z.MaxRad);
				SetPropValue<FVector>(ClipNode, TEXT("Origin"), Orig);
				SetPropValue<FVector>(ClipNode, TEXT("Normal"), Norm);
				ClipNode->ReconstructNode();

				if (UEdGraphPin* ClipOut = FindPinMatching(ClipNode, EGPD_Output, TEXT("Modifier")))
				if (ModsPin)
					ClipOut->MakeLinkTo(ModsPin);
				++SubIdx;
			}
			++ZoneIdx;
		}
	}

	const ECustomizableObjectCompilationState State = UCustomizableObjectEditorFunctionLibrary::CompileCustomizableObjectSynchronously(
		CO, ECustomizableObjectOptimizationLevel::None, ECustomizableObjectTextureCompression::Fast, false);

	CO->MarkPackageDirty();
	UPackage* Pkg = CO->GetOutermost();
	const FString Filename = FPackageName::LongPackageNameToFilename(Pkg->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	UPackage::SavePackage(Pkg, CO, *Filename, SaveArgs);

	UE_LOG(LogTemp, Log, TEXT("CoH Mutable (%s): asset=%s compileState=%d isCompiled=%d comps=%d params=%d sections=%d neckZ=%.1f"),
		*Body, *AssetName, (int32)State, CO->IsCompiled() ? 1 : 0, CO->GetComponentCount(), CO->GetParameterCount(), SectionIdx, RefNeckZ);
	return CO->IsCompiled();
#else
	return false;
#endif
}

bool UCoHMutableBuilder::BuildAllMutableHeroBases()
{
#if WITH_EDITOR
	const bool bHero = BuildAndCompileDefaultHeroCO();
	const bool bMale = BuildAndCompileCoHBodyCO(TEXT("male"));
	const bool bFem  = BuildAndCompileCoHBodyCO(TEXT("fem"));
	const bool bHuge = BuildAndCompileCoHBodyCO(TEXT("huge"));
	UE_LOG(LogTemp, Log, TEXT("COH_MUTABLE_BASES_BUILT: hero=%d male=%d fem=%d huge=%d"),
		bHero ? 1 : 0, bMale ? 1 : 0, bFem ? 1 : 0, bHuge ? 1 : 0);
	return bHero && bMale && bFem && bHuge;
#else
	return false;
#endif
}

bool UCoHMutableBuilder::BuildMetaHumanHeroPreset(const FString& SourcePresetPath, const FString& TargetHeroName)
{
#if WITH_EDITOR
	if (SourcePresetPath.IsEmpty() || TargetHeroName.IsEmpty() || !GEditor)
	{
		return false;
	}
	UMetaHumanCharacterEditorSubsystem* Sub = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	UMetaHumanCharacter* Src = LoadObject<UMetaHumanCharacter>(nullptr, *SourcePresetPath);
	if (!Sub || !Src)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH MH Builder: missing Subsystem (%d) or Source (%s)"), Sub != nullptr, *SourcePresetPath);
		return false;
	}

	UMetaHumanCharacter* WorkChar = DuplicateObject<UMetaHumanCharacter>(Src, GetTransientPackage(), *TargetHeroName);
	if (!WorkChar)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH MH Builder: failed to duplicate %s"), *SourcePresetPath);
		return false;
	}
	WorkChar->SetFlags(RF_Transient);

	if (!Sub->TryAddObjectToEdit(WorkChar))
	{
		UE_LOG(LogTemp, Error, TEXT("CoH MH Builder: TryAddObjectToEdit failed for %s"), *TargetHeroName);
		return false;
	}

	Sub->UpdateCharacterPreviewMaterial(WorkChar, EMetaHumanCharacterSkinPreviewMaterial::Editable, false);

	FMetaHumanCharacterPreviewAssetOptions POpts;
	POpts.bGenerateMergedHeadAndBodyMesh = false;
	POpts.bGenerateBodyMeasurements = false;
	FMetaHumanCharacterPreviewAssets Preview;
	const bool bGotPreview = Sub->TryGetCharacterPreviewAssets(WorkChar, POpts, Preview);

	if (!bGotPreview || !Preview.BodyMesh || !Preview.FaceMesh)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH MH Builder: TryGetCharacterPreviewAssets failed for %s (bGot=%d Body=%d Face=%d)"),
			*TargetHeroName, bGotPreview ? 1 : 0, Preview.BodyMesh != nullptr, Preview.FaceMesh != nullptr);
		if (Sub->IsObjectAddedForEditing(WorkChar)) Sub->RemoveObjectToEdit(WorkChar);
		return false;
	}

	TMap<UTexture*, EFaceTextureType> FaceTexTypeMap;
	for (const TPair<EFaceTextureType, TObjectPtr<UTexture2D>>& Pair : WorkChar->SynthesizedFaceTextures)
	{
		if (Pair.Value)
		{
			FaceTexTypeMap.Add(Pair.Value.Get(), Pair.Key);
		}
	}

	struct FPkgItem
	{
		UPackage* Pkg = nullptr;
		UObject* Obj = nullptr;
	};
	TArray<FPkgItem> TexSaves, MatSaves, MeshSaves;
	TMap<UTexture*, UTexture*> ClonedTextures;
	TMap<UMaterialInterface*, UMaterialInterface*> ConvertedMats;

	auto IsTransientAsset = [](const UObject* Obj) -> bool
	{
		if (!Obj) return false;
		const UPackage* Out = Obj->GetOutermost();
		return Obj->HasAnyFlags(RF_Transient) || !Out || Out == GetTransientPackage() || Out->GetName().StartsWith(TEXT("/Engine/Transient"));
	};

	auto CloneTransientTexture = [&](UTexture* SrcTex, const FString& TexSubDir) -> UTexture*
	{
		if (!SrcTex || !IsTransientAsset(SrcTex)) return SrcTex;
		if (UTexture** Cached = ClonedTextures.Find(SrcTex)) return *Cached;

		UTexture2D* Src2D = Cast<UTexture2D>(SrcTex);
		if (!Src2D) return SrcTex;

		FString TexName = FPaths::MakeValidFileName(Src2D->GetName());
		if (!TexName.StartsWith(TEXT("T_"))) TexName = TEXT("T_") + TexName;
		const FString TexPkgPath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/%s/%s/%s"), *TargetHeroName, *TexSubDir, *TexName);
		UPackage* TexPkg = CreatePackage(*TexPkgPath);
		if (!TexPkg) return SrcTex;

		UTexture2D* Clone = DuplicateObject<UTexture2D>(Src2D, TexPkg, *TexName);
		if (!Clone) return SrcTex;
		Clone->ClearFlags(RF_Transient);
		Clone->SetFlags(RF_Public | RF_Standalone);

		if (!Clone->Source.IsValid())
		{
			const ERawImageFormat::Type ImgFmt = FImageCoreUtils::GetRawImageFormatForPixelFormat(Clone->GetPixelFormat());
			bool bFilled = false;
			if (const EFaceTextureType* FaceKey = FaceTexTypeMap.Find(SrcTex))
			{
				const TFuture<FSharedBuffer> FutureBuf = WorkChar->GetSynthesizedFaceTextureDataAsync(*FaceKey);
				FutureBuf.Wait();
				const FSharedBuffer& Buf = FutureBuf.Get();
				if (!Buf.IsNull() && ImgFmt != ERawImageFormat::Invalid)
				{
					Clone->Source.Init(FImageView(
						const_cast<void*>(Buf.GetData()),
						Clone->GetSizeX(),
						Clone->GetSizeY(),
						ImgFmt));
					bFilled = Clone->Source.IsValid();
				}
			}
			if (!bFilled && ImgFmt != ERawImageFormat::Invalid && Src2D->GetPlatformData() && Src2D->GetPlatformData()->Mips.Num() > 0)
			{
				FTexture2DMipMap& Mip0 = Src2D->GetPlatformData()->Mips[0];
				const int32 SizeX = Mip0.SizeX;
				const int32 SizeY = Mip0.SizeY;
				const int64 BulkBytes = Mip0.BulkData.GetBulkDataSize();
				const int64 ExpectedBytes = (int64)SizeX * (int64)SizeY * (int64)ERawImageFormat::GetBytesPerPixel(ImgFmt);
				if (SizeX > 0 && SizeY > 0 && BulkBytes >= ExpectedBytes)
				{
					if (const void* RawPixels = Mip0.BulkData.LockReadOnly())
					{
						Clone->Source.Init(FImageView(const_cast<void*>(RawPixels), SizeX, SizeY, ImgFmt));
						Mip0.BulkData.Unlock();
					}
				}
			}
		}

		Clone->PostEditChange();
		Clone->UpdateResource();
		FAssetRegistryModule::AssetCreated(Clone);
		TexPkg->MarkPackageDirty();
		TexSaves.Add({TexPkg, Clone});
		ClonedTextures.Add(SrcTex, Clone);
		return Clone;
	};

	auto ConvertMatToPersistentMIC = [&](UMaterialInterface* OrigMat, const FString& MatSubDir, const FString& MatName) -> UMaterialInterface*
	{
		if (!OrigMat) return nullptr;
		if (!OrigMat->IsA<UMaterialInstanceDynamic>() && !IsTransientAsset(OrigMat))
		{
			return OrigMat;
		}
		if (UMaterialInterface** Cached = ConvertedMats.Find(OrigMat)) return *Cached;

		UMaterialInterface* BaseParent = OrigMat;
		while (UMaterialInstance* AsMI = Cast<UMaterialInstance>(BaseParent))
		{
			if (!AsMI->IsA<UMaterialInstanceDynamic>() && !IsTransientAsset(AsMI))
			{
				break;
			}
			BaseParent = AsMI->Parent;
			if (!BaseParent) break;
		}
		if (!BaseParent || IsTransientAsset(BaseParent))
		{
			BaseParent = OrigMat->GetMaterial();
		}

		const FString MatPkgPath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/%s/%s/%s"), *TargetHeroName, *MatSubDir, *MatName);
		UPackage* MatPkg = CreatePackage(*MatPkgPath);
		if (!MatPkg || !BaseParent) return OrigMat;

		UMaterialInstanceConstant* MIC = NewObject<UMaterialInstanceConstant>(MatPkg, *MatName, RF_Public | RF_Standalone);
		if (!MIC) return OrigMat;
		MIC->SetParentEditorOnly(BaseParent);

		if (UMaterialInstance* SrcMI = Cast<UMaterialInstance>(OrigMat))
		{
			for (const FScalarParameterValue& P : SrcMI->ScalarParameterValues)
			{
				MIC->SetScalarParameterValueEditorOnly(P.ParameterInfo, P.ParameterValue);
			}
			for (const FVectorParameterValue& P : SrcMI->VectorParameterValues)
			{
				MIC->SetVectorParameterValueEditorOnly(P.ParameterInfo, P.ParameterValue);
			}
			for (const FTextureParameterValue& P : SrcMI->TextureParameterValues)
			{
				if (UTexture* Tex = CloneTransientTexture(P.ParameterValue, MatSubDir + TEXT("/Textures")))
				{
					MIC->SetTextureParameterValueEditorOnly(P.ParameterInfo, Tex);
				}
			}
		}

		MIC->PostEditChange();
		FAssetRegistryModule::AssetCreated(MIC);
		MatPkg->MarkPackageDirty();
		MatSaves.Add({MatPkg, MIC});
		ConvertedMats.Add(OrigMat, MIC);
		return MIC;
	};

	auto CloneMeshPackage = [&](USkeletalMesh* SrcMesh, const FString& SubDir, const FString& MeshAssetName, const TCHAR* FallbackPhysPath) -> USkeletalMesh*
	{
		if (!SrcMesh) return nullptr;
		const FString PkgPath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/%s/%s/%s"), *TargetHeroName, *SubDir, *MeshAssetName);
		UPackage* Pkg = CreatePackage(*PkgPath);
		if (!Pkg) return nullptr;

		USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(SrcMesh, Pkg, *MeshAssetName);
		if (!Mesh) return nullptr;
		Mesh->ClearFlags(RF_Transient);
		Mesh->SetFlags(RF_Public | RF_Standalone);

		// Remove transient DNA / asset user data so SavePackage has zero transient object references
		if (const TArray<UAssetUserData*>* AudPtr = Mesh->GetAssetUserDataArray())
		{
			TArray<UAssetUserData*> CopyAud = *AudPtr;
			for (UAssetUserData* D : CopyAud)
			{
				if (D) Mesh->RemoveUserDataOfClass(D->GetClass());
			}
		}

		if (!Mesh->GetPhysicsAsset() || IsTransientAsset(Mesh->GetPhysicsAsset()))
		{
			Mesh->SetPhysicsAsset(LoadObject<UPhysicsAsset>(nullptr, FallbackPhysPath));
		}

		TArray<FSkeletalMaterial>& Mats = Mesh->GetMaterials();
		for (int32 i = 0; i < Mats.Num(); ++i)
		{
			const FString SlotClean = FPaths::MakeValidFileName(Mats[i].MaterialSlotName.ToString());
			const FString MatName = FString::Printf(TEXT("MI_%s_%d_%s"), *SubDir, i, *SlotClean);
			Mats[i].MaterialInterface = ConvertMatToPersistentMIC(Mats[i].MaterialInterface, SubDir + TEXT("/Materials"), MatName);
		}

		Mesh->PostEditChange();
		FAssetRegistryModule::AssetCreated(Mesh);
		Pkg->MarkPackageDirty();
		MeshSaves.Add({Pkg, Mesh});
		return Mesh;
	};

	USkeletalMesh* SavedBody = CloneMeshPackage(
		Preview.BodyMesh,
		TEXT("Body"),
		FString::Printf(TEXT("SKM_%s_BodyMesh"), *TargetHeroName),
		TEXT("/MetaHumanCharacter/Body/IdentityTemplate/PHYS_Body"));
	USkeletalMesh* SavedFace = CloneMeshPackage(
		Preview.FaceMesh,
		TEXT("Face"),
		FString::Printf(TEXT("SKM_%s_FaceMesh"), *TargetHeroName),
		TEXT("/MetaHumanCharacter/Face/PHYS_Face"));

	if (Sub->IsObjectAddedForEditing(WorkChar))
	{
		Sub->RemoveObjectToEdit(WorkChar);
	}

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	int32 SavedCount = 0;
	int32 TotalCount = TexSaves.Num() + MatSaves.Num() + MeshSaves.Num();
	auto SaveList = [&](const TArray<FPkgItem>& Items)
	{
		for (const FPkgItem& Item : Items)
		{
			const FString Filename = FPackageName::LongPackageNameToFilename(Item.Pkg->GetName(), FPackageName::GetAssetPackageExtension());
			if (UPackage::SavePackage(Item.Pkg, Item.Obj, *Filename, SaveArgs))
			{
				++SavedCount;
			}
			else
			{
				UE_LOG(LogTemp, Warning, TEXT("CoH MH Builder: failed to save %s"), *Item.Pkg->GetName());
			}
		}
	};
	SaveList(TexSaves);
	SaveList(MatSaves);
	SaveList(MeshSaves);

	auto LogSkelStats = [](const TCHAR* Tag, USkeletalMesh* Mesh)
	{
		if (!Mesh) return;
		const FBoxSphereBounds B = Mesh->GetBounds();
		const FVector Mn = B.Origin - B.BoxExtent;
		const FVector Mx = B.Origin + B.BoxExtent;
		const int32 HeadIdx = Mesh->GetRefSkeleton().FindBoneIndex(TEXT("head"));
		const FVector HeadLoc = HeadIdx != INDEX_NONE ? Mesh->GetComposedRefPoseMatrix(HeadIdx).GetOrigin() : FVector::ZeroVector;
		UE_LOG(LogTemp, Log, TEXT("CoH MH %s: %s Skel=%s BoundsZ=[%.2f..%.2f] Ext=(%.2f,%.2f,%.2f) Head=(%.2f,%.2f,%.2f) Mats=%d"),
			Tag, *Mesh->GetName(), *GetNameSafe(Mesh->GetSkeleton()), Mn.Z, Mx.Z, B.BoxExtent.X, B.BoxExtent.Y, B.BoxExtent.Z, HeadLoc.X, HeadLoc.Y, HeadLoc.Z, Mesh->GetMaterials().Num());
		for (int32 i = 0; i < Mesh->GetMaterials().Num(); ++i)
		{
			const FSkeletalMaterial& SM = Mesh->GetMaterials()[i];
			FString Vecs, Scals;
			if (SM.MaterialInterface)
			{
				TArray<FMaterialParameterInfo> Infos;
				TArray<FGuid> Ids;
				SM.MaterialInterface->GetAllVectorParameterInfo(Infos, Ids);
				for (const auto& P : Infos) Vecs += P.Name.ToString() + TEXT(",");
				Infos.Reset(); Ids.Reset();
				SM.MaterialInterface->GetAllScalarParameterInfo(Infos, Ids);
				for (const auto& P : Infos) Scals += P.Name.ToString() + TEXT(",");
			}
			UE_LOG(LogTemp, Log, TEXT("  Slot[%d] %s -> %s | Vecs=[%s] Scals=[%s]"),
				i, *SM.MaterialSlotName.ToString(), *GetNameSafe(SM.MaterialInterface), *Vecs, *Scals);
		}
	};
	LogSkelStats(TEXT("Body"), SavedBody);
	LogSkelStats(TEXT("Face"), SavedFace);

	UE_LOG(LogTemp, Log, TEXT("CoH MH Builder: %s generated and saved %d/%d asset(s)"), *TargetHeroName, SavedCount, TotalCount);
	return SavedBody && SavedFace && SavedCount == TotalCount;
#else
	return false;
#endif
}

FBox UCoHMutableBuilder::InspectGroomBounds(const FString& GroomAssetPath)
{
	FBox TotalBounds(ForceInit);
#if WITH_EDITOR
	auto LogSkelHead = [](const TCHAR* Path)
	{
		if (USkeletalMesh* Sk = LoadObject<USkeletalMesh>(nullptr, Path))
		{
			const int32 Idx = Sk->GetRefSkeleton().FindBoneIndex(TEXT("head"));
			const FMatrix M = Idx != INDEX_NONE ? Sk->GetComposedRefPoseMatrix(Idx) : FMatrix::Identity;
			const FVector Loc = M.GetOrigin();
			const FRotator Rot = M.Rotator();
			UE_LOG(LogTemp, Log, TEXT("CoH Groom Diag Mesh %s: head idx=%d loc=(%.3f,%.3f,%.3f) rot=(P=%.2f,Y=%.2f,R=%.2f)"),
				Path, Idx, Loc.X, Loc.Y, Loc.Z, Rot.Pitch, Rot.Yaw, Rot.Roll);
		}
	};
	LogSkelHead(TEXT("/MetaHumanCharacter/Face/SKM_Face"));
	LogSkelHead(TEXT("/MetaHumanCharacter/Optional/Grooms/GroomMesh/MH_Groom_Head"));

	UGroomAsset* Asset = LoadObject<UGroomAsset>(nullptr, *GroomAssetPath);
	if (!Asset)
	{
		UE_LOG(LogTemp, Warning, TEXT("CoH Groom Diag: missing %s"), *GroomAssetPath);
		return TotalBounds;
	}
	const TArray<FHairGroupPlatformData>& Groups = Asset->GetHairGroupsPlatformData();
	for (int32 i = 0; i < Groups.Num(); ++i)
	{
		const FBox& SB = Groups[i].Strands.GetBounds();
		const FBox& GB = Groups[i].Guides.GetBounds();
		if (SB.IsValid) TotalBounds += SB;
		if (!SB.IsValid && GB.IsValid) TotalBounds += GB;
		UE_LOG(LogTemp, Log, TEXT("CoH Groom %s Group[%d]: StrandsValid=%d Min=(%.3f,%.3f,%.3f) Max=(%.3f,%.3f,%.3f) Center=(%.3f,%.3f,%.3f) | GuidesValid=%d MinZ=%.3f MaxZ=%.3f"),
			*Asset->GetName(), i,
			SB.IsValid ? 1 : 0, SB.Min.X, SB.Min.Y, SB.Min.Z, SB.Max.X, SB.Max.Y, SB.Max.Z, SB.GetCenter().X, SB.GetCenter().Y, SB.GetCenter().Z,
			GB.IsValid ? 1 : 0, GB.Min.Z, GB.Max.Z);
	}
#endif
	return TotalBounds;
}

bool UCoHMutableBuilder::BakeHeroMorphTargets(const FString& TargetHeroName)
{
#if WITH_EDITOR
	const FString HeroKey = TargetHeroName.IsEmpty() ? TEXT("MH_Hero_Male") : TargetHeroName;
	const FString BodyPath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/%s/Body/SKM_%s_BodyMesh"), *HeroKey, *HeroKey);
	const FString FacePath = FString::Printf(TEXT("/Game/Characters/MetaHumans/Heroes/%s/Face/SKM_%s_FaceMesh"), *HeroKey, *HeroKey);

	USkeletalMesh* BodyMesh = LoadObject<USkeletalMesh>(nullptr, *BodyPath);
	USkeletalMesh* FaceMesh = LoadObject<USkeletalMesh>(nullptr, *FacePath);
	if (!BodyMesh || !FaceMesh)
	{
		UE_LOG(LogTemp, Error, TEXT("CoH MorphBaker: missing BodyMesh (%s -> %d) or FaceMesh (%s -> %d)"),
			*BodyPath, BodyMesh != nullptr, *FacePath, FaceMesh != nullptr);
		return false;
	}

	auto SmoothStep = [](float Edge0, float Edge1, float X) -> float
	{
		if (FMath::IsNearlyEqual(Edge0, Edge1)) return X >= Edge1 ? 1.f : 0.f;
		const float T = FMath::Clamp((X - Edge0) / (Edge1 - Edge0), 0.f, 1.f);
		return T * T * (3.f - 2.f * T);
	};

	auto Gauss = [](float Dist, float Radius) -> float
	{
		if (Radius <= KINDA_SMALL_NUMBER) return 0.f;
		const float R = Dist / Radius;
		return FMath::Exp(-R * R);
	};

	auto ClosestPointParam = [](const FVector3f& P, const FVector3f& A, const FVector3f& B, float& OutT, FVector3f& OutRadialDir) -> float
	{
		const FVector3f AB = B - A;
		const float LenSq = AB.SizeSquared();
		if (LenSq < 1e-4f)
		{
			OutT = 0.f;
			OutRadialDir = (P - A).GetSafeNormal();
			return (P - A).Size();
		}
		OutT = FMath::Clamp(FVector3f::DotProduct(P - A, AB) / LenSq, 0.f, 1.f);
		const FVector3f Closest = A + AB * OutT;
		const FVector3f Diff = P - Closest;
		const float D = Diff.Size();
		OutRadialDir = D > 1e-4f ? (Diff / D) : FVector3f::ZeroVector;
		return D;
	};

	auto QuantizeKey = [](const FVector3f& P) -> FIntVector
	{
		return FIntVector(FMath::RoundToInt(P.X * 100.f), FMath::RoundToInt(P.Y * 100.f), FMath::RoundToInt(P.Z * 100.f));
	};

	auto FindBonePos = [](const USkeletalMesh* Mesh, std::initializer_list<const TCHAR*> Candidates, const FVector3f& Fallback) -> FVector3f
	{
		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		for (const TCHAR* Cand : Candidates)
		{
			const int32 Idx = Ref.FindBoneIndex(FName(Cand));
			if (Idx != INDEX_NONE)
			{
				return FVector3f(Mesh->GetComposedRefPoseMatrix(Idx).GetOrigin());
			}
		}
		for (int32 i = 0; i < Ref.GetNum(); ++i)
		{
			const FString BName = Ref.GetBoneName(i).ToString();
			for (const TCHAR* Cand : Candidates)
			{
				if (BName.Equals(Cand, ESearchCase::IgnoreCase))
				{
					return FVector3f(Mesh->GetComposedRefPoseMatrix(i).GetOrigin());
				}
			}
		}
		return Fallback;
	};

	// =========================================================================
	// PART 1: BODY MORPHS (24 morphs on BodyMesh)
	// =========================================================================
	enum EBoneGroup
	{
		BG_Torso = 0,
		BG_Pelvis,
		BG_Neck,
		BG_ClavL, BG_ClavR,
		BG_UpArmL, BG_UpArmR,
		BG_LoArmL, BG_LoArmR,
		BG_HandL, BG_HandR,
		BG_ThighL, BG_ThighR,
		BG_CalfL, BG_CalfR,
		BG_FootL, BG_FootR,
		BG_Count
	};

	struct FBodyRigMeta
	{
		FVector3f UpAxis, RightAxis, ForwardAxis;
		FVector3f Pelvis, Spine1, Spine2, Spine3, Spine4, Spine5, Neck1, Neck2, Head;
		FVector3f ClavL, ClavR, UpArmL, UpArmR, LoArmL, LoArmR, HandL, HandR;
		FVector3f ThighL, ThighR, CalfL, CalfR, FootL, FootR, BallL;
		float MinZ = 0.f, MaxZ = 180.f, ScaleH = 1.f;
		TArray<int32> BoneToGroup;
	};

	auto BuildBodyRigMeta = [&](const USkeletalMesh* Mesh) -> FBodyRigMeta
	{
		FBodyRigMeta M;
		M.Pelvis = FindBonePos(Mesh, {TEXT("pelvis")}, FVector3f(0, 0, 95));
		M.Spine1 = FindBonePos(Mesh, {TEXT("spine_01")}, M.Pelvis + FVector3f(0, 0, 8));
		M.Spine2 = FindBonePos(Mesh, {TEXT("spine_02")}, M.Pelvis + FVector3f(0, 0, 16));
		M.Spine3 = FindBonePos(Mesh, {TEXT("spine_03")}, M.Pelvis + FVector3f(0, 0, 26));
		M.Spine4 = FindBonePos(Mesh, {TEXT("spine_04")}, M.Pelvis + FVector3f(0, 0, 36));
		M.Spine5 = FindBonePos(Mesh, {TEXT("spine_05")}, M.Pelvis + FVector3f(0, 0, 44));
		M.Neck1  = FindBonePos(Mesh, {TEXT("neck_01")},  M.Pelvis + FVector3f(0, 0, 52));
		M.Neck2  = FindBonePos(Mesh, {TEXT("neck_02")},  M.Neck1 + FVector3f(0, 0, 6));
		M.Head   = FindBonePos(Mesh, {TEXT("head")},     M.Neck2 + FVector3f(0, 0, 8));

		M.ClavL  = FindBonePos(Mesh, {TEXT("clavicle_l")}, M.Spine5 + FVector3f(5, 0, 2));
		M.ClavR  = FindBonePos(Mesh, {TEXT("clavicle_r")}, M.Spine5 + FVector3f(-5, 0, 2));
		M.UpArmL = FindBonePos(Mesh, {TEXT("upperarm_l")}, M.Spine5 + FVector3f(18, 0, 0));
		M.UpArmR = FindBonePos(Mesh, {TEXT("upperarm_r")}, M.Spine5 + FVector3f(-18, 0, 0));
		M.LoArmL = FindBonePos(Mesh, {TEXT("lowerarm_l")}, M.UpArmL + FVector3f(18, 0, -18));
		M.LoArmR = FindBonePos(Mesh, {TEXT("lowerarm_r")}, M.UpArmR + FVector3f(-18, 0, -18));
		M.HandL  = FindBonePos(Mesh, {TEXT("hand_l")},     M.LoArmL + FVector3f(16, 0, -16));
		M.HandR  = FindBonePos(Mesh, {TEXT("hand_r")},     M.LoArmR + FVector3f(-16, 0, -16));

		M.ThighL = FindBonePos(Mesh, {TEXT("thigh_l")}, M.Pelvis + FVector3f(9, 0, -6));
		M.ThighR = FindBonePos(Mesh, {TEXT("thigh_r")}, M.Pelvis + FVector3f(-9, 0, -6));
		M.CalfL  = FindBonePos(Mesh, {TEXT("calf_l")},  M.ThighL + FVector3f(0, 0, -42));
		M.CalfR  = FindBonePos(Mesh, {TEXT("calf_r")},  M.ThighR + FVector3f(0, 0, -42));
		M.FootL  = FindBonePos(Mesh, {TEXT("foot_l")},  M.CalfL + FVector3f(0, 0, -40));
		M.FootR  = FindBonePos(Mesh, {TEXT("foot_r")},  M.CalfR + FVector3f(0, 0, -40));
		M.BallL  = FindBonePos(Mesh, {TEXT("ball_l")},  M.FootL + FVector3f(0, 12, -5));

		M.UpAxis = (M.Neck1 - M.Pelvis).GetSafeNormal();
		if (M.UpAxis.IsNearlyZero()) M.UpAxis = FVector3f(0, 0, 1);
		M.RightAxis = (M.UpArmR - M.UpArmL).GetSafeNormal();
		if (M.RightAxis.IsNearlyZero()) M.RightAxis = FVector3f(-1, 0, 0);
		M.ForwardAxis = FVector3f::CrossProduct(M.UpAxis, M.RightAxis).GetSafeNormal();
		if (M.ForwardAxis.IsNearlyZero()) M.ForwardAxis = FVector3f(0, 1, 0);
		if (FVector3f::DotProduct(M.ForwardAxis, M.BallL - M.FootL) < 0.f)
		{
			M.ForwardAxis = -M.ForwardAxis;
		}
		M.RightAxis = FVector3f::CrossProduct(M.ForwardAxis, M.UpAxis).GetSafeNormal();

		const FBoxSphereBounds B = Mesh->GetBounds();
		M.MinZ = B.Origin.Z - B.BoxExtent.Z;
		M.MaxZ = B.Origin.Z + B.BoxExtent.Z;
		M.ScaleH = FMath::Clamp((M.MaxZ - M.MinZ) / 178.f, 0.80f, 1.25f);

		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		M.BoneToGroup.Init(-1, Ref.GetNum());
		for (int32 i = 0; i < Ref.GetNum(); ++i)
		{
			const FString N = Ref.GetBoneName(i).ToString().ToLower();
			const bool bL = N.EndsWith(TEXT("_l")) || N.Contains(TEXT("_l_"));
			const bool bR = N.EndsWith(TEXT("_r")) || N.Contains(TEXT("_r_"));
			if (N.Contains(TEXT("spine")) || N.Contains(TEXT("rib")) || N.Contains(TEXT("pectoral")) || N.Contains(TEXT("latissimus")))
				M.BoneToGroup[i] = BG_Torso;
			else if (N.Contains(TEXT("pelvis")) || N.Contains(TEXT("glute")))
				M.BoneToGroup[i] = BG_Pelvis;
			else if (N.Contains(TEXT("neck")) || N.Contains(TEXT("head")))
				M.BoneToGroup[i] = BG_Neck;
			else if (N.Contains(TEXT("clavicle")) || N.Contains(TEXT("trapezius")))
				M.BoneToGroup[i] = bL ? BG_ClavL : (bR ? BG_ClavR : BG_Torso);
			else if (N.Contains(TEXT("upperarm")) || N.Contains(TEXT("bicep")) || N.Contains(TEXT("tricep")) || N.Contains(TEXT("deltoid")) || N.Contains(TEXT("shoulder")))
				M.BoneToGroup[i] = bL ? BG_UpArmL : BG_UpArmR;
			else if (N.Contains(TEXT("lowerarm")) || N.Contains(TEXT("forearm")) || N.Contains(TEXT("wrist")))
				M.BoneToGroup[i] = bL ? BG_LoArmL : BG_LoArmR;
			else if (N.Contains(TEXT("hand")) || N.Contains(TEXT("thumb")) || N.Contains(TEXT("index")) || N.Contains(TEXT("middle")) || N.Contains(TEXT("ring")) || N.Contains(TEXT("pinky")) || N.Contains(TEXT("metacarpal")))
				M.BoneToGroup[i] = bL ? BG_HandL : BG_HandR;
			else if (N.Contains(TEXT("thigh")) || N.Contains(TEXT("quad")) || N.Contains(TEXT("hip")) || N.Contains(TEXT("knee")))
				M.BoneToGroup[i] = bL ? BG_ThighL : BG_ThighR;
			else if (N.Contains(TEXT("calf")) || N.Contains(TEXT("ankle")))
				M.BoneToGroup[i] = bL ? BG_CalfL : BG_CalfR;
			else if (N.Contains(TEXT("foot")) || N.Contains(TEXT("ball")) || N.Contains(TEXT("toe")) || N.Contains(TEXT("heel")))
				M.BoneToGroup[i] = bL ? BG_FootL : BG_FootR;
		}
		return M;
	};

	const FBodyRigMeta BM = BuildBodyRigMeta(BodyMesh);

	auto IsHeadSkinSlotName = [](const FString& SlotName) -> bool
	{
		const FString L = SlotName.ToLower();
		if (L.Contains(TEXT("eye")) || L.Contains(TEXT("teeth")) || L.Contains(TEXT("saliva")) ||
			L.Contains(TEXT("lash")) || L.Contains(TEXT("cartilage")) || L.Contains(TEXT("edge")) ||
			L.Contains(TEXT("lacrimal")) || L.Contains(TEXT("occlusion")))
		{
			return false;
		}
		return L.Contains(TEXT("head")) || L.Contains(TEXT("skin")) || L.Contains(TEXT("face"));
	};

	// Extract the exact scoop-neck collar seam where BodyMesh LOD0 meets FaceMesh LOD0 head-skin
	TArray<FVector3f> SeamPoints;
	{
		TMap<FIntVector, TArray<FVector3f>> BodyCollarGrid;
		auto AddBodyCand = [&](const FVector3f& P)
		{
			if (P.Z <= BM.Spine3.Z) return;
			const FIntVector C(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
			BodyCollarGrid.FindOrAdd(C).Add(P);
		};
		if (BodyMesh->HasMeshDescription(0))
		{
			if (const FMeshDescription* BMD = BodyMesh->GetMeshDescription(0))
			{
				const auto BPos = BMD->GetVertexPositions();
				for (const FVertexID VID : BMD->Vertices().GetElementIDs()) AddBodyCand(BPos[VID]);
			}
		}
		else if (FSkeletalMeshModel* BImp = BodyMesh->GetImportedModel(); BImp && BImp->LODModels.Num() > 0)
		{
			for (const FSkelMeshSection& Sec : BImp->LODModels[0].Sections)
			{
				for (const FSoftSkinVertex& V : Sec.SoftVertices) AddBodyCand(V.Position);
			}
		}

		TSet<FIntVector> SeenSeamCells;
		auto CheckFaceCand = [&](const FVector3f& P)
		{
			const FIntVector C(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
			for (int32 dx = -1; dx <= 1; ++dx)
			for (int32 dy = -1; dy <= 1; ++dy)
			for (int32 dz = -1; dz <= 1; ++dz)
			{
				if (const TArray<FVector3f>* List = BodyCollarGrid.Find(C + FIntVector(dx, dy, dz)))
				{
					for (const FVector3f& BP : *List)
					{
						if ((BP - P).SizeSquared() <= 0.8f * 0.8f)
						{
							const FIntVector SeamKey(FMath::RoundToInt(BP.X * 4.f), FMath::RoundToInt(BP.Y * 4.f), FMath::RoundToInt(BP.Z * 4.f));
							if (!SeenSeamCells.Contains(SeamKey))
							{
								SeenSeamCells.Add(SeamKey);
								SeamPoints.Add(BP);
							}
							return;
						}
					}
				}
			}
		};
		if (FaceMesh->HasMeshDescription(0))
		{
			if (const FMeshDescription* FMD = FaceMesh->GetMeshDescription(0))
			{
				FStaticMeshConstAttributes FStatic(*FMD);
				const auto FPos = FMD->GetVertexPositions();
				const auto PGMatNames = FStatic.GetPolygonGroupMaterialSlotNames();
				const TArray<FSkeletalMaterial>& FaceMats = FaceMesh->GetMaterials();
				TMap<FPolygonGroupID, bool> SkinPGs;
				for (const FPolygonGroupID PG : FMD->PolygonGroups().GetElementIDs())
				{
					FString Slot = PGMatNames.IsValid() ? PGMatNames[PG].ToString() : FString();
					if ((Slot.IsEmpty() || Slot.Equals(TEXT("None"), ESearchCase::IgnoreCase)) && FaceMats.IsValidIndex(PG.GetValue()))
						Slot = FaceMats[PG.GetValue()].MaterialSlotName.ToString();
					SkinPGs.Add(PG, IsHeadSkinSlotName(Slot));
				}
				TSet<FVertexID> SeenVIDs;
				for (const FTriangleID TriID : FMD->Triangles().GetElementIDs())
				{
					const bool* bSkin = SkinPGs.Find(FMD->GetTrianglePolygonGroup(TriID));
					if (!bSkin || !*bSkin) continue;
					for (const FVertexID VID : FMD->GetTriangleVertices(TriID))
					{
						if (!SeenVIDs.Contains(VID)) { SeenVIDs.Add(VID); CheckFaceCand(FPos[VID]); }
					}
				}
			}
		}
		else if (FSkeletalMeshModel* FImp = FaceMesh->GetImportedModel(); FImp && FImp->LODModels.Num() > 0)
		{
			const TArray<FSkeletalMaterial>& FaceMats = FaceMesh->GetMaterials();
			for (const FSkelMeshSection& Sec : FImp->LODModels[0].Sections)
			{
				const FString Slot = FaceMats.IsValidIndex(Sec.MaterialIndex) ? FaceMats[Sec.MaterialIndex].MaterialSlotName.ToString() : FString();
				if (!IsHeadSkinSlotName(Slot)) continue;
				for (const FSoftSkinVertex& V : Sec.SoftVertices) CheckFaceCand(V.Position);
			}
		}
		UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker [%s]: Spine5Z=%.2f Neck1Z=%.2f Neck2Z=%.2f HeadZ=%.2f SeamPoints=%d"),
			*HeroKey, BM.Spine5.Z, BM.Neck1.Z, BM.Neck2.Z, BM.Head.Z, SeamPoints.Num());
	}

	auto DistToCollarSeam = [&](const FVector3f& P) -> float
	{
		if (SeamPoints.IsEmpty()) return FMath::Abs(P.Z - BM.Spine5.Z);
		float BestSq = FLT_MAX;
		for (const FVector3f& SP : SeamPoints)
		{
			BestSq = FMath::Min(BestSq, (P - SP).SizeSquared());
		}
		return FMath::Sqrt(BestSq);
	};

	auto ComputeSpatialCollarWeights = [&](const FVector3f& P, float OutG[BG_Count])
	{
		for (int32 k = 0; k < BG_Count; ++k) OutG[k] = 0.f;
		const float S = BM.ScaleH;
		const FVector3f TorsoC = (BM.Pelvis + BM.Spine5) * 0.5f;
		const float Rx = FVector3f::DotProduct(P - TorsoC, BM.RightAxis);
		const float UpArmLat = FMath::Max(12.f * S, FMath::Abs(FVector3f::DotProduct(BM.UpArmR - TorsoC, BM.RightAxis)));
		const float ArmL = SmoothStep(UpArmLat * 0.72f, UpArmLat * 1.05f, -Rx);
		const float ArmR = SmoothStep(UpArmLat * 0.72f, UpArmLat * 1.05f, Rx);
		const float WNeck = SmoothStep(BM.Spine5.Z - 2.f * S, BM.Neck1.Z + 2.f * S, P.Z) * SmoothStep(12.f * S, 4.f * S, FMath::Abs(Rx));
		const float ClavMask = (1.f - FMath::Clamp(ArmL + ArmR, 0.f, 1.f)) * SmoothStep(3.f * S, 10.f * S, FMath::Abs(Rx)) * SmoothStep(BM.Spine3.Z, BM.Spine5.Z, P.Z);
		const float ClavL = Rx < 0.f ? ClavMask : 0.f;
		const float ClavR = Rx >= 0.f ? ClavMask : 0.f;
		const float WTorso = FMath::Max(0.15f, 1.f - FMath::Clamp(ArmL + ArmR + WNeck * 0.75f + ClavMask * 0.5f, 0.f, 0.95f));
		OutG[BG_UpArmL] = ArmL;
		OutG[BG_UpArmR] = ArmR;
		OutG[BG_Neck]   = WNeck;
		OutG[BG_ClavL]  = ClavL;
		OutG[BG_ClavR]  = ClavR;
		OutG[BG_Torso]  = WTorso;
		float Sum = 0.f;
		for (int32 k = 0; k < BG_Count; ++k) Sum += OutG[k];
		if (Sum > 1e-4f) { for (int32 k = 0; k < BG_Count; ++k) OutG[k] /= Sum; }
		else OutG[BG_Torso] = 1.f;
	};

	static const TCHAR* BodyMorphNames[24] = {
		TEXT("Shoulders_Width"), TEXT("Delts_Mass"), TEXT("Traps_Mass"), TEXT("Neck_Thickness"),
		TEXT("Chest_Pecs"), TEXT("Bust_Volume"), TEXT("Lats_Width"), TEXT("Upper_Back"),
		TEXT("Biceps_Mass"), TEXT("Triceps_Mass"), TEXT("Forearms_Mass"), TEXT("Waist_Slim"),
		TEXT("Abs_Definition"), TEXT("Belly_Mass"), TEXT("Hips_Width"), TEXT("Glutes_Mass"),
		TEXT("Thighs_Mass"), TEXT("Calves_Mass"),
		TEXT("Muscular"), TEXT("Colossus"), TEXT("Heroic_VTaper"), TEXT("Slim"), TEXT("Heavy_Brawler"), TEXT("Athletic_Tone")
	};

	auto ComputeBodyMorphsAtPoint = [&](const FVector3f& P, const float RawG[BG_Count], float DistToSeam, bool bUsePureSpatial, FVector3f OutDeltas[24])
	{
		for (int32 i = 0; i < 24; ++i) OutDeltas[i] = FVector3f::ZeroVector;

		// Smoothly fade body morphs only above lower neck (Head.Z - 1.5 cm), keeping scoop-neck collar at 1.0 on BOTH BodyMesh and FaceMesh!
		const float HeadFade = SmoothStep(BM.Head.Z - 1.5f, BM.Neck1.Z + 1.5f, P.Z);
		if (HeadFade <= 0.001f) return;

		float SpatialG[BG_Count];
		ComputeSpatialCollarWeights(P, SpatialG);
		const float CollarBlend = bUsePureSpatial ? 1.f : SmoothStep(10.0f, 1.5f, DistToSeam);
		float G[BG_Count];
		for (int32 k = 0; k < BG_Count; ++k)
		{
			G[k] = FMath::Lerp(RawG[k], SpatialG[k], CollarBlend);
		}

		const float WTorso  = G[BG_Torso];
		const float WPelvis = G[BG_Pelvis];
		const float WNeck   = G[BG_Neck];
		const float WClav   = G[BG_ClavL] + G[BG_ClavR];
		const float WUpArmL = G[BG_UpArmL];
		const float WUpArmR = G[BG_UpArmR];
		const float WLoArmL = G[BG_LoArmL];
		const float WLoArmR = G[BG_LoArmR];
		const float WHand   = G[BG_HandL] + G[BG_HandR];
		const float WThighL = G[BG_ThighL];
		const float WThighR = G[BG_ThighR];
		const float WCalfL  = G[BG_CalfL];
		const float WCalfR  = G[BG_CalfR];
		const float WFoot   = G[BG_FootL] + G[BG_FootR];

		const float WristFade = FMath::Clamp(1.f - WHand * 3.0f, 0.f, 1.f);
		const float AnkleFade = FMath::Clamp(1.f - WFoot * 3.0f, 0.f, 1.f) * SmoothStep(BM.FootL.Z + 1.5f, BM.FootL.Z + 7.f, P.Z);

		const FVector3f TorsoCenter = (BM.Pelvis + BM.Spine5) * 0.5f;
		const float RightSigned = FVector3f::DotProduct(P - TorsoCenter, BM.RightAxis);
		const float SideSign = RightSigned >= 0.f ? 1.f : -1.f;
		const FVector3f LatDir = BM.RightAxis * SideSign;
		const float S = BM.ScaleH;

		// Spine radial
		float TSpine = 0.f;
		FVector3f SpineRad;
		ClosestPointParam(P, BM.Pelvis, BM.Neck1, TSpine, SpineRad);
		const float FwdDotSpine = FVector3f::DotProduct(SpineRad, BM.ForwardAxis);
		const float LatAbsSpine = FMath::Abs(FVector3f::DotProduct(SpineRad, BM.RightAxis));

		// Neck radial
		float TNeck = 0.f;
		FVector3f NeckRad;
		ClosestPointParam(P, BM.Neck1 - FVector3f(0, 0, 2.f), BM.Neck2 + FVector3f(0, 0, 4.f), TNeck, NeckRad);

		// Shoulders / Arms / Forearms / Legs closest segments
		float TUpL = 0.f, TUpR = 0.f, TLoL = 0.f, TLoR = 0.f, TThL = 0.f, TThR = 0.f, TCaL = 0.f, TCaR = 0.f;
		FVector3f RUpL, RUpR, RLoL, RLoR, RThL, RThR, RCaL, RCaR;
		ClosestPointParam(P, BM.UpArmL, BM.LoArmL, TUpL, RUpL);
		ClosestPointParam(P, BM.UpArmR, BM.LoArmR, TUpR, RUpR);
		ClosestPointParam(P, BM.LoArmL, BM.HandL,  TLoL, RLoL);
		ClosestPointParam(P, BM.LoArmR, BM.HandR,  TLoR, RLoR);
		ClosestPointParam(P, BM.ThighL, BM.CalfL,  TThL, RThL);
		ClosestPointParam(P, BM.ThighR, BM.CalfR,  TThR, RThR);
		ClosestPointParam(P, BM.CalfL,  BM.FootL,  TCaL, RCaL);
		ClosestPointParam(P, BM.CalfR,  BM.FootR,  TCaR, RCaR);

		// [0] Shoulders_Width (smooth lateral sweep across upper torso, clavicles, and upper arms)
		{
			const float WShArm = (WUpArmL + WUpArmR) * SmoothStep(0.70f, 0.05f, FMath::Min(WUpArmL > 0.1f ? TUpL : 1.f, WUpArmR > 0.1f ? TUpR : 1.f));
			const float WShTorso = (WTorso + WClav) * SmoothStep(BM.Spine3.Z, BM.Spine5.Z, P.Z) * SmoothStep(5.f * S, 15.f * S, FMath::Abs(RightSigned));
			const float MSh = FMath::Clamp(WShArm + WShTorso, 0.f, 1.f);
			OutDeltas[0] = (LatDir * 1.65f + (RUpL * WUpArmL + RUpR * WUpArmR) * 0.55f) * (MSh * S * WristFade);
		}

		// [1] Delts_Mass (natural rounded deltoid cap without boxy flat top)
		{
			const float DL = WUpArmL * (0.35f + 0.65f * SmoothStep(0.55f, 0.05f, TUpL)) * Gauss((P - BM.UpArmL).Size(), 15.f * S);
			const float DR = WUpArmR * (0.35f + 0.65f * SmoothStep(0.55f, 0.05f, TUpR)) * Gauss((P - BM.UpArmR).Size(), 15.f * S);
			OutDeltas[1] = (RUpL * DL + RUpR * DR) * (1.55f * S);
		}

		// [2] Traps_Mass (smooth anatomical slope from neck to clavicles)
		{
			const float MidBand = Gauss(FMath::Abs(RightSigned) - 6.5f * S, 9.0f * S);
			const float HeightBand = SmoothStep(BM.Spine4.Z - 2.f * S, BM.Neck1.Z - 2.f * S, P.Z) * SmoothStep(BM.Neck2.Z + 2.f * S, BM.Neck1.Z, P.Z);
			const float BackBias = FMath::Clamp(0.55f - FwdDotSpine * 0.35f, 0.20f, 0.90f);
			const float WTr = FMath::Clamp(WNeck * 0.75f + WClav + WTorso * 0.65f, 0.f, 1.f) * MidBand * HeightBand * BackBias;
			OutDeltas[2] = (BM.UpAxis * 0.90f - BM.ForwardAxis * 0.55f + LatDir * 0.45f) * (WTr * S);
		}

		// [3] Neck_Thickness
		{
			const float HNeck = SmoothStep(BM.Spine5.Z - 2.f * S, BM.Neck1.Z, P.Z) * SmoothStep(BM.Head.Z + 2.f * S, BM.Neck2.Z, P.Z);
			OutDeltas[3] = NeckRad * (FMath::Clamp(WNeck + WClav * 0.3f, 0.f, 1.f) * HNeck * 1.15f * S);
		}

		// [4] Chest_Pecs (torso bone-weighted so inner arms are never affected)
		{
			const float ChestZ = SmoothStep(BM.Spine2.Z + 1.f * S, BM.Spine4.Z, P.Z) * SmoothStep(BM.Neck1.Z, BM.Spine4.Z + 3.f * S, P.Z);
			const float FrontMask = SmoothStep(-0.05f, 0.55f, FwdDotSpine);
			const float WidthMask = SmoothStep(21.f * S, 9.f * S, FMath::Abs(RightSigned));
			const float SternumGap = SmoothStep(0.4f * S, 3.8f * S, FMath::Abs(RightSigned));
			const float WCh = (WTorso + WClav * 0.35f) * ChestZ * FrontMask * WidthMask * (0.50f + 0.50f * SternumGap);
			OutDeltas[4] = (BM.ForwardAxis * 2.20f + LatDir * 0.45f - BM.UpAxis * 0.15f) * (WCh * S);
		}

		// [5] Bust_Volume
		{
			const float BustCenterZ = FMath::Lerp(BM.Spine3.Z, BM.Spine4.Z, 0.55f);
			const float ChestMask = WTorso * SmoothStep(0.15f, 0.65f, FwdDotSpine);
			const float DLeft = (P - (TorsoCenter + BM.UpAxis * (BustCenterZ - TorsoCenter.Z) - BM.RightAxis * (8.5f * S) + BM.ForwardAxis * (10.f * S))).Size();
			const float DRight = (P - (TorsoCenter + BM.UpAxis * (BustCenterZ - TorsoCenter.Z) + BM.RightAxis * (8.5f * S) + BM.ForwardAxis * (10.f * S))).Size();
			const float Lobe = FMath::Max(Gauss(DLeft, 9.5f * S), Gauss(DRight, 9.5f * S));
			OutDeltas[5] = (BM.ForwardAxis * 2.8f + LatDir * 0.45f - BM.UpAxis * 0.45f) * (ChestMask * Lobe * S);
		}

		// [6] Lats_Width (Torso-only lateral flare below armpit!)
		{
			const float LatZ = SmoothStep(BM.Spine1.Z - 2.f * S, BM.Spine3.Z + 2.f * S, P.Z) * SmoothStep(BM.Spine5.Z + 4.f * S, BM.Spine4.Z, P.Z);
			const float SideMask = SmoothStep(0.20f, 0.72f, LatAbsSpine) * SmoothStep(0.45f, -0.35f, FwdDotSpine);
			const float WLats = WTorso * LatZ * SideMask;
			OutDeltas[6] = (LatDir * 2.15f - BM.ForwardAxis * 0.65f) * (WLats * S);
		}

		// [7] Upper_Back
		{
			const float BackZ = SmoothStep(BM.Spine2.Z, BM.Spine4.Z, P.Z) * SmoothStep(BM.Neck1.Z, BM.Spine5.Z, P.Z);
			const float BackMask = (WTorso + WClav * 0.35f) * SmoothStep(-0.05f, -0.60f, FwdDotSpine);
			OutDeltas[7] = (-BM.ForwardAxis * 1.75f + LatDir * 0.45f) * (BackMask * BackZ * S);
		}

		// [8] Biceps_Mass (continuous thickness through shoulder & elbow, peaking mid-bicep)
		{
			auto CalcBi = [&](float ArmW, float TArm, const FVector3f& Rad) -> FVector3f
			{
				const float MidBell = SmoothStep(0.05f, 0.35f, TArm) * SmoothStep(0.98f, 0.65f, TArm);
				const float Env = 0.45f + 0.55f * MidBell;
				const float FrontOuter = 0.55f + 0.45f * FMath::Max(0.f, FVector3f::DotProduct(Rad, BM.ForwardAxis));
				return Rad * (ArmW * Env * FrontOuter * 1.45f * S);
			};
			OutDeltas[8] = (CalcBi(WUpArmL, TUpL, RUpL) + CalcBi(WUpArmR, TUpR, RUpR)) * WristFade;
		}

		// [9] Triceps_Mass (continuous thickness through shoulder & elbow)
		{
			auto CalcTri = [&](float ArmW, float TArm, const FVector3f& Rad) -> FVector3f
			{
				const float MidBell = SmoothStep(0.05f, 0.35f, TArm) * SmoothStep(0.98f, 0.65f, TArm);
				const float Env = 0.45f + 0.55f * MidBell;
				const float BackOuter = 0.55f + 0.45f * FMath::Max(0.f, FVector3f::DotProduct(Rad, -BM.ForwardAxis));
				return Rad * (ArmW * Env * BackOuter * 1.45f * S);
			};
			OutDeltas[9] = (CalcTri(WUpArmL, TUpL, RUpL) + CalcTri(WUpArmR, TUpR, RUpR)) * WristFade;
		}

		// [10] Forearms_Mass (flows smoothly from elbow, fading cleanly at wrist)
		{
			auto CalcFA = [&](float ArmW, float TArm, const FVector3f& Rad) -> FVector3f
			{
				const float Env = (0.55f + 0.45f * SmoothStep(0.05f, 0.32f, TArm)) * SmoothStep(0.88f, 0.45f, TArm);
				return Rad * (ArmW * Env * 1.25f * S);
			};
			OutDeltas[10] = (CalcFA(WLoArmL, TLoL, RLoL) + CalcFA(WLoArmR, TLoR, RLoR)) * WristFade;
		}

		// [11] Waist_Slim (inward cinch around Spine1..Spine2)
		{
			const float WaistZ = SmoothStep(BM.Pelvis.Z - 2.f * S, BM.Spine1.Z + 2.f * S, P.Z) * SmoothStep(BM.Spine3.Z + 4.f * S, BM.Spine2.Z, P.Z);
			const float WaistMask = FMath::Clamp(WTorso + WPelvis * 0.45f, 0.f, 1.f) * WaistZ;
			OutDeltas[11] = (-BM.RightAxis * FVector3f::DotProduct(SpineRad, BM.RightAxis) * 1.8f - BM.ForwardAxis * FVector3f::DotProduct(SpineRad, BM.ForwardAxis) * 1.0f) * (WaistMask * S);
		}

		// [12] Abs_Definition (6-pack contour on anterior core)
		{
			const float AbsZ = SmoothStep(BM.Pelvis.Z + 1.f * S, BM.Spine1.Z + 2.f * S, P.Z) * SmoothStep(BM.Spine3.Z + 5.f * S, BM.Spine3.Z - 1.f * S, P.Z);
			const float CenterMask = Gauss(FMath::Abs(RightSigned), 8.f * S) * SmoothStep(0.25f, 0.72f, FwdDotSpine);
			const float RowWave = 0.65f + 0.35f * FMath::Cos(((P.Z - BM.Spine1.Z) / (7.5f * S)) * UE_TWO_PI);
			const float LineaAlba = 0.45f + 0.55f * SmoothStep(0.3f * S, 2.2f * S, FMath::Abs(RightSigned));
			const float WAbs = (WTorso + WPelvis * 0.35f) * AbsZ * CenterMask * RowWave * LineaAlba;
			OutDeltas[12] = BM.ForwardAxis * (WAbs * 1.15f * S);
		}

		// [13] Belly_Mass
		{
			const float BellyZ = SmoothStep(BM.Pelvis.Z - 5.f * S, BM.Spine1.Z, P.Z) * SmoothStep(BM.Spine3.Z + 4.f * S, BM.Spine1.Z + 4.f * S, P.Z);
			const float FrontMask = SmoothStep(-0.15f, 0.55f, FwdDotSpine);
			const float WBel = FMath::Clamp(WTorso + WPelvis * 0.7f, 0.f, 1.f) * BellyZ * (0.35f + 0.65f * FrontMask);
			OutDeltas[13] = (BM.ForwardAxis * 3.2f + LatDir * 1.4f) * (WBel * S);
		}

		// [14] Hips_Width
		{
			const float HipZ = SmoothStep(BM.ThighL.Z - 12.f * S, BM.Pelvis.Z, P.Z) * SmoothStep(BM.Spine2.Z, BM.Pelvis.Z + 3.f * S, P.Z);
			const float WHip = FMath::Clamp(WPelvis + WThighL * 0.45f + WThighR * 0.45f + WTorso * 0.25f, 0.f, 1.f) * HipZ * SmoothStep(0.2f, 0.75f, LatAbsSpine);
			OutDeltas[14] = LatDir * (WHip * 2.0f * S);
		}

		// [15] Glutes_Mass
		{
			const float GluteZ = SmoothStep(BM.ThighL.Z - 14.f * S, BM.ThighL.Z - 2.f * S, P.Z) * SmoothStep(BM.Spine1.Z + 4.f * S, BM.Pelvis.Z + 1.f * S, P.Z);
			const float BackMask = SmoothStep(-0.15f, -0.68f, FwdDotSpine);
			const float WGl = FMath::Clamp(WPelvis + WThighL * 0.6f + WThighR * 0.6f, 0.f, 1.f) * GluteZ * BackMask;
			OutDeltas[15] = (-BM.ForwardAxis * 2.2f + LatDir * 0.45f) * (WGl * S);
		}

		// [16] Thighs_Mass (continuous thickness through hip & knee, no pinched joints)
		{
			auto CalcThigh = [&](float ThW, float TTh, const FVector3f& Rad) -> FVector3f
			{
				const float MidBell = SmoothStep(0.02f, 0.28f, TTh) * SmoothStep(1.00f, 0.68f, TTh);
				const float Env = 0.50f + 0.50f * MidBell;
				const float InnerDot = FVector3f::DotProduct(Rad, -LatDir);
				const float OuterMask = 1.f - 0.55f * FMath::Clamp(InnerDot, 0.f, 1.f);
				const float QuadBoost = 1.f + 0.25f * FMath::Max(0.f, FVector3f::DotProduct(Rad, BM.ForwardAxis));
				return Rad * (ThW * Env * OuterMask * QuadBoost * 1.85f * S);
			};
			OutDeltas[16] = (CalcThigh(WThighL, TThL, RThL) + CalcThigh(WThighR, TThR, RThR)) * AnkleFade;
		}

		// [17] Calves_Mass (continuous from knee, fading cleanly at ankle)
		{
			auto CalcCalf = [&](float CaW, float TCa, const FVector3f& Rad) -> FVector3f
			{
				const float Env = (0.55f + 0.45f * SmoothStep(0.05f, 0.30f, TCa)) * SmoothStep(0.85f, 0.48f, TCa);
				const float BackBoost = 0.72f + 0.50f * FMath::Max(0.f, FVector3f::DotProduct(Rad, -BM.ForwardAxis));
				return Rad * (CaW * Env * BackBoost * 1.50f * S);
			};
			OutDeltas[17] = (CalcCalf(WCalfL, TCaL, RCaL) + CalcCalf(WCalfR, TCaR, RCaR)) * AnkleFade;
		}

		// ---- Full-Body Archetypes [18..23] ----
		// [18] Muscular (clean athletic bodybuilder hero)
		OutDeltas[18] =
			OutDeltas[0]  * 0.70f + // Shoulders_Width
			OutDeltas[1]  * 0.85f + // Delts_Mass
			OutDeltas[2]  * 0.65f + // Traps_Mass
			OutDeltas[3]  * 0.50f + // Neck_Thickness
			OutDeltas[4]  * 0.85f + // Chest_Pecs
			OutDeltas[6]  * 0.80f + // Lats_Width
			OutDeltas[7]  * 0.60f + // Upper_Back
			OutDeltas[8]  * 0.85f + // Biceps_Mass
			OutDeltas[9]  * 0.80f + // Triceps_Mass
			OutDeltas[10] * 0.75f + // Forearms_Mass
			OutDeltas[11] * 0.35f + // Waist_Slim
			OutDeltas[12] * 0.75f + // Abs_Definition
			OutDeltas[16] * 0.80f + // Thighs_Mass
			OutDeltas[17] * 0.75f;  // Calves_Mass

		// [19] Colossus (powerful comic-book powerhouse with smooth continuous limb & torso mass)
		OutDeltas[19] =
			OutDeltas[0]  * 1.05f +
			OutDeltas[1]  * 1.15f +
			OutDeltas[2]  * 0.95f +
			OutDeltas[3]  * 0.85f +
			OutDeltas[4]  * 1.10f +
			OutDeltas[6]  * 1.10f +
			OutDeltas[7]  * 0.95f +
			OutDeltas[8]  * 1.15f +
			OutDeltas[9]  * 1.10f +
			OutDeltas[10] * 1.10f +
			OutDeltas[12] * 0.80f +
			OutDeltas[14] * 0.55f +
			OutDeltas[15] * 0.85f +
			OutDeltas[16] * 1.15f +
			OutDeltas[17] * 1.10f;

		// [20] Heroic_VTaper
		OutDeltas[20] =
			OutDeltas[0]  * 0.95f +
			OutDeltas[1]  * 0.80f +
			OutDeltas[6]  * 0.90f +
			OutDeltas[4]  * 0.75f +
			OutDeltas[11] * 0.85f +
			OutDeltas[8]  * 0.55f +
			OutDeltas[12] * 0.50f +
			OutDeltas[16] * 0.45f;

		// [21] Slim (clean inward radial trim across torso & limbs)
		{
			const FVector3f TorsoTrim = SpineRad * (FMath::Clamp(WTorso + WPelvis * 0.7f, 0.f, 1.f) * (-1.35f) * S);
			const FVector3f ArmTrim = (RUpL * WUpArmL + RUpR * WUpArmR + RLoL * WLoArmL + RLoR * WLoArmR) * (-0.85f * S * WristFade);
			const FVector3f LegTrim = (RThL * WThighL + RThR * WThighR + RCaL * WCalfL + RCaR * WCalfR) * (-1.05f * S * AnkleFade);
			// Keep upper chest/shoulders slightly less pinched than waist:
			const float SlimTorsoAtten = 0.75f + 0.25f * SmoothStep(BM.Spine4.Z, BM.Spine1.Z, P.Z);
			OutDeltas[21] = TorsoTrim * SlimTorsoAtten + ArmTrim + LegTrim;
		}

		// [22] Heavy_Brawler
		OutDeltas[22] =
			OutDeltas[13] * 0.90f +
			OutDeltas[4]  * 0.85f +
			OutDeltas[7]  * 0.90f +
			OutDeltas[2]  * 0.85f +
			OutDeltas[0]  * 0.75f +
			OutDeltas[3]  * 0.85f +
			OutDeltas[8]  * 0.85f +
			OutDeltas[9]  * 0.85f +
			OutDeltas[10] * 0.80f +
			OutDeltas[14] * 0.80f +
			OutDeltas[15] * 0.85f +
			OutDeltas[16] * 1.00f +
			OutDeltas[17] * 0.85f;

		// [23] Athletic_Tone
		OutDeltas[23] =
			OutDeltas[1]  * 0.45f +
			OutDeltas[4]  * 0.40f +
			OutDeltas[8]  * 0.45f +
			OutDeltas[9]  * 0.40f +
			OutDeltas[11] * 0.50f +
			OutDeltas[12] * 0.95f +
			OutDeltas[16] * 0.45f +
			OutDeltas[17] * 0.45f;

		for (int32 i = 0; i < 24; ++i)
		{
			OutDeltas[i] *= HeadFade;
		}
	};

	TArray<TPair<FVector3f, FVector3f>> BodySeamCheckVerts; // Pos -> Muscular/Colossus packed? Store separate Muscular & Colossus maps:
	TArray<FVector3f> BodySeamPos, BodySeamMusc, BodySeamCol;

	auto BakeBodyMesh = [&]() -> bool
	{
		const int32 NumMorphs = 24;
		if (BodyMesh->HasMeshDescription(0))
		{
			for (int32 LOD = 0; LOD < BodyMesh->GetLODNum(); ++LOD)
			{
				FMeshDescription* MD = BodyMesh->GetMeshDescription(LOD);
				if (!MD) continue;
				FSkeletalMeshAttributes Attrs(*MD);
				const auto Positions = MD->GetVertexPositions();
				const auto SkinWeights = Attrs.GetVertexSkinWeights();

				TMap<FIntVector, TArray<float>> CoincidentGroups;
				for (const FVertexID VID : MD->Vertices().GetElementIDs())
				{
					const FVector3f P = Positions[VID];
					const FIntVector Key = QuantizeKey(P);
					TArray<float>& SumG = CoincidentGroups.FindOrAdd(Key);
					if (SumG.Num() != BG_Count) SumG.Init(0.f, BG_Count);
					if (SkinWeights.IsValid())
					{
						const auto VW = SkinWeights.Get(VID);
						for (const UE::AnimationCore::FBoneWeight& BW : VW)
						{
							const int32 BIdx = BW.GetBoneIndex();
							if (BM.BoneToGroup.IsValidIndex(BIdx) && BM.BoneToGroup[BIdx] >= 0)
							{
								SumG[BM.BoneToGroup[BIdx]] += BW.GetWeight();
							}
						}
					}
				}

				for (int32 m = 0; m < NumMorphs; ++m)
				{
					const FName MName(BodyMorphNames[m]);
					if (Attrs.HasMorphTargetPositionsAttribute(MName))
					{
						Attrs.UnregisterMorphTargetAttribute(MName);
					}
					Attrs.RegisterMorphTargetAttribute(MName, false);
				}

				TArray<TVertexAttributesRef<FVector3f>> DeltaRefs;
				DeltaRefs.Reserve(NumMorphs);
				for (int32 m = 0; m < NumMorphs; ++m)
				{
					DeltaRefs.Add(Attrs.GetVertexMorphPositionDelta(FName(BodyMorphNames[m])));
				}

				float MaxMorphDelta[24] = {};
				for (const FVertexID VID : MD->Vertices().GetElementIDs())
				{
					const FVector3f P = Positions[VID];
					float G[BG_Count] = {};
					if (const TArray<float>* SumG = CoincidentGroups.Find(QuantizeKey(P)))
					{
						float Tot = 0.f;
						for (int32 k = 0; k < BG_Count; ++k) Tot += (*SumG)[k];
						if (Tot > 1e-4f)
						{
							for (int32 k = 0; k < BG_Count; ++k) G[k] = (*SumG)[k] / Tot;
						}
						else
						{
							G[BG_Torso] = 1.f;
						}
					}
					const float DSeam = DistToCollarSeam(P);
					FVector3f Deltas[24];
					ComputeBodyMorphsAtPoint(P, G, DSeam, false, Deltas);
					for (int32 m = 0; m < NumMorphs; ++m)
					{
						DeltaRefs[m][VID] = Deltas[m];
						MaxMorphDelta[m] = FMath::Max(MaxMorphDelta[m], Deltas[m].Size());
					}
					if (LOD == 0 && DSeam <= 0.35f)
					{
						BodySeamPos.Add(P);
						BodySeamMusc.Add(Deltas[18]);
						BodySeamCol.Add(Deltas[19]);
					}
				}

				USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
				CommitParams.bMarkPackageDirty = true;
				CommitParams.bUpdateMorphTargets = true;
				BodyMesh->CommitMeshDescription(LOD, CommitParams);
				if (LOD == 0)
				{
					UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker Body [%s] MeshDescription LOD0: MuscularMax=%.2fcm ColossusMax=%.2fcm SeamVerts=%d"),
						*HeroKey, MaxMorphDelta[18], MaxMorphDelta[19], BodySeamPos.Num());
				}
			}
			BodyMesh->Build();
			BodyMesh->InitMorphTargetsAndRebuildRenderData();
			BodyMesh->PostEditChange();
			return true;
		}

		FSkeletalMeshModel* Imp = BodyMesh->GetImportedModel();
		if (!Imp || Imp->LODModels.Num() == 0)
		{
			UE_LOG(LogTemp, Error, TEXT("CoH MorphBaker: %s BodyMesh has neither MeshDescription nor ImportedModel"), *HeroKey);
			return false;
		}
		for (int32 m = 0; m < NumMorphs; ++m)
		{
			if (UMorphTarget* OldMT = BodyMesh->FindMorphTarget(FName(BodyMorphNames[m])))
			{
				BodyMesh->UnregisterMorphTarget(OldMT, false);
			}
		}
		TArray<UMorphTarget*> NewMTs;
		TArray<TArray<FMorphTargetDelta>> PerMorphDeltas;
		PerMorphDeltas.SetNum(NumMorphs);
		for (int32 m = 0; m < NumMorphs; ++m)
		{
			UMorphTarget* MT = NewObject<UMorphTarget>(BodyMesh, FName(BodyMorphNames[m]), RF_Public | RF_Standalone);
			MT->BaseSkelMesh = BodyMesh;
			NewMTs.Add(MT);
		}
		for (int32 LOD = 0; LOD < Imp->LODModels.Num(); ++LOD)
		{
			const FSkeletalMeshLODModel& LM = Imp->LODModels[LOD];
			for (int32 m = 0; m < NumMorphs; ++m) PerMorphDeltas[m].Reset();
			float MaxNeckDelta = 0.f;
			uint32 RunningVertIdx = 0;
			for (const FSkelMeshSection& Sec : LM.Sections)
			{
				for (const FSoftSkinVertex& V : Sec.SoftVertices)
				{
					float G[BG_Count] = {};
					float Tot = 0.f;
					for (int32 w = 0; w < MAX_TOTAL_INFLUENCES; ++w)
					{
						if (V.InfluenceWeights[w] == 0) continue;
						const uint16 RawIdx = Sec.BoneMap.IsValidIndex(V.InfluenceBones[w]) ? Sec.BoneMap[V.InfluenceBones[w]] : 0;
						if (BM.BoneToGroup.IsValidIndex(RawIdx) && BM.BoneToGroup[RawIdx] >= 0)
						{
							const float FW = (float)V.InfluenceWeights[w] / 255.f;
							G[BM.BoneToGroup[RawIdx]] += FW;
							Tot += FW;
						}
					}
					if (Tot > 1e-4f) { for (int32 k = 0; k < BG_Count; ++k) G[k] /= Tot; }
					else { G[BG_Torso] = 1.f; }

					FVector3f Deltas[24];
					ComputeBodyMorphsAtPoint(V.Position, G, DistToCollarSeam(V.Position), false, Deltas);
					for (int32 m = 0; m < NumMorphs; ++m)
					{
						const float Mag = Deltas[m].Size();
						if (V.Position.Z >= BM.MaxZ - 0.35f) MaxNeckDelta = FMath::Max(MaxNeckDelta, Mag);
						if (Mag > 0.002f)
						{
							FMorphTargetDelta D;
							D.PositionDelta = Deltas[m];
							D.TangentZDelta = FVector3f::ZeroVector;
							D.SourceIdx = RunningVertIdx;
							PerMorphDeltas[m].Add(D);
						}
					}
					++RunningVertIdx;
				}
			}
			for (int32 m = 0; m < NumMorphs; ++m)
			{
				NewMTs[m]->PopulateDeltas(PerMorphDeltas[m], LOD, LM.Sections, false, false, 0.001f);
			}
			if (LOD == 0)
			{
				UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker Body [%s] ImportedModel LOD0: NeckSeamMaxDelta=%.4f"), *HeroKey, MaxNeckDelta);
			}
		}
		for (UMorphTarget* MT : NewMTs) BodyMesh->RegisterMorphTarget(MT, false);
		BodyMesh->InitMorphTargetsAndRebuildRenderData();
		BodyMesh->MarkPackageDirty();
		return true;
	};

	// =========================================================================
	// PART 2: FACE MORPHS (14 morphs on FaceMesh, Head skin slot only!)
	// =========================================================================
	struct FFaceRigMeta
	{
		FVector3f Head, EyeL, EyeR, NoseTip, Jaw, Chin, LipU, LipL;
		FVector3f Right, Up, Forward;
		float MinSkinZ = 140.f, MaxSkinZ = 190.f;
	};

	const FVector3f HeadFallback = FindBonePos(FaceMesh, {TEXT("head")}, FVector3f(0, 0, 165));
	FFaceRigMeta FM;
	FM.Head    = HeadFallback;
	FM.EyeL    = FindBonePos(FaceMesh, {TEXT("FACIAL_L_Eye")}, HeadFallback + FVector3f(3.2f, 8.f, 4.f));
	FM.EyeR    = FindBonePos(FaceMesh, {TEXT("FACIAL_R_Eye")}, HeadFallback + FVector3f(-3.2f, 8.f, 4.f));
	FM.NoseTip = FindBonePos(FaceMesh, {TEXT("FACIAL_C_NoseTip"), TEXT("FACIAL_C_Nose")}, HeadFallback + FVector3f(0, 12.f, 0.5f));
	FM.Jaw     = FindBonePos(FaceMesh, {TEXT("FACIAL_C_Jaw")}, HeadFallback + FVector3f(0, 2.f, -5.f));
	FM.LipU    = FindBonePos(FaceMesh, {TEXT("FACIAL_C_UpperLip")}, FM.NoseTip + FVector3f(0, -1.f, -3.2f));
	FM.LipL    = FindBonePos(FaceMesh, {TEXT("FACIAL_C_LowerLip")}, FM.LipU + FVector3f(0, -0.3f, -1.6f));
	FM.Chin    = FindBonePos(FaceMesh, {TEXT("FACIAL_C_Chin")}, FM.LipL + FVector3f(0, -0.4f, -3.5f));

	FM.Right = (FM.EyeR - FM.EyeL).GetSafeNormal();
	if (FM.Right.IsNearlyZero()) FM.Right = FVector3f(-1, 0, 0);
	FM.Up = FVector3f(0, 0, 1);
	FM.Forward = FVector3f::CrossProduct(FM.Up, FM.Right).GetSafeNormal();
	if (FVector3f::DotProduct(FM.Forward, FM.NoseTip - FM.Head) < 0.f) FM.Forward = -FM.Forward;
	FM.Right = FVector3f::CrossProduct(FM.Forward, FM.Up).GetSafeNormal();

	static const TCHAR* FaceMorphNames[14] = {
		TEXT("Face_Width"), TEXT("Face_Slim"), TEXT("Jaw_Width"), TEXT("Jaw_Square"),
		TEXT("Chin_Length"), TEXT("Chin_Prominence"), TEXT("Cheekbones_High"), TEXT("Cheeks_Full"),
		TEXT("Cheeks_Hollow"), TEXT("Brow_Ridge"), TEXT("Nose_Length"), TEXT("Nose_Width"),
		TEXT("Nose_Bridge"), TEXT("Lips_Fullness")
	};

	auto ComputeFaceMorphsAtPoint = [&](const FVector3f& P, float MinSkinZ, float DistToSeam, FVector3f OutDeltas[14])
	{
		for (int32 i = 0; i < 14; ++i) OutDeltas[i] = FVector3f::ZeroVector;

		const float NeckFade = SmoothStep(MinSkinZ + 0.5f, MinSkinZ + 4.2f, P.Z) * SmoothStep(0.5f, 5.5f, DistToSeam);
		if (NeckFade <= 0.001f) return;

		const float DToEyeL = (P - FM.EyeL).Size();
		const float DToEyeR = (P - FM.EyeR).Size();
		const float EyeSafe = FMath::Min(SmoothStep(1.65f, 2.95f, DToEyeL), SmoothStep(1.65f, 2.95f, DToEyeR));

		const FVector3f MidEye = (FM.EyeL + FM.EyeR) * 0.5f;
		const float Rx = FVector3f::DotProduct(P - MidEye, FM.Right);
		const float Side = Rx >= 0.f ? 1.f : -1.f;
		const FVector3f LatDir = FM.Right * Side;
		const float FrontMask = SmoothStep(-2.f, 4.f, FVector3f::DotProduct(P - FM.Head, FM.Forward));

		// [0] Face_Width & [1] Face_Slim
		const float WidthLat = SmoothStep(2.0f, 5.5f, FMath::Abs(Rx));
		const float FaceBandZ = SmoothStep(MinSkinZ + 2.f, FM.Chin.Z, P.Z) * SmoothStep(MidEye.Z + 8.f, MidEye.Z + 2.f, P.Z);
		const float WWidth = WidthLat * FaceBandZ * EyeSafe;
		OutDeltas[0] = (LatDir * 0.90f) * WWidth;
		OutDeltas[1] = (-LatDir * 0.80f) * WWidth;

		// [2] Jaw_Width
		const float JawZ = SmoothStep(MinSkinZ + 1.5f, FM.Chin.Z + 1.f, P.Z) * SmoothStep(FM.LipU.Z + 1.f, FM.LipL.Z - 1.f, P.Z);
		const float JawLat = SmoothStep(1.8f, 4.8f, FMath::Abs(Rx));
		OutDeltas[2] = LatDir * (JawZ * JawLat * 1.05f * EyeSafe);

		// [3] Jaw_Square
		const float JawCornerMask = Gauss(FMath::Abs(Rx) - 5.2f, 2.4f) * Gauss(P.Z - (FM.Chin.Z + 1.8f), 2.5f) * FrontMask;
		OutDeltas[3] = (LatDir * 0.80f - FM.Up * 0.45f + FM.Forward * 0.25f) * (JawCornerMask * EyeSafe);

		// [4] Chin_Length & [5] Chin_Prominence
		const float ChinMask = Gauss((P - FM.Chin).Size(), 3.6f) * SmoothStep(FM.LipL.Z - 0.6f, FM.Chin.Z, P.Z);
		OutDeltas[4] = (-FM.Up * 1.05f) * ChinMask;
		OutDeltas[5] = (FM.Forward * 1.05f) * ChinMask;

		// [6] Cheekbones_High
		const FVector3f CheekPosL = FM.EyeL + FVector3f::DotProduct(FM.NoseTip - FM.EyeL, FM.Forward) * 0.25f * FM.Forward - FM.Up * 2.1f + (FM.EyeL - MidEye).GetSafeNormal() * 1.6f;
		const FVector3f CheekPosR = FM.EyeR + FVector3f::DotProduct(FM.NoseTip - FM.EyeR, FM.Forward) * 0.25f * FM.Forward - FM.Up * 2.1f + (FM.EyeR - MidEye).GetSafeNormal() * 1.6f;
		const float WCheekBone = FMath::Max(Gauss((P - CheekPosL).Size(), 2.8f), Gauss((P - CheekPosR).Size(), 2.8f)) * EyeSafe;
		OutDeltas[6] = (LatDir * 0.65f + FM.Forward * 0.45f + FM.Up * 0.35f) * WCheekBone;

		// [7] Cheeks_Full & [8] Cheeks_Hollow
		const FVector3f LowCheekL = CheekPosL - FM.Up * 2.2f + (FM.EyeL - MidEye).GetSafeNormal() * 0.4f;
		const FVector3f LowCheekR = CheekPosR - FM.Up * 2.2f + (FM.EyeR - MidEye).GetSafeNormal() * 0.4f;
		const float WLowCheek = FMath::Max(Gauss((P - LowCheekL).Size(), 3.2f), Gauss((P - LowCheekR).Size(), 3.2f)) * EyeSafe;
		OutDeltas[7] = (LatDir * 0.70f + FM.Forward * 0.35f) * WLowCheek;
		OutDeltas[8] = (-LatDir * 0.55f - FM.Forward * 0.25f) * WLowCheek;

		// [9] Brow_Ridge
		const float BrowZ = Gauss(P.Z - (MidEye.Z + 2.2f), 1.6f);
		const float BrowX = SmoothStep(6.5f, 4.0f, FMath::Abs(Rx));
		const float WBrow = BrowZ * BrowX * FrontMask * EyeSafe;
		OutDeltas[9] = (FM.Forward * 0.85f - FM.Up * 0.15f) * WBrow;

		// [10] Nose_Length & [11] Nose_Width & [12] Nose_Bridge
		const float NoseTipMask = Gauss((P - FM.NoseTip).Size(), 2.4f);
		OutDeltas[10] = (-FM.Up * 0.75f + FM.Forward * 0.20f) * NoseTipMask;

		const float NostrilWingMask = Gauss(P.Z - FM.NoseTip.Z, 1.4f) * Gauss(FVector3f::DotProduct(P - FM.NoseTip, FM.Forward), 2.0f) * Gauss(FMath::Abs(Rx) - 1.2f, 1.3f);
		OutDeltas[11] = LatDir * (NostrilWingMask * 0.58f);

		const FVector3f BridgePt = FMath::Lerp(MidEye + FM.Forward * (FVector3f::DotProduct(FM.NoseTip - MidEye, FM.Forward) * 0.65f), FM.NoseTip, 0.45f);
		const float BridgeMask = Gauss(FMath::Abs(Rx), 1.4f) * Gauss(P.Z - BridgePt.Z, 2.0f) * SmoothStep(MidEye.Z - 3.5f, MidEye.Z, P.Z + 3.f) * FrontMask * EyeSafe;
		OutDeltas[12] = FM.Forward * (BridgeMask * 0.55f);

		// [13] Lips_Fullness
		const FVector3f LipMid = (FM.LipU + FM.LipL) * 0.5f;
		const float LipLat = SmoothStep(2.6f, 0.4f, FMath::Abs(Rx));
		const float WLipU = Gauss(P.Z - FM.LipU.Z, 0.9f) * SmoothStep(0.3f, 2.5f, FVector3f::DotProduct(P - FM.LipU, FM.Forward) + 1.5f) * LipLat;
		const float WLipL = Gauss(P.Z - FM.LipL.Z, 0.9f) * SmoothStep(0.3f, 2.5f, FVector3f::DotProduct(P - FM.LipL, FM.Forward) + 1.5f) * LipLat;
		OutDeltas[13] = (FM.Forward * 0.42f + FM.Up * 0.14f) * WLipU + (FM.Forward * 0.42f - FM.Up * 0.14f) * WLipL;
		(void)LipMid;

		for (int32 i = 0; i < 14; ++i)
		{
			OutDeltas[i] *= NeckFade;
		}
	};

	auto BakeFaceMesh = [&]() -> bool
	{
		const int32 NumBody = 24;
		const int32 NumFace = 14;
		const int32 TotalCustom = NumBody + NumFace;
		auto GetCustomName = [&](int32 Idx) -> FName
		{
			return Idx < NumBody ? FName(BodyMorphNames[Idx]) : FName(FaceMorphNames[Idx - NumBody]);
		};
		float DummyG[BG_Count] = {};

		int32 SeamCheckPairs = 0;
		float MaxMismatchMuscular = 0.f;
		float MaxMismatchColossus = 0.f;
		auto CheckSeamMatch = [&](const FVector3f& FP, const FVector3f& FMusc, const FVector3f& FCol)
		{
			for (int32 i = 0; i < BodySeamPos.Num(); ++i)
			{
				if ((BodySeamPos[i] - FP).SizeSquared() <= 0.15f * 0.15f)
				{
					++SeamCheckPairs;
					MaxMismatchMuscular = FMath::Max(MaxMismatchMuscular, (BodySeamMusc[i] - FMusc).Size());
					MaxMismatchColossus = FMath::Max(MaxMismatchColossus, (BodySeamCol[i] - FCol).Size());
					break;
				}
			}
		};

		if (FaceMesh->HasMeshDescription(0))
		{
			for (int32 LOD = 0; LOD < FaceMesh->GetLODNum(); ++LOD)
			{
				FMeshDescription* MD = FaceMesh->GetMeshDescription(LOD);
				if (!MD) continue;
				FSkeletalMeshAttributes Attrs(*MD);
				FStaticMeshAttributes StaticAttrs(*MD);
				const auto Positions = MD->GetVertexPositions();
				const TPolygonGroupAttributesConstRef<FName> PGMatNames = StaticAttrs.GetPolygonGroupMaterialSlotNames();
				const TArray<FSkeletalMaterial>& FaceMats = FaceMesh->GetMaterials();

				TMap<FPolygonGroupID, bool> HeadSkinPGs;
				for (const FPolygonGroupID PG : MD->PolygonGroups().GetElementIDs())
				{
					FString Slot = PGMatNames.IsValid() ? PGMatNames[PG].ToString() : FString();
					if ((Slot.IsEmpty() || Slot.Equals(TEXT("None"), ESearchCase::IgnoreCase)) && FaceMats.IsValidIndex(PG.GetValue()))
					{
						Slot = FaceMats[PG.GetValue()].MaterialSlotName.ToString();
					}
					HeadSkinPGs.Add(PG, IsHeadSkinSlotName(Slot));
				}

				TSet<FVertexID> HeadSkinVerts;
				TSet<FVertexID> NonSkinVerts;
				float MinSkinZ = FLT_MAX;
				for (const FTriangleID TriID : MD->Triangles().GetElementIDs())
				{
					const bool* bSkin = HeadSkinPGs.Find(MD->GetTrianglePolygonGroup(TriID));
					const bool bIsSkin = bSkin && *bSkin;
					for (const FVertexID VID : MD->GetTriangleVertices(TriID))
					{
						if (bIsSkin)
						{
							HeadSkinVerts.Add(VID);
							MinSkinZ = FMath::Min(MinSkinZ, Positions[VID].Z);
						}
						else
						{
							NonSkinVerts.Add(VID);
						}
					}
				}
				if (MinSkinZ == FLT_MAX) MinSkinZ = FM.Jaw.Z - 12.f;

				for (int32 m = 0; m < TotalCustom; ++m)
				{
					const FName MName = GetCustomName(m);
					if (Attrs.HasMorphTargetPositionsAttribute(MName))
					{
						Attrs.UnregisterMorphTargetAttribute(MName);
					}
					Attrs.RegisterMorphTargetAttribute(MName, false);
				}

				TArray<TVertexAttributesRef<FVector3f>> DeltaRefs;
				DeltaRefs.Reserve(TotalCustom);
				for (int32 m = 0; m < TotalCustom; ++m)
				{
					DeltaRefs.Add(Attrs.GetVertexMorphPositionDelta(GetCustomName(m)));
				}

				float MaxNeckFaceDelta = 0.f;
				float MaxJawDelta = 0.f;
				for (const FVertexID VID : MD->Vertices().GetElementIDs())
				{
					const bool bAllow = HeadSkinVerts.Contains(VID) && !NonSkinVerts.Contains(VID);
					if (!bAllow)
					{
						for (int32 m = 0; m < TotalCustom; ++m) DeltaRefs[m][VID] = FVector3f::ZeroVector;
						continue;
					}
					const FVector3f P = Positions[VID];
					const float DSeam = DistToCollarSeam(P);
					FVector3f BodyDeltas[24];
					FVector3f FaceDeltas[14];
					ComputeBodyMorphsAtPoint(P, DummyG, DSeam, true, BodyDeltas);
					ComputeFaceMorphsAtPoint(P, MinSkinZ, DSeam, FaceDeltas);
					for (int32 m = 0; m < NumBody; ++m) DeltaRefs[m][VID] = BodyDeltas[m];
					for (int32 m = 0; m < NumFace; ++m)
					{
						DeltaRefs[NumBody + m][VID] = FaceDeltas[m];
						if (P.Z <= MinSkinZ + 0.5f) MaxNeckFaceDelta = FMath::Max(MaxNeckFaceDelta, FaceDeltas[m].Size());
					}
					MaxJawDelta = FMath::Max(MaxJawDelta, FaceDeltas[2].Size());
					if (LOD == 0 && DSeam <= 0.35f)
					{
						CheckSeamMatch(P, BodyDeltas[18], BodyDeltas[19]);
					}
				}

				USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
				CommitParams.bMarkPackageDirty = true;
				CommitParams.bUpdateMorphTargets = true;
				FaceMesh->CommitMeshDescription(LOD, CommitParams);
				if (LOD == 0)
				{
					UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker Face [%s] MeshDescription LOD0: HeadSkinVerts=%d MinSkinZ=%.2f NeckSeamFaceDelta=%.4f JawWidthMax=%.2fcm CollarSeamPairs=%d MaxMismatchMuscular=%.4fcm MaxMismatchColossus=%.4fcm"),
						*HeroKey, HeadSkinVerts.Num(), MinSkinZ, MaxNeckFaceDelta, MaxJawDelta, SeamCheckPairs, MaxMismatchMuscular, MaxMismatchColossus);
				}
			}
			FaceMesh->Build();
			FaceMesh->InitMorphTargetsAndRebuildRenderData();
			FaceMesh->PostEditChange();
			return true;
		}

		FSkeletalMeshModel* Imp = FaceMesh->GetImportedModel();
		if (!Imp || Imp->LODModels.Num() == 0)
		{
			UE_LOG(LogTemp, Error, TEXT("CoH MorphBaker: %s FaceMesh has neither MeshDescription nor ImportedModel"), *HeroKey);
			return false;
		}
		for (int32 m = 0; m < TotalCustom; ++m)
		{
			if (UMorphTarget* OldMT = FaceMesh->FindMorphTarget(GetCustomName(m)))
			{
				FaceMesh->UnregisterMorphTarget(OldMT, false);
			}
		}
		TArray<UMorphTarget*> NewMTs;
		TArray<TArray<FMorphTargetDelta>> PerMorphDeltas;
		PerMorphDeltas.SetNum(TotalCustom);
		for (int32 m = 0; m < TotalCustom; ++m)
		{
			UMorphTarget* MT = NewObject<UMorphTarget>(FaceMesh, GetCustomName(m), RF_Public | RF_Standalone);
			MT->BaseSkelMesh = FaceMesh;
			NewMTs.Add(MT);
		}
		const TArray<FSkeletalMaterial>& FaceMats = FaceMesh->GetMaterials();
		for (int32 LOD = 0; LOD < Imp->LODModels.Num(); ++LOD)
		{
			const FSkeletalMeshLODModel& LM = Imp->LODModels[LOD];
			for (int32 m = 0; m < TotalCustom; ++m) PerMorphDeltas[m].Reset();

			float MinSkinZ = FLT_MAX;
			for (const FSkelMeshSection& Sec : LM.Sections)
			{
				const FString Slot = FaceMats.IsValidIndex(Sec.MaterialIndex) ? FaceMats[Sec.MaterialIndex].MaterialSlotName.ToString() : FString();
				if (!IsHeadSkinSlotName(Slot)) continue;
				for (const FSoftSkinVertex& V : Sec.SoftVertices)
				{
					MinSkinZ = FMath::Min(MinSkinZ, V.Position.Z);
				}
			}
			if (MinSkinZ == FLT_MAX) MinSkinZ = FM.Jaw.Z - 12.f;

			uint32 RunningVertIdx = 0;
			float MaxNeckFaceDelta = 0.f;
			for (const FSkelMeshSection& Sec : LM.Sections)
			{
				const FString Slot = FaceMats.IsValidIndex(Sec.MaterialIndex) ? FaceMats[Sec.MaterialIndex].MaterialSlotName.ToString() : FString();
				const bool bSkin = IsHeadSkinSlotName(Slot);
				for (const FSoftSkinVertex& V : Sec.SoftVertices)
				{
					if (bSkin)
					{
						const float DSeam = DistToCollarSeam(V.Position);
						FVector3f BodyDeltas[24];
						FVector3f FaceDeltas[14];
						ComputeBodyMorphsAtPoint(V.Position, DummyG, DSeam, true, BodyDeltas);
						ComputeFaceMorphsAtPoint(V.Position, MinSkinZ, DSeam, FaceDeltas);
						for (int32 m = 0; m < NumBody; ++m)
						{
							if (BodyDeltas[m].Size() > 0.002f)
							{
								FMorphTargetDelta D;
								D.PositionDelta = BodyDeltas[m];
								D.TangentZDelta = FVector3f::ZeroVector;
								D.SourceIdx = RunningVertIdx;
								PerMorphDeltas[m].Add(D);
							}
						}
						for (int32 m = 0; m < NumFace; ++m)
						{
							const float Mag = FaceDeltas[m].Size();
							if (V.Position.Z <= MinSkinZ + 0.5f) MaxNeckFaceDelta = FMath::Max(MaxNeckFaceDelta, Mag);
							if (Mag > 0.002f)
							{
								FMorphTargetDelta D;
								D.PositionDelta = FaceDeltas[m];
								D.TangentZDelta = FVector3f::ZeroVector;
								D.SourceIdx = RunningVertIdx;
								PerMorphDeltas[NumBody + m].Add(D);
							}
						}
						if (LOD == 0 && DSeam <= 0.35f) CheckSeamMatch(V.Position, BodyDeltas[18], BodyDeltas[19]);
					}
					++RunningVertIdx;
				}
			}
			for (int32 m = 0; m < TotalCustom; ++m)
			{
				NewMTs[m]->PopulateDeltas(PerMorphDeltas[m], LOD, LM.Sections, false, false, 0.001f);
			}
			if (LOD == 0)
			{
				UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker Face [%s] ImportedModel LOD0: MinSkinZ=%.2f NeckSeamFaceDelta=%.4f CollarSeamPairs=%d MaxMismatchMuscular=%.4fcm"),
					*HeroKey, MinSkinZ, MaxNeckFaceDelta, SeamCheckPairs, MaxMismatchMuscular);
			}
		}
		for (UMorphTarget* MT : NewMTs) FaceMesh->RegisterMorphTarget(MT, false);
		FaceMesh->InitMorphTargetsAndRebuildRenderData();
		FaceMesh->MarkPackageDirty();
		return true;
	};

	const bool bBodyOk = BakeBodyMesh();
	const bool bFaceOk = BakeFaceMesh();
	if (!bBodyOk || !bFaceOk) return false;

	auto SaveSkelPkg = [](USkeletalMesh* Mesh) -> bool
	{
		UPackage* Pkg = Mesh ? Mesh->GetOutermost() : nullptr;
		if (!Pkg) return false;
		const FString Filename = FPackageName::LongPackageNameToFilename(Pkg->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(Pkg, Mesh, *Filename, Args);
		UE_LOG(LogTemp, Log, TEXT("CoH MorphBaker: Saved %s (%d morphs) -> %d"),
			*Mesh->GetName(), Mesh->GetMorphTargets().Num(), bSaved ? 1 : 0);
		return bSaved;
	};

	const bool bSavedBody = SaveSkelPkg(BodyMesh);
	const bool bSavedFace = SaveSkelPkg(FaceMesh);
	return bSavedBody && bSavedFace;
#else
	return false;
#endif
}
