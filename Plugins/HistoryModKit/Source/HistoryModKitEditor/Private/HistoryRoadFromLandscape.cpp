#include "HistoryRoadFromLandscape.h"
#include "HistoryMarkerNaming.h"
#include "HistoryRoadNavSpline.h"
#include "HistoryMarkerTypes.h"

#include "Components/SplineComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "LandscapeSplinesComponent.h"
#include "Math/InterpCurve.h"
#include "Misc/Crc.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/WorldPartition.h"

namespace HistoryRoadFromLandscape
{
namespace
{
	const TCHAR* FolderName = TEXT("RoadNav_FromLandscapeSplines");

	/** The segment's curve (component space). A protected UPROPERTY of the engine class, read by name; null if a later engine renames it. */
	const FInterpCurveVector* GetSplineInfo(const ULandscapeSplineSegment* Seg)
	{
		static const FStructProperty* Prop = FindFProperty<FStructProperty>(ULandscapeSplineSegment::StaticClass(), TEXT("SplineInfo"));
		return (Prop && Prop->Struct == TBaseStructure<FInterpCurveVector>::Get()) ? Prop->ContainerPtrToValuePtr<FInterpCurveVector>(Seg) : nullptr;
	}

	ULandscapeSplinesComponent* SplinesOf(const ULandscapeSplineSegment* Seg)
	{
		return Seg ? Seg->GetOuterSafe() : nullptr;
	}

	/** The segment still belongs to a living landscape spline (a deleted landscape keeps its objects until garbage collection). */
	bool IsLive(const ULandscapeSplineSegment* Seg)
	{
		const ULandscapeSplinesComponent* Comp = SplinesOf(Seg);
		return IsValid(Seg) && IsValid(Comp) && IsValid(Comp->GetOwner()) && !Comp->GetOwner()->IsActorBeingDestroyed() && Comp->GetSegments().Contains(Seg);
	}

	/**
	 * Half-Width at a control point, in world units: the control point's Half-Width (component space) times the component's scale
	 * across the road there (LocalTangent = the curve's tangent at that point, component space).
	 */
	float HalfWidthAt(const ULandscapeSplineControlPoint* CP, const FTransform& XForm, const FVector& LocalTangent)
	{
		if (!CP)
		{
			return 0.f;
		}
		FVector Side(-LocalTangent.Y, LocalTangent.X, 0.f);
		Side = Side.IsNearlyZero() ? FVector::RightVector : Side.GetSafeNormal();
		return CP->Width * (float)XForm.TransformVector(Side).Size2D();
	}

	/**
	 * A run of segments joined end to end through control points that have exactly two segments (34b). Runs end at a control
	 * point with one segment (end of the road) or three or more (a junction). A ring is cut at one of its control points.
	 */
	struct FChain
	{
		TArray<ULandscapeSplineSegment*> Segs;
		TArray<bool> Reversed; // walked from Connections[1] to Connections[0]
	};

	/** The chains of a set of segments (one landscape splines component, or several: segments only join through a shared control point). */
	TArray<FChain> BuildChains(const TArray<ULandscapeSplineSegment*>& Segments)
	{
		TMap<const ULandscapeSplineControlPoint*, TArray<TPair<ULandscapeSplineSegment*, int32>>> AtPoint;
		TArray<ULandscapeSplineSegment*> Usable;
		for (ULandscapeSplineSegment* S : Segments)
		{
			if (!S || !S->Connections[0].ControlPoint || !S->Connections[1].ControlPoint) continue;
			Usable.Add(S);
			for (int32 E = 0; E < 2; ++E) AtPoint.FindOrAdd(S->Connections[E].ControlPoint).Emplace(S, E);
		}
		auto Degree = [&AtPoint](const ULandscapeSplineControlPoint* CP) { const auto* A = AtPoint.Find(CP); return A ? A->Num() : 0; };
		TSet<const ULandscapeSplineSegment*> Done;
		TArray<FChain> Chains;
		auto Walk = [&](ULandscapeSplineSegment* Seg, int32 EnterEnd)
		{
			FChain C;
			for (;;)
			{
				C.Segs.Add(Seg);
				C.Reversed.Add(EnterEnd == 1);
				Done.Add(Seg);
				const ULandscapeSplineControlPoint* Exit = Seg->Connections[1 - EnterEnd].ControlPoint;
				if (Degree(Exit) != 2) break;
				const TPair<ULandscapeSplineSegment*, int32>* Next = nullptr;
				for (const TPair<ULandscapeSplineSegment*, int32>& P : AtPoint[Exit])
				{
					if (P.Key != Seg) Next = &P;
				}
				if (!Next || Done.Contains(Next->Key)) break; // a segment looping onto itself, or the ring is closed
				Seg = Next->Key;
				EnterEnd = Next->Value;
			}
			Chains.Add(MoveTemp(C));
		};
		// Chains starting at an end or a junction, in the landscape's segment order.
		for (ULandscapeSplineSegment* S : Usable)
		{
			for (int32 E = 0; E < 2; ++E)
			{
				if (!Done.Contains(S) && Degree(S->Connections[E].ControlPoint) != 2) Walk(S, E);
			}
		}
		// What is left are rings: cut each at its first segment's first control point.
		for (ULandscapeSplineSegment* S : Usable)
		{
			if (!Done.Contains(S)) Walk(S, 0);
		}
		return Chains;
	}

