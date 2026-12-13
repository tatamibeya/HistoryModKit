#include "HistoryMarkerRules.h"
#include "HistoryModMarker.h"
#include "Engine/Level.h"

namespace
{
	const TCHAR* KindName(EHistoryMarkerKind Kind)
	{
		switch (Kind)
		{
		// Addendum 36: the menu names (class name split into words), the same in every language.
		case EHistoryMarkerKind::ArmySpawn: return TEXT("History Army Spawn Marker");
		case EHistoryMarkerKind::DefenceHorse: return TEXT("History Army Defence Spawn Marker");
		case EHistoryMarkerKind::DefenceTank: return TEXT("History Army Defence Tank Spawn Marker");
		case EHistoryMarkerKind::Gate: return TEXT("History Gate Marker");
		case EHistoryMarkerKind::ArcherPoint: return TEXT("History Archer Point Marker");
		case EHistoryMarkerKind::Duel: return TEXT("History Duel Marker");
		case EHistoryMarkerKind::KillZ: return TEXT("History KillZ Marker");
		case EHistoryMarkerKind::BattleBounds: return TEXT("History Battle Bounds Marker");
		case EHistoryMarkerKind::WorldStart: return TEXT("History World Start Marker");
		case EHistoryMarkerKind::WorldBounds: return TEXT("History World Bounds Marker");
		case EHistoryMarkerKind::Spot: return TEXT("History Spot Marker");
		case EHistoryMarkerKind::WorldFeature: return TEXT("History World Feature Marker");
		}
		return TEXT("?");
	}

	const TCHAR* TypeName(EHistoryBattlefieldType Type)
	{
		switch (Type)
		{
		case EHistoryBattlefieldType::Spot: return TEXT("town/castle");
		case EHistoryBattlefieldType::Village: return TEXT("village");
		default: return TEXT("field");
		}
	}

	bool IsBattlefieldKind(EHistoryMarkerKind K)
	{
		return K <= EHistoryMarkerKind::BattleBounds;
	}

	bool IsWorldKind(EHistoryMarkerKind K)
	{
		return K >= EHistoryMarkerKind::WorldStart;
	}

	constexpr int32 SideAttack = (int32)EHistoryBattleSide::Attacking;
	constexpr int32 SideDefend = (int32)EHistoryBattleSide::Defending;
	/** Addendum 36: ArmySpawn sub type of a History Army Defence Wall Spawn Marker (its Side is always Defending). */
	constexpr int32 SpawnWall = 2;
	const TCHAR* WallSpawnName = TEXT("History Army Defence Wall Spawn Marker");

	/** ArmySpawn sub type: SpawnWall for the wall spawn class, else its Side. */
	int32 SpawnSubType(const AHistoryArmySpawnMarker* S)
	{
		return S->IsA<AHistoryArmyDefenceWallSpawnMarker>() ? SpawnWall : (int32)S->Side;
	}
	constexpr int32 CityGate = (int32)EHistoryGateKind::CityGate;
	constexpr int32 Resistance = (int32)EHistoryGateKind::ResistanceBase;
}

