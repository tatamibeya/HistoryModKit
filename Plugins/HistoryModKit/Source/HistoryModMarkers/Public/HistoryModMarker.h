// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// MOD markers: C++ actors MOD authors place instead of the base game's Blueprint parts.
// At load time the game spawns its own BP (spawn point, gate, archer spot, ...) at each marker (decision 18 / 33).
// Contract with the game: class paths /Script/HistoryModMarkers.<Class> and the UPROPERTY names below never change
// (only additions). Cooked levels contain only the actor and its root SceneComponent: every visual is editor-only.
// Addendum 36 (12/10): HistoryDefenceHorseMarker -> HistoryArmyDefenceSpawnMarker and HistoryDefenceTankMarker ->
// HistoryArmyDefenceTankSpawnMarker. The old paths load through [CoreRedirects] in the plugin's Config/DefaultHistoryModKit.ini.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Engine/EngineTypes.h" // FFilePath (LookGlb)
#include "UObject/ObjectSaveContext.h"
#include "HistoryMarkerTypes.h"
#include "HistoryModMarker.generated.h"

class UArrowComponent;
class UBillboardComponent;
class UBoxComponent;
class UTextRenderComponent;
class UHistoryMarkerLinesComponent;
class UStaticMesh;
class UHistorySpotNavComponent;
struct FHistorySpotLayout;

UCLASS(Abstract, NotBlueprintable, HideCategories = (Rendering, Replication, Collision, Input, HLOD, Physics, Networking, LOD, Cooking, DataLayers, WorldPartition, Actor, LevelInstance))
class HISTORYMODMARKERS_API AHistoryModMarker : public AActor
{
	GENERATED_BODY()
public:
	AHistoryModMarker();

	virtual EHistoryMarkerKind GetMarkerKind() const PURE_VIRTUAL(AHistoryModMarker::GetMarkerKind, return EHistoryMarkerKind::ArmySpawn;);

	/**
	 * Text shown above the marker in the editor (ASCII: the editor text font has no CJK glyphs). Empty = no label.
	 * Addendum 36: the menu name (the class name split into words, as in Place Actors); a second line names the role where one
	 * class has several (attacking / defending, city gate / resistance base, battlefield type, feature type).
	 */
	virtual FString GetMarkerLabel() const;
	/** The class's menu name (DisplayName, e.g. "History Army Spawn Marker"); the same name the checks use. */
	static FString GetMarkerMenuName(const UClass* Class);

	/** Checks that need only this marker's own values. */
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const {}

	/** Facing used by the base game (actor forward, flattened to the ground plane). */
	FVector GetFacing2D() const;

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void PostActorCreated() override;
#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
#endif

	/**
	 * Addendum 36 H: markers that stand on the ground (army spawns, defence areas, archer points) keep their pivot on the
	 * ground and their box above it. False (the default, so every level saved before has false) = the old way: the spawn and
	 * defence boxes centred on the pivot, the archer box below it. Set on markers placed with this kit and by MovePivotToGround.
	 * The game's loader reads it to place the base parts the same way in both cases.
	 */
	UPROPERTY() bool bPivotOnGround = false;

	/** How far the pivot goes down when it moves to the ground (0 = not a ground marker): the box's half height (spawns, areas) or its full height (archer). */
	virtual float GetGroundDrop() const { return 0.f; }

	UFUNCTION(BlueprintPure, Category = "History|MOD") bool IsPivotOnGround() const { return bPivotOnGround; }

	/** Old level: move the pivot down by GetGroundDrop (the box stays where it was) and set bPivotOnGround. False when nothing changed. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD") bool MovePivotToGround();

	/** Centre of the spawn / defence box in the world (pivot on the ground: half its height above the pivot). */
	FVector GetGroundBoxCenter() const;

	/** Redraw the editor visuals of every marker of class Only (and subclasses) in Level. */
	static void RefreshMarkersInLevel(ULevel* Level, UClass* Only);

protected:
	/** Refresh boxes, label and lines from the properties. */
	void RefreshVisuals();
	virtual void UpdateMarkerVisuals() {}
	virtual FLinearColor GetMarkerColor() const { return FLinearColor(1.f, 0.8f, 0.1f); }

