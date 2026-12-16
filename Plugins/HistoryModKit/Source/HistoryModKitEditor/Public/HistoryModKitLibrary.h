// Python / Editor Utility entry points of the kit tools (used by the packaging batch scripts, which run the editor headless).
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HistoryModKitLibrary.generated.h"

UCLASS()
class HISTORYMODKITEDITOR_API UHistoryModKitLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/** Create a new MOD (content plugin + ModFiles). Returns an empty string on success, else the reason. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString CreateNewMod(const FString& ModName);

	/**
	 * Create a new MOD with the chosen content (bit flags: 1 continent, 2 field, 4 town/castle, 8 village, 16 looks = mannequin skeleton).
	 * The chosen templates are copied into /<Mod>/Maps/ under MOD names. Created gets the new packages. Returns "" on success.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString CreateNewModWithContents(const FString& ModName, int32 Contents, TArray<FString>& Created);

	/** Add content (same flags) to an existing MOD. Returns "" on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString AddContentToMod(const FString& ModName, int32 Contents, TArray<FString>& Created);
	/** 12/10 (tests): AddContentToMod with the answer to "the level already exists": 0 another name, 1 overwrite, 2 cancel. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString AddContentToModWithAnswer(const FString& ModName, int32 Contents, int32 ExistingAnswer, TArray<FString>& Created);

	/** Stage 1 for a MOD. Returns the number of errors; Messages gets every finding as text. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 CheckModAssets(const FString& ModName, TArray<FString>& Messages);

	/**
	 * Stage 2 for a level loaded in World (battlefield or continent, decided by its markers). LevelPackage e.g. /MyMod/Maps/BF_Hill.
	 * bExport: also write Battlefield.json / World.json + DT_SpotList rows when there is no error. Returns the number of errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 CheckLevel(UWorld* World, const FString& LevelPackage, bool bExport, const FString& SpotJsonPath, TArray<FString>& Messages);

	/** Stage 2, once per MOD: Battlefield.json entries whose level no longer exists (warnings). Returns the number of errors (0). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 CheckBattlefieldJson(const FString& ModName, TArray<FString>& Messages);

	/** Addendum 38, packaging: drop the Battlefield.json rows the kit wrote for levels that no longer exist. Returns the number of errors. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 RemoveDeletedBattlefieldRows(const FString& ModName, TArray<FString>& Messages);

	/** Addendum 38: the "still the template" warnings of every level of the MOD (as Package MOD shows before it starts). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void FindUneditedTemplates(const FString& ModName, TArray<FString>& Messages);

	/** Maintainer: "" when the level is an unedited template, else the first difference. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static FString DescribeTemplateDifference(const FString& LevelPackage);

	/** Maintainer (Scripts/write_template_descriptions.py): write Config/Templates/<Version>/<template>.txt. Returns the file, "" when it was not written. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static FString WriteTemplateDescription(const FString& LevelPackage, const FString& Version);

	/** Fit the NavMeshBoundsVolume of a battlefield level to its bounds marker. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool FitNavBounds(UWorld* World, const FString& LevelPackage, FString& Message);

	/** Add missing back connections between spot markers of a continent level. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 MakeConnectionsTwoWay(UWorld* World, const FString& LevelPackage);

	/**
	 * Addendum 35A: "Make Road Nav from Landscape Splines" without dialogs (bOverwriteEdited / bDeleteGone answer them).
	 * Returns the summary; Counts = { Segments, Made, Remade, Unchanged, KeptEdited, Deleted, KeptOrphans, Unknown, Chains, Replaced }.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString MakeRoadNavFromLandscapeSplines(UWorld* World, const FString& LevelPackage, bool bOverwriteEdited, bool bDeleteGone, TArray<int32>& Counts);

	/** Maintainer test helper: a Landscape (no heightmap) with a landscape spline through Points (Half-Width per point). Returns the landscape's label. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static FString MakeTestLandscapeSpline(UWorld* World, const FString& LevelPackage, const TArray<FVector>& Points, const TArray<float>& HalfWidths);

	/** Maintainer test helper: move one control point of the test landscape spline (made by MakeTestLandscapeSpline) to Location. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static bool MoveTestLandscapeSplinePoint(UWorld* World, const FString& LandscapeLabel, int32 PointIndex, const FVector& Location);

	/** Maintainer test helper (34b): a branch from control point FromPointIndex of the test landscape spline through Points (new control points). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static bool AddTestLandscapeSplineBranch(UWorld* World, const FString& LandscapeLabel, int32 FromPointIndex, const TArray<FVector>& Points, float HalfWidth);

	/** Maintainer test helper (34b): roads of the level's landscape splines in the 35A form (one per segment). Returns how many. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static int32 MakePerSegmentRoadsForTest(UWorld* World, const FString& LevelPackage);

	/** Maintainer test helper: road state of a History Road Nav Spline (0 not from landscape, 1 up to date, 2 stale, 3 gone, 4 unknown). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static int32 GetRoadFromLandscapeState(AActor* Road);

	/** Maintainer test helper (addendum 34): answer of the SpotLooks.json overwrite question at Export (1 yes, 0 no, -1 ask with the dialog again).
	 *  Returns the SpotIDs asked about since the last call. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static TArray<FString> SetSpotLooksOverwriteAnswerForTest(int32 Answer);

	/** Maintainer test helper (addendum 34): the spot marker's Look preview: "NONE", "MESH <mesh name> <triangles> <collision> <affects nav>" or "ERROR <why>". */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit|Test")
	static FString GetSpotLookPreviewState(AActor* Marker);

	/** Write ModOutput/<Mod>/ModManifest.json. Empty string on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString WriteManifest(const FString& ModOutputDir, const FString& ModName);

	/** Stage 3 for a finished MOD folder. Returns the number of errors. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 CheckPackage(const FString& ModOutputDir, TArray<FString>& Messages);

	/** Levels (package names) of a MOD's Maps folder and below. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> ListModLevels(const FString& ModName);

	/**
	 * UE4 Mannequin subset rule on a bone list (BoneNames[i] has parent ParentNames[i], "" or "None" for the root).
	 * True when every bone is a Mannequin bone with the same parent. Why gets the reason on failure. Used by the kit self-test.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool CheckBonesAgainstMannequin(const TArray<FString>& BoneNames, const TArray<FString>& ParentNames, FString& Why);

	/** Same rule on a Skeleton asset (object path). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool CheckSkeletonAgainstMannequin(const FString& SkeletonPath, FString& Why);

	/** The Mannequin definition the kit uses (from Config/HistoryModKit/MannequinSkeleton.json, refused bones removed). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void GetMannequinBones(TArray<FString>& BoneNames, TArray<FString>& ParentNames);

	/** Raw bones of a Skeleton asset (object path): names and parent names ("" for the root). False when it cannot be loaded. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool GetSkeletonBones(const FString& SkeletonPath, TArray<FString>& BoneNames, TArray<FString>& ParentNames);

	// --- Package-time offset (PackageMod, Scripts/kit_offset_levels.py) ---------------------------------------------------

	/** Offset the level gets at package time (battlefield: SlotCenter XY; continent: beyond ContinentMaxX). Returns the number of errors. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 ComputeKitOffset(UWorld* World, const FString& LevelPackage, FVector& Offset, TArray<FString>& Messages);

	/** Move every actor of the level by Offset (engine level transform) and verify it. The caller rebakes the navmesh and saves. Returns the number of errors. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 ApplyKitOffset(UWorld* World, const FString& LevelPackage, const FVector& Offset, TArray<FString>& Messages);

	/**
	 * After the move and the rebake: battlefield = stage 2 check again around the slot (BF-SLOT at Offset, navmesh, paths);
	 * continent = check and write the moved World.json / DT_SpotList.json into StageDir. Returns the number of errors.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 CheckLevelForPackage(UWorld* World, const FString& LevelPackage, const FVector& Offset, const FString& StageDir, TArray<FString>& Messages);

	/** Navmesh tiles saved in the level and the box they cover. Returns the tile count. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 GetLevelNavTileBounds(UWorld* World, const FString& LevelPackage, FVector& Min, FVector& Max);

	/** Kit self-test: where the level's things are ("KIND name x y z" lines: LANDSCAPE, FOLIAGE (editor data and ISM), NAVBOUNDS, MARKER). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> DescribeLevelPlacement(UWorld* World, const FString& LevelPackage);

	/** Kit self-test: add a small flat Landscape and one foliage instance to the level. Empty string on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString AddTestLandscapeAndFoliage(UWorld* World, const FString& LevelPackage, const FVector& LandscapeCenter, const FVector& FoliageLocation);

	/** Copy the kit's mannequin skeleton into the MOD (/<Mod>/Mannequin/UE4_Mannequin_Skeleton). Empty string on success, else the reason. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString AddMannequinSkeletonToMod(const FString& ModName);

	/** Maintainer (addendum 30): FHistoryModKitTools::CopyAssetsWithRemap. Returns an error or empty. */
	UFUNCTION(BlueprintCallable, Category = "HistoryModKit")
	static FString CopyAssetsWithRemap(const TArray<FString>& SourcePackages, const FString& DestFolder, TArray<FString>& Created);

	/** Kit self-test (addendum 30): the check message as the Message Log shows it in the current language. */
	UFUNCTION(BlueprintCallable, Category = "HistoryModKit")
	static FString LocalizeCheckMessage(const FString& Code, const FString& Message);

	/** Kit self-test: give Mesh the Skeleton, and clear its physics asset and materials (so a duplicated kit mesh no longer references the kit). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool PrepareTestPart(class USkeletalMesh* Mesh, class USkeleton* Skeleton);

	/** Kit self-test: set (in memory only) the base weapon meshes of JS-VEH-ORIENT. Each line "TypeName|Mesh|SizeX|SizeY|SizeZ|Scale|Yaw"; empty array clears. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void SetVehicleRefsForTest(const TArray<FString>& Lines);

	// --- Working in the author's own level (addendum 22, B12) -------------------------------------------------------------

	/** Place the transient working actors (sky, sun, fog, cloud, navmesh) in a directly opened MOD level. Returns how many. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 PrepareWorkingLevel(UWorld* World);

	/** Names of the kit's transient working actors in World (tag HistoryKitWorking), with "transient" when they are. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> ListWorkingActors(UWorld* World);

	/** "Bake Navmesh" for a MOD level opened directly: bake as a sublevel of the hidden host, save the level, reopen it when bReopen. Returns the tile count (0 = failed). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 BakeNavmeshOfLevel(const FString& LevelPackage, bool bReopen, FString& Message);

	/**
	 * 12/10 (addendum 37 C / package time): "Update Navigation Automatically" of this editor session (the Level Editor
	 * setting and the editor world's navigation system). Off = levels keep the navmesh saved in them when they are loaded
	 * or edited (no rebuild); an explicit rebuild (RebuildNavigation, Bake Navmesh) still works. Returns the previous value.
	 * Not saved to the user's settings.
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool SetNavigationAutoUpdate(bool bEnable);

	/** 12/10: a continent level by its content (world markers, no battle bounds); the name only when it cannot be loaded. Picks the host map. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool IsContinentLevel(const FString& LevelPackage);

	/**
	 * Kit self-test: what the level file on disk holds. Call with the package not loaded (open another map and collect garbage
	 * first). Lines: "LOADED_BEFORE 0|1", "ACTOR <class> <name>[ WORKING]" per actor of the saved level, "NAVTILES <n>".
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> DescribeLevelOnDisk(const FString& LevelPackage);

	/**
	 * Kit self-test (B2/B3): what a marker draws in the editor. Lines "LINE x1 y1 z1 x2 y2 z2 r g b" and boxes
	 * "BOX cx cy cz hx hy hz r g b a" (world space, colour 0-1).
	 */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> GetMarkerEditorShapes(AActor* Marker);

	/** Kit self-test (B3): move an actor the way the editor's move tool does (ApplyDeltaToActor, then PostEditMove while dragging and at the end). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void MoveActorLikeEditor(AActor* Actor, const FVector& Delta);

	/** Kit screenshots: show the New MOD window (not modal) with Contents checked and Name typed. Call ShootNewModDialog a few frames later. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool OpenNewModDialogForShot(int32 Contents, const FString& Name);

	/** Kit screenshots: show the Package MOD window (not modal) for ModName. ShootNewModDialog saves it. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool OpenPackageDialogForShot(const FString& ModName);

	/** 12/9: the checks Package MOD runs before closing the editor, and their window (not modal; ShootNewModDialog saves it).
	 *  Returns 2 errors / 1 warnings only / 0 nothing (no window). Lines: "ERROR|WARN code message". */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static int32 OpenPackagePrecheckForShot(const FString& ModName, TArray<FString>& Lines);

	/** Kit screenshots: show the Check MOD Assets window (not modal; empty ModName = the default choice). ShootNewModDialog saves it. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool OpenCheckAssetsDialogForShot(const FString& ModName);

	/** Kit screenshots: PNG of the window opened by OpenNewModDialogForShot, then close it. Empty string on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootNewModDialog(const FString& PngPath);

	/** Kit screenshots: PNG of the active level viewport as the author sees it (includes the SpotID text drawn on the canvas). Empty string on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootLevelViewport(const FString& PngPath);

	/** Kit screenshots: bring the Level Editor tab (and its viewport) to the front of the main window, so the viewport is really drawn on screen (the SpotID text on the debug canvas is drawn only then). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool FocusLevelEditor();

	/** Kit maintenance (screenshots): turn the level viewports' Navigation show flag (the P key) on or off. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void SetLevelViewportsShowNavigation(bool bShow);

	/** Kit self-test (42A): name of the navigation area class of the navmesh polygon nearest Location (within 2 m), "" when none. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString GetNavAreaClassAt(UWorld* World, const FVector& Location);

	/** Menu "Make Selected Meshes Battlements" on the given actors (kit self-test / scripts). Returns the author message; OutBoxes = boxes made. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString MakeBattlements(const TArray<AActor*>& Actors, int32& OutBoxes);

	/** Kit maintenance (guide screenshots, HANDOFF self-test): a Look Template Editor action, arguments separated by | (e.g. "open", "mod|MyMod", "drop|Chest|/MyMod/SK_X.SK_X", "save"). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString LookEditorCommand(const FString& CommandLine);

	/** Kit screenshots: PNG of the window the Look Template Editor is in (bFacePicker: the face picker opened by "facepicker", then closed). Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootLookEditor(const FString& PngPath, bool bFacePicker);

	/** Kit screenshots: PNG of the main editor window (menus, outliner, viewport, Message Log). Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootMainWindow(const FString& PngPath);

	/** Addendum 36, maintainer screenshots only: open a Level Editor tab ("LevelEditorSceneOutliner", "PlacementBrowser")
	 *  and type SearchText into its first search box (empty = leave it). WidthShare > 0: the tab's column takes that share
	 *  of the window width (not saved). Call ShootLevelEditorTab a few frames later. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool OpenLevelEditorTabForShot(const FString& TabName, const FString& SearchText, float WidthShare);

	/** Addendum 36: PNG of the Level Editor tab opened by OpenLevelEditorTabForShot. Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootLevelEditorTab(const FString& TabName, const FString& PngPath);

	/** Kit screenshots: PNG of the first top-level window whose title contains TitleContains (e.g. an asset editor). Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootWindowByTitle(const FString& TitleContains, const FString& PngPath);

	/** Kit screenshots: titles of the open top-level windows. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static TArray<FString> ListWindowTitles();

	/** Kit screenshots: resize the main editor window (and every other top-level window whose title contains AlsoTitle, if given). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void ResizeWindows(int32 Width, int32 Height, const FString& AlsoTitle);

	/** Kit screenshots: show the History MOD Kit menu in a window of its own (as it drops down). Call ShootKitMenu a few frames later. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool OpenKitMenuForShot();

	/** Kit screenshots: PNG of the menu window opened by OpenKitMenuForShot, then close it. Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootKitMenu(const FString& PngPath);

	/** Kit screenshots: level viewports' view mode: lit, unlit, wireframe, collision_pawn (Player Collision), collision_visibility. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void SetLevelViewportsViewMode(const FString& Mode);

	/** Kit screenshots: what the menu Check This Level (bExport false) / Export Marker Data to JSON does, results in the Message Log (opened). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void RunLevelCheckForShot(bool bExport);

	/** Kit screenshots: a level viewport show flag by name (e.g. Bones, Collision, Navigation). False when the name is unknown. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static bool SetLevelViewportsShowFlag(const FString& FlagName, bool bOn);

	/** Kit screenshots: put every perspective level viewport's camera at Location looking along Rotation (right after a level opens too). */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void SetLevelViewportsCamera(const FVector& Location, const FRotator& Rotation);

	/** Kit screenshots: the first level viewport as the editor's Top view (bTop, centred on Center, WidthUU across) or back to Perspective. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static void SetLevelViewportTopView(bool bTop, const FVector& Center, float WidthUU);

	/** Kit screenshots: bring up the Message Log tab (the HistoryModKit page after RunLevelCheckForShot) and PNG its window. Empty on success. */
	UFUNCTION(BlueprintCallable, Category = "History|MOD Kit")
	static FString ShootMessageLog(const FString& PngPath);

	static ULevel* FindLevel(UWorld* World, const FString& LevelPackage);
};