const TArray<FHistoryMarkerRequirement>& UHistoryMarkerRules::GetBattlefieldRequirements(EHistoryBattlefieldType Type)
{
	// Common to all: bounds 1, KillZ 1, duel 1 (appendix 4: duel required on every battlefield again).
	static const TArray<FHistoryMarkerRequirement> Field = {
		{ EHistoryMarkerKind::BattleBounds, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::KillZ, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::Duel, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::ArmySpawn, 2, -1, -1, TEXT("") }, // one kind on a field (B14): the base picks a random one and a facing one (wall spawns not counted)
		{ EHistoryMarkerKind::ArmySpawn, 0, 0, SpawnWall, TEXT("") },
		{ EHistoryMarkerKind::Gate, 0, 0, -1, TEXT("") },
		{ EHistoryMarkerKind::ArcherPoint, 0, 0, -1, TEXT("") },
		{ EHistoryMarkerKind::DefenceHorse, 0, 0, -1, TEXT("") },
		{ EHistoryMarkerKind::DefenceTank, 0, 0, -1, TEXT("") },
	};
	static const TArray<FHistoryMarkerRequirement> Spot = {
		{ EHistoryMarkerKind::BattleBounds, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::KillZ, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::Duel, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::ArmySpawn, 1, -1, SideAttack, TEXT("attacking") },
		// Addendum 36: the defenders' spawn on the walls is its own class (base: the Attacked spawn point, archers / gunners /
		// artillery). A plain army spawn with Side = Defending is reported by BF-SPAWN-DEFENDING below.
		{ EHistoryMarkerKind::ArmySpawn, 1, -1, SpawnWall, TEXT("") },
		// At least 1 each; more than 1 is only a warning (B20, BF-DEFENCE-MULTI below): the base uses the first one.
		{ EHistoryMarkerKind::DefenceHorse, 1, -1, -1, TEXT("") },
		{ EHistoryMarkerKind::DefenceTank, 1, -1, -1, TEXT("") },
		// Addendum 36: at least 1 city gate (the base keeps one wall HP per spot and breaks every gate together; nothing counts them).
		{ EHistoryMarkerKind::Gate, 1, -1, CityGate, TEXT("city gate") },
		{ EHistoryMarkerKind::Gate, 1, 1, Resistance, TEXT("resistance base") },
		{ EHistoryMarkerKind::ArcherPoint, 1, -1, -1, TEXT("") },
	};
	static const TArray<FHistoryMarkerRequirement> Village = {
		{ EHistoryMarkerKind::BattleBounds, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::KillZ, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::Duel, 1, 1, -1, TEXT("") },
		{ EHistoryMarkerKind::ArmySpawn, 1, -1, SideAttack, TEXT("attacking") },
		{ EHistoryMarkerKind::ArmySpawn, 1, -1, SideDefend, TEXT("defending") },
		{ EHistoryMarkerKind::ArmySpawn, 0, 0, SpawnWall, TEXT("") },
		{ EHistoryMarkerKind::Gate, 0, 0, CityGate, TEXT("city gate") },
		{ EHistoryMarkerKind::Gate, 1, 1, Resistance, TEXT("resistance base") },
		{ EHistoryMarkerKind::ArcherPoint, 0, 0, -1, TEXT("") },
		{ EHistoryMarkerKind::DefenceHorse, 0, 0, -1, TEXT("") },
		{ EHistoryMarkerKind::DefenceTank, 0, 0, -1, TEXT("") },
	};
	switch (Type)
	{
	case EHistoryBattlefieldType::Spot: return Spot;
	case EHistoryBattlefieldType::Village: return Village;
	default: return Field;
	}
}

void UHistoryMarkerRules::GatherMarkers(const ULevel* Level, TArray<AHistoryModMarker*>& Out)
{
	if (!Level)
	{
		return;
	}
	for (AActor* Actor : Level->Actors)
	{
		if (AHistoryModMarker* M = Cast<AHistoryModMarker>(Actor))
		{
			if (IsValid(M))
			{
				Out.Add(M);
			}
		}
	}
}

bool UHistoryMarkerRules::HasErrors(const TArray<FHistoryMarkerIssue>& Issues)
{
	return Issues.ContainsByPredicate([](const FHistoryMarkerIssue& I) { return I.Severity == EHistoryIssueSeverity::Error; });
}