	/** What the road of a chain must be: its place, its spline points (local to the road, one per control point) and its width. */
	struct FDesired
	{
		FVector Origin = FVector::ZeroVector;
		TArray<FSplinePoint> Points;
		float RoadWidth = 400.f;
	};

	bool MakeDesired(const FChain& Chain, FDesired& Out)
	{
		if (Chain.Segs.Num() == 0) return false;
		const ULandscapeSplinesComponent* Comp = SplinesOf(Chain.Segs[0]);
		if (!Comp) return false;
		const FTransform XForm = Comp->GetComponentTransform();
		// Each segment's curve is a Hermite curve over keys 0..1 in the component's space, like a spline component's: one spline
		// point per control point (keys 0, 1, 2, ...) with the segments' tangents (turned into world space) gives the same centre line.
		TArray<FVector> Pos, Arrive, Leave;
		TArray<float> Half;
		for (int32 i = 0; i < Chain.Segs.Num(); ++i)
		{
			const ULandscapeSplineSegment* Seg = Chain.Segs[i];
			const FInterpCurveVector* Curve = GetSplineInfo(Seg);
			if (!Curve || Curve->Points.Num() < 2) return false;
			const FInterpCurvePoint<FVector>& A = Curve->Points[0];
			const FInterpCurvePoint<FVector>& B = Curve->Points.Last();
			const bool bRev = Chain.Reversed[i];
			// Walked backwards: same positions, tangents negated and arrive/leave swapped.
			const FVector StartPos = bRev ? B.OutVal : A.OutVal, EndPos = bRev ? A.OutVal : B.OutVal;
			const FVector StartArrive = bRev ? -B.LeaveTangent : A.ArriveTangent, StartLeave = bRev ? -B.ArriveTangent : A.LeaveTangent;
			const FVector EndArrive = bRev ? -A.LeaveTangent : B.ArriveTangent, EndLeave = bRev ? -A.ArriveTangent : B.LeaveTangent;
			const ULandscapeSplineControlPoint* StartCP = Seg->Connections[bRev ? 1 : 0].ControlPoint;
			const ULandscapeSplineControlPoint* EndCP = Seg->Connections[bRev ? 0 : 1].ControlPoint;
			if (i == 0)
			{
				Pos.Add(StartPos);
				Arrive.Add(StartArrive);
				Leave.Add(StartLeave);
				Half.Add(HalfWidthAt(StartCP, XForm, StartLeave));
			}
			else
			{
				Leave.Last() = StartLeave; // the joint: arrive from the previous segment, leave into this one
			}
			Pos.Add(EndPos);
			Arrive.Add(EndArrive);
			Leave.Add(EndLeave);
			Half.Add(HalfWidthAt(EndCP, XForm, EndArrive));
		}
		float HMax = 25.f;
		for (float H : Half) HMax = FMath::Max(HMax, H);
		const FVector Origin = XForm.TransformPosition(Pos[0]);
		Out.Origin = Origin;
		Out.RoadWidth = HMax * 2.f;
		Out.Points.Reset();
		for (int32 k = 0; k < Pos.Num(); ++k)
		{
			Out.Points.Emplace((float)k, XForm.TransformPosition(Pos[k]) - Origin, XForm.TransformVector(Arrive[k]), XForm.TransformVector(Leave[k]), FRotator::ZeroRotator,
				FVector(1.f, FMath::Max(0.05f, Half[k] / HMax), 1.f), ESplinePointType::CurveCustomTangent);
		}
		return true;
	}

