#include "HistoryRoadNavSpline.h"
#include "HistoryMarkerLinesComponent.h"
#include "Components/SplineComponent.h"
#include "AI/NavigationModifier.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "AI/Navigation/NavigationTypes.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Obstacle.h"
#include "NavigationSystem.h"
#include "UObject/UnrealType.h"
#include "Misc/CommandLine.h"

UHistoryRoadNavComponent::UHistoryRoadNavComponent()
{
	bAttachToOwnersRoot = false; // own octree entry (the spline component itself is not navigation relevant)
}

void UHistoryRoadNavComponent::GetQuads(TArray<FVector>& Out) const
{
	Out.Reset();
	const AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(GetOwner());
	if (!Road || !Road->Spline)
	{
		return;
	}
	const USplineComponent* S = Road->Spline;
	const float Length = S->GetSplineLength();
	if (Length <= 1.f)
	{
		return;
	}
	const int32 Count = FMath::Clamp(FMath::CeilToInt(Length / FMath::Max(50.f, Road->SegmentLength)), 1, 4096);
	auto Edge = [&](float D, FVector& L, FVector& R)
	{
		// Width per point: the spline point's scale Y multiplies RoadWidth (scale a point with the scale tool, R).
		const float Half = Road->RoadWidth * 0.5f * FMath::Max(0.05f, (float)S->GetScaleAtDistanceAlongSpline(D).Y);
		const FVector P = S->GetLocationAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);
		FVector Dir = S->GetDirectionAtDistanceAlongSpline(D, ESplineCoordinateSpace::World);
		Dir.Z = 0.f;
		const FVector Side = Dir.IsNearlyZero() ? FVector::RightVector : FVector(-Dir.Y, Dir.X, 0.f).GetSafeNormal();
		L = P - Side * Half;
		R = P + Side * Half;
	};
	FVector L0, R0;
	Edge(0.f, L0, R0);
	for (int32 i = 1; i <= Count; ++i)
	{
		FVector L1, R1;
		Edge(Length * i / Count, L1, R1);
		Out.Append({ L0, R0, R1, L1 });
		L0 = L1;
		R0 = R1;
	}
}

void UHistoryRoadNavComponent::GetNavigationData(FNavigationRelevantData& Data) const
{
	const AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(GetOwner());
	if (!Road)
	{
		return;
	}
	TSubclassOf<UNavArea> Area = Road->AreaClass ? Road->AreaClass : TSubclassOf<UNavArea>(UNavArea_Default::StaticClass());
	TArray<FVector> Quads;
	GetQuads(Quads);
	const FVector Up(0.f, 0.f, Road->HalfHeight);
	for (int32 i = 0; i + 3 < Quads.Num(); i += 4)
	{
		// A convex piece: the quad's 4 corners above and below (the modifier takes the 2D hull and the Z range).
		TArray<FVector> P;
		for (int32 k = 0; k < 4; ++k)
		{
			P.Add(Quads[i + k] + Up);
			P.Add(Quads[i + k] - Up);
		}
		FAreaNavModifier Mod(P, ENavigationCoordSystem::Unreal, FTransform::Identity, Area);
		if (Area == UNavArea_Default::StaticClass())
		{
			// The ground off the roads is NavArea_Obstacle (the continent's off-road volume, as in the base game). Recast applies
			// modifiers from low to high cost, so a plain Default road would be painted over by Obstacle; a "replace" modifier
			// is applied after all of them and turns Obstacle back into Default on the road (elsewhere the ground is Default anyway).
			Mod.SetApplyMode(ENavigationAreaMode::Replace);
			Mod.SetAreaClassToReplace(UNavArea_Obstacle::StaticClass());
		}
		Data.Modifiers.Add(Mod);
	}
}

