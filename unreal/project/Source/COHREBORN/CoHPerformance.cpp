#include "CoHPerformance.h"
#include "CoHLifeManager.h"
#include "CoHStationLamp.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHI.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <dxgi1_4.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// names are prefixed CoHPerf: the module builds in unity mode
static const TCHAR* CoHPerfSection = TEXT("CoH.CitySettings");
static const FName CoHPerfShadowTag(TEXT("CoHPerfShadowOff"));
static constexpr float CoHPerfMeshSmallRadius = 2000.f;   // 20 m: trees and props, not buildings
static bool GCoHPerfDetected = false;
static int32 GCoHPerfLampOverride = -1;
static int32 GCoHPerfPropOverride = -1;

// ---------------------------------------------------------------- settings

static int32 CoHPerfReadLevel(const TCHAR* Key)
{
	int32 Level = 3;
	GConfig->GetInt(CoHPerfSection, Key, Level, GGameUserSettingsIni);
	return FMath::Clamp(Level, 0, 3);
}

int32 UCoHPerformance::LampLevel() { return GCoHPerfLampOverride >= 0 ? GCoHPerfLampOverride : CoHPerfReadLevel(TEXT("LampLights")); }
int32 UCoHPerformance::PropLevel() { return GCoHPerfPropOverride >= 0 ? GCoHPerfPropOverride : CoHPerfReadLevel(TEXT("PropDistance")); }

void UCoHPerformance::SetLampLevel(UWorld* World, int32 Level)
{
	GCoHPerfLampOverride = -1;
	GConfig->SetInt(CoHPerfSection, TEXT("LampLights"), FMath::Clamp(Level, 0, 3), GGameUserSettingsIni);
	if (UCoHPerformance* Self = World ? World->GetSubsystem<UCoHPerformance>() : nullptr) Self->ApplyToWorld();
}

void UCoHPerformance::SetPropLevel(UWorld* World, int32 Level)
{
	GCoHPerfPropOverride = -1;
	GConfig->SetInt(CoHPerfSection, TEXT("PropDistance"), FMath::Clamp(Level, 0, 3), GGameUserSettingsIni);
	if (UCoHPerformance* Self = World ? World->GetSubsystem<UCoHPerformance>() : nullptr) Self->ApplyToWorld();
}

static void CoHPerfSetDensity(UWorld* World, float Crowd, float Traffic, bool bSave)
{
	if (World)
		for (TActorIterator<ACoHLifeManager> It(World); It; ++It) { It->CrowdDensity = Crowd; It->TrafficDensity = Traffic; }
	if (bSave)
	{
		GConfig->SetFloat(CoHPerfSection, TEXT("CrowdDensity"), Crowd, GGameUserSettingsIni);
		GConfig->SetFloat(CoHPerfSection, TEXT("TrafficDensity"), Traffic, GGameUserSettingsIni);
	}
}

/** settings Unreal will not take from Scalability.ini (or that need runtime priority), set from the chosen levels:
 *  Nanite detail and skinning screen-size cull follow view distance; VSM follows shadows; ray tracing only at Cinematic */