	UPROPERTY(VisibleAnywhere, Category = "Marker") TObjectPtr<USceneComponent> Root;

#if WITH_EDITORONLY_DATA
	UPROPERTY() TObjectPtr<UArrowComponent> Arrow;
	UPROPERTY() TObjectPtr<UBillboardComponent> Sprite;
	UPROPERTY() TObjectPtr<UTextRenderComponent> Label;
	UPROPERTY() TObjectPtr<UBoxComponent> RangeBox;
	UPROPERTY() TObjectPtr<UHistoryMarkerLinesComponent> Lines;
#endif

	/** Helpers for derived classes (no-ops in cooked builds). */
	void ShowRangeBox(const FVector& HalfExtent, const FVector& RelativeOffset, const FLinearColor& Color);
	void HideRangeBox();
	void SetEditorLines(const TArray<struct FHistoryMarkerLine>& InLines);
	void SetEditorBoxes(const TArray<struct FHistoryMarkerSolidBox>& InBoxes);
	void ShowArrow(bool bShow, float Length = 200.f);
};

// ---------------------------------------------------------------------------------------------------------------------
// Battlefield markers
// ---------------------------------------------------------------------------------------------------------------------

/** Army spawn area (base BattleArmySpawnPoint). Forward = the direction the army faces. */
UCLASS(meta = (DisplayName = "History Army Spawn Marker"))
class HISTORYMODMARKERS_API AHistoryArmySpawnMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::ArmySpawn; }
	virtual FString GetMarkerLabel() const override;
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/**
	 * Attacking or defending army. Town/castle/village: becomes the base tag Attacking / Attacked.
	 * Field: not shown. The base field battle picks a random spawn for one army and a facing one (>= 120 degrees) for the other,
	 * so a field has one kind of spawn marker; the kit fills Side / Order in itself when the level is saved (PreSave).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (EditCondition = "!bInFieldBattlefield && !bSideFixed", EditConditionHides)) EHistoryBattleSide Side = EHistoryBattleSide::Attacking;

	/**
	 * Addendum 36 G (owner 12/10): no longer shown. Neither the base game nor the loader reads it (the base shuffles the spawn
	 * points and assigns them i % N). Kept, not edited, so that older levels and the game's copy of the class still load.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Marker") int32 Order = 0;

	/** Half size of the spawn area in cm: X = depth (forward), Y = width, Z = height. The game scales its spawn cube to it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (ClampMin = "50")) FVector HalfExtent = FVector(600.f, 1500.f, 100.f);

#if WITH_EDITORONLY_DATA
	/** Editor only, not saved: the level's Battle Bounds Marker says Field (hides Side / Order, one kind of marker). */
	UPROPERTY(Transient) bool bInFieldBattlefield = false;
	/** Editor only, not saved: Side cannot be changed (History Army Defence Wall Spawn Marker is always Defending). */
	UPROPERTY(Transient) bool bSideFixed = false;
#endif

	/** True when Level holds a Battle Bounds Marker of type Field. */
	static bool IsFieldLevel(const ULevel* Level);

	virtual float GetGroundDrop() const override { return static_cast<float>(HalfExtent.Z * FMath::Abs(GetActorScale3D().Z)); }

#if WITH_EDITOR
	/** Field: Side / Order from the facing of every spawn marker in the level (see UHistoryMarkerRules::ComputeFieldSpawnSides). */
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
#endif

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override;
};

