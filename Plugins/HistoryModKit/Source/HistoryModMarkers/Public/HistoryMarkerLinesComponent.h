// LAYOUT RULE (addendum 37 E, 12/10): MODs are cooked unversioned, and the game reads each class's UPROPERTYs by their order.
// Add a new UPROPERTY only at the END of the most-derived (leaf) class. Never insert one in the middle, never remove or
// rename one, never change their order or type, never add one to a base class: every MOD cooked before would read wrong
// values or crash. (Changing only the specifiers or meta, for example hiding one from the Details panel, is safe.)
// Editor-only helper that draws marker lines (spot connections, duel pair, gate attack points) and translucent boxes
// (spot, gate) in the level viewport. Created with CreateEditorOnlyDefaultSubobject, so it never reaches a cooked level.
#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "HistoryMarkerLinesComponent.generated.h"

USTRUCT()
struct FHistoryMarkerLine
{
	GENERATED_BODY()

	UPROPERTY() FVector Start = FVector::ZeroVector; // world space
	UPROPERTY() FVector End = FVector::ZeroVector;   // world space
	UPROPERTY() FLinearColor Color = FLinearColor::White;
	UPROPERTY() float Thickness = 4.f;
};

/** A translucent solid box (world space). */
USTRUCT()
struct FHistoryMarkerSolidBox
{
	GENERATED_BODY()

	UPROPERTY() FTransform Transform;                    // world space, no scale
	UPROPERTY() FVector HalfExtent = FVector(100.f);
	UPROPERTY() FLinearColor Color = FLinearColor(1.f, 1.f, 1.f, 0.3f);
};

UCLASS(ClassGroup = (History), hidecategories = (Object, LOD, Lighting, TextureStreaming, Activation, "Components|Activation", Collision, Physics))
class HISTORYMODMARKERS_API UHistoryMarkerLinesComponent : public UPrimitiveComponent
{
	GENERATED_BODY()
public:
	UHistoryMarkerLinesComponent();

	/** Replace all lines (world space) and redraw. */
	void SetLines(const TArray<FHistoryMarkerLine>& InLines);
	/** Replace all translucent boxes (world space) and redraw. */
	void SetBoxes(const TArray<FHistoryMarkerSolidBox>& InBoxes);

	const TArray<FHistoryMarkerLine>& GetLines() const { return Lines; }
	const TArray<FHistoryMarkerSolidBox>& GetBoxes() const { return Boxes; }

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	UPROPERTY(Transient) TArray<FHistoryMarkerLine> Lines;
	UPROPERTY(Transient) TArray<FHistoryMarkerSolidBox> Boxes;
};