static void CoHPerfApplyCodeCVars()
{
	UGameUserSettings* S = UGameUserSettings::GetGameUserSettings();
	if (!S) return;
	static const int32 PixelsPerEdge[] = {4, 2, 2, 1, 1};
	static const float SkinMinScreen[] = {0.25f, 0.18f, 0.12f, 0.08f, 0.05f};
	const int32 VD = FMath::Clamp(S->GetViewDistanceQuality(), 0, 4);
	const int32 GI = S->GetGlobalIlluminationQuality();
	const int32 Sh = S->GetShadowQuality();

	const FCoHGpuInfo Gpu = QueryGpu();
	const double VramGB = Gpu.bValid ? CoHPerfGB(Gpu.DedicatedBytes) : 8.0;
	const bool bTightVram = VramGB < 10.5;

	auto SetCVarInt = [](const TCHAR* Name, int32 Val)
	{
		if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name))
			V->Set(Val, ECVF_SetByGameSetting);
	};
	auto SetCVarFloat = [](const TCHAR* Name, float Val)
	{
		if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name))
			V->Set(Val, ECVF_SetByGameSetting);
	};

	IConsoleVariable* NaniteVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.MaxPixelsPerEdge"));
	if (NaniteVar) NaniteVar->Set(PixelsPerEdge[VD], ECVF_SetByGameSetting);
	IConsoleVariable* RtVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Enable"));
	if (RtVar) RtVar->Set((!bTightVram && GI >= 4) ? 1 : 0, ECVF_SetByGameSetting);
	IConsoleVariable* VsmVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Enable"));
	if (VsmVar) VsmVar->Set((!bTightVram && Sh >= 3) ? 1 : 0, ECVF_SetByGameSetting);
	IConsoleVariable* SkinVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Skinning.DefaultAnimationMinScreenSize"));
	if (SkinVar) SkinVar->Set(SkinMinScreen[VD], ECVF_SetByGameSetting);
	if (IConsoleVariable* AaVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod")))
		AaVar->Set(4, ECVF_SetByGameSetting);

	// Strict VRAM guardrails for 19-zone open world (L_ParagonCity) so 8 GB GPUs never overflow VRAM!
	if (bTightVram)
	{
		const int32 TexPoolMB = VramGB < 6.0 ? 1000 : 1800;
		const int32 NanitePoolMB = VramGB < 6.0 ? 320 : 512;
		SetCVarInt(TEXT("r.Streaming.PoolSize"), TexPoolMB);
		SetCVarInt(TEXT("r.Streaming.UseFixedPoolSize"), 1);
		SetCVarInt(TEXT("r.Streaming.MaxTempMemoryAllowed"), 128);
		SetCVarInt(TEXT("r.Nanite.Streaming.StreamingPoolSize"), NanitePoolMB);
		SetCVarInt(TEXT("r.Lumen.HardwareRayTracing"), 0);
		SetCVarInt(TEXT("r.LumenScene.SurfaceCache.AtlasSize"), 2048);
		SetCVarFloat(TEXT("r.VT.PoolSizeScale"), 0.5f);
		SetCVarInt(TEXT("r.RayTracing.Geometry.StaticMeshes"), 0);
		SetCVarInt(TEXT("r.RayTracing.Geometry.InstancedStaticMeshes"), 0);
		SetCVarInt(TEXT("r.RayTracing.Geometry.SkeletalMeshes"), 0);
		SetCVarInt(TEXT("r.RayTracing.Culling"), 1);
		SetCVarFloat(TEXT("r.RayTracing.Culling.Radius"), 8000.f);
	}
	if (S->GetScreenResolution().X > 1920 && VD <= 2)
	{
		static const float ScreenPctCap[] = {60.f, 67.f, 75.f};
		if (IConsoleVariable* SpVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
		{
			const float Cap = ScreenPctCap[VD];
			if (SpVar->GetFloat() > Cap) SpVar->Set(Cap, ECVF_SetByGameSetting);
		}
	}

	UE_LOG(LogTemp, Display, TEXT("CoH graphics: view distance %d, shadow %d, lighting %d -> r.Nanite.MaxPixelsPerEdge %d, r.Shadow.Virtual.Enable %d, r.RayTracing.Enable %d, r.Skinning.DefaultAnimationMinScreenSize %.2f"),
		VD, Sh, GI,
		NaniteVar ? NaniteVar->GetInt() : -1,
		VsmVar ? VsmVar->GetInt() : -1,
		RtVar ? RtVar->GetInt() : -1,
		SkinVar ? SkinVar->GetFloat() : -1.f);
}

/** lamps, trees and city life that go with a quality level */
static void CoHPerfApplyDerived(UWorld* World, int32 Quality, bool bSave)
{
	static const float Crowd[] = {.30f, .50f, .70f, 1.f};
	static const float Traffic[] = {.35f, .60f, .80f, 1.f};
	static const int32 Lamps[] = {1, 1, 2, 3};
	static const int32 Props[] = {0, 1, 2, 3};
	Quality = FMath::Clamp(Quality, 0, 3);
	CoHPerfApplyCodeCVars();
	CoHPerfSetDensity(World, Crowd[Quality], Traffic[Quality], bSave);
	if (bSave)
	{
		GCoHPerfLampOverride = -1;
		GCoHPerfPropOverride = -1;
		GConfig->SetInt(CoHPerfSection, TEXT("LampLights"), Lamps[Quality], GGameUserSettingsIni);
		GConfig->SetInt(CoHPerfSection, TEXT("PropDistance"), Props[Quality], GGameUserSettingsIni);
	}
	else
	{
		GCoHPerfLampOverride = Lamps[Quality];
		GCoHPerfPropOverride = Props[Quality];
	}
	if (UCoHPerformance* Self = World ? World->GetSubsystem<UCoHPerformance>() : nullptr)
		Self->ApplyToWorld();
}

void UCoHPerformance::ApplyPreset(UWorld* World, int32 Quality, bool bSave)
{
	Quality = FMath::Clamp(Quality, 0, 3);
	if (UGameUserSettings* S = UGameUserSettings::GetGameUserSettings())
	{
		S->SetOverallScalabilityLevel(Quality);
		S->ApplyNonResolutionSettings();
		if (bSave) S->SaveSettings();
	}
	CoHPerfApplyDerived(World, Quality, bSave);
	if (bSave) GConfig->Flush(false, GGameUserSettingsIni);
}

// ---------------------------------------------------------------- hardware

FCoHGpuInfo UCoHPerformance::QueryGpu()
{
	FCoHGpuInfo Out;
#if PLATFORM_WINDOWS
	IDXGIFactory4* Factory = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), (void**)&Factory)) || !Factory) return Out;
	IDXGIAdapter1* Adapter = nullptr;
	for (UINT I = 0; Factory->EnumAdapters1(I, &Adapter) != DXGI_ERROR_NOT_FOUND; ++I)
	{
		DXGI_ADAPTER_DESC1 Desc;
		// the game runs on the card with the most memory (skip Microsoft's software adapter)
		if (SUCCEEDED(Adapter->GetDesc1(&Desc)) && !(Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
			&& (uint64)Desc.DedicatedVideoMemory > Out.DedicatedBytes)
		{
			Out.Name = FString(Desc.Description).TrimStartAndEnd();
			Out.DedicatedBytes = Desc.DedicatedVideoMemory;
			IDXGIAdapter3* Adapter3 = nullptr;
			if (SUCCEEDED(Adapter->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&Adapter3)) && Adapter3)
			{
				DXGI_QUERY_VIDEO_MEMORY_INFO Info;
				if (SUCCEEDED(Adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &Info)))
				{
					Out.UsedBytes = Info.CurrentUsage;
					Out.BudgetBytes = Info.Budget;
				}
				Adapter3->Release();
			}
			Out.bValid = true;
		}
		Adapter->Release();
	}
	Factory->Release();