	/** Hash of the chain's shape in world space (curve, tangents, Half-Widths; rounded to 1 cm). One segment: the same value as 35A. */
	int32 ChainHash(const FChain& Chain)
	{
		FDesired D;
		if (!MakeDesired(Chain, D))
		{
			return 0;
		}
		TArray<int64> V;
		auto Put = [&V](const FVector& P) { V.Add(FMath::RoundToInt64(P.X)); V.Add(FMath::RoundToInt64(P.Y)); V.Add(FMath::RoundToInt64(P.Z)); };
		Put(D.Origin);
		V.Add(FMath::RoundToInt64(D.RoadWidth));
		for (const FSplinePoint& P : D.Points)
		{
			Put(P.Position);
			Put(P.ArriveTangent);
			Put(P.LeaveTangent);
			Put(P.Scale * 1000.0);
		}
		return (int32)FCrc::MemCrc32(V.GetData(), V.Num() * sizeof(int64));
	}

	/** The segments a road remembers (35A roads: only SourceLandscapeSegment). Null entries = no longer loaded. */
	TArray<TSoftObjectPtr<UObject>> SourcesOf(const AHistoryRoadNavSpline* Road)
	{
		if (Road->SourceLandscapeSegments.Num() > 0) return Road->SourceLandscapeSegments;
		TArray<TSoftObjectPtr<UObject>> One;
		if (!Road->SourceLandscapeSegment.IsNull()) One.Add(Road->SourceLandscapeSegment);
		return One;
	}

	/** True when the road was made from exactly this chain (all its remembered segments live, the same set). */
	bool SameSet(const AHistoryRoadNavSpline* Road, const FChain& Chain)
	{
		const TArray<TSoftObjectPtr<UObject>> Src = SourcesOf(Road);
		if (Src.Num() != Chain.Segs.Num()) return false;
		for (const TSoftObjectPtr<UObject>& S : Src)
		{
			const ULandscapeSplineSegment* Seg = Cast<ULandscapeSplineSegment>(S.Get());
			if (!IsLive(Seg) || !Chain.Segs.Contains(Seg)) return false;
		}
		return true;
	}

	void Apply(AHistoryRoadNavSpline* Road, const FChain& Chain, const FDesired& D)
	{
		Road->Modify();
		Road->Spline->Modify();
		Road->SetActorLocationAndRotation(D.Origin, FRotator::ZeroRotator);
		Road->SetActorScale3D(FVector::OneVector);
		Road->RoadWidth = D.RoadWidth;
		Road->Spline->ClearSplinePoints(false);
		Road->Spline->SetClosedLoop(false, false);
		Road->Spline->AddPoints(D.Points, false);
		Road->Spline->UpdateSpline();
		Road->SourceLandscapeSegment = Chain.Segs[0];
		Road->SourceLandscapeSegments.Reset();
		for (ULandscapeSplineSegment* S : Chain.Segs) Road->SourceLandscapeSegments.Add(S);
		Road->SourceShapeHash = ChainHash(Chain);
		Road->MadeShapeHash = Road->ComputeShapeHash();
		Road->RefreshRoad();
	}

	/** World Partition: is the landscape spline actor named in the soft path loaded? (Its segments can only be read then.) */
	bool IsSourceOwnerLoaded(const AHistoryRoadNavSpline* Road, const ULevel* Level)
	{
		// Sub path: PersistentLevel.<Actor>.<Component>.<Segment>
		FString Sub = Road->SourceLandscapeSegment.ToSoftObjectPath().GetSubPathString();
		TArray<FString> Parts;
		Sub.ParseIntoArray(Parts, TEXT("."));
		if (Parts.Num() < 2)
		{
			return true;
		}
		return FindObject<AActor>(const_cast<ULevel*>(Level), *Parts[1]) != nullptr;
	}

