// Kit-wide values that come from the game (MOD slot, navmesh budget, allowed classes).
// Stored in Config/DefaultHistoryModKit.ini of the kit. Authors must not change them.
#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "HistoryModKitSettings.generated.h"

/**
 * A base-game weapon mesh the Vehicle check of SoldierLookTemplate.json compares with (JS-VEH-ORIENT). Values come from the integration
 * thread: Size = the mesh's local bounds size (cm), Scale / Yaw = the component's relative scale and yaw in the game, so that
 * Size * Scale turned by Yaw is what the player sees (front +Y).
 */
USTRUCT(BlueprintType)
struct FHistoryKitVehicleRef
{
	GENERATED_BODY()
	/** DT_SoldierTypeList TypeName of the unit kind (e.g. 砲兵, 砲戦車, 飛行戦艦). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle") FString TypeName;
	/** Base-game mesh name, for the message only (e.g. MyEarlyCanon). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle") FString Mesh;
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle") FVector Size = FVector::ZeroVector;
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle") float Scale = 1.f;
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Vehicle") float Yaw = 0.f;
};

UCLASS(Config = HistoryModKit, DefaultConfig, BlueprintType, meta = (DisplayName = "History MOD Kit"))
class HISTORYMODKITEDITOR_API UHistoryModKitSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UHistoryModKitSettings();

	/** Kit version written into ModManifest.json. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Kit") FString KitVersion = TEXT("0.1.0");

	/** Content compatibility version written into ModManifest.json. The game refuses MODs whose value differs from its own. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Kit") int32 ContentCompatibilityVersion = 1;

	/** Name of the game release the MODs are cooked against (Releases/<name>/Windows/AssetRegistry.bin). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Kit") FString BasedOnRelease = TEXT("Latest");

	/** Centre of the game's MOD battlefield slot (world cm). Authors build at the origin; the kit moves the level here at package time. Aligned to the 3990 cm tile grid (12/3). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Battlefield slot") FVector SlotCenter = FVector(131670.f, 199500.f, 0.f);

	/** Half size of the slot. Every battlefield must fit inside. PROVISIONAL. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Battlefield slot") FVector SlotHalfExtent = FVector(20000.f, 20000.f, 10000.f);

	/** Ground height of the slot in the game (the template ground is placed here). PROVISIONAL. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Battlefield slot") float SlotGroundZ = 0.f;

	/** Most navmesh tiles a continent MOD may use (game tile pool - base - battlefield slot - reserve). PROVISIONAL until T1-T5. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Continent") int32 ContinentTileBudget = 60000;

	/** Search node limit of the walking-path check between connected spots (WD-NAV-PATH). The kit's navmesh default (2048) gives up on long paths. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Continent") int32 NavCheckMaxSearchNodes = 65536;

	/** WD-NAV-ROAD: a walking path between connected spots that goes this far (cm) over the ground off the roads (NavArea_Obstacle) is reported. Short gaps where the green areas meet are not. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Continent") float OffRoadWarnCm = 200.f;

	/** A continent MOD is moved at package time so that its bounds box ends at or before this X (world cm, the edge of the base continent). Authors build at the origin. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Continent") float ContinentMaxX = -410000.f;

	/** Collision profile names a battlefield's collision meshes may use (the kit's presets). Empty = only Visibility blocking is checked. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Checks") TArray<FName> CollisionPresetNames;

	/** Native actor classes a MOD battlefield / continent level may contain (besides the History markers). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Checks") TArray<FString> AllowedLevelActorClasses;

	/** Top-level asset classes a MOD may contain. */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Checks") TArray<FString> AllowedAssetClasses;

	/** File extensions allowed in a finished MOD folder (lower case, with dot). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Checks") TArray<FString> AllowedModFileExtensions;

	/** Base-game weapon meshes per TypeName for JS-VEH-ORIENT. Empty until the integration thread sends the values (the check is skipped with an Info). */
	UPROPERTY(Config, VisibleAnywhere, BlueprintReadOnly, Category = "Checks") TArray<FHistoryKitVehicleRef> VehicleRefs;

	static const UHistoryModKitSettings* Get() { return GetDefault<UHistoryModKitSettings>(); }

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