#endif
	return Out;
}

static double CoHPerfGB(uint64 Bytes) { return double(Bytes) / (1024.0 * 1024.0 * 1024.0); }

FString UCoHPerformance::HardwareLine()
{
	const FCoHGpuInfo Gpu = QueryGpu();
	const FPlatformMemoryStats Mem = FPlatformMemory::GetStats();
	FString Line = Gpu.bValid
		? FString::Printf(TEXT("%s: %.1f of %.1f GB video memory"), *Gpu.Name, CoHPerfGB(Gpu.UsedBytes), CoHPerfGB(Gpu.DedicatedBytes))
		: FString(TEXT("Graphics card: unknown"));
	Line += FString::Printf(TEXT("  |  RAM %.1f of %u GB"), CoHPerfGB(Mem.UsedPhysical), FPlatformMemory::GetConstants().TotalPhysicalGB);
	return Line;
}

int32 UCoHPerformance::AutoDetect(UWorld* World)
{
	UGameUserSettings* S = UGameUserSettings::GetGameUserSettings();
	if (!S) return 2;
	S->RunHardwareBenchmark();
	S->ApplyHardwareBenchmarkResults();
	int32 Quality = FMath::Min3(S->GetShadowQuality(), S->GetGlobalIlluminationQuality(), S->GetViewDistanceQuality());
	Quality = FMath::Clamp(Quality, 0, 3);

	// the benchmark measures speed, not memory: the city's textures and
	// Lumen need room, so small cards are capped (Robert's 8 GB card ran out at Epic)
	const FCoHGpuInfo Gpu = QueryGpu();
	const double VramGB = CoHPerfGB(Gpu.DedicatedBytes);
	if (Gpu.bValid && VramGB < 3.0)
	{
		Quality = 0;                                         // laptop / built-in graphics
		S->SetOverallScalabilityLevel(0);
		S->SetResolutionScaleValueEx(67.f);
	}
	else if (Gpu.bValid && VramGB < 6.0)
	{
		Quality = FMath::Min(Quality, 1);
		S->SetTextureQuality(FMath::Min(S->GetTextureQuality(), 1));
		S->SetGlobalIlluminationQuality(FMath::Min(S->GetGlobalIlluminationQuality(), 1));
		S->SetReflectionQuality(FMath::Min(S->GetReflectionQuality(), 1));
		S->SetShadowQuality(FMath::Min(S->GetShadowQuality(), 1));
		S->SetViewDistanceQuality(FMath::Min(S->GetViewDistanceQuality(), 1));
		S->SetVisualEffectQuality(FMath::Min(S->GetVisualEffectQuality(), 1));
		S->SetFoliageQuality(FMath::Min(S->GetFoliageQuality(), 1));
	}
	else if (Gpu.bValid && VramGB < 10.0)
	{
		Quality = FMath::Min(Quality, 2);                    // High is the 8 GB preset
		S->SetViewDistanceQuality(FMath::Min(S->GetViewDistanceQuality(), 2));
		S->SetShadowQuality(FMath::Min(S->GetShadowQuality(), 2));
		S->SetGlobalIlluminationQuality(FMath::Min(S->GetGlobalIlluminationQuality(), 2));
		S->SetReflectionQuality(FMath::Min(S->GetReflectionQuality(), 2));
		S->SetTextureQuality(FMath::Min(S->GetTextureQuality(), 2));
		S->SetVisualEffectQuality(FMath::Min(S->GetVisualEffectQuality(), 2));
		S->SetFoliageQuality(FMath::Min(S->GetFoliageQuality(), 2));
	}
	S->ApplyNonResolutionSettings();
	S->ApplyResolutionSettings(false);
	S->SaveSettings();
	CoHPerfApplyDerived(World, Quality, true);
	GConfig->Flush(false, GGameUserSettingsIni);
	UE_LOG(LogTemp, Display, TEXT("CoH graphics auto-detect: %s, %.1f GB VRAM, CPU score %.0f, GPU score %.0f -> quality %d"),
		*Gpu.Name, VramGB, S->GetLastCPUBenchmarkResult(), S->GetLastGPUBenchmarkResult(), Quality);
	return Quality;
}

