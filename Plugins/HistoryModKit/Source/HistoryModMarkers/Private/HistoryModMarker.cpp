#include "HistoryModMarker.h"
#include "HistoryMarkerLinesComponent.h"
#include "HistoryMarkerRules.h"
#include "HistorySpotNav.h"
#include "Engine/Level.h"
#include "UObject/ObjectSaveContext.h"
#include "Components/ArrowComponent.h"
#include "Components/BillboardComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "UObject/ConstructorHelpers.h"

FString FHistoryMarkerIssue::ToString() const
{
	const TCHAR* Sev = Severity == EHistoryIssueSeverity::Error ? TEXT("ERROR") : Severity == EHistoryIssueSeverity::Warning ? TEXT("WARN") : TEXT("INFO");
	const AActor* A = Actor.Get();
#if WITH_EDITOR
	const FString Who = A ? A->GetActorLabel() : FString();
#else
	const FString Who = A ? A->GetName() : FString();
#endif
	return Who.IsEmpty() ? FString::Printf(TEXT("%s %s %s"), Sev, *Code, *Message) : FString::Printf(TEXT("%s %s [%s] %s"), Sev, *Code, *Who, *Message);
}

namespace
{
	void AddCross(TArray<FHistoryMarkerLine>& Out, const FVector& P, float Size, const FLinearColor& Color, float Thickness = 3.f)
	{
		Out.Add({ P - FVector(Size, 0, 0), P + FVector(Size, 0, 0), Color, Thickness });
		Out.Add({ P - FVector(0, Size, 0), P + FVector(0, Size, 0), Color, Thickness });
		Out.Add({ P, P + FVector(0, 0, Size * 2.f), Color, Thickness });
	}