	bool IsWorldPartition(const ULevel* Level)
	{
		const UWorld* World = Level ? Level->GetWorld() : nullptr;
		return World && World->GetWorldPartition() != nullptr;
	}


	void GatherLevel(ULevel* Level, TArray<ULandscapeSplineSegment*>& Segments, TArray<AHistoryRoadNavSpline*>& Roads, TArray<TArray<ULandscapeSplineSegment*>>* PerComponent)
	{
		for (AActor* Actor : Level->Actors)
		{
			if (!IsValid(Actor) || Actor->HasAnyFlags(RF_Transient))
			{
				continue;
			}
			if (AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(Actor))
			{
				if (!SourcesOf(Road).IsEmpty()) Roads.Add(Road); // roads placed by hand are never touched
				continue;
			}
			TInlineComponentArray<ULandscapeSplinesComponent*> Comps(Actor);
			for (ULandscapeSplinesComponent* C : Comps)
			{
				TArray<ULandscapeSplineSegment*> Mine;
				for (ULandscapeSplineSegment* S : C->GetSegments())
				{
					if (IsValid(S)) Mine.Add(S);
				}
				Segments.Append(Mine);
				if (PerComponent && Mine.Num()) PerComponent->Add(MoveTemp(Mine));
			}
		}
	}

	AHistoryRoadNavSpline* SpawnRoad(ULevel* Level, const FChain& Chain, const FDesired& D, int32 Index)
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = Level;
		Params.ObjectFlags = RF_Transactional;
		AHistoryRoadNavSpline* Road = Level->GetWorld()->SpawnActor<AHistoryRoadNavSpline>(AHistoryRoadNavSpline::StaticClass(), D.Origin, FRotator::ZeroRotator, Params);
		if (!Road)
		{
			return nullptr;
		}
		Road->SetActorLabel(HistoryMarkerNaming::MakeNewLabel(Road)); // addendum 36: RoadNavSpline_NN
		Road->SetFolderPath(FolderName);
		Apply(Road, Chain, D);
		return Road;
	}
}

FString FResult::Summary() const
{
	FString S = FString::Printf(TEXT("Landscape spline segments: %d, joined into %d roads (split at the ends and junctions). Road navmesh splines: %d new, %d made again, %d up to date."), Segments, Chains, Made, Remade, Unchanged);
	if (Replaced) S += FString::Printf(TEXT(" %d older road navmesh splines (one per segment, or of a spline you joined or split) were replaced by these."), Replaced);
	if (KeptEdited) S += FString::Printf(TEXT(" %d edited by hand were kept."), KeptEdited);
	if (Deleted) S += FString::Printf(TEXT(" %d whose landscape spline was deleted were deleted."), Deleted);
	if (KeptOrphans) S += FString::Printf(TEXT(" %d whose landscape spline was deleted were kept (Check This Level warns RD-LS-GONE)."), KeptOrphans);
	if (Unknown) S += FString::Printf(TEXT(" %d were not touched because their landscape spline is not loaded (load the whole map and press again)."), Unknown);
	if (bWorldPartition) S += TEXT(" World Partition level: only loaded actors are seen. Load the whole map (World Partition window: select all cells > Load) before pressing, or roads of unloaded areas may be made twice.");
	return S;
}

