#include "HistorySpotNav.h"
#include "HistoryModMarker.h"
#include "AI/NavigationModifier.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Null.h"
#include "NavAreas/NavArea_Obstacle.h"
#include "NavMesh/RecastNavMesh.h"

void FHistorySpotBox::GetLocalCorners2D(FVector2D Out[4]) const
{
	const float C = FMath::Cos(FMath::DegreesToRadians(Yaw)), S = FMath::Sin(FMath::DegreesToRadians(Yaw));
	const FVector2D Sign[4] = { { -1.f, -1.f }, { 1.f, -1.f }, { 1.f, 1.f }, { -1.f, 1.f } };
	for (int32 i = 0; i < 4; ++i)
	{
		const float X = Sign[i].X * HalfExtent.X, Y = Sign[i].Y * HalfExtent.Y;
		Out[i] = FVector2D(Center.X + C * X - S * Y, Center.Y + S * X + C * Y);
	}
}

bool FHistorySpotBox::ContainsLocal2D(const FVector& Local) const
{
	const float C = FMath::Cos(FMath::DegreesToRadians(Yaw)), S = FMath::Sin(FMath::DegreesToRadians(Yaw));
	const float DX = Local.X - Center.X, DY = Local.Y - Center.Y;
	// Into the box's own frame (rotate by -Yaw).
	const float BX = C * DX + S * DY, BY = -S * DX + C * DY;
	return FMath::Abs(BX) <= HalfExtent.X && FMath::Abs(BY) <= HalfExtent.Y;
}

namespace
{
	// SurroundingGreenNavmeshArea of the base parts: BoxExtent 100 scaled by (12.9991, 11.82, 3.62909) (castle (11.8291, 9.95, 3.62909)).
	FHistorySpotBox OuterBox(const FVector& Center, float ScaleX, float ScaleY)
	{
		return { Center, FVector(100.f * ScaleX, 100.f * ScaleY, 100.f * 3.62909f), 0.f };
	}

	// CastleMesh01's wall boxes _Box_CollForStaticMesh, _Box_CollForStaticMesh1 ... 8: BoxExtent (933.558, 964.538, 364.506) scaled per box.
	FHistorySpotBox CastleBox(float X, float Y, float Yaw, float ScaleX, float ScaleY)
	{
		return { FVector(X, Y, 339.605f), FVector(933.558f * ScaleX, 964.538f * ScaleY, 364.506f * 1.70791f), Yaw };
	}

	FHistorySpotBox BoundsOf(const TArray<FHistorySpotBox>& Boxes)
	{
		FBox B(ForceInit);
		for (const FHistorySpotBox& H : Boxes)
		{
			FVector2D C[4];
			H.GetLocalCorners2D(C);
			for (const FVector2D& P : C)
			{
				B += FVector(P.X, P.Y, H.Center.Z - H.HalfExtent.Z);
				B += FVector(P.X, P.Y, H.Center.Z + H.HalfExtent.Z);
			}
		}
		return { B.GetCenter(), B.GetExtent(), 0.f };
	}

	FHistorySpotLayout MakeTown()
	{
		FHistorySpotLayout L;
		L.Outer = OuterBox(FVector(939.305f, 0.f, 104.681f), 12.9991f, 11.82f);
		// CityMesh01._BoxColl: 18.7 x 18.4 x 7.3 m (yaw 180 in the part: the same footprint).
		L.Holes = { { FVector(1126.43f, -27.4983f, 204.981f), FVector(933.558f, 920.f, 364.506f), 0.f } };
		L.Inner = L.Holes[0];
		return L;
	}

	FHistorySpotLayout MakeCastle()
	{
		FHistorySpotLayout L;
		L.Outer = OuterBox(FVector(1054.38f, -136.996f, 104.681f), 11.8291f, 9.95f);
		L.Holes = {
			CastleBox(1089.2f, -0.967452f, 180.f, 0.94792f, 0.247412f),  // _Box_CollForStaticMesh (the keep)
			CastleBox(1030.21f, -627.875f, 180.f, 0.34f, 0.328922f),     // 1
			CastleBox(1580.84f, -519.058f, 200.f, 0.379941f, 0.328922f), // 2
			CastleBox(1609.3f, 31.6419f, 200.f, 0.34f, 0.328922f),       // 3
			CastleBox(1700.46f, -375.865f, 180.f, 0.34f, 0.328922f),     // 4
			CastleBox(782.533f, -300.523f, 220.f, 0.34f, 0.328922f),     // 5
			CastleBox(893.92f, 328.344f, 190.f, 0.470903f, 0.328922f),   // 6
			CastleBox(1500.73f, 296.984f, 170.f, 0.364311f, 0.328922f),  // 7
			CastleBox(1599.45f, 268.479f, 200.f, 0.364311f, 0.179047f),  // 8
		};
		L.Inner = BoundsOf(L.Holes);
		return L;
	}

	FHistorySpotLayout MakeVillage()
	{
		FHistorySpotLayout L;
		L.Outer = OuterBox(FVector(939.305f, 24.6593f, 104.681f), 12.9991f, 11.82f);
		// VillageMesh01.BoxCollForStaticMesh2: 16 x 16 x 6 m.
		L.Holes = { { FVector(1067.42f, 9.88586f, 167.717f), FVector(800.f, 800.f, 300.f), 0.f } };
		L.Inner = L.Holes[0];
		return L;
	}