	void AddArrow(TArray<FHistoryMarkerLine>& Out, const FVector& From, const FVector& To, const FLinearColor& Color, float Thickness = 4.f)
	{
		Out.Add({ From, To, Color, Thickness });
		const FVector Dir = (To - From).GetSafeNormal2D();
		if (!Dir.IsNearlyZero())
		{
			const FVector Side = FVector::CrossProduct(Dir, FVector::UpVector);
			const float Head = FMath::Min(120.f, (To - From).Size() * 0.25f);
			Out.Add({ To, To - Dir * Head + Side * Head * 0.5f, Color, Thickness });
			Out.Add({ To, To - Dir * Head - Side * Head * 0.5f, Color, Thickness });
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// AHistoryModMarker
// ---------------------------------------------------------------------------------------------------------------------

AHistoryModMarker::AHistoryModMarker()
{
	PrimaryActorTick.bCanEverTick = false;
	SetHidden(true);           // never drawn in the game; the game spawns its own parts
	SetCanBeDamaged(false);
	bRelevantForLevelBounds = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	RootComponent = Root;

#if WITH_EDITORONLY_DATA
	Arrow = CreateEditorOnlyDefaultSubobject<UArrowComponent>(TEXT("Arrow"));
	if (Arrow)
	{
		Arrow->SetupAttachment(Root);
		Arrow->ArrowSize = 3.f;
		Arrow->ArrowLength = 120.f;
		Arrow->SetUsingAbsoluteScale(true);
		Arrow->bIsScreenSizeScaled = false;
	}

	Sprite = CreateEditorOnlyDefaultSubobject<UBillboardComponent>(TEXT("Sprite"));
	if (Sprite)
	{
		static ConstructorHelpers::FObjectFinderOptional<UTexture2D> Icon(TEXT("/Engine/EditorMaterials/TargetIcon"));
		Sprite->Sprite = Icon.Get();
		Sprite->SetupAttachment(Root);
		Sprite->SetUsingAbsoluteScale(true);
		Sprite->bIsScreenSizeScaled = true;
	}

	Label = CreateEditorOnlyDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	if (Label)
	{
		Label->SetupAttachment(Root);
		Label->SetRelativeLocation(FVector(0.f, 0.f, 260.f));
		Label->SetHorizontalAlignment(EHTA_Center);
		Label->SetWorldSize(70.f);
		Label->SetUsingAbsoluteScale(true);
		Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Label->SetHiddenInGame(true);
	}

	RangeBox = CreateEditorOnlyDefaultSubobject<UBoxComponent>(TEXT("RangeBox"));
	if (RangeBox)
	{
		RangeBox->SetupAttachment(Root);
		RangeBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		RangeBox->SetGenerateOverlapEvents(false);
		RangeBox->SetCanEverAffectNavigation(false);
		RangeBox->SetUsingAbsoluteScale(true);
		RangeBox->SetHiddenInGame(true);
		RangeBox->SetLineThickness(6.f);
		RangeBox->SetVisibility(false);
	}

	Lines = CreateEditorOnlyDefaultSubobject<UHistoryMarkerLinesComponent>(TEXT("Lines"));
	if (Lines)
	{
		Lines->SetupAttachment(Root);
	}
#endif
}

FString AHistoryModMarker::GetMarkerMenuName(const UClass* Class)
{
	if (!Class)
	{
		return FString();
	}
#if WITH_EDITORONLY_DATA
	// The nearest class with a DisplayName (the menu name in Place Actors).
	for (const UClass* C = Class; C; C = C->GetSuperClass())
	{
		const FString Name = C->GetMetaData(TEXT("DisplayName"));
		if (!Name.IsEmpty())
		{
			return Name;
		}
	}
#endif
	return Class->GetName();
}

FString AHistoryModMarker::GetMarkerLabel() const
{
	return GetMarkerMenuName(GetClass());
}

FVector AHistoryModMarker::GetFacing2D() const
{
	return GetActorForwardVector().GetSafeNormal2D();
}

void AHistoryModMarker::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	RefreshVisuals();
}

void AHistoryModMarker::PostActorCreated()
{
	Super::PostActorCreated();
	// Placed with this kit (not loaded): a ground marker stands with its pivot on the ground (addendum 36 H).
	if (GetGroundDrop() > 0.f)
	{
		bPivotOnGround = true;
	}
}

bool AHistoryModMarker::MovePivotToGround()
{
	const float Drop = GetGroundDrop();
	if (bPivotOnGround || Drop <= 0.f)
	{
		return false;
	}
	Modify();
	SetActorLocation(GetActorLocation() - FVector(0.f, 0.f, Drop));
	bPivotOnGround = true;
	RefreshVisuals();
	return true;
}

FVector AHistoryModMarker::GetGroundBoxCenter() const
{
	return GetActorLocation() + FVector(0.f, 0.f, bPivotOnGround ? GetGroundDrop() : 0.f);
}

#if WITH_EDITOR
void AHistoryModMarker::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	RefreshVisuals();
}
#endif

void AHistoryModMarker::RefreshMarkersInLevel(ULevel* Level, UClass* Only)
{
	if (!Level || !Only)
	{
		return;
	}
	for (AActor* A : Level->Actors)
	{
		if (AHistoryModMarker* M = Cast<AHistoryModMarker>(A))
		{
			if (IsValid(M) && M->IsA(Only)) M->RefreshVisuals();
		}
	}
}

void AHistoryModMarker::RefreshVisuals()
{
#if WITH_EDITORONLY_DATA
	const FLinearColor Color = GetMarkerColor();
	if (Label)
	{
		const FString Text = GetMarkerLabel();
		Label->SetText(FText::FromString(Text));
		Label->SetVisibility(!Text.IsEmpty());
		Label->SetTextRenderColor(Color.ToFColor(true));
	}
	if (Arrow)
	{
		Arrow->SetArrowColor(Color);
	}
	UpdateMarkerVisuals();
#endif
}

void AHistoryModMarker::ShowRangeBox(const FVector& HalfExtent, const FVector& RelativeOffset, const FLinearColor& Color)
{
#if WITH_EDITORONLY_DATA
	if (RangeBox)
	{
		RangeBox->SetBoxExtent(HalfExtent, false);
		RangeBox->SetRelativeLocation(RelativeOffset);
		RangeBox->ShapeColor = Color.ToFColor(true);
		RangeBox->SetVisibility(true);
		RangeBox->MarkRenderStateDirty();
	}
#endif
}

void AHistoryModMarker::HideRangeBox()
{
#if WITH_EDITORONLY_DATA
	if (RangeBox)
	{
		RangeBox->SetVisibility(false);
	}
#endif
}

void AHistoryModMarker::SetEditorLines(const TArray<FHistoryMarkerLine>& InLines)
{
#if WITH_EDITORONLY_DATA
	if (Lines)
	{
		Lines->SetLines(InLines);
	}
#endif
}

void AHistoryModMarker::SetEditorBoxes(const TArray<FHistoryMarkerSolidBox>& InBoxes)
{
#if WITH_EDITORONLY_DATA
	if (Lines)
	{
		Lines->SetBoxes(InBoxes);
	}
#endif
}

void AHistoryModMarker::ShowArrow(bool bShow, float Length)
{
#if WITH_EDITORONLY_DATA
	if (Arrow)
	{
		Arrow->SetVisibility(bShow);
		Arrow->ArrowLength = Length;
		Arrow->MarkRenderStateDirty();
	}
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// Army spawn
// ---------------------------------------------------------------------------------------------------------------------

bool AHistoryArmySpawnMarker::IsFieldLevel(const ULevel* Level)
{
	if (!Level)
	{
		return false;
	}
	for (const AActor* A : Level->Actors)
	{
		if (const AHistoryBattleBoundsMarker* B = Cast<AHistoryBattleBoundsMarker>(A))
		{
			return B->BattlefieldType == EHistoryBattlefieldType::Field;
		}
	}
	return false;
}

FString AHistoryArmySpawnMarker::GetMarkerLabel() const
{
#if WITH_EDITORONLY_DATA
	if (bInFieldBattlefield)
	{
		return GetMarkerMenuName(GetClass());
	}
#endif
	return GetMarkerMenuName(GetClass()) + (Side == EHistoryBattleSide::Attacking ? TEXT("\nAttacking") : TEXT("\nDefending"));
}

// ---------------------------------------------------------------------------------------------------------------------
// Army defence wall spawn (addendum 36)
// ---------------------------------------------------------------------------------------------------------------------

AHistoryArmyDefenceWallSpawnMarker::AHistoryArmyDefenceWallSpawnMarker()
{
	Side = EHistoryBattleSide::Defending;
	HalfExtent = FVector(100.f, 1000.f, 100.f); // a strip along the wall walk, as the kit's town template
#if WITH_EDITORONLY_DATA
	bSideFixed = true;
#endif
}

FString AHistoryArmyDefenceWallSpawnMarker::GetMarkerLabel() const
{
	return GetMarkerMenuName(GetClass());
}

void AHistoryArmyDefenceWallSpawnMarker::PostLoad()
{
	Super::PostLoad();
	Side = EHistoryBattleSide::Defending;
}

#if WITH_EDITOR
void AHistoryArmyDefenceWallSpawnMarker::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);
	Side = EHistoryBattleSide::Defending;
}

void AHistoryArmyDefenceWallSpawnMarker::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Side = EHistoryBattleSide::Defending;
	Super::PostEditChangeProperty(Event);
}
#endif

FLinearColor AHistoryArmySpawnMarker::GetMarkerColor() const
{
#if WITH_EDITORONLY_DATA
	if (bInFieldBattlefield)
	{
		return FLinearColor(1.f, 0.65f, 0.1f);
	}
#endif
	return Side == EHistoryBattleSide::Attacking ? FLinearColor(1.f, 0.25f, 0.15f) : FLinearColor(0.2f, 0.5f, 1.f);
}

