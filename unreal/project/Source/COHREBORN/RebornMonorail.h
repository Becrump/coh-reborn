// A rideable monorail train that runs a timetable along a track spline.
//
// The train's place on the line is a pure function of the server clock
// (AGameStateBase::GetServerWorldTimeSeconds), so every client shows the
// same train in the same place without streaming positions: the actor only
// replicates its existence. The cars are movable static meshes with walkable
// floors, so players who step inside ride along (character "based"
// movement). At each stop the train eases in, opens its doors, waits and
// leaves; at the ends of the line it reverses.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RebornMonorail.generated.h"

class USplineComponent;
class UStaticMesh;
class UStaticMeshComponent;

USTRUCT(BlueprintType)
struct FRebornMonorailStop
{
	GENERATED_BODY()

	/** Shown to riders ("Atlas Park", "Steel Canyon"...). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	FText Name;

	/** Where the middle of the train stops (world space; snapped to the track). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	FVector Location = FVector::ZeroVector;

	/** Distance along the track, filled in at BeginPlay. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Monorail")
	float Distance = 0.f;
};

USTRUCT(BlueprintType)
struct FRebornDestination
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	FText Name;

	/** Zone map to travel to; leave empty for "coming soon". */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	TSoftObjectPtr<UWorld> Map;
};

UCLASS()
class COHREBORN_API ARebornMonorail : public AActor
{
	GENERATED_BODY()

public:
	ARebornMonorail();

	/** Actor whose spline is the track (beam top = spline). If unset, BuiltInTrack is used. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	TObjectPtr<AActor> Track;

	/** Built-in spline component used directly when no external Track actor is assigned. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Monorail")
	TObjectPtr<USplineComponent> BuiltInTrack;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	TArray<FRebornMonorailStop> Stops;

	UPROPERTY(EditAnywhere, Category = "Monorail|Look")
	TObjectPtr<UStaticMesh> CarMesh;

	/** End cars (nose forward on the leading end). */
	UPROPERTY(EditAnywhere, Category = "Monorail|Look")
	TObjectPtr<UStaticMesh> NoseMesh;

	UPROPERTY(EditAnywhere, Category = "Monorail|Look")
	TObjectPtr<UStaticMesh> DoorMesh;

	UPROPERTY(EditAnywhere, Category = "Monorail")
	int32 NumCars = 3;

	/** Car length plus gap (cm). */
	UPROPERTY(EditAnywhere, Category = "Monorail")
	float CarPitch = 1550.f;

	UPROPERTY(EditAnywhere, Category = "Monorail")
	float CruiseSpeed = 2200.f;

	UPROPERTY(EditAnywhere, Category = "Monorail")
	float Acceleration = 120.f;

	/** Seconds at each stop with the doors open. */
	UPROPERTY(EditAnywhere, Category = "Monorail")
	float DwellSeconds = 25.f;

	/** Seconds the train waits at each end of the line before reversing. */
	UPROPERTY(EditAnywhere, Category = "Monorail")
	float TurnaroundSeconds = 30.f;

	/** Door x positions on a car (cm from the car centre) and how far a leaf slides. */
	UPROPERTY(EditAnywhere, Category = "Monorail")
	TArray<float> DoorX = { -350.f, 350.f };

	UPROPERTY(EditAnywhere, Category = "Monorail")
	float DoorSlide = 85.f;

	/** Closed continuous loop around Paragon City (wraps from end of spline back to start). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail")
	bool bClosedLoop = false;

	/** Allow riders to pick any station on this line for scenic express arrival (no loading screen!). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail|Travel")
	bool bEnableStopExpress = true;

	/** Zones this line serves. Riders pick one in the train; when the train
	 *  heads into the tunnel portal at either end of the line
	 *  the server takes everyone through the ride level to that zone. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail|Travel")
	TArray<FRebornDestination> Destinations;

	/** Transition level shown while the next zone loads. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Monorail|Travel")
	TSoftObjectPtr<UWorld> RideMap;

	UPROPERTY(ReplicatedUsing = OnRep_Destination, BlueprintReadOnly, Category = "Monorail|Travel")
	int32 Destination = INDEX_NONE;

	UPROPERTY(ReplicatedUsing = OnRep_ExpressStop, BlueprintReadOnly, Category = "Monorail|Travel")
	int32 ExpressTargetStop = INDEX_NONE;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Monorail|Travel")
	double ClockShift = 0.0;

	UFUNCTION(BlueprintCallable, Category = "Monorail")
	void ChooseStop(int32 StopIndex, APawn* Who);

	/** Server: a rider chose a destination. */
	void ChooseDestination(int32 Index, APawn* Who);

	/** Start the timetable with the train standing at its first stop, doors
	 *  opening (riders arriving by monorail appear inside it). */
	UPROPERTY(EditAnywhere, Category = "Monorail")
	bool bStartAtFirstStop = true;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Name of the stop the train is at (empty while moving). */
	UFUNCTION(BlueprintPure, Category = "Monorail")
	FText CurrentStopName() const;

	/** Name of the next stop. */
	UFUNCTION(BlueprintPure, Category = "Monorail")
	FText NextStopName() const;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnConstruction(const FTransform& Transform) override;

private:
	struct FLeg
	{
		float From, To;      // distances along the track
		float Start;         // timetable time the leg starts (s)
		float Move;          // seconds moving
		float Wait;          // seconds waiting at To
		int32 StopTo;        // stop index at To, or INDEX_NONE (line end)
	};

	USplineComponent* TrackSpline() const;
	void BuildCars();
	void BuildTimetable();
	/** Distance along the track and door opening (0..1) at timetable time T. */
	void Evaluate(double T, float& OutDist, float& OutDoors, int32& OutStop, int32& OutNext) const;
	float MoveTime(float Length) const;
	float TravelDistance(float Elapsed, float Length) const;
	void PlaceCars(float Dist, float Doors, float Direction);

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Cars;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Doors;

	TArray<FLeg> Legs;
	float Cycle = 0.f;
	float StartOffset = 0.f;
	double ExpressDepartTime = -1.0;
	bool bTravelling = false;
	bool IsAboard(const APawn* Pawn) const;
	void TickTravel(float Dist);
	void TickExpress(double BaseNow);
	void UpdateMenu();
	UFUNCTION()
	void OnRep_Destination();
	UFUNCTION()
	void OnRep_ExpressStop();
	TSharedPtr<class SWidget> Menu;
	TWeakObjectPtr<class APlayerController> MenuPlayer;
	bool bMenuDismissed = false;
	void ShowMenu(class APlayerController* PC);
	void HideMenu();
	int32 AtStop = INDEX_NONE;
	int32 NextStop = INDEX_NONE;
};