/** Base for the town/castle defenders' areas. */
UCLASS(Abstract)
class HISTORYMODMARKERS_API AHistoryDefenceAreaMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/** Half size of the area in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (ClampMin = "50")) FVector HalfExtent = FVector(800.f, 800.f, 100.f);

	virtual float GetGroundDrop() const override { return static_cast<float>(HalfExtent.Z * FMath::Abs(GetActorScale3D().Z)); }

protected:
	virtual void UpdateMarkerVisuals() override;
};

/**
 * Defenders on the walls of a town/castle (the base game's BattleArmySpawnPoint with the tag Attacked): the defenders' archers,
 * gunners and artillery appear at random points in the box. Addendum 36: on a town/castle battlefield this is the only kind of
 * defending spawn (at least 1); a History Army Spawn Marker with Side = Defending is an error there. Always Defending.
 * The game places it as an army spawn point with the tag Attacked (GetMarkerKind = ArmySpawn, Side = Defending).
 */
UCLASS(meta = (DisplayName = "History Army Defence Wall Spawn Marker"))
class HISTORYMODMARKERS_API AHistoryArmyDefenceWallSpawnMarker : public AHistoryArmySpawnMarker
{
	GENERATED_BODY()
public:
	AHistoryArmyDefenceWallSpawnMarker();
	virtual FString GetMarkerLabel() const override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif
protected:
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.2f, 0.5f, 1.f); }
};

/**
 * Town/castle defenders inside the walls (base BattleArmySpawnPoint_DefenceHorse): the defenders' infantry, cavalry, gun cavalry,
 * porters and their general appear at random points in the box. Was HistoryDefenceHorseMarker (CoreRedirects load old levels);
 * the JSON kind name stays DefenceHorse. 1 in a town/castle battlefield (the game uses only the first; more = warning BF-DEFENCE-MULTI).
 */
UCLASS(meta = (DisplayName = "History Army Defence Spawn Marker"))
class HISTORYMODMARKERS_API AHistoryArmyDefenceSpawnMarker : public AHistoryDefenceAreaMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::DefenceHorse; }
protected:
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.2f, 0.5f, 1.f); }
};

/**
 * Town/castle defenders' tanks and airships outside the walls (base BattleArmySpawnPoint_DefenceTank). Was HistoryDefenceTankMarker
 * (CoreRedirects load old levels); the JSON kind name stays DefenceTank. 1 in a town/castle battlefield (the game uses only the
 * first; more = warning BF-DEFENCE-MULTI).
 */
UCLASS(meta = (DisplayName = "History Army Defence Tank Spawn Marker"))
class HISTORYMODMARKERS_API AHistoryArmyDefenceTankSpawnMarker : public AHistoryDefenceAreaMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::DefenceTank; }
protected:
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.1f, 0.3f, 0.8f); }
};

/**
 * City gate or residents' resistance base (base SpotBattle_CityWallActor2). Forward (+X, the green arrow) = the gate's front,
 * pointing OUT toward the attackers (the base gate's +Y; the loader turns the base gate by GateYawFromMarker).
 * The game spawns its own gate BP here. The collision boxes are fixed (base values); only position, facing and the look change.
 */