void UHistoryMarkerRules::ComputeFieldSpawnSides(const TArray<const AHistoryArmySpawnMarker*>& InSpawns, TMap<const AHistoryArmySpawnMarker*, TPair<EHistoryBattleSide, int32>>& Out)
{
	Out.Reset();
	TArray<const AHistoryArmySpawnMarker*> Spawns;
	for (const AHistoryArmySpawnMarker* S : InSpawns)
	{
		if (S) Spawns.AddUnique(S);
	}
	Spawns.Sort([](const AHistoryArmySpawnMarker& A, const AHistoryArmySpawnMarker& B) { return A.GetFName().LexicalLess(B.GetFName()); });
	const int32 N = Spawns.Num();
	TArray<int32> Color;
	Color.Init(-1, N);
	for (int32 Root = 0; Root < N; ++Root)
	{
		if (Color[Root] >= 0)
		{
			continue;
		}
		// Breadth-first over "faces" edges: a spanning tree, so every spawn with a partner gets one of the other colour.
		Color[Root] = 0;
		TArray<int32> Queue = { Root };
		for (int32 q = 0; q < Queue.Num(); ++q)
		{
			const int32 i = Queue[q];
			for (int32 j = 0; j < N; ++j)
			{
				if (j != i && Color[j] < 0 && FVector::DotProduct(Spawns[i]->GetFacing2D(), Spawns[j]->GetFacing2D()) <= HistoryMarkerConstants::FieldOpposingDot)
				{
					Color[j] = 1 - Color[i];
					Queue.Add(j);
				}
			}
		}
	}
	int32 Next[2] = { 0, 0 };
	for (int32 i = 0; i < N; ++i)
	{
		Out.Add(Spawns[i], TPair<EHistoryBattleSide, int32>(Color[i] == 0 ? EHistoryBattleSide::Attacking : EHistoryBattleSide::Defending, Next[Color[i]]++));
	}
}