// ---------------------------------------------------------------- world

bool UCoHPerformance::ShouldCreateSubsystem(UObject* Outer) const
{
	return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}

bool UCoHPerformance::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCoHPerformance::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UWorld* World = &InWorld;

	bool bAppliedCVars = false;
	if (!GCoHPerfDetected)
	{
		GCoHPerfDetected = true;
		int32 Forced = -1;
		if (FParse::Value(FCommandLine::Get(), TEXT("cohquality="), Forced))
		{
			ApplyPreset(World, Forced, false);              // test runs leave the player's settings alone
			bAppliedCVars = true;
		}
		else if (UGameUserSettings* S = UGameUserSettings::GetGameUserSettings())
		{
			if (S->GetLastCPUBenchmarkResult() < 0.f)       // never measured: first start on this PC
			{
				AutoDetect(World);
				bAppliedCVars = true;
			}
		}
	}
	if (!bAppliedCVars)
		CoHPerfApplyCodeCVars();                     // saved settings / subsequent PIE runs: Nanite, VSM, skinning, RT to match

	if (!LevelAddedHandle.IsValid())
	{
		LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UCoHPerformance::OnLevelAdded);

		float Seconds = 0.f;
		if (!World->GetMapName().Contains(TEXT("Entry")) && FParse::Value(FCommandLine::Get(), TEXT("cohbench="), Seconds) && Seconds > 0.f)
		{
			// let the streamed cells, textures and shaders settle before measuring
			float Warmup = 20.f;
			FParse::Value(FCommandLine::Get(), TEXT("cohbenchwarmup="), Warmup);
			BenchDelay = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Seconds](float)
			{
				BenchDelay.Reset();
				StartBench(Seconds, true);
				return false;
			}), FMath::Max(1.f, Warmup));
		}
	}
	ApplyToWorld();
}