void AHistoryArmySpawnMarker::UpdateMarkerVisuals()
{
#if WITH_EDITORONLY_DATA
	const bool bField = IsFieldLevel(GetLevel());
	if (bField != bInFieldBattlefield)
	{
		bInFieldBattlefield = bField;
		if (Label)
		{
			Label->SetText(FText::FromString(GetMarkerLabel()));
			Label->SetTextRenderColor(GetMarkerColor().ToFColor(true));
		}
		if (Arrow)
		{
			Arrow->SetArrowColor(GetMarkerColor());
		}
	}
#endif
	// Addendum 36 H: pivot on the ground = the box stands on it. Addendum 37 I-20: the game scales the base spawn area by the
	// marker's scale too (HistoryModBattleParts FitToHalfExtent: scale x HalfExtent), so the box shows HalfExtent x |scale|
	// (the box component keeps an absolute scale; its offset is scaled by the actor, as the game's lift HalfExtent.Z x scale Z).
	ShowRangeBox(HalfExtent * GetActorScale3D().GetAbs(), FVector(0.f, 0.f, bPivotOnGround ? HalfExtent.Z : 0.f), GetMarkerColor());
	ShowArrow(true, FMath::Max(200.f, HalfExtent.X + 200.f));
}

#if WITH_EDITOR
void AHistoryArmySpawnMarker::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);
	// The game (loader) still checks Side on a field (each spawn needs a facing one of the other side): fill it in from facing.
	ULevel* Level = GetLevel();
	if (!IsFieldLevel(Level))
	{
		return;
	}
	TArray<const AHistoryArmySpawnMarker*> Spawns;
	for (const AActor* A : Level->Actors)
	{
		if (const AHistoryArmySpawnMarker* S = Cast<AHistoryArmySpawnMarker>(A))
		{
			if (IsValid(S)) Spawns.Add(S);
		}
	}
	TMap<const AHistoryArmySpawnMarker*, TPair<EHistoryBattleSide, int32>> Result;
	UHistoryMarkerRules::ComputeFieldSpawnSides(Spawns, Result);
	if (const TPair<EHistoryBattleSide, int32>* Mine = Result.Find(this))
	{
		Side = Mine->Key;
		Order = Mine->Value;
	}
}
#endif

void AHistoryArmySpawnMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	const FRotator R = GetActorRotation();
	if (FMath::Abs(R.Pitch) > 5.f || FMath::Abs(R.Roll) > 5.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-SPAWN-TILT"), TEXT("The spawn marker is tilted. Turn only its facing (Yaw); the game uses only the horizontal facing."), this);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Defence areas
// ---------------------------------------------------------------------------------------------------------------------

void AHistoryDefenceAreaMarker::UpdateMarkerVisuals()
{
	// Addendum 37 I-20: scaled by the marker's scale, as the game's base area (see AHistoryArmySpawnMarker::UpdateMarkerVisuals).
	ShowRangeBox(HalfExtent * GetActorScale3D().GetAbs(), FVector(0.f, 0.f, bPivotOnGround ? HalfExtent.Z : 0.f), GetMarkerColor());
	ShowArrow(false);
}

void AHistoryDefenceAreaMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	const FRotator R = GetActorRotation();
	if (FMath::Abs(R.Pitch) > 5.f || FMath::Abs(R.Roll) > 5.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-AREA-TILT"), TEXT("The defence area is tilted. Set Roll and Pitch of its Rotation back to 0 and turn only its facing (Yaw)."), this);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Gate
// ---------------------------------------------------------------------------------------------------------------------

AHistoryGateMarker::AHistoryGateMarker()
{
	for (int32 i = 0; i < HistoryMarkerConstants::GateDefaultAttackPoints; ++i)
	{
		const float Y = (i - (HistoryMarkerConstants::GateDefaultAttackPoints - 1) * 0.5f) * HistoryMarkerConstants::GateAttackPointSpacing;
		AttackPoints.Add(FVector(0.f, Y, 0.f)); // 12/10: as the base gate (ChildAttackPoint1-5: on the gate's face, -200..+200 along it)
	}

#if WITH_EDITORONLY_DATA
	VisualPreview = CreateEditorOnlyDefaultSubobject<UStaticMeshComponent>(TEXT("VisualPreview"));
	if (VisualPreview)
	{
		VisualPreview->SetupAttachment(Root);
		VisualPreview->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		VisualPreview->SetCanEverAffectNavigation(false);
		VisualPreview->SetHiddenInGame(true);
		VisualPreview->SetMobility(EComponentMobility::Static);
	}
#endif
}

FString AHistoryGateMarker::GetMarkerLabel() const
{
	return GetMarkerMenuName(GetClass()) + (GateKind == EHistoryGateKind::CityGate ? TEXT("\nCity Gate") : TEXT("\nResistance Base"));
}

FLinearColor AHistoryGateMarker::GetMarkerColor() const
{
	return GateKind == EHistoryGateKind::CityGate ? FLinearColor(1.f, 0.15f, 0.1f) : FLinearColor(1.f, 0.35f, 0.25f);
}

FBox AHistoryGateMarker::ComputeGateDamageBox(const TArray<FVector>& Points, const FVector& BaseCenter, const FVector& BaseHalf, float Margin)
{
	float MinX = BaseCenter.X - BaseHalf.X, MaxX = BaseCenter.X + BaseHalf.X, HalfW = BaseHalf.Y;
	for (const FVector& P : Points)
	{
		MinX = FMath::Min(MinX, P.X - Margin);
		MaxX = FMath::Max(MaxX, P.X + Margin);
		HalfW = FMath::Max(HalfW, FMath::Abs(P.Y - BaseCenter.Y) + Margin);
	}
	const FVector C(0.5f * (MinX + MaxX), BaseCenter.Y, BaseCenter.Z);
	const FVector H(0.5f * (MaxX - MinX), HalfW, BaseHalf.Z);
	return FBox(C - H, C + H);
}

FBox AHistoryGateMarker::GetGateDamageBox() const
{
	// 12/10 (owner: "as in the real game"): the loader no longer stretches the box to the attack points; the game uses the base
	// gate's own thin box, drawn and checked as that. Addendum 36: it stands on the marker's origin (centre Z = its half height
	// 363.53: bottom = the floor). Put the origin on the gate passage floor.
	return ComputeGateDamageBox({}, FVector(0.f, 0.f, HistoryMarkerConstants::GateDamageBaseHalf.Z), HistoryMarkerConstants::GateDamageBaseHalf, 0.f);
}

void AHistoryGateMarker::UpdateMarkerVisuals()
{
	// Frame of the damage box the game will use, editor only like every marker visual. 12/10 (second step): the game gives the
	// gate / resistance base actor the marker's scale, and its damage box, AttackPoints and SightTarget scale with it (they are
	// children of the base actor). So everything here is drawn through the full actor transform, scale included, like the
	// MakeEditWidget diamonds and the RangeBox (a child component).
	const FBox Dmg = GetGateDamageBox();
	ShowRangeBox(Dmg.GetExtent(), Dmg.GetCenter(), GetMarkerColor());
	ShowArrow(true, 300.f);

	TArray<FHistoryMarkerLine> L;
	const FTransform T = GetActorTransform();
	// Translucent red block = the gate the game spawns here (its damage box, which follows the attack points).
	const FLinearColor Fill = GetMarkerColor();
	const FVector S = T.GetScale3D().GetAbs();
	SetEditorBoxes({ { FTransform(T.GetRotation(), T.TransformPosition(Dmg.GetCenter())), Dmg.GetExtent() * S, FLinearColor(Fill.R, Fill.G, Fill.B, 0.35f) } });
	// "Gate front (+X)": a long green arrow from the gate out toward the attackers (its length is not scaled).
	AddArrow(L, T.TransformPositionNoScale(FVector(Dmg.Min.X * S.X - 150.f, 0.f, 30.f)), T.TransformPositionNoScale(FVector(Dmg.Max.X * S.X + 400.f, 0.f, 30.f)), FLinearColor(0.1f, 1.f, 0.2f), 6.f);
	for (const FVector& P : AttackPoints)
	{
		AddCross(L, T.TransformPosition(P), 40.f, FLinearColor(1.f, 0.25f, 0.15f));
	}
	if (VisualMesh.IsNull())
	{
		// Empty look = the base game's portcullis: its outline (light grey), scaled with the marker like the game does.
		const FVector LC = HistoryMarkerConstants::GateBaseLookCenter, LH = HistoryMarkerConstants::GateBaseLookHalf;
		FVector V[8];
		for (int32 i = 0; i < 8; ++i)
		{
			V[i] = T.TransformPosition(LC + FVector((i & 1) ? LH.X : -LH.X, (i & 2) ? LH.Y : -LH.Y, (i & 4) ? LH.Z : -LH.Z));
		}
		static const int32 E[12][2] = { {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7} };
		for (const auto& Ed : E)
		{
			L.Add({ V[Ed[0]], V[Ed[1]], FLinearColor(0.85f, 0.85f, 0.85f), 2.f });
		}
	}
	const FVector Sight = T.TransformPosition(SightTarget);
	AddCross(L, Sight, 60.f, FLinearColor(1.f, 1.f, 0.f));
	L.Add({ GetActorLocation(), Sight, FLinearColor(1.f, 1.f, 0.f), 2.f });
	SetEditorLines(L);

#if WITH_EDITORONLY_DATA
	if (VisualPreview)
	{
		UStaticMesh* Mesh = VisualMesh.IsNull() ? nullptr : VisualMesh.LoadSynchronous();
		VisualPreview->SetStaticMesh(Mesh);
		VisualPreview->SetRelativeTransform(VisualMeshTransform);
		VisualPreview->SetVisibility(Mesh != nullptr);
	}
#endif
}

void AHistoryGateMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	if (AttackPoints.Num() == 0)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-NOATTACK"), TEXT("There are no attack points (AttackPoints). Soldiers would run to the world origin. Add at least 1 in Attack Points (Details panel) and drag its diamond to where attackers gather."), this);
	}
	if (AttackPoints.Num() > HistoryMarkerConstants::GateMaxAttackPoints)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-MANYATTACK"), FString::Printf(TEXT("Too many attack points (%d). Use at most %d: remove the extra entries from Attack Points (Details panel)."), AttackPoints.Num(), HistoryMarkerConstants::GateMaxAttackPoints), this);
	}
	if (SightTarget.IsNearlyZero())
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-NOSIGHT"), TEXT("SightTarget (the point the AI looks at) is (0,0,0), the marker's own position, so soldiers cannot aim at the gate. Put it in front of the gate and high (e.g. 100,0,600)."), this);
	}
	else if (GetGateDamageBox().IsInside(SightTarget))
	{
		// The box and SightTarget scale together with the marker, so this holds at any (positive) scale.
		// 12/10: the damage box blocks Visibility, so a target inside it is never seen and soldiers never attack the gate.
		// Judged on the base gate's own (thin) box: the loader is going back to the base box (owner: "as in the real game").
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-SIGHT-INSIDE"), TEXT("The gate's SightTarget is inside the gate's collision box (red). Soldiers cannot see the gate and will not attack it. Move SightTarget in front of the box's front face (+X, the green arrow's side) and high, like the base gate: 100 cm in front of the gate, 600 cm high."), this);
	}
	// 12/10: soldiers hit the gate with a 100 cm sword sphere from their attack point; the base points stand on the gate's face.
	// In the game the box and the points scale with the marker; the sword reach (100 cm) does not.
	const FVector Scale = GetActorScale3D().GetAbs();
	for (const FVector& P : AttackPoints)
	{
		const FVector& H = HistoryMarkerConstants::GateDamageBaseHalf;
		if (FMath::Abs(P.X * Scale.X) > H.X * Scale.X + 100.f || FMath::Abs(P.Y) > H.Y)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-ATTACKPOINT-FAR"), TEXT("An attack point of the city gate is too far from the gate. Soldiers there cannot hit the gate. Put every attack point within 1 m of the gate's front face and within 2.8 m to either side of its centre (the base gate's points stand on the gate's face, -2 m to +2 m along it)."), this);
			break;
		}
	}
	for (const FVector& P : AttackPoints)
	{
		if (P.X < 0.f)
		{
			Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-GATE-ATTACKBEHIND"), TEXT("An attack point is behind the gate (on the defenders' side). The green arrow points from the gate toward the attackers; put the attack points on the arrow's side of the gate."), this);
			break;
		}
	}
#if WITH_EDITOR
	// The base gate's wall runs along the marker's Y. A replaced look that is longer along X is probably turned by 90 degrees.
	if (!VisualMesh.IsNull())
	{
		if (const UStaticMesh* Mesh = VisualMesh.LoadSynchronous())
		{
			const FBox B = Mesh->GetBoundingBox().TransformBy(VisualMeshTransform);
			const FVector Size = B.GetSize();
			if (Size.X > Size.Y * 1.05f)
			{
				Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-GATE-MESHROT"), FString::Printf(TEXT("The gate mesh may be turned by 90 degrees (%.0f cm along the marker's X is longer than %.0f cm along Y). The look and where soldiers attack would not match. Lay the gate's wall along the marker's Y (at right angles to the green arrow)."), Size.X, Size.Y), this);
			}
		}
	}
#endif
	const FRotator R = GetActorRotation();
	if (FMath::Abs(R.Pitch) > 1.f || FMath::Abs(R.Roll) > 1.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-TILT"), TEXT("The gate is tilted. A gate can only be turned by its facing (Yaw): set Roll and Pitch of its Rotation back to 0."), this);
	}
	// 12/10 (second step): the game now scales the gate / resistance base with the marker (the base game places resistance bases
	// at 0.64 in towns, 0.25 in villages). Only a zero or mirrored scale is refused.
	const FVector Sc = GetActorScale3D();
	if (Sc.X < 0.05f || Sc.Y < 0.05f || Sc.Z < 0.05f)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-SCALE"), TEXT("The gate's scale is zero, negative (mirrored) or too small (under 0.05). The game scales the gate, its collision box, attack points and SightTarget with the marker: use positive values (the base game uses 0.64 for town resistance bases, 0.25 for village ones)."), this);
	}
	const FString MeshPath = VisualMesh.ToSoftObjectPath().ToString();
	if (MeshPath.StartsWith(TEXT("/Game/")) || MeshPath.StartsWith(TEXT("/Engine/")))
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-GATE-MESHPATH"), FString::Printf(TEXT("The look mesh %s is outside the MOD. Pick a mesh in your MOD's folder, or leave it empty (empty = the base game's gate look)."), *MeshPath), this);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Archer point
// ---------------------------------------------------------------------------------------------------------------------

