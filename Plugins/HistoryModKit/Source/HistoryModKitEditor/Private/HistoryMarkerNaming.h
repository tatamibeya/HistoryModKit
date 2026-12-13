// Addendum 36: outliner names of the kit's markers, battlement boxes and road splines.
//   <class name without History>[_<role>]_<number from 01>[_<direction>]
// e.g. ArmySpawnMarker_Attack_01_West, ArmyDefenceWallSpawnMarker_01_North, GateMarker_CityGate_North, KillZMarker.
// Directions on a battlefield (the kit's town template): North = +Y, South = -Y, East = +X, West = -X. An attacking army spawn
// is named after the side it comes from (the opposite of its arrow), a wall spawn and a city gate after their arrow.
// The same rules as Scripts/convert_markers_to_new_names.py (which renumbers a whole level); here a new actor gets the next free number.
#pragma once

#include "CoreMinimal.h"

class AActor;

namespace HistoryMarkerNaming
{
	/** The name a newly placed actor of a kit class gets (next free number in its level). Empty for other classes. */
	FString MakeNewLabel(const AActor* Actor);

	/** True when the actor's label already has the form of its class / role and no other actor of its level has it. */
	bool HasGoodLabel(const AActor* Actor);

	/** Placed / duplicated / pasted kit actors get their name on the next tick (never on load, never later). */
	void Register();
	void Unregister();
}
