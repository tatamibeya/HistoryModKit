// Kit tools: new MOD, checks, export (Battlefield.json, World.json, DT_SpotList rows), manifest, package verification.
// Used by the editor menu (History MOD Kit) and by the commandlet (-run=HistoryModKit) that the packaging batch calls.
#pragma once

#include "CoreMinimal.h"
#include "HistoryMarkerTypes.h"

class UWorld;
class ULevel;
class AHistoryBattleBoundsMarker;

/** What a MOD contains, chosen in the "New MOD" / "Add to This MOD" dialog (bit flags). */
namespace EHistoryModContent
{
	enum Type : uint32
	{
		None       = 0,
		World      = 1 << 0, // continent: W_Template_World -> /<Mod>/Maps/<Mod>_World
		Field      = 1 << 1, // field battlefield: BF_Template_Field -> /<Mod>/Maps/<Mod>_Field
		CityCastle = 1 << 2, // town / castle battlefield: BF_Template_Spot -> /<Mod>/Maps/<Mod>_CityCastle (12/11: was TownCastle; same bit 4)
		Village    = 1 << 3, // village battlefield: BF_Template_Village -> /<Mod>/Maps/<Mod>_Village
		Looks      = 1 << 4, // character / soldier looks: the MOD's own mannequin skeleton /<Mod>/Mannequin/UE4_Mannequin_Skeleton
		Maps       = World | Field | CityCastle | Village,
	};
}

/** Which check stage an issue came from (the kit's own 3 stages, mirroring the game's). */
enum class EHistoryKitStage : uint8
{
	Assets,     // stage 1: asset classes, dependencies, materials, skeletons, JSON
	Levels,     // stage 2: markers, level actors, ground, navmesh, collision, slot
	Package     // stage 3: finished MOD folder (files, manifest)
};

struct HISTORYMODKITEDITOR_API FHistoryModKitTools
{
	// --- MOD folders --------------------------------------------------------------------------------------------------

	/** Plugins/<Mod>/ of the kit project (empty when the MOD does not exist). */
	static FString GetModPluginDir(const FString& ModName);
	/** Plugins/<Mod>/ModFiles/: the hand-written and exported JSON that go next to the pak. */
	static FString GetModFilesDir(const FString& ModName);
	/** ModOutput/<Mod>/: the finished MOD folder made by the packaging batch. */
	static FString GetModOutputDir(const FString& ModName);
	/** /<Mod>/... package path -> MOD name, or empty for kit / engine content. */
	static FString GetModNameOfPackage(const FString& PackageName);
	/** MOD names = content plugins of the kit project except HistoryModKit. */
	static TArray<FString> ListMods();

	/**
	 * Create a new MOD: content plugin Plugins/<Mod>/ (mount /<Mod>/), ModFiles/ with ModKit.json (fixed ModID), mod.json,
	 * Battlefield.json, empty SoldierLookTemplate.json / UnitLookTemplate.json (samples in Templates/) and the MOD's own copy of the mannequin
	 * skeleton (/<Mod>/Mannequin/UE4_Mannequin_Skeleton). Name: letters, digits and _ only, e.g. Author_HillField.
	 */
	static bool CreateNewMod(const FString& ModName, FString& OutError);
	/** CreateNewMod, then AddContentToMod(Contents). OutCreated lists what was added. */
	static bool CreateNewMod(const FString& ModName, uint32 Contents, FString& OutError, TArray<FString>* OutCreated = nullptr);
	/**
	 * Add content to an existing MOD: copies the chosen templates into /<Mod>/Maps/ under MOD names (a free name gets _2, _3 ...)
	 * and, for Looks, the MOD's own mannequin skeleton. OutCreated lists the new packages; returns false on the first failure.
	 */
	/** 12/10 (owner): what to do when the level a template would be copied to already exists. */
	enum class EExistingLevel : uint8 { Numbered, Overwrite, Skip };
	/** Asked once per content type whose level already exists: (existing level package, the numbered name it would get). */
	using FAskExistingLevel = TFunction<EExistingLevel(const FString& ExistingPackage, const FString& NumberedName)>;
	static bool AddContentToMod(const FString& ModName, uint32 Contents, TArray<FString>& OutCreated, FString& OutError, const FAskExistingLevel& AskExisting = nullptr);
	/** 12/10: unload the level package (opens a blank map if it is open) and move its files (the .umap, _BuiltData, external
	 *  actors / objects) to Saved/ReplacedLevels/<MOD>/<time>/. OutMovedTo = that folder. */
	static bool MoveLevelAside(const FString& LevelPackage, FString& OutMovedTo, FString& OutError);