void AHistoryArcherPointMarker::UpdateMarkerVisuals()
{
	// Addendum 36 H: pivot on the ground = the box stands on it; before, the base box hung below the pivot.
	// Addendum 37 I-20: the game spawns the base archer spot with the marker's whole transform, scale included.
	ShowRangeBox(HistoryMarkerConstants::ArcherBoxSize * 0.5f * GetActorScale3D().GetAbs(), bPivotOnGround ? -HistoryMarkerConstants::ArcherBoxOffset : HistoryMarkerConstants::ArcherBoxOffset, GetMarkerColor());
	ShowArrow(true, 150.f);
}

// ---------------------------------------------------------------------------------------------------------------------
// Duel
// ---------------------------------------------------------------------------------------------------------------------

FTransform AHistoryDuelMarker::GetPointTransform(int32 Index) const
{
	const FTransform T = GetActorTransform();
	const FVector A = T.TransformPositionNoScale(PointA);
	const FVector B = T.TransformPositionNoScale(PointB);
	const FVector Self = Index == 0 ? A : B;
	const FVector Other = Index == 0 ? B : A;
	const FRotator Facing = (Other - Self).GetSafeNormal2D().Rotation();
	return FTransform(FRotator(0.f, Facing.Yaw, 0.f), Self);
}

void AHistoryDuelMarker::UpdateMarkerVisuals()
{
	HideRangeBox();
	ShowArrow(false);
	TArray<FHistoryMarkerLine> L;
	const FVector A = GetPointTransform(0).GetLocation();
	const FVector B = GetPointTransform(1).GetLocation();
	AddCross(L, A, 60.f, FLinearColor(1.f, 0.3f, 0.2f));
	AddCross(L, B, 60.f, FLinearColor(0.2f, 0.5f, 1.f));
	const FVector Mid = (A + B) * 0.5f;
	AddArrow(L, A, FMath::Lerp(A, Mid, 0.8f), FLinearColor(1.f, 0.3f, 0.2f));
	AddArrow(L, B, FMath::Lerp(B, Mid, 0.8f), FLinearColor(0.2f, 0.5f, 1.f));
	SetEditorLines(L);
}

void AHistoryDuelMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	const float Dist = FVector::Dist2D(PointA, PointB);
	if (Dist < 200.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-DUEL-CLOSE"), FString::Printf(TEXT("Duel positions A and B are too close (%.0f cm). Keep them at least 2 m apart."), Dist), this);
	}
	else if (Dist > 3000.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-DUEL-FAR"), FString::Printf(TEXT("Duel positions A and B are far apart (%.0f cm). The base game uses about 8 m; drag the diamonds A and B closer."), Dist), this);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// KillZ
// ---------------------------------------------------------------------------------------------------------------------

void AHistoryKillZMarker::UpdateMarkerVisuals()
{
	ShowRangeBox(FVector(HalfSize.X, HalfSize.Y, 5.f), FVector::ZeroVector, GetMarkerColor());
	ShowArrow(false);
}

// ---------------------------------------------------------------------------------------------------------------------
// Battle bounds
// ---------------------------------------------------------------------------------------------------------------------

FString AHistoryBattleBoundsMarker::GetMarkerLabel() const
{
	switch (BattlefieldType)
	{
	case EHistoryBattlefieldType::Spot: return GetMarkerMenuName(GetClass()) + TEXT("\nTown / Castle");
	case EHistoryBattlefieldType::Village: return GetMarkerMenuName(GetClass()) + TEXT("\nVillage");
	default: return GetMarkerMenuName(GetClass()) + TEXT("\nField");
	}
}

bool AHistoryBattleBoundsMarker::ContainsPoint(const FVector& WorldPoint) const
{
	const FVector Local = FTransform(FRotator(0.f, GetActorRotation().Yaw, 0.f), GetActorLocation()).InverseTransformPositionNoScale(WorldPoint);
	return FMath::Abs(Local.X) <= HalfExtent.X && FMath::Abs(Local.Y) <= HalfExtent.Y && FMath::Abs(Local.Z) <= HalfExtent.Z;
}

void AHistoryBattleBoundsMarker::UpdateMarkerVisuals()
{
	ShowRangeBox(HalfExtent, FVector::ZeroVector, GetMarkerColor());
	ShowArrow(false);
#if WITH_EDITOR
	// Spawn markers look different on a field (one kind): follow BattlefieldType changes.
	if (GIsEditor && !IsTemplate())
	{
		RefreshMarkersInLevel(GetLevel(), AHistoryArmySpawnMarker::StaticClass());
	}
#endif
}

void AHistoryBattleBoundsMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	const FRotator R = GetActorRotation();
	if (FMath::Abs(R.Pitch) > 0.1f || FMath::Abs(R.Roll) > 0.1f)
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-BOUNDS-TILT"), TEXT("The battle bounds are tilted. Set Roll and Pitch of its Rotation back to 0 and turn only the facing (Yaw)."), this);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// World markers
// ---------------------------------------------------------------------------------------------------------------------

bool AHistoryWorldBoundsMarker::ContainsPoint(const FVector& WorldPoint) const
{
	const FVector H = GetBoundsHalfExtent();
	const FVector Local = FTransform(FRotator(0.f, GetActorRotation().Yaw, 0.f), GetActorLocation()).InverseTransformPositionNoScale(WorldPoint);
	return FMath::Abs(Local.X) <= H.X && FMath::Abs(Local.Y) <= H.Y && FMath::Abs(Local.Z) <= H.Z;
}

void AHistoryWorldBoundsMarker::PostLoad()
{
	Super::PostLoad();
	// Levels saved before 12/8 have an X/Y/Z HalfExtent (only the parts that differed from the old default (1000 m, 1000 m,
	// 200 m) were saved; the rest load as 0 and keep the new defaults, which are the same values). Square: the larger of X, Y.
	if (HalfExtent.X > 0.0 || HalfExtent.Y > 0.0)
	{
		MapHalfSize = static_cast<float>(FMath::Max(FMath::Abs(HalfExtent.X), FMath::Abs(HalfExtent.Y)));
	}
	if (HalfExtent.Z > 0.0)
	{
		HalfHeight = static_cast<float>(FMath::Abs(HalfExtent.Z));
	}
	HalfExtent = FVector::ZeroVector;
}

void AHistoryWorldBoundsMarker::UpdateMarkerVisuals()
{
	ShowRangeBox(GetBoundsHalfExtent(), FVector::ZeroVector, GetMarkerColor());
	ShowArrow(false);
}

void AHistoryWorldBoundsMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	if (MapHalfSize < 10000.f)
	{
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-WORLDBOUNDS-SMALL"), FString::Printf(TEXT("The world map area is very small (%.0f m square). The game's continent is about 4 km across. Make Map Half Size (cm) of the History World Bounds Marker larger so the square covers all spots."), MapHalfSize * 0.02f), this);
	}
	// 34c: the bounds are a square, so a yaw in steps of 90 degrees (within 0.1) gives the same area as no rotation. The kit
	// treats it as the axis-aligned square (World.json unchanged); the map image's top is always the world's +X.
	const FRotator R = GetActorRotation();
	const float YawStep = FMath::Fmod(FMath::Abs(R.Yaw), 90.f);
	const bool bYaw90 = YawStep <= 0.1f || YawStep >= 89.9f;
	if (!bYaw90 || !FMath::IsNearlyZero(R.Pitch, 0.1f) || !FMath::IsNearlyZero(R.Roll, 0.1f))
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-WORLDBOUNDS-ROT"), FString::Printf(TEXT("The world map bounds can be turned only in steps of 90 degrees (yaw), with pitch and roll 0 (now yaw %.1f, pitch %.1f, roll %.1f). The top of the map image is always the world's +X direction."), R.Yaw, R.Pitch, R.Roll), this);
	}
	else if (!FMath::IsNearlyZero(R.Yaw, 0.1f))
	{
		Out.Emplace(EHistoryIssueSeverity::Info, TEXT("MK-WORLDBOUNDS-ROT90"), FString::Printf(TEXT("The world map bounds marker is turned by %.0f degrees. The area is used as the same square as with no rotation; the top of the map image is always the world's +X direction, whatever way the marker faces."), R.Yaw), this);
	}
}

