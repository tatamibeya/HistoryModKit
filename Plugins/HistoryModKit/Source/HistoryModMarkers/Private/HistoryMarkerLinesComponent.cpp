#include "HistoryMarkerLinesComponent.h"
#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"
#include "PrimitiveViewRelevance.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"
#include "Engine/Engine.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"

namespace
{
	class FHistoryMarkerLinesSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		FHistoryMarkerLinesSceneProxy(const UHistoryMarkerLinesComponent* Component)
			: FPrimitiveSceneProxy(Component)
			, Lines(Component->GetLines())
			, Boxes(Component->GetBoxes())
		{
			bWillEverBeLit = false;
			// The engine's translucent debug-shape material (what DrawDebugSolidBox uses), tinted per box with its alpha.
			// Engine content: referenced, never copied. (The joint-limit material used before drew nothing visible.)
			if (GEngine && GEngine->DebugMeshMaterial)
			{
				BoxMaterial = GEngine->DebugMeshMaterial;
			}
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (!(VisibilityMap & (1 << ViewIndex)))
				{
					continue;
				}
				FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
				for (const FHistoryMarkerLine& Line : Lines)
				{
					PDI->DrawLine(Line.Start, Line.End, Line.Color, SDPG_World, Line.Thickness, 0.f, true);
				}
				if (BoxMaterial)
				{
					for (const FHistoryMarkerSolidBox& Box : Boxes)
					{
						FColoredMaterialRenderProxy* Proxy = new FColoredMaterialRenderProxy(BoxMaterial->GetRenderProxy(), Box.Color, FName(TEXT("Color")));
						Collector.RegisterOneFrameMaterialProxy(Proxy);
						// Through the collector (DrawBox on the collector's PDI has no view and crashes in GetDynamicMeshElements).
						GetBoxMesh(Box.Transform.ToMatrixNoScale(), Box.HalfExtent, Proxy, SDPG_World, ViewIndex, Collector);
					}
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bDynamicRelevance = true;
			Result.bShadowRelevance = false;
			// Editor compositing drops translucent meshes: a proxy with solid boxes draws in the normal translucency pass.
			Result.bEditorPrimitiveRelevance = UseEditorCompositing(View) && Boxes.Num() == 0;
			Result.bSeparateTranslucency = Result.bNormalTranslucency = Boxes.Num() > 0;
			return Result;
		}

		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }
		uint32 GetAllocatedSize() const { return FPrimitiveSceneProxy::GetAllocatedSize() + Lines.GetAllocatedSize() + Boxes.GetAllocatedSize(); }

	private:
		TArray<FHistoryMarkerLine> Lines;
		TArray<FHistoryMarkerSolidBox> Boxes;
		const UMaterialInterface* BoxMaterial = nullptr;
	};
}

UHistoryMarkerLinesComponent::UHistoryMarkerLinesComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	CastShadow = false;
	bHiddenInGame = true;
	bIsEditorOnly = true;
	bUseEditorCompositing = true;
	SetCanEverAffectNavigation(false);
	// 12/10: not clickable, so the diamonds of SightTarget / AttackPoints (MakeEditWidget) inside the gate's red box can be
	// grabbed and dragged; the marker is still selected by its sprite and arrow.
	bSelectable = false;
}

void UHistoryMarkerLinesComponent::SetLines(const TArray<FHistoryMarkerLine>& InLines)
{
	Lines = InLines;
	UpdateBounds();
	MarkRenderStateDirty();
}

void UHistoryMarkerLinesComponent::SetBoxes(const TArray<FHistoryMarkerSolidBox>& InBoxes)
{
	Boxes = InBoxes;
	UpdateBounds();
	MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UHistoryMarkerLinesComponent::CreateSceneProxy()
{
	return Lines.Num() + Boxes.Num() > 0 ? new FHistoryMarkerLinesSceneProxy(this) : nullptr;
}

FBoxSphereBounds UHistoryMarkerLinesComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	// Lines and boxes are stored in world space, so the bounds ignore LocalToWorld.
	if (Lines.Num() + Boxes.Num() == 0)
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(1.f), 1.f);
	}
	FBox Box(ForceInit);
	for (const FHistoryMarkerLine& Line : Lines)
	{
		Box += Line.Start;
		Box += Line.End;
	}
	for (const FHistoryMarkerSolidBox& B : Boxes)
	{
		Box += FBox(-B.HalfExtent, B.HalfExtent).TransformBy(B.Transform);
	}
	return FBoxSphereBounds(Box.ExpandBy(10.f));
}