	/**
	 * Copy the kit's /HistoryModKit/Mannequin/UE4_Mannequin_Skeleton to /<Mod>/Mannequin/UE4_Mannequin_Skeleton (skeleton only: preview
	 * meshes and retarget meshes are cleared, so the copy does not reference the kit). True when it exists afterwards.
	 */
	static bool AddMannequinSkeletonToMod(const FString& ModName, FString& OutMessage);

	/**
	 * Addendum 30: copies the assets (package names) into DestFolder with the same names (an existing copy there is reused) and
	 * points the copies, and the objects of ExtraPackages, at the copies instead of the originals. Saves the copies.
	 */
	static bool CopyAssetsWithRemap(const TArray<FString>& SourcePackages, const FString& DestFolder, const TArray<UPackage*>& ExtraPackages, TArray<FString>& OutCreated, FString& OutError);

	// --- Checks --------------------------------------------------------------------------------------------------------

	/** Stage 1 for one MOD. */
	static void CheckModAssets(const FString& ModName, TArray<FHistoryMarkerIssue>& Out);

	/**
	 * Stage 2 for one battlefield level that is loaded in World (as a streaming sublevel of the kit host map).
	 * Authors build around the origin: the bounds must fit in SlotHalfExtent around SlotOrigin (zero; PackageMod passes
	 * the package-time offset when it checks the moved level again).
	 */
	static void CheckBattlefieldLevel(UWorld* World, ULevel* Level, TArray<FHistoryMarkerIssue>& Out, const FVector& SlotOrigin = FVector::ZeroVector);

	/**
	 * Stage 2 for one continent level loaded in World. SpotJsonPath empty = ModFiles/Json/DT_SpotList.json (rows and spot
	 * markers must match 1:1). bAtPackagePosition: the level was already moved by PackageMod (no WD-FAR forecast).
	 */
	static void CheckWorldLevel(UWorld* World, ULevel* Level, const FString& SpotJsonPath, TArray<FHistoryMarkerIssue>& Out, bool bAtPackagePosition = false);

	/** Stage 2, once per MOD: Battlefield.json entries whose Level no longer exists (warning BF-JSON-STALE). */
	/**
	 * A continent MOD replaces the game's people: ModFiles/Json must hold DT_UnitList_fullReplace.json,
	 * DT_CountryList_fullReplace.json and DT_PowerList_fullReplace.json (contents not checked). Missing -> WD-NEED-DT error.
	 * Stage 1 (CheckModAssets, when the MOD has a continent level) and stage 2 (CheckWorldLevel).
	 */
	static void CheckContinentDataTables(const FString& ModName, TArray<FHistoryMarkerIssue>& Out);

	/** True when the MOD has a continent level: a level named W_* or under a World folder, or ModFiles/World.json. */
	static bool HasContinentLevel(const FString& ModName);

	/**
	 * 12/10: a continent level by its content (world markers, no battle bounds; FHistoryModKitWorkspace::IsWorldLevel), loading
	 * the level package when it is not in memory. Only when it cannot be loaded, the name decides (/World/, W_..., ..._World).
	 */
	static bool IsContinentLevelPackage(const FString& LevelPackage);

	static void CheckBattlefieldJsonLevels(const FString& ModName, TArray<FHistoryMarkerIssue>& Out);

	// --- Addendum 38 (HistoryModKitTemplateCheck.cpp): battlefields that are still the kit's template ----------------------

	/** The level's actors and values as sorted text lines (what "still the template" compares). */
	static TArray<FString> DescribeLevelForTemplateCheck(const ULevel* Level);
	/** True when the battlefield level is the same as a template version in Config/Templates. OutDifference: the first difference from the newest. */
	static bool IsUneditedTemplate(const ULevel* Level, FString* OutDifference = nullptr);
	/** Maintainer: write Config/Templates/<Version>/<template>.txt from a template level. Never overwrites. */
	static bool WriteTemplateDescription(const ULevel* Level, const FString& Version, FString& OutFile);
	/** Warning BF-TEMPLATE when Level is an unedited template. */
	static void WarnUneditedTemplate(const ULevel* Level, TArray<FHistoryMarkerIssue>& Out);
	/** The same for every level of the MOD (loads small levels that are not in memory). */
	static void WarnUneditedTemplates(const FString& ModName, TArray<FHistoryMarkerIssue>& Out);
	/** Packaging: drop the Battlefield.json rows the kit wrote for levels that no longer exist (rows the author changed stay). */
	static void RemoveDeletedBattlefieldRows(const FString& ModName, TArray<FHistoryMarkerIssue>& Out);