void UCoHPerformance::Deinitialize()
{
	if (LevelAddedHandle.IsValid()) FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	if (BenchTick.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(BenchTick);
	if (BenchDelay.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(BenchDelay);
	BenchTick.Reset();
	BenchDelay.Reset();
	Super::Deinitialize();
}

void UCoHPerformance::OnLevelAdded(ULevel* Level, UWorld* InWorld)
{
	if (InWorld == GetWorld()) ApplyToLevel(Level);
}

void UCoHPerformance::ApplyToWorld()
{
	for (auto It = OriginalCull.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) It.RemoveCurrent();
	}
	for (auto It = OriginalSkinnedCull.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) It.RemoveCurrent();
	}
	if (UWorld* World = GetWorld())
		for (ULevel* Level : World->GetLevels())
			ApplyToLevel(Level);
	UE_LOG(LogTemp, Display, TEXT("CoH perf: applied lamps %d, props %d -> %d static ISMs, %d skinned ISMs"),
		LampLevel(), PropLevel(), OriginalCull.Num(), OriginalSkinnedCull.Num());
}

static void CoHPerfApplyLamp(ULocalLightComponent* Light, int32 Level)
{
	static const float Distance[] = {0.f, 3500.f, 7500.f, 12000.f};
	const bool bHadShadows = Light->CastShadows || Light->ComponentTags.Contains(CoHPerfShadowTag);
	const bool bShadows = bHadShadows && Level >= 3;
	const ACoHStationLamp* StationLamp = Cast<ACoHStationLamp>(Light->GetOwner());
	const bool bNightOff = StationLamp && StationLamp->bOnlyAtNight && Light->Intensity <= 0.01f;
	const bool bNewVis = Level > 0 && !bNightOff;
	const float NewDist = Distance[Level];
	const float NewFade = NewDist > 0.f ? 1500.f : 0.f;
	const bool bDirty = (Light->GetVisibleFlag() != bNewVis) ||
		!FMath::IsNearlyEqual(Light->MaxDrawDistance, NewDist) ||
		!FMath::IsNearlyEqual(Light->MaxDistanceFadeRange, NewFade) ||
		(Light->CastShadows != bShadows);
	if (!bDirty) return;
	Light->SetVisibility(bNewVis);
	Light->MaxDrawDistance = NewDist;
	Light->MaxDistanceFadeRange = NewFade;
	if (bHadShadows && !bShadows) Light->ComponentTags.AddUnique(CoHPerfShadowTag);
	else Light->ComponentTags.Remove(CoHPerfShadowTag);
	Light->SetCastShadows(bShadows);
	Light->MarkRenderStateDirty();
}

void UCoHPerformance::ApplyToLevel(ULevel* Level)
{
	if (!Level) return;
	const int32 Lamps = LampLevel();
	const int32 Props = PropLevel();
	static const int32 PropCull[] = {10000, 20000, 40000, 0};
	static const float SkinnedAnimCutoff[] = {0.35f, 0.22f, 0.14f, 0.0f};
	UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings();
	const bool bAllowRT = Settings && Settings->GetGlobalIlluminationQuality() >= 4;

	TArray<ULocalLightComponent*> Lights;
	TArray<UInstancedStaticMeshComponent*> Instanced;
	TArray<UInstancedSkinnedMeshComponent*> SkinnedInstanced;
	for (AActor* Actor : Level->Actors)
	{
		if (!IsValid(Actor) || Actor->IsA<APawn>()) continue;

		// street lamps (BP_RebornStreetLamp) and station lamps (ACoHStationLamp)
		if (Actor->GetClass()->GetName().Contains(TEXT("Lamp")))
		{
			Actor->GetComponents(Lights);
			for (ULocalLightComponent* Light : Lights) CoHPerfApplyLamp(Light, Lamps);
		}

		// trees, bushes, props: instanced meshes small enough not to be buildings
		Actor->GetComponents(Instanced);
		for (UInstancedStaticMeshComponent* Ism : Instanced)
		{
			const UStaticMesh* Mesh = Ism->GetStaticMesh();
			if (!Mesh || Mesh->GetBounds().SphereRadius * Ism->GetComponentScale().GetMax() > CoHPerfMeshSmallRadius) continue;
			const FIntPoint* Saved = OriginalCull.Find(Ism);
			const FIntPoint Orig = Saved ? *Saved : FIntPoint(Ism->InstanceStartCullDistance, Ism->InstanceEndCullDistance);
			if (!Saved) OriginalCull.Add(Ism, Orig);
			const int32 Cap = PropCull[Props];
			const int32 NewEnd = (Cap == 0) ? Orig.Y : (Orig.Y > 0 ? FMath::Min(Orig.Y, Cap) : Cap);
			const int32 NewStart = (Cap == 0) ? Orig.X : (Orig.X > 0 ? FMath::Min(Orig.X, NewEnd) : NewEnd * 4 / 5);
			if (Ism->InstanceStartCullDistance != NewStart || Ism->InstanceEndCullDistance != NewEnd)
				Ism->SetCullDistances(NewStart, NewEnd);
		}

		// Nanite Foliage skinned tree instances: cull by per-instance distance & screen-size animation cutoff
		Actor->GetComponents(SkinnedInstanced);
		for (UInstancedSkinnedMeshComponent* Skm : SkinnedInstanced)
		{
			if (!IsValid(Skm)) continue;
			const FIntPoint* Saved = OriginalSkinnedCull.Find(Skm);
			FIntPoint Orig;
			if (Saved) Orig = *Saved;
			else
			{
				Skm->GetCullDistances(Orig.X, Orig.Y);
				OriginalSkinnedCull.Add(Skm, Orig);
			}
			const int32 Cap = PropCull[Props];
			if (Cap == 0)
			{
				Skm->SetCullDistances(Orig.X, Orig.Y);
				Skm->SetAnimationMinScreenSize(0.f);
			}
			else
			{
				const int32 End = Orig.Y > 0 ? FMath::Min(Orig.Y, Cap) : Cap;
				const int32 Start = Orig.X > 0 ? FMath::Min(Orig.X, End) : End * 4 / 5;
				Skm->SetCullDistances(Start, End);
				Skm->SetAnimationMinScreenSize(SkinnedAnimCutoff[Props]);
			}
			if (Skm->bVisibleInRayTracing != bAllowRT)
			{
				Skm->bVisibleInRayTracing = bAllowRT;
				Skm->MarkRenderStateDirty();
			}
		}
	}
}