FResult Run(ULevel* Level, TFunctionRef<bool(const TArray<FString>&)> AskOverwrite, TFunctionRef<bool(const TArray<FString>&)> AskDelete)
{
	FResult R;
	UWorld* World = Level ? Level->GetWorld() : nullptr;
	if (!World)
	{
		return R;
	}
	// Segments of every landscape spline in the level: the splines inside a Landscape (no World Partition) and the
	// Landscape Spline Actors (World Partition).
	TArray<ULandscapeSplineSegment*> Segments;
	TArray<AHistoryRoadNavSpline*> Roads;
	TArray<TArray<ULandscapeSplineSegment*>> PerComponent;
	GatherLevel(Level, Segments, Roads, &PerComponent);
	R.Segments = Segments.Num();
	TArray<FChain> Chains;
	for (const TArray<ULandscapeSplineSegment*>& Segs : PerComponent) Chains.Append(BuildChains(Segs));
	R.Chains = Chains.Num();
	TMap<const ULandscapeSplineSegment*, int32> ChainOf;
	for (int32 c = 0; c < Chains.Num(); ++c) for (const ULandscapeSplineSegment* S : Chains[c].Segs) ChainOf.Add(S, c);

	const bool bWP = IsWorldPartition(Level);
	R.bWorldPartition = bWP;
	// Each chain's road (the first made from exactly this chain), and the older roads that overlap a chain without matching it
	// (35A one-per-segment roads, or roads of a spline that was joined or split since): those are replaced.
	TArray<AHistoryRoadNavSpline*> MatchOf;
	MatchOf.Init(nullptr, Chains.Num());
	TArray<TArray<AHistoryRoadNavSpline*>> OverlapOf;
	OverlapOf.SetNum(Chains.Num());
	TArray<AHistoryRoadNavSpline*> Leftovers;
	for (AHistoryRoadNavSpline* Road : Roads)
	{
		TSet<int32> Hit;
		for (const TSoftObjectPtr<UObject>& S : SourcesOf(Road))
		{
			const ULandscapeSplineSegment* Seg = Cast<ULandscapeSplineSegment>(S.Get());
			if (const int32* C = Seg && IsLive(Seg) ? ChainOf.Find(Seg) : nullptr) Hit.Add(*C);
		}
		if (Hit.Num() == 0)
		{
			if (bWP && !IsSourceOwnerLoaded(Road, Level)) ++R.Unknown;
			else Leftovers.Add(Road);
			continue;
		}
		const int32 First = *Hit.CreateConstIterator();
		if (Hit.Num() == 1 && !MatchOf[First] && SameSet(Road, Chains[First]))
		{
			MatchOf[First] = Road;
			continue;
		}
		for (int32 C : Hit) OverlapOf[C].AddUnique(Road);
	}

	// Roads edited by hand that would be made again (their chain moved) or replaced: ask once for all of them.
	TArray<FString> Edited;
	TSet<AHistoryRoadNavSpline*> EditedSet;
	auto IsEdited = [](const AHistoryRoadNavSpline* Road) { return Road->ComputeShapeHash() != Road->MadeShapeHash; };
	for (int32 c = 0; c < Chains.Num(); ++c)
	{
		if (AHistoryRoadNavSpline* M = MatchOf[c])
		{
			// A road edited by hand whose chain has not moved is left as the author made it (pressing again changes nothing).
			if (IsEdited(M) && ChainHash(Chains[c]) != M->SourceShapeHash && !EditedSet.Contains(M)) { EditedSet.Add(M); Edited.Add(M->GetActorLabel()); }
		}
		for (AHistoryRoadNavSpline* O : OverlapOf[c])
		{
			if (IsEdited(O) && !EditedSet.Contains(O)) { EditedSet.Add(O); Edited.Add(O->GetActorLabel()); }
		}
	}
	const bool bOverwrite = Edited.Num() > 0 && AskOverwrite(Edited);
	auto Keep = [&](const AHistoryRoadNavSpline* Road) { return EditedSet.Contains(Road) && !bOverwrite; };

	TSet<AHistoryRoadNavSpline*> ToDelete, Kept;
	for (int32 c = 0; c < Chains.Num(); ++c)
	{
		FDesired D;
		if (!MakeDesired(Chains[c], D))
		{
			continue;
		}
		// An older road kept as edited blocks the new road of every chain it overlaps (no doubles).
		bool bBlocked = false;
		for (AHistoryRoadNavSpline* O : OverlapOf[c]) if (Keep(O)) { bBlocked = true; Kept.Add(O); }
		if (AHistoryRoadNavSpline* M = MatchOf[c])
		{
			for (AHistoryRoadNavSpline* O : OverlapOf[c]) if (!Keep(O)) ToDelete.Add(O);
			if (ChainHash(Chains[c]) == M->SourceShapeHash) ++R.Unchanged;
			else if (Keep(M)) Kept.Add(M);
			else { Apply(M, Chains[c], D); ++R.Remade; }
			continue;
		}
		if (bBlocked)
		{
			continue;
		}
		for (AHistoryRoadNavSpline* O : OverlapOf[c]) ToDelete.Add(O);
		if (SpawnRoad(Level, Chains[c], D, c + 1)) ++R.Made;
	}
	for (AHistoryRoadNavSpline* Road : ToDelete)
	{
		if (Kept.Contains(Road)) continue;
		World->EditorDestroyActor(Road, true);
		++R.Replaced;
	}
	R.KeptEdited = Kept.Num();

	if (Leftovers.Num() > 0)
	{
		TArray<FString> Names;
		for (const AHistoryRoadNavSpline* Road : Leftovers) Names.Add(Road->GetActorLabel());
		if (AskDelete(Names))
		{
			for (AHistoryRoadNavSpline* Road : Leftovers)
			{
				World->EditorDestroyActor(Road, true);
				++R.Deleted;
			}
		}
		else
		{
			R.KeptOrphans = Leftovers.Num();
		}
	}
	return R;
}