bool UHistoryMarkerRules::CheckBattlefieldMarkers(const TArray<AHistoryModMarker*>& Markers, TArray<FHistoryMarkerIssue>& Out, const EHistoryBattlefieldType* InType)
{
	const int32 ErrorsBefore = Out.FilterByPredicate([](const FHistoryMarkerIssue& I) { return I.Severity == EHistoryIssueSeverity::Error; }).Num();

	TArray<const AHistoryBattleBoundsMarker*> BoundsMarkers;
	for (const AHistoryModMarker* M : Markers)
	{
		if (const AHistoryBattleBoundsMarker* B = Cast<AHistoryBattleBoundsMarker>(M))
		{
			BoundsMarkers.Add(B);
		}
		if (IsWorldKind(M->GetMarkerKind()))
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-WORLDMARKER"), FString::Printf(TEXT("The battlefield has a continent marker (%s). Delete it."), KindName(M->GetMarkerKind())), M);
		}
		M->CollectOwnIssues(Out);
	}

	EHistoryBattlefieldType Type = EHistoryBattlefieldType::Field;
	if (InType)
	{
		Type = *InType;
		if (BoundsMarkers.Num() == 1 && BoundsMarkers[0]->BattlefieldType != Type)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-TYPE-MISMATCH"), FString::Printf(TEXT("The battle bounds marker says \"%s\", but the level is registered as a \"%s\" battlefield. Set Battlefield Type of the History Battle Bounds Marker (Details panel) to the registered type."), TypeName(BoundsMarkers[0]->BattlefieldType), TypeName(Type)), BoundsMarkers[0]);
		}
	}
	else if (BoundsMarkers.Num() > 0)
	{
		Type = BoundsMarkers[0]->BattlefieldType;
	}

	// Required counts.
	for (const FHistoryMarkerRequirement& Req : GetBattlefieldRequirements(Type))
	{
		int32 Count = 0;
		for (const AHistoryModMarker* M : Markers)
		{
			if (M->GetMarkerKind() != Req.Kind)
			{
				continue;
			}
			if (const AHistoryArmySpawnMarker* S = Cast<AHistoryArmySpawnMarker>(M))
			{
				// SubType -1 for army spawns: every plain one (not the wall spawns).
				const int32 Sub = SpawnSubType(S);
				if (Req.SubType >= 0 ? Sub != Req.SubType : Sub == SpawnWall) continue;
			}
			else if (Req.SubType >= 0)
			{
				if (const AHistoryGateMarker* G = Cast<AHistoryGateMarker>(M))
				{
					if ((int32)G->GateKind != Req.SubType) continue;
				}
			}
			++Count;
		}
		const FString What = Req.Kind == EHistoryMarkerKind::ArmySpawn && Req.SubType == SpawnWall
			? FString(WallSpawnName)
			: FString::Printf(TEXT("%s%s%s"), KindName(Req.Kind), Req.What[0] != 0 ? TEXT(" / ") : TEXT(""), Req.What);
		if (Count < Req.Min)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-COUNT-LOW"), Req.Max == Req.Min
				? FString::Printf(TEXT("A %s battlefield needs %s: exactly %d (now %d). Add or delete markers (Window > Place Actors, search \"History\")."), TypeName(Type), *What, Req.Min, Count)
				: FString::Printf(TEXT("A %s battlefield needs %s: at least %d (now %d). Add it from Window > Place Actors (search \"History\") and drag it into the level."), TypeName(Type), *What, Req.Min, Count));
		}
		else if (Req.Max >= 0 && Count > Req.Max)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-COUNT-HIGH"), Req.Max == 0
				? FString::Printf(TEXT("A %s battlefield does not use %s (%d placed). Delete them."), TypeName(Type), *What, Count)
				: FString::Printf(TEXT("A %s battlefield allows %s: at most %d (now %d). Delete the extra markers."), TypeName(Type), *What, Req.Max, Count));
		}
	}

	// B20: the base finds each defence area with GetAllActorsOfClass and uses only element [0] (C4), so a second one is ignored.
	if (Type == EHistoryBattlefieldType::Spot)
	{
		for (const EHistoryMarkerKind Kind : { EHistoryMarkerKind::DefenceHorse, EHistoryMarkerKind::DefenceTank })
		{
			TArray<const AHistoryModMarker*> Found;
			for (const AHistoryModMarker* M : Markers)
			{
				if (M->GetMarkerKind() == Kind) Found.Add(M);
			}
			for (int32 i = 1; i < Found.Num(); ++i)
			{
				Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("BF-DEFENCE-MULTI"), FString::Printf(TEXT("There are %d %s markers. The game uses only one of them (the first one it finds, which you cannot choose) and ignores the rest. Keep one and make it cover the whole area."), Found.Num(), KindName(Kind)), Found[i]);
			}
		}
	}
	// Every spawn marker needs an opposing one, by the base game's own test (forward dot product).
	const float Threshold = Type == EHistoryBattlefieldType::Field ? HistoryMarkerConstants::FieldOpposingDot : HistoryMarkerConstants::SpotOpposingDot;
	TArray<const AHistoryArmySpawnMarker*> Spawns;
	for (const AHistoryModMarker* M : Markers)
	{
		if (const AHistoryArmySpawnMarker* S = Cast<AHistoryArmySpawnMarker>(M))
		{
			Spawns.Add(S);
		}
	}
	const bool bField = Type == EHistoryBattlefieldType::Field;
	for (const AHistoryArmySpawnMarker* S : Spawns)
	{
		bool bHasOpponent = false;
		bool bOtherSideExists = false;
		for (const AHistoryArmySpawnMarker* O : Spawns)
		{
			// Field: one kind of marker, any other spawn can be the opponent. Others: the other side.
			if (bField ? O == S : O->Side == S->Side)
			{
				continue;
			}
			bOtherSideExists = true;
			if (FVector::DotProduct(S->GetFacing2D(), O->GetFacing2D()) <= Threshold)
			{
				bHasOpponent = true;
				break;
			}
		}
		if (bOtherSideExists && !bHasOpponent)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-SPAWN-FACING"), bField
				? TEXT("No other army spawn marker faces this one. On a field, the game picks one spawn at random and puts the other army on a spawn turned at least 120 degrees away (nearly face to face): give every spawn such a partner.")
				: TEXT("No spawn marker of the other side faces this one. Turn it at least 90 degrees away from the other side's arrow."), S);
		}
	}

	// Addendum 36: on a town/castle battlefield the defenders spawn only at History Army Defence Wall Spawn Markers (the base's
	// Attacked spawn points on the walls). BF-SPAWN-ORDER (12/10, owner): removed, Order is not used by the base or the loader.
	if (Type == EHistoryBattlefieldType::Spot)
	{
		for (const AHistoryArmySpawnMarker* S : Spawns)
		{
			if (SpawnSubType(S) == SideDefend)
			{
				Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-SPAWN-DEFENDING"), TEXT("A History Army Spawn Marker with Side = Defending cannot be used on a town/castle battlefield. Replace it with History Army Defence Wall Spawn Marker."), S);
			}
		}
	}

	// Everything inside the playable area.
	if (BoundsMarkers.Num() == 1)
	{
		const AHistoryBattleBoundsMarker* B = BoundsMarkers[0];
		for (const AHistoryModMarker* M : Markers)
		{
			if (M == B || M->GetMarkerKind() == EHistoryMarkerKind::KillZ || !IsBattlefieldKind(M->GetMarkerKind()))
			{
				continue;
			}
			if (!B->ContainsPoint(M->GetActorLocation()))
			{
				Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-OUTSIDE"), TEXT("Outside the battle bounds (Battle Bounds Marker). Move it inside or make the bounds larger."), M);
			}
			if (const AHistoryDuelMarker* D = Cast<AHistoryDuelMarker>(M))
			{
				for (int32 i = 0; i < 2; ++i)
				{
					if (!B->ContainsPoint(D->GetPointTransform(i).GetLocation()))
					{
						Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-OUTSIDE"), FString::Printf(TEXT("Duel position %s is outside the battle bounds. Drag the diamond of that position inside the bounds, or make the bounds larger."), i == 0 ? TEXT("A") : TEXT("B")), D);
					}
				}
			}
		}
		for (const AHistoryModMarker* M : Markers)
		{
			if (const AHistoryKillZMarker* K = Cast<AHistoryKillZMarker>(M))
			{
				const float BoundsBottom = B->GetActorLocation().Z - B->HalfExtent.Z;
				if (K->GetActorLocation().Z > B->GetActorLocation().Z)
				{
					Out.Emplace(EHistoryIssueSeverity::Error, TEXT("BF-KILLZ-HIGH"), TEXT("The KillZ height is above the centre of the battle bounds. Put it well below the ground."), K);
				}
				else if (K->GetActorLocation().Z > BoundsBottom + 100.f)
				{
					Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("BF-KILLZ-INSIDE"), TEXT("The KillZ height is inside the battle bounds. Make sure it is below the lowest ground."), K);
				}
			}
		}
	}

	const int32 ErrorsAfter = Out.FilterByPredicate([](const FHistoryMarkerIssue& I) { return I.Severity == EHistoryIssueSeverity::Error; }).Num();
	return ErrorsAfter == ErrorsBefore;
}