	/** Stage 3 for a finished MOD folder (ModOutput/<Mod>/): allowed files only, manifest present and matching. */
	static void CheckPackage(const FString& ModOutputDir, TArray<FHistoryMarkerIssue>& Out);

	// --- Export ----------------------------------------------------------------------------------------------------------

	/** Checks the level, then adds / updates its entry in ModFiles/Battlefield.json. False when the check found errors. */
	static bool ExportBattlefield(UWorld* World, ULevel* Level, TArray<FHistoryMarkerIssue>& Out);

	/**
	 * Checks the continent level, writes ModFiles/World.json and writes Location / Transform / ConnectionSpots of every
	 * Spot marker into the row with the same RowName of the DT_SpotList JSON (SpotJsonPath; empty = ModFiles/Json/DT_SpotList.json).
	 * Values the author typed in those columns are overwritten (warning). Rows without a marker, markers without a row: errors.
	 */
	static bool ExportWorld(UWorld* World, ULevel* Level, const FString& SpotJsonPath, TArray<FHistoryMarkerIssue>& Out);

	// --- Package-time offset (authors build at the origin; PackageMod moves the level, rebakes the navmesh, cooks, restores) ---

	/**
	 * Offset PackageMod applies to the level: battlefield = (SlotCenter.X, SlotCenter.Y, 0); continent =
	 * X floor((ContinentMaxX - bounds max X) / tile) * tile, Y round(-bounds centre Y / tile) * tile, Z 0.
	 * Continent: WD-FAR warning when a moved bounds corner is farther than 1,050,000 cm from the origin, WD-MAXX error past ContinentMaxX.
	 */
	static bool ComputeKitOffset(UWorld* World, ULevel* Level, FVector& OutOffset, TArray<FHistoryMarkerIssue>& Out);

	/**
	 * Move every actor of the level (Landscape and its proxies, foliage, NavMeshBoundsVolume, markers ...) by Offset with the
	 * engine's level transform (FLevelUtils::ApplyLevelTransform + PostEditMove, as "apply level transform" of a sublevel does),
	 * then verify that each actor and its bounds moved by exactly Offset. The package is marked dirty (the caller rebakes and saves).
	 */
	static bool ApplyKitOffset(ULevel* Level, const FVector& Offset, TArray<FHistoryMarkerIssue>& Out);

	/**
	 * For a continent already moved by Offset: check it, then write World.json (with "KitOffset" and the rebaked tile count) and
	 * DT_SpotList.json (moved Location / Transform) into OutDir (World.json, Json/DT_SpotList.json). ModFiles is not changed.
	 */
	static bool ExportWorldForPackage(UWorld* World, ULevel* Level, const FString& OutDir, const FVector& Offset, TArray<FHistoryMarkerIssue>& Out);

	/**
	 * Right before the cook (the moved level is saved): continent = every marker matches the moved World.json / DT_SpotList.json
	 * in StageDir within 100 cm; battlefield = every marker inside the game slot. Both: the navmesh tiles are at the moved place
	 * (their centre inside the moved box, nothing left in the original box). Errors OF-VERIFY-*.
	 */
	static bool VerifyMovedLevel(ULevel* Level, const FVector& Offset, const FString& StageDir, TArray<FHistoryMarkerIssue>& Out);

	/** Tiles saved in the level's navmesh chunks and the world box they cover (from the tile headers). */
	static int32 GetLevelNavTileBounds(const ULevel* Level, FBox& OutBox);

	/** After a successful "Bake Navmesh": remember the level's navmesh (Plugins/<MOD>/Saved/HistoryModKit/NavBake.json), so the check can tell when it was lost or rebuilt another way (X-NAV-LOST / X-NAV-REBUILT). */
	static void RecordNavBake(const ULevel* Level);

	/** True while PackageMod checks its moved copy of a level (that copy is rebaked on purpose: no bake-record findings). */
	static bool bPackageCheck;