int32 MakePerSegmentRoadsForTest(ULevel* Level)
{
	TArray<ULandscapeSplineSegment*> Segments;
	TArray<AHistoryRoadNavSpline*> Roads;
	GatherLevel(Level, Segments, Roads, nullptr);
	int32 Made = 0;
	for (ULandscapeSplineSegment* Seg : Segments)
	{
		FChain One;
		One.Segs.Add(Seg);
		One.Reversed.Add(false);
		FDesired D;
		if (!MakeDesired(One, D)) continue;
		if (AHistoryRoadNavSpline* Road = SpawnRoad(Level, One, D, ++Made))
		{
			Road->SourceLandscapeSegments.Reset(); // as 35A wrote it: only SourceLandscapeSegment
			Road->SetActorLabel(Road->GetActorLabel() + TEXT("_35A"));
		}
	}
	return Made;
}

EState GetState(const AHistoryRoadNavSpline* Road)
{
	const TArray<TSoftObjectPtr<UObject>> Src = Road ? SourcesOf(Road) : TArray<TSoftObjectPtr<UObject>>();
	if (Src.IsEmpty())
	{
		return EState::NotFromLandscape;
	}
	const ULandscapeSplineSegment* Live = nullptr;
	int32 NumLive = 0;
	for (const TSoftObjectPtr<UObject>& S : Src)
	{
		const ULandscapeSplineSegment* Seg = Cast<ULandscapeSplineSegment>(S.Get());
		if (IsLive(Seg)) { ++NumLive; if (!Live) Live = Seg; }
	}
	if (!Live)
	{
		const ULevel* Level = Road->GetLevel();
		return (IsWorldPartition(Level) && !IsSourceOwnerLoaded(Road, Level)) ? EState::Unknown : EState::Gone;
	}
	if (NumLive != Src.Num())
	{
		return EState::Stale; // part of its landscape spline was deleted
	}
	TArray<ULandscapeSplineSegment*> Segs;
	for (ULandscapeSplineSegment* S : SplinesOf(Live)->GetSegments()) if (IsValid(S)) Segs.Add(S);
	for (const FChain& C : BuildChains(Segs))
	{
		if (C.Segs.Contains(Live))
		{
			return (SameSet(Road, C) && ChainHash(C) == Road->SourceShapeHash) ? EState::UpToDate : EState::Stale;
		}
	}
	return EState::Stale;
}

void CheckRoad(const AHistoryRoadNavSpline* Road, TArray<FHistoryMarkerIssue>& Out)
{
	switch (GetState(Road))
	{
	case EState::Stale:
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("RD-LS-STALE"), TEXT("The landscape spline this road navmesh was made from has changed since. Press History MOD Kit > Make Road Nav from Landscape Splines again, then bake the navmesh."), Road);
		break;
	case EState::Gone:
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("RD-LS-GONE"), TEXT("The landscape spline this road navmesh was made from has been deleted. Press History MOD Kit > Make Road Nav from Landscape Splines again to delete this road, or delete it yourself."), Road);
		break;
	default:
		break;
	}
}
}
