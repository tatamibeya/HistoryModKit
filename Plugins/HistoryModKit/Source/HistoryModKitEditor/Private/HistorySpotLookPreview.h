// Addendum 34 (decisions 55A / 56A): the editor preview of a spot marker's LookGlb. The kit's editor module reads the .glb with
// glTFRuntime, with the game's loader settings (HistoryModGltf.cpp MakeLoaderConfig: no external files, no archive, UE's glTF
// axes (UE X = glTF X, UE Y = glTF Z, UE Z = glTF Y), metres -> cm), and shows the StaticMesh on a component of the marker:
// marker origin = .glb origin, marker yaw. The component is transient (never saved, never duplicated, never cooked), editor
// only, without collision and never affects the navmesh. The Markers module does not depend on glTFRuntime.
#pragma once

#include "CoreMinimal.h"

class AHistorySpotMarker;
class UWorld;

namespace HistorySpotLookPreview
{
	/** Module startup: property change, actor added, map opened, undo/redo, and a 2 s check of the files' dates. */
	void Register();
	void Unregister();

	/** Loads (or reuses) the marker's .glb and puts it on the marker's preview component, or removes it when LookGlb is empty. */
	void RefreshMarker(AHistorySpotMarker* Marker);
	/** Every spot marker of the world. */
	void RefreshAll(UWorld* World);

	/** Why the marker's look cannot be shown ("" = shown or no look). Drawn in red under the SpotID. */
	FString GetLookError(const AHistorySpotMarker* Marker);

	/** Bounds of the .glb as the preview shows it (in the marker's frame, cm). False with OutError when it cannot be read. */
	bool GetLookBounds(const FString& AbsPath, FBox& OutBox, FString& OutError);
}
