// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Addendum 32 (decisions 51A / 54A): a spot marker has the base game's spot layout (_SpotLayout_C) built in.
// The base game bakes its continent navmesh with an editor-only layout actor at every spot: the building parts' wall boxes
// (WorldStatic, block Pawn, bFillCollisionUnderneathForNavmesh) cut a hole into the navmesh where the buildings stand, and
// the parts' SurroundingGreenNavmeshArea (a NavModifier, NavArea_Default) makes the ground around the spot plain ground.
// The kit gives the same two areas to the spot marker itself, as navigation modifiers (no collision is left in the level):
//   - Outer: NavArea_Default, replacing the continent's NavArea_Obstacle (the same "replace" rule as the road splines)
//   - Holes: NavArea_Null (the wall boxes; a castle has 9 of them)
// The component is editor-only (CreateEditorOnlyDefaultSubobject): it changes only the baked navmesh, which every bake path
// (Bake Navmesh, Package MOD's rebake, a manual RebuildNavigation) builds in the editor. The cooked level keeps only the
// marker and its root, as before. All values are the base game's (read from CityMesh01 / CastleMesh01 / VillageMesh01).
#pragma once

#include "CoreMinimal.h"
#include "NavRelevantComponent.h"
#include "HistoryMarkerTypes.h"
#include "HistorySpotNav.generated.h"

/** One box of a spot's layout, in the spot marker's frame (cm, +X = into the spot; Yaw in degrees around Z). */
struct FHistorySpotBox
{
	FVector Center = FVector::ZeroVector;
	FVector HalfExtent = FVector(100.f);
	float Yaw = 0.f;

	/** The 4 corners of the box's footprint in the marker's frame (counter-clockwise seen from above). */
	void GetLocalCorners2D(FVector2D Out[4]) const;
	/** True when the local point's X/Y is inside the box's footprint. */
	bool ContainsLocal2D(const FVector& Local) const;
};

/** The base game's layout of one spot type. */
struct HISTORYMODMARKERS_API FHistorySpotLayout
{
	/** SurroundingGreenNavmeshArea: the ground around the spot, NavArea_Default. */
	FHistorySpotBox Outer;
	/** The building parts' wall boxes: holes in the navmesh (NavArea_Null). */
	TArray<FHistorySpotBox> Holes;
	/** The box the buildings stand in (town / village: the wall box; castle: the bounds of its 9 boxes). The gate side is its -X face. */
	FHistorySpotBox Inner;

	/** Layout of a spot type (NotSet = town). */
	static const FHistorySpotLayout& Get(EHistorySpotType Type);

	/** Where the game puts an army that leaves the spot, in the marker's frame: 3 m in front of the entrance, 1 m up, facing -X (base spawn point turned by 180 degrees). */
	static FVector GetSpawnPoint() { return FVector(-300.f, 0.f, 100.f); }

	/** How far below the marker the holes reach (cm): the base boxes fill the navmesh under themselves (bFillCollisionUnderneathForNavmesh). */
	static float GetHoleDepthBelow() { return 1000.f; }
};

/** Navigation modifier of a spot marker: the outer area (NavArea_Default) and the building holes (NavArea_Null). */
UCLASS(ClassGroup = (History))
class HISTORYMODMARKERS_API UHistorySpotNavComponent : public UNavRelevantComponent
{
	GENERATED_BODY()
public:
	UHistorySpotNavComponent();
	virtual void GetNavigationData(FNavigationRelevantData& Data) const override;
	virtual void CalcAndCacheBounds() const override;

	/** Re-register the areas after the marker moved or its type changed. */
	void RefreshSpotNav();
};