FString AHistorySpotMarker::GetMarkerLabel() const
{
	// The type word. Spot IDs are often Japanese and the text render font has no CJK glyphs: the kit's editor module draws
	// the SpotID and this word above the box with the editor UI font (the world-space label is hidden for spots).
#if WITH_EDITORONLY_DATA
	switch (SpotType)
	{
	case EHistorySpotType::City: return TEXT("TOWN");
	case EHistorySpotType::Fort: return TEXT("CASTLE");
	case EHistorySpotType::Village: return TEXT("VILLAGE");
	default: break;
	}
#endif
	return TEXT("SPOT");
}

FLinearColor AHistorySpotMarker::GetMarkerColor() const
{
#if WITH_EDITORONLY_DATA
	switch (SpotType)
	{
	case EHistorySpotType::City: return FLinearColor(0.15f, 0.5f, 1.f);
	case EHistorySpotType::Fort: return FLinearColor(0.95f, 0.15f, 0.15f);
	case EHistorySpotType::Village: return FLinearColor(0.25f, 0.85f, 0.25f);
	default: break;
	}
#endif
	return FLinearColor(0.75f, 0.75f, 0.75f);
}

AHistorySpotMarker::AHistorySpotMarker()
{
#if WITH_EDITORONLY_DATA
	SpotNav = CreateEditorOnlyDefaultSubobject<UHistorySpotNavComponent>(TEXT("SpotNav"));
#endif
}

EHistorySpotType AHistorySpotMarker::GetLayoutType() const
{
#if WITH_EDITORONLY_DATA
	return SpotType;
#else
	return EHistorySpotType::NotSet;
#endif
}

const FHistorySpotLayout& AHistorySpotMarker::GetLayout() const
{
	return FHistorySpotLayout::Get(GetLayoutType());
}

FTransform AHistorySpotMarker::GetLayoutTransform() const
{
	return FTransform(FRotator(0.f, GetActorRotation().Yaw, 0.f), GetActorLocation());
}

bool AHistorySpotMarker::IsInsideBuildingBox2D(const FVector& WorldPoint) const
{
	return GetLayout().Inner.ContainsLocal2D(GetLayoutTransform().InverseTransformPositionNoScale(WorldPoint));
}

#if WITH_EDITOR
void AHistorySpotMarker::RefreshSpotNav()
{
	if (SpotNav && GetWorld() && !GetWorld()->IsGameWorld())
	{
		SpotNav->RefreshSpotNav();
	}
}
#endif

namespace
{
	/** Edges of a layout box (in the marker's frame) as world lines: the footprint at Z0 and Z1 and the 4 uprights. */
	void AddBoxEdges(TArray<FHistoryMarkerLine>& Out, const FHistorySpotBox& Box, const FTransform& T, float Z0, float Z1, const FLinearColor& Color, float Thickness)
	{
		FVector2D C[4];
		Box.GetLocalCorners2D(C);
		for (int32 i = 0; i < 4; ++i)
		{
			const FVector2D& A = C[i];
			const FVector2D& B = C[(i + 1) % 4];
			Out.Add({ T.TransformPositionNoScale(FVector(A.X, A.Y, Z0)), T.TransformPositionNoScale(FVector(B.X, B.Y, Z0)), Color, Thickness });
			if (Z1 != Z0)
			{
				Out.Add({ T.TransformPositionNoScale(FVector(A.X, A.Y, Z1)), T.TransformPositionNoScale(FVector(B.X, B.Y, Z1)), Color, Thickness });
				Out.Add({ T.TransformPositionNoScale(FVector(A.X, A.Y, Z0)), T.TransformPositionNoScale(FVector(A.X, A.Y, Z1)), Color, Thickness });
			}
		}
	}
}