	/** Kit self-test only: a small flat Landscape (one component) and one foliage instance in Level, to test the package-time move. */
	static bool AddTestLandscapeAndFoliage(ULevel* Level, const FVector& LandscapeCenter, const FVector& FoliageLocation, FString& OutError);

	/** Add the missing back connections so every spot connection is two-way. Returns the number added. */
	static int32 MakeConnectionsTwoWay(ULevel* Level);

	/** Place / resize the NavMeshBoundsVolume of the battlefield level to the Battle Bounds Marker. */
	static bool FitNavBoundsToMarker(ULevel* Level, FString& OutMessage);

	/** Continent: one NavModifierVolume (NavArea_Obstacle, tag HistoryKitOffRoad) over the level's NavMeshBoundsVolumes, made / fitted on every bake. Roads replace it with NavArea_Default. */
	static bool FitOffRoadArea(ULevel* Level, FString& OutMessage);
	static const FName OffRoadTag;

	/** Write ModOutput/<Mod>/ModManifest.json (size + SHA1 of every file under Paks/, ModID, kit and release names). */
	static bool WriteManifest(const FString& ModOutputDir, const FString& ModName, FString& OutError);

	// --- UE4 Mannequin bone rule (subset rule) ----------------------------------------------------------------------------

	/** Every bone (Names[i], parent Parents[i], NAME_None = root) must be a Mannequin bone with the same parent. */
	static bool CheckBonesAgainstMannequin(const TArray<FName>& Names, const TArray<FName>& Parents, FString& OutWhy);
	/** Same rule on a skeleton asset. */
	static bool CheckSkeletonAgainstMannequin(const class USkeleton* Skeleton, FString& OutWhy);
	/** Mannequin bones and parents as the kit uses them (refused bones removed). */
	/** Menu "Make Selected Meshes Battlements": turn off the meshes' collision and put History Battlement Collision boxes on their merlons (fitted to the height profile). Returns the number of boxes; OutMessage for the author. */
	static int32 MakeBattlements(const TArray<AActor*>& Actors, FString& OutMessage);
	/** Base game attack skill names a MOD can use in AttackSkill (Config/HistoryModKit/AttackSkills.json, decision 49A). */
	static TArray<FString> GetBaseAttackSkills();
	static void GetMannequinBones(TArray<FName>& OutNames, TArray<FName>& OutParents);

	// --- Helpers -----------------------------------------------------------------------------------------------------------

	static AHistoryBattleBoundsMarker* FindBattleBounds(const ULevel* Level);
	static int32 CountIssues(const TArray<FHistoryMarkerIssue>& Issues, EHistoryIssueSeverity Severity);

	/**
	 * Addendum 30: the check message in the editor's language for the screen (Message Log). The English message (logs,
	 * KITCHECK) is matched against Plugins/HistoryModKit/Config/Localization/check_messages.tsv (code, English printf
	 * format, ja, zh-Hans, zh-Hant; {0} {1} ... = the values in order). No row / no match / English editor = the English message.
	 */
	static FString LocalizeIssueMessage(const FString& Code, const FString& Message);

	// --- Addendum 34: spot looks picked on the marker (LookGlb) ------------------------------------------------------------

	/**
	 * The marker's LookGlb as the kit stores it: a path relative to the MOD's ModFiles folder with forward slashes
	 * ("Spots/MyCity.glb"). An absolute path inside ModFiles is turned into that form. False (OutError) when it is outside
	 * ModFiles or not a .glb; OutAbs is the file (it may not exist: check with FPaths::FileExists).
	 */
	static bool ResolveLookGlb(const FString& ModName, const FString& Raw, FString& OutRelative, FString& OutAbs, FString& OutError);
	/**
	 * Export Marker Data to JSON: writes the rows of the spot markers' LookGlb into ModFiles/SpotLooks.json ({"SpotID", "Meshes": [{"Mesh"}]}),
	 * keeps the rows the author wrote (the kit's rows are recorded in ModFiles/.kit_spotlooks.json), removes the kit's rows of
	 * markers whose LookGlb was cleared. Rows the author wrote for a spot that also has LookGlb are replaced only when
	 * AskSpotLooksOverwrite (the menu sets a dialog; unset = keep them) returns true for the list.
	 */
	static bool ExportSpotLooks(ULevel* Level, const FString& ModName, TArray<FHistoryMarkerIssue>& Out);
	static TFunction<bool(const TArray<FString>&)> AskSpotLooksOverwrite;
};