void UHistoryRoadNavComponent::CalcAndCacheBounds() const
{
	const AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(GetOwner());
	TArray<FVector> Quads;
	GetQuads(Quads);
	Bounds = FBox(ForceInit);
	for (const FVector& P : Quads)
	{
		Bounds += P;
	}
	if (Bounds.IsValid && Road)
	{
		Bounds = Bounds.ExpandBy(FVector(0.f, 0.f, Road->HalfHeight));
	}
	bBoundsInitialized = true;
}

AHistoryRoadNavSpline::AHistoryRoadNavSpline()
{
	PrimaryActorTick.bCanEverTick = false;
	Spline = CreateDefaultSubobject<UHistoryRoadSplineComponent>(TEXT("Spline"));
	Spline->SetMobility(EComponentMobility::Static);
	RootComponent = Spline;
	RoadNav = CreateDefaultSubobject<UHistoryRoadNavComponent>(TEXT("RoadNav"));
	AreaClass = UNavArea_Default::StaticClass();
#if WITH_EDITORONLY_DATA
	Lines = CreateEditorOnlyDefaultSubobject<UHistoryMarkerLinesComponent>(TEXT("Lines"));
	if (Lines)
	{
		Lines->SetupAttachment(Spline);
	}
#endif
}

void AHistoryRoadNavSpline::RefreshRoad()
{
	if (RoadNav)
	{
		// The component caches its bounds (UNavRelevantComponent::GetNavigationBounds). After the spline changes they are
		// stale and the octree update would rebuild only the old area: recompute them first. The update removes the old
		// element (its area is rebuilt) and adds the new one (the new area is rebuilt).
		RoadNav->UpdateNavigationBounds();
		RoadNav->RefreshNavigationModifiers();
	}
	UpdatePreview();
}

void AHistoryRoadNavSpline::UpdatePreview()
{
#if WITH_EDITORONLY_DATA
	if (!Lines || !RoadNav)
	{
		return;
	}
	TArray<FVector> Q;
	RoadNav->GetQuads(Q);
	// Drawn in the colour of the road's navigation area (its DrawColor, the colour the navmesh shows with P).
	const TSubclassOf<UNavArea> AreaForColor = AreaClass ? AreaClass : TSubclassOf<UNavArea>(UNavArea_Default::StaticClass());
	const FLinearColor AreaColor = FLinearColor(GetDefault<UNavArea>(AreaForColor)->DrawColor);
	const FLinearColor Edge(AreaColor.R, AreaColor.G, AreaColor.B, 1.f);
	const FLinearColor Fill(AreaColor.R, AreaColor.G, AreaColor.B, 0.35f);
	TArray<FHistoryMarkerLine> L;
	TArray<FHistoryMarkerSolidBox> B;
	const FVector Lift(0.f, 0.f, 5.f); // just above the road surface
	for (int32 i = 0; i + 3 < Q.Num(); i += 4)
	{
		// The same corners the navmesh modifier uses: what is drawn is what gets marked (to one navmesh cell).
		L.Add({ Q[i] + Lift, Q[i + 3] + Lift, Edge, 4.f });
		L.Add({ Q[i + 1] + Lift, Q[i + 2] + Lift, Edge, 4.f });
		if (i == 0) L.Add({ Q[i] + Lift, Q[i + 1] + Lift, Edge, 4.f });
		if (i + 4 >= Q.Num()) L.Add({ Q[i + 3] + Lift, Q[i + 2] + Lift, Edge, 4.f });
		const FVector Start = (Q[i] + Q[i + 1]) * 0.5f, End = (Q[i + 3] + Q[i + 2]) * 0.5f;
		const FVector Along = End - Start;
		if (Along.SizeSquared() < 1.f) continue;
		const FRotator Rot = FRotationMatrix::MakeFromXZ(Along, FVector::UpVector).Rotator();
		const float HalfW = 0.25f * (float)(FVector::Dist(Q[i], Q[i + 1]) + FVector::Dist(Q[i + 3], Q[i + 2]));
		B.Add({ FTransform(Rot, (Start + End) * 0.5f + Lift), FVector(Along.Size() * 0.5f, HalfW, 3.f), Fill });
	}
	// Height of the area at every spline point (the area reaches HalfHeight above and below the spline).
	if (Spline)
	{
		for (int32 p = 0; p < Spline->GetNumberOfSplinePoints(); ++p)
		{
			const FVector P = Spline->GetLocationAtSplinePoint(p, ESplineCoordinateSpace::World);
			L.Add({ P - FVector(0, 0, HalfHeight), P + FVector(0, 0, HalfHeight), Edge, 2.f });
		}
	}
	// A bend tighter than half the width folds the inner edge: drawn in red where it happens (and reported by RD-TIGHT).
	if (Spline && Spline->GetSplineLength() > 1.f)
	{
		const float Length = Spline->GetSplineLength();
		const int32 Count = Q.Num() / 4;
		for (int32 k = 1; k < Count; ++k)
		{
			const float D0 = Length * (k - 1) / Count, D1 = Length * k / Count, D2 = Length * (k + 1) / Count;
			FVector A = Spline->GetDirectionAtDistanceAlongSpline(D0, ESplineCoordinateSpace::World); A.Z = 0;
			FVector C = Spline->GetDirectionAtDistanceAlongSpline(D2, ESplineCoordinateSpace::World); C.Z = 0;
			const float Angle = FMath::Acos(FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(), C.GetSafeNormal()), -1.f, 1.f));
			if (Angle > KINDA_SMALL_NUMBER && (D2 - D0) / Angle < GetHalfWidthAt(D1))
			{
				const FVector P = Spline->GetLocationAtDistanceAlongSpline(D1, ESplineCoordinateSpace::World);
				L.Add({ P - FVector(0, 0, HalfHeight), P + FVector(0, 0, HalfHeight), FLinearColor::Red, 8.f });
			}
		}
	}
	Lines->SetLines(L);
	Lines->SetBoxes(B);
