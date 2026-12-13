// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Battlement collision box (addendum 23). MOD levels cannot hold Blueprints, so this native actor gives authors the base
// game's battlement collision (Battle_CityWall001's BoxTopSmall boxes): Custom, Query Only, Object Type WorldDynamic,
// overlap events on, characters can step up on it; traces Visibility / Camera / MouseClick ignored; objects: ArrowGunBullet
// ignored (the defenders' arrows and bullets appear just outside the merlons and must not vanish there), everything else
// blocked (soldiers, cannon balls, ...). The responses are fixed; authors change only the size.
// Unlike the markers this actor stays in the cooked level and is used by the game as collision.
// Contract with the game: class path /Script/HistoryModMarkers.HistoryBattlementCollision and the property names never change.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HistoryBattlementCollision.generated.h"

class UBoxComponent;

UCLASS(meta = (DisplayName = "History Battlement Collision"), HideCategories = (Rendering, Replication, Collision, Input, HLOD, Physics, Networking, LOD, Cooking, DataLayers, WorldPartition, LevelInstance))
class HISTORYMODMARKERS_API AHistoryBattlementCollision : public AActor
{
	GENERATED_BODY()
public:
	AHistoryBattlementCollision();

	/**
	 * Half size of the box in cm: X = along the wall, Y = thickness, Z = height. Default = the base game's merlon box
	 * (BoxTopSmall: 100 x 30 x 260 cm, bottom about 1 m below the wall walk, top about 1.6 m above it).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Battlement", meta = (ClampMin = "1")) FVector HalfExtent = FVector(50.f, 15.f, 130.f);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Battlement") TObjectPtr<UBoxComponent> Box;

	/** The base game's merlon box (BoxTopSmall) half size, spacing (centre to centre along the wall) and its bottom below the walk. */
	static FVector GetDefaultHalfExtent() { return FVector(50.f, 15.f, 130.f); }
	static float GetDefaultSpacing() { return 220.f; }
	static float GetDefaultBottomBelowWalk() { return 100.f; }

	/** Apply the fixed collision of BoxTopSmall to a box component (used by the actor and the kit's checks). */
	static void ApplyBattlementCollision(UBoxComponent* Box);

	virtual void OnConstruction(const FTransform& Transform) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
};