UCLASS(meta = (DisplayName = "History Gate Marker"))
class HISTORYMODMARKERS_API AHistoryGateMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	AHistoryGateMarker();

	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::Gate; }
	virtual FString GetMarkerLabel() const override;
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker") EHistoryGateKind GateKind = EHistoryGateKind::CityGate;

	/** Where soldiers stand to attack (base ChildAttackPoint tag), relative to the marker. Default (12/10) as the base gate: on the gate's face, 5 points from -200 to +200 along it. Within 1 m of the face and 2.8 m to the side (MK-GATE-ATTACKPOINT-FAR). Drag the diamonds in the viewport. At least 1. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (MakeEditWidget = true)) TArray<FVector> AttackPoints;

	/**
	 * What the AI sight looks at (base SightTarget child actor), relative to the marker. Soldiers see the gate only when a
	 * Visibility line from their eyes reaches this point, and the damage box (red) blocks Visibility: keep it OUTSIDE the box,
	 * in front of it (+X) and high, like the base gate: 100 cm in front of the gate's face (60 cm in front of its 39 cm thick
	 * damage box), 600 cm high. Default (12/10) = that. Only the default changed, not the layout.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (MakeEditWidget = true)) FVector SightTarget = FVector(100.f, 0.f, 600.f);

	/** Optional look. Empty = the game shows its own gate as it is (decision 37 A). Must be a StaticMesh inside your MOD. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker|Look") TSoftObjectPtr<UStaticMesh> VisualMesh;

	/** Transform of the look relative to the marker. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker|Look") FTransform VisualMeshTransform;

	/**
	 * The base gate's damage box (BoxCollForDamageFromEnemy) after it is stretched to reach every attack point, in the marker's
	 * frame (+X = toward the attackers). Same rule as the loader (HistoryModBattleParts FitGateDamageBox):
	 *   MinX = min(C.X - D, P.X - Margin), MaxX = max(C.X + D, P.X + Margin), HalfW = max(W, |P.Y - C.Y| + Margin) over all points P,
	 *   result centre (MinX+MaxX)/2, C.Y, C.Z, half extent ((MaxX-MinX)/2, HalfW, H).
	 * BaseCenter / BaseHalf: the base box in the marker's frame (centre, half extent: X depth, Y width, Z height).
	 */
	static FBox ComputeGateDamageBox(const TArray<FVector>& Points, const FVector& BaseCenter, const FVector& BaseHalf, float Margin);
	/** ComputeGateDamageBox with the base gate's values (HistoryMarkerConstants::GateDamageBaseHalf, centre at the marker). */
	FBox GetGateDamageBox() const;

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override;

#if WITH_EDITORONLY_DATA
	/** Preview of VisualMesh (editor only, the game spawns its own component). */
	UPROPERTY() TObjectPtr<class UStaticMeshComponent> VisualPreview;
#endif
};

/** Archer position on a wall (base ArcherySpotOnCityWallActor, tag ArcherySpot). Forward = shooting direction. */
UCLASS(meta = (DisplayName = "History Archer Point Marker"))
class HISTORYMODMARKERS_API AHistoryArcherPointMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::ArcherPoint; }

	/**
	 * Addendum 37 B (owner 12/10): no longer in the Details panel. Every archer point is used by the defenders (the base game's
	 * archers on walls are defenders), and the kit checks every archer point as a defender's. Kept as a property, and in this
	 * place, because cooked MODs read the markers' properties by their order (see the layout rule at the top of this file).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Marker") EHistoryBattleSide Side = EHistoryBattleSide::Defending;

	/** The base archer spot's box (100 cm high) hangs below its pivot; the pivot goes down by its height (x scale). */
	virtual float GetGroundDrop() const override { return HistoryMarkerConstants::ArcherBoxSize.Z * FMath::Abs(static_cast<float>(GetActorScale3D().Z)); }

	/**
	 * Addendum 36 G (owner 12/10): no longer shown. Neither the base game (its archers pick the nearest free archer spot that sees
	 * an enemy) nor the loader reads it. Kept, not edited, so that older levels still load.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Marker") int32 WallSection = 0;

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.9f, 0.3f, 0.9f); }
};

/** The two duel positions (base DuelSpawnPoint index 0 and 1). Exactly 1 per battlefield. */
UCLASS(meta = (DisplayName = "History Duel Marker"))
class HISTORYMODMARKERS_API AHistoryDuelMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::Duel; }
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/** Position A (index 0), relative to the marker. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (MakeEditWidget = true)) FVector PointA = FVector(-400.f, 0.f, 0.f);
	/** Position B (index 1), relative to the marker. A and B face each other. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (MakeEditWidget = true)) FVector PointB = FVector(400.f, 0.f, 0.f);

	UFUNCTION(BlueprintPure, Category = "History|MOD") FTransform GetPointTransform(int32 Index) const;

protected:
	virtual void UpdateMarkerVisuals() override;
};

/** Fall-out height (base KillZVolume_Battle). Soldiers below the marker's Z are out of the battle. Exactly 1. */
UCLASS(meta = (DisplayName = "History KillZ Marker"))
class HISTORYMODMARKERS_API AHistoryKillZMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::KillZ; }

	/** Half size of the KillZ volume the game spawns (X, Y). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (ClampMin = "1000")) FVector2D HalfSize = FVector2D(160000.f, 160000.f);

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(1.f, 0.1f, 0.1f); }
};

/** Playable area of a battlefield. Also the navmesh bake range. Exactly 1; it also says which kind of battlefield the level is. */
UCLASS(meta = (DisplayName = "History Battle Bounds Marker"))
class HISTORYMODMARKERS_API AHistoryBattleBoundsMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::BattleBounds; }
	virtual FString GetMarkerLabel() const override;
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker") EHistoryBattlefieldType BattlefieldType = EHistoryBattlefieldType::Field;

	/** Half size of the playable area in cm (axis aligned to the marker's yaw). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (ClampMin = "1000")) FVector HalfExtent = FVector(15000.f, 15000.f, 5000.f);

	UFUNCTION(BlueprintPure, Category = "History|MOD") bool ContainsPoint(const FVector& WorldPoint) const;

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.2f, 1.f, 0.4f); }
};

// ---------------------------------------------------------------------------------------------------------------------
// Continent (world) markers
// ---------------------------------------------------------------------------------------------------------------------

/**
 * No longer used (addendum 28, decision 43A): a new game starts at the player's spot. Kept only so that levels made with an
 * earlier kit still load; NotPlaceable keeps it out of Place Actors. Check This Level says it can be deleted (WD-START-UNUSED).
 */