#endif
}

float AHistoryRoadNavSpline::GetTightestRadius() const
{
	float Tightest = TNumericLimits<float>::Max();
	if (!Spline || Spline->GetSplineLength() <= 1.f)
	{
		return Tightest;
	}
	const float Length = Spline->GetSplineLength();
	const int32 Count = FMath::Clamp(FMath::CeilToInt(Length / FMath::Max(50.f, SegmentLength)), 1, 4096);
	for (int32 k = 1; k < Count; ++k)
	{
		const float D0 = Length * (k - 1) / Count, D2 = Length * (k + 1) / Count;
		FVector A = Spline->GetDirectionAtDistanceAlongSpline(D0, ESplineCoordinateSpace::World); A.Z = 0;
		FVector C = Spline->GetDirectionAtDistanceAlongSpline(D2, ESplineCoordinateSpace::World); C.Z = 0;
		const float Angle = FMath::Acos(FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(), C.GetSafeNormal()), -1.f, 1.f));
		if (Angle > KINDA_SMALL_NUMBER)
		{
			// Compared with the half width there (per-point widths): the radius is scaled so that 1.0 = exactly half the width.
			const float R = (D2 - D0) / Angle;
			Tightest = FMath::Min(Tightest, R * (RoadWidth * 0.5f) / FMath::Max(1.f, GetHalfWidthAt(Length * k / Count)));
		}
	}
	return Tightest;
}

#if WITH_EDITOR
int32 AHistoryRoadNavSpline::ComputeShapeHash() const
{
	TArray<int64> V;
	auto Put = [&V](const FVector& P) { V.Add(FMath::RoundToInt64(P.X)); V.Add(FMath::RoundToInt64(P.Y)); V.Add(FMath::RoundToInt64(P.Z)); };
	Put(GetActorLocation());
	Put(GetActorRotation().Euler());
	Put(GetActorScale3D() * 1000.0);
	V.Add(FMath::RoundToInt64(RoadWidth));
	if (Spline)
	{
		for (int32 i = 0; i < Spline->GetNumberOfSplinePoints(); ++i)
		{
			Put(Spline->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::Local));
			Put(Spline->GetArriveTangentAtSplinePoint(i, ESplineCoordinateSpace::Local));
			Put(Spline->GetLeaveTangentAtSplinePoint(i, ESplineCoordinateSpace::Local));
			Put(Spline->GetScaleAtSplinePoint(i) * 1000.0);
		}
	}
	return (int32)FCrc::MemCrc32(V.GetData(), V.Num() * sizeof(int64));
}
#endif

