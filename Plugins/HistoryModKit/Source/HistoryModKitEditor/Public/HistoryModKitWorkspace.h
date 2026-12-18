// Addendum 22 (B12): authors open their own level (a copy of a template) directly. There is no work map to add it to.
// - When a MOD level is opened, the kit places a sky, a sun and a navmesh actor in it for working. They are transient: never
//   saved into the author's level (and a save strips any navigation data the engine may have put there).
// - "Bake Navmesh" needs the level as a sublevel (the engine writes navmesh chunks only into sublevels, never into the
//   persistent level): the kit saves the level, loads its internal host map, adds the level as a sublevel, bakes, saves only
//   the level and opens the level directly again. The host map is never shown to the author and never saved.
#pragma once

#include "CoreMinimal.h"
#include "HistoryMarkerTypes.h"

class UWorld;
class ULevel;

/** What the check of one level of a MOD found (Package MOD checks every level, open or not). */
struct FHistoryLevelCheck
{
	FString LevelPackage;
	TArray<FHistoryMarkerIssue> Issues; // the actors of a level that is not open are gone: use Labels
	TArray<FString> Labels;             // same order as Issues: the actor's label, or empty
	TArray<FSoftObjectPath> ActorPaths; // same order: the actor, found again when the level is open
	bool bChecked = false;
	bool bFromCache = false;            // nothing this level uses has changed since its last check
};

struct HISTORYMODKITEDITOR_API FHistoryModKitWorkspace
{
	/** Tag on the actors the kit places for working (sky, sun, fog, cloud, navmesh). */
	static const FName PreviewTag;

	/** The kit's internal host maps (never opened for authors; used to bake, by PackageMod and by the self-test). */
	static const TCHAR* HostBattlefield;
	static const TCHAR* HostWorld;

	/** True while the kit itself switches maps (its own loads must not be prepared again). */
	static bool bKitSwitchingMaps;

	/** 12/18: the working navmesh of the level just opened is waiting to be built (PrepareWorld asks for it on a later tick). */
	static bool bWorkingNavPending;

	/** The world's persistent level is a MOD level (/<Mod>/...). */
	static bool IsModLevelWorld(const UWorld* World);

	/** A continent level (has world markers and no battle bounds). */
	static bool IsWorldLevel(const ULevel* Level);

	/**
	 * Place the transient working actors in a directly opened MOD level: sun, sky atmosphere, sky light, fog, cloud and a
	 * navmesh actor (which then builds the navmesh live). Does nothing for other worlds or when already done. Keeps the level's
	 * dirty flag as it was. Returns the number of actors placed.
	 */
	static int32 PrepareWorld(UWorld* World);

	/** Before a save of a MOD level: mark every navigation data actor and kit working actor in it transient (not saved). */
	static void StripBeforeSave(UWorld* World);

	/**
	 * Bake the navmesh of a MOD level in the kit's host map (as a sublevel, the way the game and PackageMod load it): saves the
	 * level first if it is loaded and dirty, fits the battlefield's NavMeshBoundsVolume to its bounds marker, builds, writes the
	 * chunks, saves only the level. bReopen: open the level directly again afterwards. Returns false with the reason in OutMessage.
	 */
	static bool BakeNavmesh(const FString& LevelPackage, bool bReopen, FString& OutMessage, int32* OutTiles = nullptr);

	/** The result of the level's last check when nothing it uses has changed since (Saved/KitPrecheck). False: check it. */
	static bool LoadLevelCheck(FHistoryLevelCheck& Check);

	/**
	 * Check levels that are not open, one after the other in the kit's host map (as step 2 of PackageMod does), then open
	 * Reopen again. Saves the results for LoadLevelCheck. Replaces the open map: save it first. Nothing in the levels is changed.
	 */
	static void CheckLevels(const TArray<FHistoryLevelCheck*>& Checks, const FString& Reopen);

	/** "Update Navigation Automatically" for this session (Level Editor setting + editor world's navigation system), not saved. Returns the previous value. */
	static bool SetNavigationAutoUpdate(bool bEnable);
};
