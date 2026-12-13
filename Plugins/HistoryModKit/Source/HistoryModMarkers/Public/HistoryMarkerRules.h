// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Rules for which markers a battlefield / continent needs. Pure data checks (no world queries), so the game's loader
// (stage 3 "use-time" check) and the kit's pre-check use the SAME code and can never disagree.
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HistoryMarkerTypes.h"
#include "HistoryMarkerRules.generated.h"

class AHistoryModMarker;
class ULevel;

/** Required count of one marker kind in one battlefield type. Max < 0 = no upper limit. */
struct HISTORYMODMARKERS_API FHistoryMarkerRequirement
{
	EHistoryMarkerKind Kind;
	int32 Min;
	int32 Max;
	/** For ArmySpawn: counted per side. For Gate: counted per gate kind. Unused otherwise. */
	int32 SubType = -1;
	const TCHAR* What;
};

UCLASS()
class HISTORYMODMARKERS_API UHistoryMarkerRules : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** The requirement table of a battlefield type (spec 3-3, appendix 4 C). */
	static const TArray<FHistoryMarkerRequirement>& GetBattlefieldRequirements(EHistoryBattlefieldType Type);

	/** Every marker in a level (any marker class). */
	static void GatherMarkers(const ULevel* Level, TArray<AHistoryModMarker*>& Out);

	/**
	 * Counts and relations of battlefield markers: required counts, exactly one bounds marker that names the type,
	 * every spawn marker has an opposing one (base dot test), all markers inside the bounds, markers' own checks.
	 * If Type is null the type is read from the bounds marker. Returns false when any Error was added.
	 */
	static bool CheckBattlefieldMarkers(const TArray<AHistoryModMarker*>& Markers, TArray<FHistoryMarkerIssue>& Out, const EHistoryBattlefieldType* Type = nullptr);

	/**
	 * Continent markers: exactly one start and one bounds marker, unique non-empty spot IDs, two-way connections,
	 * spots and start inside the bounds, at least one spot, markers' own checks. Returns false when any Error was added.
	 */
	static bool CheckWorldMarkers(const TArray<AHistoryModMarker*>& Markers, TArray<FHistoryMarkerIssue>& Out);

	static bool HasErrors(const TArray<FHistoryMarkerIssue>& Issues);

	/**
	 * Field battlefields have one kind of spawn marker (the base picks a random one and a facing one). The game's loader
	 * (its copy of these rules, 12/6) still wants each spawn to have a facing (dot <= FieldOpposingDot) spawn of the other
	 * Side, so the kit derives Side from facing: spawns sorted by name, "faces" edges, each connected group 2-coloured over
	 * a spanning tree (every spawn with a facing partner then has one of the other side). Order = index within its side.
	 * Does not depend on the current Side / Order.
	 */
	static void ComputeFieldSpawnSides(const TArray<const class AHistoryArmySpawnMarker*>& Spawns, TMap<const class AHistoryArmySpawnMarker*, TPair<EHistoryBattleSide, int32>>& Out);

	/** Blueprint/loader entry: check the markers of a loaded level as a battlefield of the given type. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD", meta = (DisplayName = "Check Battlefield Markers In Level"))
	static bool CheckBattlefieldLevel(const ULevel* Level, EHistoryBattlefieldType Type, TArray<FString>& Messages);
};