// ---------------------------------------------------------------- benchmark

void UCoHPerformance::StartBench(float Seconds, bool bQuit)
{
	if (BenchTick.IsValid()) return;
	BenchFrameMs.Reset();
	BenchGpuMs.Reset();
	BenchSeconds = FMath::Max(5.f, Seconds);
	BenchElapsed = 0.f;
	bBenchQuit = bQuit;
	BenchPeakVram = 0;
	UE_LOG(LogTemp, Display, TEXT("coh.bench: measuring for %.0f s"), BenchSeconds);
	BenchTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UCoHPerformance::TickBench));
}

bool UCoHPerformance::TickBench(float Delta)
{
	UWorld* World = GetWorld();
	if (!World) { BenchTick.Reset(); return false; }
	BenchElapsed += Delta;
	BenchFrameMs.Add(Delta * 1000.f);
	BenchGpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
	if ((BenchFrameMs.Num() % 30) == 0) BenchPeakVram = FMath::Max(BenchPeakVram, QueryGpu().UsedBytes);

	// a slow full turn, so the numbers cover the whole view and not one wall
	if (APlayerController* PC = World->GetFirstPlayerController())
		PC->SetControlRotation(PC->GetControlRotation() + FRotator(0.f, 360.f / 30.f * Delta, 0.f));

	if (BenchElapsed < BenchSeconds) return true;
	BenchTick.Reset();
	FinishBench();
	return false;
}