	/**
	 * The base boxes are collision: the navmesh build erodes the walkable ground around them by the agent radius, so paths keep
	 * that far from the walls. A NavArea_Null modifier is not eroded (it is marked after the erosion), so the holes are made
	 * larger by the agent radius (RecastNavMesh AgentRadius, 34 cm in the kit and the game) to give the same clearance.
	 */
	FHistorySpotBox Grown(const FHistorySpotBox& Box)
	{
		const float R = FMath::Max(0.f, GetDefault<ARecastNavMesh>()->AgentRadius);
		FHistorySpotBox B = Box;
		B.HalfExtent.X += R;
		B.HalfExtent.Y += R;
		return B;
	}

	/** World corners of a box footprint (top and bottom), for FAreaNavModifier (it takes the 2D hull and the Z range). */
	void WorldPrism(const FHistorySpotBox& Box, const FTransform& T, float LocalMinZ, float LocalMaxZ, TArray<FVector>& Out)
	{
		FVector2D C[4];
		Box.GetLocalCorners2D(C);
		Out.Reset();
		for (const FVector2D& P : C)
		{
			Out.Add(T.TransformPositionNoScale(FVector(P.X, P.Y, LocalMinZ)));
			Out.Add(T.TransformPositionNoScale(FVector(P.X, P.Y, LocalMaxZ)));
		}
	}
}

const FHistorySpotLayout& FHistorySpotLayout::Get(EHistorySpotType Type)
{
	static const FHistorySpotLayout Town = MakeTown();
	static const FHistorySpotLayout Castle = MakeCastle();
	static const FHistorySpotLayout Village = MakeVillage();
	switch (Type)
	{
	case EHistorySpotType::Fort: return Castle;
	case EHistorySpotType::Village: return Village;
	default: return Town;
	}
}

UHistorySpotNavComponent::UHistorySpotNavComponent()
{
	bAttachToOwnersRoot = false; // own octree entry (the marker's root is not navigation relevant)
}

void UHistorySpotNavComponent::GetNavigationData(FNavigationRelevantData& Data) const
{
	const AHistorySpotMarker* Spot = Cast<AHistorySpotMarker>(GetOwner());
	if (!Spot)
	{
		return;
	}
	const FHistorySpotLayout& L = FHistorySpotLayout::Get(Spot->GetLayoutType());
	const FTransform T = Spot->GetLayoutTransform();
	TArray<FVector> P;
	// Outer: plain ground around the spot. The continent's off-road ground is NavArea_Obstacle; a "replace" modifier is
	// applied after every plain one, so it turns Obstacle into Default here whatever the order (the same rule as the roads).
	WorldPrism(L.Outer, T, L.Outer.Center.Z - L.Outer.HalfExtent.Z, L.Outer.Center.Z + L.Outer.HalfExtent.Z, P);
	FAreaNavModifier Outer(P, ENavigationCoordSystem::Unreal, FTransform::Identity, UNavArea_Default::StaticClass());
	Outer.SetApplyMode(ENavigationAreaMode::Replace);
	Outer.SetAreaClassToReplace(UNavArea_Obstacle::StaticClass());
	Data.Modifiers.Add(Outer);
	// Holes: NavArea_Null, grown by the agent radius. Recast never paints over a null cell again, so the holes win over the outer area and the roads.
	for (const FHistorySpotBox& H : L.Holes)
	{
		WorldPrism(Grown(H), T, FMath::Min(H.Center.Z - H.HalfExtent.Z, -FHistorySpotLayout::GetHoleDepthBelow()), H.Center.Z + H.HalfExtent.Z, P);
		Data.Modifiers.Add(FAreaNavModifier(P, ENavigationCoordSystem::Unreal, FTransform::Identity, UNavArea_Null::StaticClass()));
	}
}

void UHistorySpotNavComponent::CalcAndCacheBounds() const
{
	Bounds = FBox(ForceInit);
	if (const AHistorySpotMarker* Spot = Cast<AHistorySpotMarker>(GetOwner()))
	{
		const FHistorySpotLayout& L = FHistorySpotLayout::Get(Spot->GetLayoutType());
		const FTransform T = Spot->GetLayoutTransform();
		TArray<FVector> P;
		WorldPrism(L.Outer, T, L.Outer.Center.Z - L.Outer.HalfExtent.Z, L.Outer.Center.Z + L.Outer.HalfExtent.Z, P);
		for (const FVector& V : P) Bounds += V;
		for (const FHistorySpotBox& H : L.Holes)
		{
			WorldPrism(Grown(H), T, FMath::Min(H.Center.Z - H.HalfExtent.Z, -FHistorySpotLayout::GetHoleDepthBelow()), H.Center.Z + H.HalfExtent.Z, P);
			for (const FVector& V : P) Bounds += V;
		}
	}
	bBoundsInitialized = true;
}

void UHistorySpotNavComponent::RefreshSpotNav()
{
	// The bounds are cached (UNavRelevantComponent::GetNavigationBounds): recompute them first, so the octree update rebuilds
	// both the old area and the new one.
	UpdateNavigationBounds();
	RefreshNavigationModifiers();
}