bool UHistoryMarkerRules::CheckWorldMarkers(const TArray<AHistoryModMarker*>& Markers, TArray<FHistoryMarkerIssue>& Out)
{
	const int32 ErrorsBefore = Out.FilterByPredicate([](const FHistoryMarkerIssue& I) { return I.Severity == EHistoryIssueSeverity::Error; }).Num();

	TArray<const AHistoryWorldStartMarker*> Starts;
	TArray<const AHistoryWorldBoundsMarker*> Bounds;
	TArray<const AHistorySpotMarker*> Spots;
	TMap<FName, const AHistorySpotMarker*> ById;
	for (const AHistoryModMarker* M : Markers)
	{
		M->CollectOwnIssues(Out);
		if (IsBattlefieldKind(M->GetMarkerKind()))
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-BATTLEMARKER"), FString::Printf(TEXT("The continent has a battlefield marker (%s). Make battlefields in their own levels."), KindName(M->GetMarkerKind())), M);
		}
		if (const AHistoryWorldStartMarker* S = Cast<AHistoryWorldStartMarker>(M)) Starts.Add(S);
		if (const AHistoryWorldBoundsMarker* B = Cast<AHistoryWorldBoundsMarker>(M)) Bounds.Add(B);
		if (const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M))
		{
			Spots.Add(P);
			if (!P->SpotID.IsNone())
			{
				if (const AHistorySpotMarker** Prev = ById.Find(P->SpotID))
				{
					Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-SPOT-DUPID"), FString::Printf(TEXT("Spot ID \"%s\" is used by two markers. Give one of them another Spot ID (Details panel); each spot needs its own ID."), *P->SpotID.ToString()), P);
				}
				else
				{
					ById.Add(P->SpotID, P);
				}
			}
		}
	}
	// Addendum 28 (decision 43A): no start marker. A new game starts at the player's spot; World.json Start was never used.
	// The class stays so that levels made with an earlier kit still load; a leftover marker only gets this note.
	for (const AHistoryWorldStartMarker* S : Starts)
	{
		Out.Emplace(EHistoryIssueSeverity::Info, TEXT("WD-START-UNUSED"), TEXT("History World Start Marker is no longer used (a new game starts at the player's spot). You can delete it."), S);
	}
	if (Bounds.Num() != 1)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-BOUNDS-COUNT"), FString::Printf(TEXT("The continent needs exactly 1 History World Bounds Marker (now %d). Add one from Window > Place Actors (search \"History\") or delete the extra ones."), Bounds.Num()));
	}
	if (Spots.Num() == 0)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-SPOT-NONE"), TEXT("There is no Spot Marker. Add one per town, castle or village from Window > Place Actors (search \"History Spot Marker\")."));
	}
	for (const AHistorySpotMarker* P : Spots)
	{
		for (const AHistorySpotMarker* Other : P->ConnectedSpots)
		{
			if (Other && Other != P && !Other->ConnectedSpots.Contains(P))
			{
				Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-LINK-ONEWAY"), FString::Printf(TEXT("The connection from \"%s\" to \"%s\" is one-way. Add this spot to the other spot's ConnectedSpots too, or use History MOD Kit > Make Spot Connections Two-Way."), *P->SpotID.ToString(), *Other->SpotID.ToString()), P);
			}
		}
		if (P->ConnectedSpots.Num() == 0 && Spots.Num() > 1)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-SPOT-ISOLATED"), FString::Printf(TEXT("Spot \"%s\" is not connected to any spot, so no army can reach it. Select the spot, add its neighbouring spots in Connected Spots (Details panel), then run History MOD Kit > Make Spot Connections Two-Way."), *P->SpotID.ToString()), P);
		}
	}
	// Connection graph must be one piece (every spot reachable over connections).
	if (Spots.Num() > 1)
	{
		TSet<const AHistorySpotMarker*> Reached;
		TArray<const AHistorySpotMarker*> Stack = { Spots[0] };
		while (Stack.Num() > 0)
		{
			const AHistorySpotMarker* Cur = Stack.Pop();
			if (Reached.Contains(Cur)) continue;
			Reached.Add(Cur);
			for (const AHistorySpotMarker* N : Cur->ConnectedSpots)
			{
				if (N && !Reached.Contains(N)) Stack.Add(N);
			}
		}
		for (const AHistorySpotMarker* P : Spots)
		{
			if (!Reached.Contains(P))
			{
				Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-SPOT-SPLIT"), FString::Printf(TEXT("Spot \"%s\" cannot be reached from the other spots over connections (the continent's connections are split into 2 or more groups). Connect a spot of this group to a nearby spot of the other group in Connected Spots, then run History MOD Kit > Make Spot Connections Two-Way."), *P->SpotID.ToString()), P);
			}
		}
	}
	if (Bounds.Num() == 1)
	{
		for (const AHistoryModMarker* M : Markers)
		{
			// The unused start marker is left out (addendum 28: it only gets WD-START-UNUSED).
			if (IsWorldKind(M->GetMarkerKind()) && M->GetMarkerKind() != EHistoryMarkerKind::WorldStart && M != Bounds[0] && !Bounds[0]->ContainsPoint(M->GetActorLocation()))
			{
				Out.Emplace(EHistoryIssueSeverity::Error, TEXT("WD-OUTSIDE"), TEXT("Outside the History World Bounds Marker. Move it inside the green box of the History World Bounds Marker or make the box larger."), M);
			}
		}
	}

	const int32 ErrorsAfter = Out.FilterByPredicate([](const FHistoryMarkerIssue& I) { return I.Severity == EHistoryIssueSeverity::Error; }).Num();
	return ErrorsAfter == ErrorsBefore;
}

bool UHistoryMarkerRules::CheckBattlefieldLevel(const ULevel* Level, EHistoryBattlefieldType Type, TArray<FString>& Messages)
{
	TArray<AHistoryModMarker*> Markers;
	GatherMarkers(Level, Markers);
	TArray<FHistoryMarkerIssue> Issues;
	const bool bOk = CheckBattlefieldMarkers(Markers, Issues, &Type);
	for (const FHistoryMarkerIssue& I : Issues)
	{
		Messages.Add(I.ToString());
	}
	return bOk;
}
