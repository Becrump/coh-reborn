#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "CoHMutableBuilder.generated.h"

/**
 * Editor-only helper to programmatically build and synchronously compile
 * /Game/CoH/HeroCreator/CO_CoHHero so Mutable bodies work out-of-the-box at runtime.
 */
UCLASS()
class COHREBORN_API UCoHMutableBuilder : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static bool BuildAndCompileDefaultHeroCO();

	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static bool BuildAndCompileCoHBodyCO(const FString& BodyKey);

	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static bool BuildAllMutableHeroBases();

	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static bool BuildMetaHumanHeroPreset(const FString& SourcePresetPath, const FString& TargetHeroName);

	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static bool BakeHeroMorphTargets(const FString& TargetHeroName);

	UFUNCTION(BlueprintCallable, Category = "CoH|HeroCreator")
	static FBox InspectGroomBounds(const FString& GroomAssetPath);
};