UCLASS(NotPlaceable, meta = (DisplayName = "History World Start Marker (no longer used)"))
class HISTORYMODMARKERS_API AHistoryWorldStartMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::WorldStart; }
protected:
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.2f, 1.f, 1.f); }
};

/** Playable area of the continent = the area the map image covers (World.json Bounds). Exactly 1. */
UCLASS(meta = (DisplayName = "History World Bounds Marker"))
class HISTORYMODMARKERS_API AHistoryWorldBoundsMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::WorldBounds; }
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/**
	 * Half of one side of the square map area, in cm (the area is 2 x this along X = map up / north and Y = map right / east).
	 * The game's map is square, so the area and the map image are square (decision 12/8). The land itself may be a rectangle:
	 * paint the rest of the square as sea. No upper limit (decision): the kit checks the navmesh tile budget.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (DisplayName = "Map Half Size (cm)", ClampMin = "100", UIMin = "1000")) float MapHalfSize = 100000.f;

	/** Half of the box height in cm (the box goes from centre - this to centre + this). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker", meta = (DisplayName = "Half Height (cm)", ClampMin = "100")) float HalfHeight = 20000.f;

	/** Old X/Y/Z half size (before 12/8). Kept only to read old levels: PostLoad moves max(X, Y) to MapHalfSize and Z to HalfHeight. */
	UPROPERTY() FVector HalfExtent = FVector::ZeroVector;

	/** The box half size as the game uses it (World.json Bounds.HalfExtent): (MapHalfSize, MapHalfSize, HalfHeight). */
	UFUNCTION(BlueprintPure, Category = "History|MOD") FVector GetBoundsHalfExtent() const { return FVector(MapHalfSize, MapHalfSize, HalfHeight); }

	UFUNCTION(BlueprintPure, Category = "History|MOD") bool ContainsPoint(const FVector& WorldPoint) const;

	virtual void PostLoad() override;

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.2f, 1.f, 0.4f); }
};

/**
 * A town, castle or village on the MOD continent. Holds the spot ID (= DT_SpotList row name), its type and its connections.
 * Every other column (name, culture, GeneralStringMap["BattlefieldID"] ...) is written by the author in the DT_SpotList JSON; the export
 * tool writes Location / Transform / ConnectionSpots / SpotType from this marker into the row with the same ID.
 */
