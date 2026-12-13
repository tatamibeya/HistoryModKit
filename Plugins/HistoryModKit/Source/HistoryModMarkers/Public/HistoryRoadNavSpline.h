// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Road navmesh along a spline (addendum 22, C7 / decision 42A). The base game marks its continent roads with
// My_RoadNavmeshSpline, which places BP_RoadNavMeshVolume boxes (NavModifierComponent, area NavArea_Default, an engine class)
// along a spline. The kit gives the same tool as a native actor: the area follows the spline as a chain of convex quads
// (curves included), not one cube. It changes only the baked navmesh; the area class must be a native engine NavArea (the
// base game's Blueprint areas are not in the kit, so the kit check refuses non-engine areas).
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Containers/Ticker.h"
#include "NavRelevantComponent.h"
#include "Components/SplineComponent.h"
#include "HistoryRoadNavSpline.generated.h"

class USplineComponent;
class UNavArea;
class UHistoryMarkerLinesComponent;

/** Navigation modifier that covers a ribbon along the owner's spline. */
UCLASS(ClassGroup = (History))
class HISTORYMODMARKERS_API UHistoryRoadNavComponent : public UNavRelevantComponent
{
	GENERATED_BODY()
public:
	UHistoryRoadNavComponent();
	virtual void GetNavigationData(FNavigationRelevantData& Data) const override;
	virtual void CalcAndCacheBounds() const override;

	/** The ribbon's quads in world space (4 points each: left/right at the start, right/left at the end), for the modifier and the editor lines. */
	void GetQuads(TArray<FVector>& OutPoints) const;
};

/**
 * The road's spline: the engine's spline (edited with the engine's spline tools: drag points and handles, add points in
 * the middle or extend from an end, snap to the ground ...). It tells the road every time it changes, also while dragging.
 */
UCLASS(ClassGroup = (History))
class HISTORYMODMARKERS_API UHistoryRoadSplineComponent : public USplineComponent
{
	GENERATED_BODY()
public:
	virtual void UpdateSpline() override;
	virtual void PostInitProperties() override;
	/** The engine material the engine's spline uses to draw its line in the editor (USplineComponent::LineMaterial / PointMaterial). */
	static const TCHAR* EngineLineMaterialPath() { return TEXT("/Engine/EngineMaterials/LineSetComponentMaterial"); }
};

UCLASS(meta = (DisplayName = "History Road Nav Spline"))
class HISTORYMODMARKERS_API AHistoryRoadNavSpline : public AActor
{
	GENERATED_BODY()
public:
	AHistoryRoadNavSpline();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Road") TObjectPtr<UHistoryRoadSplineComponent> Spline;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Road") TObjectPtr<UHistoryRoadNavComponent> RoadNav;

	/** Full width of the road area (cm). A spline point's scale Y multiplies it there (select a point and scale it with the scale tool, R): roads can widen and narrow. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Road", meta = (ClampMin = "50", UIMin = "100", UIMax = "3000")) float RoadWidth = 400.f; // addendum 30: 400 like the History body's road splines (Nav Volume Size 400 x 400)
	/** Height of the area above and below the spline (cm). The spline may be up to this far above or below the ground (default 1000 = 10 m, addendum 34). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Road", meta = (ClampMin = "20", UIMax = "2000")) float HalfHeight = 1000.f;
	/** Length of one piece along the spline (cm). Shorter follows curves more closely. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Road", meta = (ClampMin = "50", UIMax = "2000")) float SegmentLength = 200.f;
	/** Navigation area of the road. Must be a native engine class (default NavArea_Default, as the base game's roads). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Road") TSubclassOf<UNavArea> AreaClass;

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Destroyed() override;
	/** Called by the spline on every change (also during a drag): redraw the preview now, update the navmesh when it is still. */
	void OnSplineChanged();
#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

	/** Re-register the area with the navigation system and redraw the preview. */
	void RefreshRoad();
	/** Redraw only the preview (exactly the pieces the navmesh will get: translucent ribbon, edges, the height at each point). */
	void UpdatePreview();
	/** Tightest bend radius along the spline (cm), sampled per piece. A bend tighter than half the width folds the inner edge. */
	float GetTightestRadius() const;
	/** Half width of the area at a distance along the spline (RoadWidth / 2 times the spline scale Y there). */
	float GetHalfWidthAt(float Distance) const;

#if WITH_EDITORONLY_DATA
	/**
	 * Addendum 35A: the landscape spline segment this road was made from by "Make Road Nav from Landscape Splines" (empty = placed
	 * by hand; the button never touches such roads). Editor only: never cooked, the game does not read it.
	 */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Road|From Landscape Spline") TSoftObjectPtr<UObject> SourceLandscapeSegment;
	/** Addendum 34b: all the segments of the run of joined segments this road was made from, in order (empty on 35A roads: one segment). */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "Road|From Landscape Spline") TArray<TSoftObjectPtr<UObject>> SourceLandscapeSegments;
	/** Shape of the source segments when this road was made (to tell that the landscape spline was moved since). */
	UPROPERTY() int32 SourceShapeHash = 0;
	/** Shape of this road when it was made (to tell that the road was edited by hand since). */
	UPROPERTY() int32 MadeShapeHash = 0;
#endif
#if WITH_EDITOR
	/** Hash of this road's own shape: spline points, tangents, scales, the actor's place and RoadWidth (rounded to 1 cm). */
	int32 ComputeShapeHash() const;
#endif

private:
#if WITH_EDITORONLY_DATA
	UPROPERTY() TObjectPtr<UHistoryMarkerLinesComponent> Lines;
#endif
	double LastChangeTime = 0.0;
	FTSTicker::FDelegateHandle NavTicker;
};