float AHistoryRoadNavSpline::GetHalfWidthAt(float Distance) const
{
	const float Scale = Spline ? FMath::Max(0.05f, (float)Spline->GetScaleAtDistanceAlongSpline(Distance).Y) : 1.f;
	return RoadWidth * 0.5f * Scale;
}

void UHistoryRoadSplineComponent::PostInitProperties()
{
	Super::PostInitProperties();
	// Addendum 28: keep the engine's spline drawing material out of the MOD's pak.
	// USplineComponent (UE 5.7) points LineMaterial / PointMaterial at /Engine/EngineMaterials/LineSetComponentMaterial (which
	// uses the material function ProjectVectorOntoPlane) and loads them in OnRegister in every editor world under
	// FCookLoadScope(ECookLoadType::UsedInGame). In the cook that marks the material as used by the game, so the DLC cook
	// put both engine packages into the MOD's pak whenever the kit's game release list does not have them, and the game
	// refuses a MOD with files outside its own folder. The material only draws the spline line in the editor (the game
	// never shows a road spline), so in the cook the two soft pointers are cleared before OnRegister can load them.
	// Outside the cook nothing changes: the editor still draws the spline. The properties are private UPROPERTYs of the
	// engine class, so they are reached by name; if a later engine renames them this simply does nothing (and the
	// package check PK-FILE-OUTSIDE-MOD still stops the package).
	if (IsRunningCookCommandlet())
	{
		for (const TCHAR* Name : { TEXT("LineMaterial"), TEXT("PointMaterial") })
		{
			if (const FSoftObjectProperty* P = FindFProperty<FSoftObjectProperty>(USplineComponent::StaticClass(), Name))
			{
				*P->ContainerPtrToValuePtr<FSoftObjectPtr>(this) = FSoftObjectPtr();
			}
		}
	}
}

void UHistoryRoadSplineComponent::UpdateSpline()
{
	Super::UpdateSpline();
	if (AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(GetOwner()))
	{
		Road->OnSplineChanged();
	}
}

void AHistoryRoadNavSpline::OnSplineChanged()
{
	UWorld* World = GetWorld();
	if (!World || World->IsGameWorld() || HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return;
	}
	UpdatePreview();
	// Rebuilding the navmesh on every mouse move would be slow: do it once the spline has been still for 0.3 s.
	LastChangeTime = FPlatformTime::Seconds();
	if (!NavTicker.IsValid())
	{
		TWeakObjectPtr<AHistoryRoadNavSpline> Weak(this);
		NavTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
		{
			AHistoryRoadNavSpline* Road = Weak.Get();
			if (!Road) return false;
			if (FPlatformTime::Seconds() - Road->LastChangeTime < 0.3) return true;
			Road->NavTicker.Reset();
			Road->RefreshRoad();
			return false;
		}), 0.05f);
	}
}

void AHistoryRoadNavSpline::Destroyed()
{
	if (NavTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(NavTicker);
		NavTicker.Reset();
	}
	Super::Destroyed();
}

void AHistoryRoadNavSpline::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RefreshRoad();
}

#if WITH_EDITOR
void AHistoryRoadNavSpline::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	if (bFinished) RefreshRoad();
	else UpdatePreview(); // the preview follows while the road is being dragged
}

void AHistoryRoadNavSpline::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	RefreshRoad();
}
#endif