void AHistorySpotMarker::UpdateMarkerVisuals()
{
	const FLinearColor C = GetMarkerColor();
	HideRangeBox();
	ShowArrow(true, 300.f);
#if WITH_EDITORONLY_DATA
	if (Label)
	{
		// The editor module draws "SpotID / TYPE" above the box facing the camera (CJK capable). The world-space text render
		// was one-sided (read mirrored from behind), so it is hidden for spots.
		Label->SetVisibility(false);
	}
#endif
	// Addendum 32: the base game's layout instead of one 24 x 24 x 8 m box. The marker is the entrance; the buildings stand in
	// the inner box on its +X side, the gate is the inner box's -X face, armies come out at the spawn point facing -X, and the
	// green frame is the plain ground (NavArea_Default) around the spot. The same boxes are baked into the navmesh (SpotNav).
	const FHistorySpotLayout& Lay = GetLayout();
	const FTransform T = GetLayoutTransform();
	const FHistorySpotBox& In = Lay.Inner;
	TArray<FHistoryMarkerSolidBox> Boxes;
	Boxes.Add({ FTransform(T.GetRotation() * FQuat(FVector::UpVector, FMath::DegreesToRadians(In.Yaw)), T.TransformPositionNoScale(In.Center)), In.HalfExtent, FLinearColor(C.R, C.G, C.B, 0.3f) });
	// Gate side: a thin plate on the inner box's -X face.
	const FVector GateCenter(In.Center.X - In.HalfExtent.X, In.Center.Y, In.Center.Z);
	Boxes.Add({ FTransform(T.GetRotation(), T.TransformPositionNoScale(GateCenter)), FVector(8.f, In.HalfExtent.Y, In.HalfExtent.Z), FLinearColor(1.f, 0.55f, 0.f, 0.6f) });
	SetEditorBoxes(Boxes);
	TArray<FHistoryMarkerLine> L;
	// Outer area: a green frame on the ground (and at its top).
	const FLinearColor Green(0.1f, 0.9f, 0.2f, 1.f);
	AddBoxEdges(L, Lay.Outer, T, 5.f, Lay.Outer.Center.Z + Lay.Outer.HalfExtent.Z, Green, 6.f);
	// The building holes (a castle has several): their footprint on the ground, in the type's colour.
	for (const FHistorySpotBox& H : Lay.Holes)
	{
		AddBoxEdges(L, H, T, 10.f, 10.f, FLinearColor(C.R * 0.6f, C.G * 0.6f, C.B * 0.6f, 1.f), 5.f);
	}
	// Spawn point: a cross and an arrow facing -X.
	const FVector SP = T.TransformPositionNoScale(FHistorySpotLayout::GetSpawnPoint());
	const FLinearColor White(1.f, 1.f, 1.f, 1.f);
	AddCross(L, SP, 60.f, White, 4.f);
	AddArrow(L, SP, T.TransformPositionNoScale(FHistorySpotLayout::GetSpawnPoint() - FVector(250.f, 0.f, 0.f)), White, 6.f);
	const FVector Up(0.f, 0.f, 200.f);
	for (const AHistorySpotMarker* Other : ConnectedSpots)
	{
		if (!IsValid(Other) || Other == this)
		{
			continue;
		}
		const bool bTwoWay = Other->ConnectedSpots.Contains(this);
		// Two-way connections are drawn by both ends (same line twice is fine); one-way ones in red with an arrow.
		if (bTwoWay)
		{
			L.Add({ GetActorLocation() + Up, Other->GetActorLocation() + Up, FLinearColor(1.f, 0.85f, 0.2f), 8.f });
		}
		else
		{
			AddArrow(L, GetActorLocation() + Up, Other->GetActorLocation() + Up, FLinearColor(1.f, 0.f, 0.f), 10.f);
		}
	}
	SetEditorLines(L);
#if WITH_EDITOR
	// Addendum 36: the outliner name follows the spot ID as SpotMarker_<ID> (History taken off the class name).
	if (!SpotID.IsNone() && GetActorLabel() != TEXT("SpotMarker_") + SpotID.ToString())
	{
		SetActorLabel(TEXT("SpotMarker_") + SpotID.ToString());
	}
#endif
}

#if WITH_EDITOR
void AHistorySpotMarker::RefreshAllSpots(UWorld* World, const AHistorySpotMarker* Except)
{
	if (!World)
	{
		return;
	}
	for (TActorIterator<AHistorySpotMarker> It(World); It; ++It)
	{
		if (*It != Except && IsValid(*It))
		{
			It->RefreshVisuals();
		}
	}
}

void AHistorySpotMarker::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	// Lines of the other end change too (one-way <-> two-way).
	RefreshAllSpots(GetWorld(), this);
	// The spot type changes the navmesh areas.
	RefreshSpotNav();
}

void AHistorySpotMarker::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	// The lines other spots draw toward this one must follow it.
	RefreshAllSpots(GetWorld(), this);
	if (bFinished)
	{
		RefreshSpotNav(); // rebuilding the navmesh on every mouse move would be slow
	}
}

void AHistorySpotMarker::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshAllSpots(GetWorld());
	RefreshSpotNav();
}

void AHistorySpotMarker::Destroyed()
{
	Super::Destroyed();
	// Lines toward a deleted spot disappear (connections to it stay listed as empty and the check reports them).
	if (UWorld* World = GetWorld())
	{
		if (!World->IsGameWorld())
		{
			RefreshAllSpots(World, this);
		}
	}
}
#endif

void AHistorySpotMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	if (SpotID.IsNone())
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-SPOT-NOID"), TEXT("The spot ID (SpotID) is empty. Enter the row name used in the DT_SpotList JSON."), this);
	}
#if WITH_EDITORONLY_DATA
	if (SpotType == EHistorySpotType::NotSet)
	{
		Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-SPOT-NOTYPE"), TEXT("The spot type (SpotType: Town / Castle / Village) is not set. The export keeps the SpotType written in DT_SpotList.json. To set it here, choose Spot Type in the Details panel."), this);
	}
#endif
	TSet<const AHistorySpotMarker*> Seen;
	for (const AHistorySpotMarker* Other : ConnectedSpots)
	{
		if (!Other)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-SPOT-NULLLINK"), TEXT("ConnectedSpots has an empty entry. Pick a spot or remove the entry."), this);
			continue;
		}
		if (Other == this)
		{
			Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-SPOT-SELFLINK"), TEXT("The spot is connected to itself. Remove itself from Connected Spots (Details panel)."), this);
			continue;
		}
		if (Seen.Contains(Other))
		{
			Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("MK-SPOT-DUPLINK"), FString::Printf(TEXT("The connection to spot %s is listed twice in Connected Spots. Remove one of the two entries."), *Other->SpotID.ToString()), this);
		}
		Seen.Add(Other);
	}
}

FString AHistoryWorldFeatureMarker::GetMarkerLabel() const
{
	return FString::Printf(TEXT("%s\n%s"), *GetMarkerMenuName(GetClass()), *FeatureType.ToString());
}

void AHistoryWorldFeatureMarker::CollectOwnIssues(TArray<FHistoryMarkerIssue>& Out) const
{
	if (FeatureType.IsNone() || FeatureID.IsNone())
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("MK-FEATURE-NOID"), TEXT("The feature marker has no type or ID. Enter Feature Type and Feature ID in the Details panel."), this);
	}
}