void UCoHPerformance::FinishBench()
{
	UWorld* World = GetWorld();
	TArray<float> Sorted = BenchFrameMs;
	Sorted.Sort();
	double Sum = 0.0, GpuSum = 0.0;
	for (float Ms : BenchFrameMs) Sum += Ms;
	for (float Ms : BenchGpuMs) GpuSum += Ms;
	const int32 N = FMath::Max(1, BenchFrameMs.Num());
	const double AvgMs = Sum / N;
	const float Worst1 = Sorted.Num() ? Sorted[FMath::Clamp(FMath::FloorToInt(Sorted.Num() * 0.99f), 0, Sorted.Num() - 1)] : 0.f;

	UGameUserSettings* S = UGameUserSettings::GetGameUserSettings();
	float NormScale = 100.f, Scale = 100.f, MinScale = 0.f, MaxScale = 100.f;
	if (S) S->GetResolutionScaleInformationEx(NormScale, Scale, MinScale, MaxScale);
	const FIntPoint Res = S ? S->GetScreenResolution() : FIntPoint::ZeroValue;
	const FCoHGpuInfo Gpu = QueryGpu();
	const FPlatformMemoryStats Mem = FPlatformMemory::GetStats();
	const int32 Overall = S ? S->GetOverallScalabilityLevel() : -1;
	static const TCHAR* Names[] = {TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Epic"), TEXT("Cinematic")};

	const FString Line = FString::Printf(
		TEXT("%s | map %s | preset %s | lamps %d, trees %d | %dx%d at %.0f%% | avg %.1f FPS (%.1f ms), 1%% low %.1f FPS | GPU %.1f ms | ")
		TEXT("VRAM %.2f GB now, %.2f GB peak, card %.1f GB (budget %.1f) | RAM %.2f GB, peak %.2f GB of %u GB | %s | %s\n"),
		*FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M")), World ? *World->GetMapName() : TEXT("?"),
		Overall >= 0 && Overall <= 4 ? Names[Overall] : TEXT("Custom"), LampLevel(), PropLevel(),
		Res.X, Res.Y, Scale, 1000.0 / FMath::Max(0.001, AvgMs), AvgMs, 1000.f / FMath::Max(0.001f, Worst1),
		GpuSum / FMath::Max(1, BenchGpuMs.Num()),
		CoHPerfGB(Gpu.UsedBytes), CoHPerfGB(FMath::Max(BenchPeakVram, Gpu.UsedBytes)), CoHPerfGB(Gpu.DedicatedBytes), CoHPerfGB(Gpu.BudgetBytes),
		CoHPerfGB(Mem.UsedPhysical), CoHPerfGB(Mem.PeakUsedPhysical), FPlatformMemory::GetConstants().TotalPhysicalGB,
		*Gpu.Name, *FPlatformMisc::GetCPUBrand().TrimStartAndEnd());

	FString Out = FPaths::ProjectLogDir() / TEXT("coh_bench.txt");
	FParse::Value(FCommandLine::Get(), TEXT("cohbenchout="), Out);
	FFileHelper::SaveStringToFile(Line, *Out, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
	UE_LOG(LogTemp, Display, TEXT("coh.bench: %s"), *Line);
	if (GEngine && World) GEngine->Exec(World, TEXT("memreport -full"));   // detail: Saved/Profiling/MemReports
	if (bBenchQuit) FPlatformMisc::RequestExit(false, TEXT("coh.bench"));
}

// ---------------------------------------------------------------- console

static void CoHPerfBenchCommand(const TArray<FString>& Args, UWorld* World)
{
	const float Seconds = Args.Num() ? FCString::Atof(*Args[0]) : 60.f;
	if (UCoHPerformance* Self = World ? World->GetSubsystem<UCoHPerformance>() : nullptr)
		Self->StartBench(Seconds, Args.Num() > 1 && Args[1] == TEXT("quit"));
}
static FAutoConsoleCommandWithWorldAndArgs CoHPerfBenchCmd(TEXT("coh.bench"),
	TEXT("coh.bench [seconds] [quit]: measure FPS, GPU time, RAM and VRAM while the camera turns; appends to Saved/Logs/coh_bench.txt"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CoHPerfBenchCommand));

static void CoHPerfPresetCommand(const TArray<FString>& Args, UWorld* World)
{
	if (Args.Num()) UCoHPerformance::ApplyPreset(World, FCString::Atoi(*Args[0]), false);
}
static FAutoConsoleCommandWithWorldAndArgs CoHPerfPresetCmd(TEXT("coh.preset"),
	TEXT("coh.preset 0-3: Low/Medium/High/Epic with lamps, trees and city life to match (not saved)"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CoHPerfPresetCommand));

static void CoHPerfLampsCommand(const TArray<FString>& Args, UWorld* World)
{
	if (Args.Num()) UCoHPerformance::SetLampLevel(World, FCString::Atoi(*Args[0]));
}
static FAutoConsoleCommandWithWorldAndArgs CoHPerfLampsCmd(TEXT("coh.lamps"),
	TEXT("coh.lamps 0-3: street lamp lights glow only / 40 m / 100 m with shadows / all"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CoHPerfLampsCommand));

static void CoHPerfPropsCommand(const TArray<FString>& Args, UWorld* World)
{
	if (Args.Num()) UCoHPerformance::SetPropLevel(World, FCString::Atoi(*Args[0]));
}
static FAutoConsoleCommandWithWorldAndArgs CoHPerfPropsCmd(TEXT("coh.trees"),
	TEXT("coh.trees 0-3: trees and props drawn to 100 / 200 / 400 m / as placed"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CoHPerfPropsCommand));