UCLASS(meta = (DisplayName = "History Spot Marker"))
class HISTORYMODMARKERS_API AHistorySpotMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::Spot; }
	virtual FString GetMarkerLabel() const override;
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/** DT_SpotList row name of this spot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker") FName SpotID;

#if WITH_EDITORONLY_DATA
	/** Town, castle or village. The export writes it into DT_SpotList.json "SpotType" (City / Fort / Village). Editor only (the game reads the JSON). */
	UPROPERTY(EditAnywhere, Category = "Marker") EHistorySpotType SpotType = EHistorySpotType::NotSet;
#endif

	/** Spots reachable from here (pick other Spot markers in this level). The kit checks that every connection is two-way. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category = "Marker") TArray<TObjectPtr<AHistorySpotMarker>> ConnectedSpots;

#if WITH_EDITORONLY_DATA
	/**
	 * Addendum 34 (decisions 55A / 56A): the look of this spot, a .glb inside this MOD's ModFiles folder (stored relative to it,
	 * e.g. Spots/MyCity.glb). The editor shows it at the marker; Export Marker Data to JSON writes it into ModFiles/SpotLooks.json as
	 * this spot's row (writing SpotLooks.json by hand gives the same file). Editor only: the game reads SpotLooks.json.
	 */
	UPROPERTY(EditInstanceOnly, Category = "Marker|Look", meta = (DisplayName = "Look (.glb in ModFiles)", FilePathFilter = "glTF Binary (*.glb)|*.glb"))
	FFilePath LookGlb;
#endif

	/**
	 * Addendum 32 (decisions 51A / 54A): the marker is the spot's entrance, the buildings stand on its +X side, as the base game's
	 * _SpotLayout_C. The layout of the spot type (FHistorySpotLayout: the outer area, the building box and its holes, the gate side
	 * and the army's spawn point) is drawn in the editor and baked into the navmesh by SpotNav.
	 */
	EHistorySpotType GetLayoutType() const;
	const FHistorySpotLayout& GetLayout() const;
	/** The marker's place and yaw (no pitch, roll or scale): the frame of the layout. */
	FTransform GetLayoutTransform() const;
	/** True when the world point's X/Y is inside the building box (FHistorySpotLayout::Inner) of this spot. */
	bool IsInsideBuildingBox2D(const FVector& WorldPoint) const;

	/** Colour of the spot type (town blue, castle red, village green), for the editor's SpotID text. */
	FLinearColor GetMarkerColorForEditor() const { return GetMarkerColor(); }

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
	virtual void PostEditMove(bool bFinished) override;
	virtual void PostEditUndo() override;
	virtual void Destroyed() override;
	/** Redraw every spot marker in the world (connection lines are drawn by both ends). */
	static void RefreshAllSpots(UWorld* World, const AHistorySpotMarker* Except = nullptr);
#endif

protected:
	virtual void UpdateMarkerVisuals() override;
	virtual FLinearColor GetMarkerColor() const override;

#if WITH_EDITORONLY_DATA
	/** The navmesh areas of the layout (editor only: they change only the baked navmesh). */
	UPROPERTY() TObjectPtr<UHistorySpotNavComponent> SpotNav;
#endif
public:
	AHistorySpotMarker();
#if WITH_EDITOR
	/** Re-register the navmesh areas (after a move or a type change). */
	void RefreshSpotNav();
#endif
};

/** Optional continent elements (discovery spot, witch's house, obelisk ...). Written into World.json Features. */
UCLASS(meta = (DisplayName = "History World Feature Marker"))
class HISTORYMODMARKERS_API AHistoryWorldFeatureMarker : public AHistoryModMarker
{
	GENERATED_BODY()
public:
	virtual EHistoryMarkerKind GetMarkerKind() const override { return EHistoryMarkerKind::WorldFeature; }
	virtual FString GetMarkerLabel() const override;
	virtual void CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const override;

	/** Kind of element, e.g. DiscoverySpot, WitchHouse, Obelisk (the game decides which kinds it reads). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker") FName FeatureType = TEXT("DiscoverySpot");

	/** Row name / ID of the element in its data table. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Marker") FName FeatureID;

protected:
	virtual FLinearColor GetMarkerColor() const override { return FLinearColor(0.7f, 0.7f, 1.f); }
};
