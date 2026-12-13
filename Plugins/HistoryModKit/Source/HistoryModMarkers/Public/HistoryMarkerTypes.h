// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Shared types of the MOD markers (kit and game use the same module, same class paths).
#pragma once

#include "CoreMinimal.h"
#include "HistoryMarkerTypes.generated.h"

/** Kind of a marker. Stable values: written into exported JSON as names, never reorder. */
UENUM(BlueprintType)
enum class EHistoryMarkerKind : uint8
{
	ArmySpawn,
	DefenceHorse,
	DefenceTank,
	Gate,
	ArcherPoint,
	Duel,
	KillZ,
	BattleBounds,
	WorldStart,
	WorldBounds,
	Spot,
	WorldFeature
};

/** Which army a spawn marker belongs to. The base game's tags: Attacking / Attacked. */
UENUM(BlueprintType)
enum class EHistoryBattleSide : uint8
{
	Attacking UMETA(DisplayName = "Attacking"),
	Defending UMETA(DisplayName = "Defending (Attacked)")
};

/** Base SpotBattle_CityWallActor2: IsWall/ResDef = true is a city gate, false is the residents' resistance base. */
UENUM(BlueprintType)
enum class EHistoryGateKind : uint8
{
	CityGate       UMETA(DisplayName = "City gate"),
	ResistanceBase UMETA(DisplayName = "Residents' resistance base")
};

/** Battlefield types (base data layers): field battle, town/castle siege, village. */
UENUM(BlueprintType)
enum class EHistoryBattlefieldType : uint8
{
	Field   UMETA(DisplayName = "Field"),
	Spot    UMETA(DisplayName = "Town / Castle"),
	Village UMETA(DisplayName = "Village")
};

/**
 * Type of a continent spot (town / castle / village). Written by the kit's export into DT_SpotList.json "SpotType"
 * (the base table's EnumSpotType values City / Fort / Village). NotSet = the export keeps the JSON value.
 */
UENUM(BlueprintType)
enum class EHistorySpotType : uint8
{
	NotSet  UMETA(DisplayName = "(not set: keep the JSON value)"),
	City    UMETA(DisplayName = "Town (City)"),
	Fort    UMETA(DisplayName = "Castle (Fort)"),
	Village UMETA(DisplayName = "Village")
};

UENUM(BlueprintType)
enum class EHistoryIssueSeverity : uint8
{
	Info,
	Warning,
	Error
};

/** One finding of a check. Code is stable (documented in the author guide), Message is for people. */
USTRUCT(BlueprintType)
struct HISTORYMODMARKERS_API FHistoryMarkerIssue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "History|MOD") EHistoryIssueSeverity Severity = EHistoryIssueSeverity::Error;
	UPROPERTY(BlueprintReadOnly, Category = "History|MOD") FString Code;
	UPROPERTY(BlueprintReadOnly, Category = "History|MOD") FString Message;
	/** The actor the finding is about (may be null). */
	UPROPERTY() TWeakObjectPtr<AActor> Actor;
#if WITH_EDITORONLY_DATA
	/** The asset the finding is about (MOD asset checks; may be empty). Editor only: the kit's message log selects it on click. */
	UPROPERTY() FSoftObjectPath Asset;
#endif

	FHistoryMarkerIssue() = default;
	FHistoryMarkerIssue(EHistoryIssueSeverity InSeverity, const FString& InCode, const FString& InMessage, const AActor* InActor = nullptr)
		: Severity(InSeverity), Code(InCode), Message(InMessage), Actor(const_cast<AActor*>(InActor)) {}

	FString ToString() const;
};

/**
 * Fixed values of the base game's battle parts that the kit shows and checks.
 * Source: reading of the base BPs (integration thread, /mnt/project-files/3dmod-integration/base-battle-parts.md).
 * Values marked PROVISIONAL must be re-checked against the base BP before release.
 */
namespace HistoryMarkerConstants
{
	/** Base spawn search: a ray from 5 m above to 50 m below the spawn point (Visibility). */
	constexpr float SpawnTraceUp = 500.f;
	constexpr float SpawnTraceDown = 5000.f;
	/**
	 * Base movement to a placed point (gate attack point, defence area, archer point, the end of a walk): AI MoveTo with
	 * Project Goal On Navigation, which projects with the navmesh's DefaultQueryExtent, the engine default (50, 50, 250)
	 * (12/11, battlefield thread, BP_MoveInToEnemyAttackRange). Was 500 high: a point 250-500 cm off the navmesh passed the
	 * kit but soldiers could not reach it in the game.
	 */
	const FVector NavProjectExtent(50.f, 50.f, 250.f);
	/** BF-SPAWN-BACK (the army moved 20 m back in a field battle) keeps its own, wider vertical search (unchanged 12/11). */
	constexpr float SpawnBackSearchZ = 500.f;
	/** Field battle: enemy spawn points are those whose forward dot product is <= this. */
	constexpr float FieldOpposingDot = -0.5f;
	/** Town / castle / village battle: same test with this threshold. */
	constexpr float SpotOpposingDot = 0.f;
	/** Gate damage / defence box, full size in cm (base: 280 x 39 x 363 with Y scale 0.4 applied). */
	const FVector GateBoxSize(280.f, 15.6f, 363.f);
	/**
	 * Base gate SpotBattle_CityWallActor2, box BoxCollForDamageFromEnemy: half extent 280.48 (along the wall) x 39.43 (thickness)
	 * x 363.53 (height), at the actor's origin. The loader spawns the base gate turned by GateYawFromMarker, so in the marker's
	 * frame the thickness runs along X (front-back) and the wall along Y. It stretches the box to reach every attack point.
	 */
	constexpr float GateYawFromMarker = -90.f;
	const FVector GateDamageBaseHalf(39.43f, 280.48f, 363.53f); // in the marker's frame: X = thickness, Y = along the wall
	constexpr float GateReachMargin = 60.f;
	// 12/10: the base gate's look (S_Portcullis, component at (0,0,-50) turned 90 degrees in SpotBattle_CityWallActor2; mesh bounds
	// origin (0.33, 0, 384.76), half (8.45, 276.86, 379.13), read from the base asset: bp_work/insp/r1210def/cw2_components.json),
	// in the marker's frame (X = thickness, toward the green arrow; Y = along the wall). The same look for city gates and
	// resistance bases; drawn as an outline when VisualMesh is empty.
	const FVector GateBaseLookCenter(0.33f, 0.f, 334.76f);
	const FVector GateBaseLookHalf(8.45f, 276.86f, 379.13f);
	/** Base KillZVolume_Battle: 320000 x 320000 x 32000 (full size in cm, X/Y). */
	constexpr float KillZBaseSize = 320000.f;
	/** Base ChildAttackPoint1-5, 100 cm apart. */
	constexpr int32 GateDefaultAttackPoints = 5;
	constexpr float GateAttackPointSpacing = 100.f;
	constexpr int32 GateMaxAttackPoints = 16;
	/** Archer spot box: 50 cm cube, Z scale 2, offset -50 (base ArcherySpotOnCityWallActor, PROVISIONAL). */
	const FVector ArcherBoxSize(50.f, 50.f, 100.f);
	const FVector ArcherBoxOffset(0.f, 0.f, -50.f);
}
