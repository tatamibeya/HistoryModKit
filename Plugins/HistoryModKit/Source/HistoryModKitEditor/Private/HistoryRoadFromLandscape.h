// Addendum 35A (owner's decision 12/9: button): "Make Road Nav from Landscape Splines". Roads are drawn with the engine's
// landscape splines (Landscape mode > Splines); the button makes one History Road Nav Spline (AHistoryRoadNavSpline) per
// run of joined segments (34b, owner 12/9: one road per segment was hard to handle): segments that meet at a control point with
// exactly two segments are joined; a run ends at an end of the road or at a junction (3 or more segments); a ring is cut at one
// control point. Points = one per control point with the segments' tangents (the same centre line), width = Half-Width x 2 at each
// point (the spline point's scale Y gives the change of width). Each made road remembers its segments (soft references) and the
// shapes of the run and of itself when it was made, so pressing again never makes doubles:
//  - run with its road: unchanged -> nothing; moved -> that road is made again; road edited by hand -> asked first
//  - run without a road -> a new road; older roads overlapping it (35A one-per-segment roads, or the roads of a spline that was
//    joined or split since) are replaced by it (edited by hand -> asked first, a road kept stops the new one: no doubles)
//  - road whose segment is gone -> asked whether to delete it (Check warns RD-LS-GONE while it stays)
//  - roads placed by hand (no source) are never touched.
#pragma once

#include "CoreMinimal.h"

class ULevel;
class AHistoryRoadNavSpline;
class ULandscapeSplineSegment;
struct FHistoryMarkerIssue;

namespace HistoryRoadFromLandscape
{
	struct FResult
	{
		int32 Made = 0;        // new roads
		int32 Remade = 0;      // roads made again (segment moved, or edited by hand and the author said yes)
		int32 Unchanged = 0;   // up to date
		int32 KeptEdited = 0;  // edited by hand, the author said no
		int32 Deleted = 0;     // segment gone, the author said yes
		int32 KeptOrphans = 0; // segment gone, the author said no
		int32 Unknown = 0;     // World Partition: the segment's landscape spline actor is not loaded (not touched)
		int32 Segments = 0;    // landscape spline segments found in the level
		int32 Chains = 0;      // runs of joined segments (one road each)
		int32 Replaced = 0;    // older roads replaced by the road of their run (35A one-per-segment roads, joined or split splines)
		bool bWorldPartition = false; // only loaded actors are seen: the summary asks to load the whole map first
		FString Summary() const;
	};

	/**
	 * Runs the button on a level. AskOverwrite gets the labels of roads edited by hand whose segment needs them made again and
	 * returns true to overwrite them; AskDelete gets the labels of roads whose segment is gone and returns true to delete them.
	 * One Undo step when called inside a transaction (the menu opens one).
	 */
	FResult Run(ULevel* Level, TFunctionRef<bool(const TArray<FString>&)> AskOverwrite, TFunctionRef<bool(const TArray<FString>&)> AskDelete);

	/** Maintainer test helper: one road per segment in the 35A form (only SourceLandscapeSegment). Returns how many. */
	int32 MakePerSegmentRoadsForTest(ULevel* Level);

	/** The state of a road made by the button (for the level check). */
	enum class EState : uint8 { NotFromLandscape, UpToDate, Stale, Gone, Unknown };
	EState GetState(const AHistoryRoadNavSpline* Road);

	/** Check This Level: RD-LS-STALE / RD-LS-GONE warnings for one road. */
	void CheckRoad(const AHistoryRoadNavSpline* Road, TArray<FHistoryMarkerIssue>& Out);
}
