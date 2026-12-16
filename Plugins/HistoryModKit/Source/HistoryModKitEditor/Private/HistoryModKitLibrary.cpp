#include "HistoryModKitLibrary.h"
#include "HistoryModKitTools.h"
#include "HistoryModKitSettings.h"
#include "Engine/SkeletalMesh.h"
#include "HistoryMarkerRules.h"
#include "HistoryModMarker.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Animation/Skeleton.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeSplinesComponent.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "HistoryRoadFromLandscape.h"
#include "HistoryRoadNavSpline.h"
#include "InstancedFoliageActor.h"
#include "InstancedFoliage.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "HistoryModKitWorkspace.h"
#include "HistoryModKitDialogs.h"
#include "HistoryModLookEditor.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Filters/SFilterSearchBox.h"
#include "MessageLogModule.h"
#include "LevelEditor.h"
#include "NavMesh/RecastNavMesh.h"
#include "SLevelViewport.h"
#include "HAL/IConsoleManager.h"
#include "HistoryMarkerLinesComponent.h"
#include "Editor.h"
#include "NavigationData.h"
#include "EngineUtils.h"
#include "Components/BoxComponent.h"
#include "UObject/Package.h"
#include "LevelEditorViewport.h"
#include "HistorySpotLookPreview.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"

namespace
{
	int32 ToMessages(const TArray<FHistoryMarkerIssue>& Issues, TArray<FString>& Messages)
	{
		for (const FHistoryMarkerIssue& I : Issues)
		{
			Messages.Add(I.ToString());
		}
		return FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Error);
	}
}

ULevel* UHistoryModKitLibrary::FindLevel(UWorld* World, const FString& LevelPackage)
{
	if (!World)
	{
		return nullptr;
	}
	for (ULevel* Level : World->GetLevels())
	{
		if (Level && Level->GetOutermost()->GetName() == LevelPackage)
		{
			return Level;
		}
	}
	return nullptr;
}

FString UHistoryModKitLibrary::CreateNewMod(const FString& ModName)
{
	FString Error;
	return FHistoryModKitTools::CreateNewMod(ModName, Error) ? FString() : Error;
}

FString UHistoryModKitLibrary::CreateNewModWithContents(const FString& ModName, int32 Contents, TArray<FString>& Created)
{
	FString Error;
	Created.Reset();
	const bool bOk = FHistoryModKitTools::CreateNewMod(ModName, (uint32)Contents, Error, &Created);
	return bOk && Error.IsEmpty() ? FString() : (Error.IsEmpty() ? TEXT("failed") : Error);
}

FString UHistoryModKitLibrary::AddContentToModWithAnswer(const FString& ModName, int32 Contents, int32 ExistingAnswer, TArray<FString>& Created)
{
	using E = FHistoryModKitTools::EExistingLevel;
	const E Answer = ExistingAnswer == 1 ? E::Overwrite : ExistingAnswer == 2 ? E::Skip : E::Numbered;
	FString Error;
	return FHistoryModKitTools::AddContentToMod(ModName, (uint32)Contents, Created, Error, [Answer](const FString&, const FString&) { return Answer; }) ? FString() : Error;
}

FString UHistoryModKitLibrary::AddContentToMod(const FString& ModName, int32 Contents, TArray<FString>& Created)
{
	FString Error;
	Created.Reset();
	return FHistoryModKitTools::AddContentToMod(ModName, (uint32)Contents, Created, Error) ? FString() : Error;
}

int32 UHistoryModKitLibrary::CheckModAssets(const FString& ModName, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::CheckModAssets(ModName, Issues);
	return ToMessages(Issues, Messages);
}

int32 UHistoryModKitLibrary::CheckLevel(UWorld* World, const FString& LevelPackage, bool bExport, const FString& SpotJsonPath, TArray<FString>& Messages)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	TArray<FHistoryMarkerIssue> Issues;
	if (!Level)
	{
		Messages.Add(FString::Printf(TEXT("ERROR LV-NOTLOADED Level %s is not loaded."), *LevelPackage));
		return 1;
	}
	// As Check This Level: the navmesh findings are about a finished navmesh (a build still running is finished first).
	for (TActorIterator<ANavigationData> It(World); It; ++It)
	{
		It->EnsureBuildCompletion();
	}
	TArray<AHistoryModMarker*> Markers;
	UHistoryMarkerRules::GatherMarkers(Level, Markers);
	const bool bWorld = Markers.ContainsByPredicate([](const AHistoryModMarker* M) { return M->GetMarkerKind() >= EHistoryMarkerKind::WorldStart; })
		&& !FHistoryModKitTools::FindBattleBounds(Level);
	if (bWorld)
	{
		if (bExport) FHistoryModKitTools::ExportWorld(World, Level, SpotJsonPath, Issues);
		else FHistoryModKitTools::CheckWorldLevel(World, Level, SpotJsonPath, Issues);
	}
	else
	{
		if (bExport) FHistoryModKitTools::ExportBattlefield(World, Level, Issues);
		else FHistoryModKitTools::CheckBattlefieldLevel(World, Level, Issues);
	}
	return ToMessages(Issues, Messages);
}

bool UHistoryModKitLibrary::FitNavBounds(UWorld* World, const FString& LevelPackage, FString& Message)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	if (!Level)
	{
		Message = FString::Printf(TEXT("Level %s is not loaded."), *LevelPackage);
		return false;
	}
	return FHistoryModKitTools::FitNavBoundsToMarker(Level, Message);
}

int32 UHistoryModKitLibrary::MakeConnectionsTwoWay(UWorld* World, const FString& LevelPackage)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	return Level ? FHistoryModKitTools::MakeConnectionsTwoWay(Level) : 0;
}

FString UHistoryModKitLibrary::MakeRoadNavFromLandscapeSplines(UWorld* World, const FString& LevelPackage, bool bOverwriteEdited, bool bDeleteGone, TArray<int32>& Counts)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	if (!Level)
	{
		return FString::Printf(TEXT("Level %s is not loaded."), *LevelPackage);
	}
	const HistoryRoadFromLandscape::FResult R = HistoryRoadFromLandscape::Run(Level,
		[bOverwriteEdited](const TArray<FString>&) { return bOverwriteEdited; },
		[bDeleteGone](const TArray<FString>&) { return bDeleteGone; });
	Counts = { R.Segments, R.Made, R.Remade, R.Unchanged, R.KeptEdited, R.Deleted, R.KeptOrphans, R.Unknown, R.Chains, R.Replaced };
	return R.Summary();
}

FString UHistoryModKitLibrary::MakeTestLandscapeSpline(UWorld* World, const FString& LevelPackage, const TArray<FVector>& Points, const TArray<float>& HalfWidths)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	if (!Level || Points.Num() < 2)
	{
		return FString();
	}
	const int32 Quads = 63, Size = Quads + 1;
	FActorSpawnParameters P;
	P.OverrideLevel = Level;
	ALandscape* L = World->SpawnActor<ALandscape>(Points[0] - FVector(Quads * 50.0, Quads * 50.0, 0.0), FRotator::ZeroRotator, P);
	if (!L)
	{
		return FString();
	}
	TMap<FGuid, TArray<uint16>> Heights;
	TArray<uint16> H;
	H.Init(32768, Size * Size);
	Heights.Add(FGuid(), H);
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> Layers;
	Layers.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());
	L->Import(FGuid::NewGuid(), 0, 0, Quads, Quads, 1, Quads, Heights, nullptr, Layers, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
	L->SetActorLabel(TEXT("KitTest LandscapeSpline"));
	// As the editor's spline tool: the splines component cancels the landscape's scale, so its space is world units.
	const FVector S = L->GetActorScale3D();
	L->CreateSplineComponent(FVector(1.0 / S.X, 1.0 / S.Y, 1.0 / S.Z));
	ULandscapeSplinesComponent* Comp = L->FindComponentByClass<ULandscapeSplinesComponent>();
	if (!Comp)
	{
		return FString();
	}
	Comp->Modify();
	const FTransform XForm = Comp->GetComponentTransform();
	TArray<ULandscapeSplineControlPoint*> CPs;
	for (int32 i = 0; i < Points.Num(); ++i)
	{
		ULandscapeSplineControlPoint* CP = NewObject<ULandscapeSplineControlPoint>(Comp, NAME_None, RF_Transactional);
		CP->Location = XForm.InverseTransformPosition(Points[i]);
		CP->Width = HalfWidths.IsValidIndex(i) ? HalfWidths[i] : 500.f;
		Comp->GetControlPoints().Add(CP);
		CPs.Add(CP);
	}
	for (int32 i = 0; i + 1 < CPs.Num(); ++i)
	{
		ULandscapeSplineSegment* Seg = NewObject<ULandscapeSplineSegment>(Comp, NAME_None, RF_Transactional);
		Seg->Connections[0].ControlPoint = CPs[i];
		Seg->Connections[1].ControlPoint = CPs[i + 1];
		const float Len = (float)FVector::Dist(Points[i], Points[i + 1]);
		Seg->Connections[0].TangentLen = Len;
		Seg->Connections[1].TangentLen = Len; // as the editor's spline tool: both positive, then AutoFlipTangents
		CPs[i]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 0));
		CPs[i + 1]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 1));
		Comp->GetSegments().Add(Seg);
	}
	for (ULandscapeSplineControlPoint* CP : CPs)
	{
		CP->AutoCalcRotation(true);
	}
	for (ULandscapeSplineSegment* Seg : Comp->GetSegments())
	{
		Seg->AutoFlipTangents();
	}
	for (ULandscapeSplineControlPoint* CP : CPs)
	{
		CP->UpdateSplinePoints();
	}
	Comp->MarkRenderStateDirty();
	return L->GetActorLabel();
}

bool UHistoryModKitLibrary::MoveTestLandscapeSplinePoint(UWorld* World, const FString& LandscapeLabel, int32 PointIndex, const FVector& Location)
{
	for (TActorIterator<ALandscape> It(World); It; ++It)
	{
		if (It->GetActorLabel() != LandscapeLabel) continue;
		ULandscapeSplinesComponent* Comp = It->FindComponentByClass<ULandscapeSplinesComponent>();
		if (!Comp || !Comp->GetControlPoints().IsValidIndex(PointIndex)) return false;
		ULandscapeSplineControlPoint* CP = Comp->GetControlPoints()[PointIndex];
		CP->Modify();
		CP->Location = Comp->GetComponentTransform().InverseTransformPosition(Location);
		CP->UpdateSplinePoints();
		return true;
	}
	return false;
}

bool UHistoryModKitLibrary::AddTestLandscapeSplineBranch(UWorld* World, const FString& LandscapeLabel, int32 FromPointIndex, const TArray<FVector>& Points, float HalfWidth)
{
	for (TActorIterator<ALandscape> It(World); It; ++It)
	{
		if (It->GetActorLabel() != LandscapeLabel) continue;
		ULandscapeSplinesComponent* Comp = It->FindComponentByClass<ULandscapeSplinesComponent>();
		if (!Comp || !Comp->GetControlPoints().IsValidIndex(FromPointIndex) || Points.Num() == 0) return false;
		Comp->Modify();
		const FTransform XForm = Comp->GetComponentTransform();
		TArray<ULandscapeSplineControlPoint*> CPs = { Comp->GetControlPoints()[FromPointIndex] };
		TArray<FVector> World3 = { XForm.TransformPosition(CPs[0]->Location) };
		for (const FVector& P : Points)
		{
			ULandscapeSplineControlPoint* CP = NewObject<ULandscapeSplineControlPoint>(Comp, NAME_None, RF_Transactional);
			CP->Location = XForm.InverseTransformPosition(P);
			CP->Width = HalfWidth;
			Comp->GetControlPoints().Add(CP);
			CPs.Add(CP);
			World3.Add(P);
		}
		for (int32 i = 0; i + 1 < CPs.Num(); ++i)
		{
			ULandscapeSplineSegment* Seg = NewObject<ULandscapeSplineSegment>(Comp, NAME_None, RF_Transactional);
			Seg->Connections[0].ControlPoint = CPs[i];
			Seg->Connections[1].ControlPoint = CPs[i + 1];
			const float Len = (float)FVector::Dist(World3[i], World3[i + 1]);
			Seg->Connections[0].TangentLen = Len;
			Seg->Connections[1].TangentLen = Len;
			CPs[i]->Modify();
			CPs[i]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 0));
			CPs[i + 1]->ConnectedSegments.Add(FLandscapeSplineConnection(Seg, 1));
			Comp->GetSegments().Add(Seg);
			Seg->AutoFlipTangents();
		}
		for (ULandscapeSplineControlPoint* CP : CPs) CP->UpdateSplinePoints();
		Comp->MarkRenderStateDirty();
		return true;
	}
	return false;
}

int32 UHistoryModKitLibrary::MakePerSegmentRoadsForTest(UWorld* World, const FString& LevelPackage)
{
	ULevel* Level = FindLevel(World, LevelPackage);
	return Level ? HistoryRoadFromLandscape::MakePerSegmentRoadsForTest(Level) : 0;
}

int32 UHistoryModKitLibrary::GetRoadFromLandscapeState(AActor* Road)
{
	return (int32)HistoryRoadFromLandscape::GetState(Cast<AHistoryRoadNavSpline>(Road));
}

TArray<FString> UHistoryModKitLibrary::SetSpotLooksOverwriteAnswerForTest(int32 Answer)
{
	static TFunction<bool(const TArray<FString>&)> Saved;
	static bool bHooked = false;
	static TArray<FString> Asked;
	TArray<FString> Result = MoveTemp(Asked);
	Asked.Reset();
	if (Answer < 0)
	{
		if (bHooked) FHistoryModKitTools::AskSpotLooksOverwrite = MoveTemp(Saved);
		bHooked = false;
		return Result;
	}
	if (!bHooked) Saved = FHistoryModKitTools::AskSpotLooksOverwrite;
	bHooked = true;
	const bool bYes = Answer > 0;
	FHistoryModKitTools::AskSpotLooksOverwrite = [bYes](const TArray<FString>& Ids) { Asked.Append(Ids); return bYes; };
	return Result;
}

FString UHistoryModKitLibrary::GetSpotLookPreviewState(AActor* Actor)
{
	AHistorySpotMarker* Marker = Cast<AHistorySpotMarker>(Actor);
	if (!Marker) return TEXT("ERROR not a spot marker");
	const FString Err = HistorySpotLookPreview::GetLookError(Marker);
	if (!Err.IsEmpty()) return TEXT("ERROR ") + Err;
	TInlineComponentArray<UStaticMeshComponent*> Comps(Marker);
	for (UStaticMeshComponent* C : Comps)
	{
		if (C->GetFName() != TEXT("LookPreview") || !C->GetStaticMesh()) continue;
		const UStaticMesh* SM = C->GetStaticMesh();
		const int32 Tris = SM->GetRenderData() && SM->GetRenderData()->LODResources.Num() ? SM->GetRenderData()->LODResources[0].GetNumTriangles() : -1;
		return FString::Printf(TEXT("MESH %s %d %s %d %d %d"), *SM->GetName(), Tris, *UEnum::GetValueAsString(C->GetCollisionEnabled()),
			C->CanEverAffectNavigation() ? 1 : 0, C->HasAnyFlags(RF_Transient) ? 1 : 0, C->IsEditorOnly() ? 1 : 0);
	}
	return TEXT("NONE");
}

FString UHistoryModKitLibrary::WriteManifest(const FString& ModOutputDir, const FString& ModName)
{
	FString Error;
	return FHistoryModKitTools::WriteManifest(ModOutputDir, ModName, Error) ? FString() : Error;
}

int32 UHistoryModKitLibrary::CheckPackage(const FString& ModOutputDir, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::CheckPackage(ModOutputDir, Issues);
	return ToMessages(Issues, Messages);
}

bool UHistoryModKitLibrary::CheckBonesAgainstMannequin(const TArray<FString>& BoneNames, const TArray<FString>& ParentNames, FString& Why)
{
	TArray<FName> Names, Parents;
	for (int32 i = 0; i < BoneNames.Num(); ++i)
	{
		Names.Add(FName(*BoneNames[i]));
		Parents.Add(ParentNames.IsValidIndex(i) ? FName(*ParentNames[i]) : NAME_None);
	}
	return FHistoryModKitTools::CheckBonesAgainstMannequin(Names, Parents, Why);
}

bool UHistoryModKitLibrary::CheckSkeletonAgainstMannequin(const FString& SkeletonPath, FString& Why)
{
	const USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath);
	if (!Skeleton)
	{
		Why = FString::Printf(TEXT("Cannot read skeleton %s"), *SkeletonPath);
		return false;
	}
	return FHistoryModKitTools::CheckSkeletonAgainstMannequin(Skeleton, Why);
}

bool UHistoryModKitLibrary::GetSkeletonBones(const FString& SkeletonPath, TArray<FString>& BoneNames, TArray<FString>& ParentNames)
{
	const USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath);
	if (!Skeleton)
	{
		return false;
	}
	const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
	for (int32 i = 0; i < Ref.GetRawBoneNum(); ++i)
	{
		const int32 ParentIndex = Ref.GetRawParentIndex(i);
		BoneNames.Add(Ref.GetBoneName(i).ToString());
		ParentNames.Add(ParentIndex == INDEX_NONE ? FString() : Ref.GetBoneName(ParentIndex).ToString());
	}
	return true;
}

void UHistoryModKitLibrary::GetMannequinBones(TArray<FString>& BoneNames, TArray<FString>& ParentNames)
{
	TArray<FName> Names, Parents;
	FHistoryModKitTools::GetMannequinBones(Names, Parents);
	for (int32 i = 0; i < Names.Num(); ++i)
	{
		BoneNames.Add(Names[i].ToString());
		ParentNames.Add(Parents[i].IsNone() ? FString() : Parents[i].ToString());
	}
}

TArray<FString> UHistoryModKitLibrary::ListModLevels(const FString& ModName)
{
	TArray<FString> Out;
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	const FString Root = TEXT("/") + ModName;
	AR.ScanPathsSynchronous({ Root }, true);
	TArray<FAssetData> Assets;
	AR.GetAssetsByPath(FName(*Root), Assets, true);
	for (const FAssetData& A : Assets)
	{
		if (A.AssetClassPath == UWorld::StaticClass()->GetClassPathName())
		{
			Out.Add(A.PackageName.ToString());
		}
	}
	Out.Sort();
	return Out;
}

// --- Package-time offset ---------------------------------------------------------------------------------------------------

int32 UHistoryModKitLibrary::ComputeKitOffset(UWorld* World, const FString& LevelPackage, FVector& Offset, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::ComputeKitOffset(World, FindLevel(World, LevelPackage), Offset, Issues);
	return ToMessages(Issues, Messages);
}

int32 UHistoryModKitLibrary::ApplyKitOffset(UWorld* World, const FString& LevelPackage, const FVector& Offset, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::ApplyKitOffset(FindLevel(World, LevelPackage), Offset, Issues);
	return ToMessages(Issues, Messages);
}

int32 UHistoryModKitLibrary::CheckLevelForPackage(UWorld* World, const FString& LevelPackage, const FVector& Offset, const FString& StageDir, TArray<FString>& Messages)
{
	TGuardValue<bool> PackageCheck(FHistoryModKitTools::bPackageCheck, true); // the moved copy is rebaked on purpose: no U6 check
	ULevel* Level = FindLevel(World, LevelPackage);
	TArray<FHistoryMarkerIssue> Issues;
	if (!Level)
	{
		Messages.Add(FString::Printf(TEXT("ERROR LV-NOTLOADED Level %s is not loaded."), *LevelPackage));
		return 1;
	}
	if (FHistoryModKitTools::FindBattleBounds(Level))
	{
		FHistoryModKitTools::CheckBattlefieldLevel(World, Level, Issues, Offset);
	}
	else
	{
		FHistoryModKitTools::ExportWorldForPackage(World, Level, StageDir, Offset, Issues);
	}
	// The battlefield needs no files; the continent needs the moved JSON that ExportWorldForPackage wrote.
	if (FHistoryModKitTools::FindBattleBounds(Level) || !FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Error))
	{
		FHistoryModKitTools::VerifyMovedLevel(Level, Offset, StageDir, Issues);
	}
	FBox Box;
	const int32 Tiles = FHistoryModKitTools::GetLevelNavTileBounds(Level, Box);
	FHistoryMarkerIssue Info;
	Info.Severity = EHistoryIssueSeverity::Info;
	Info.Code = TEXT("OF-NAV-AREA");
	Info.Message = Box.IsValid
		? FString::Printf(TEXT("Navmesh rebaked at the shifted position: %d tiles, X %.0f to %.0f, Y %.0f to %.0f"), Tiles, Box.Min.X, Box.Max.X, Box.Min.Y, Box.Max.Y)
		: FString::Printf(TEXT("Navmesh rebaked at the shifted position: %d tiles"), Tiles);
	Issues.Add(Info);
	return ToMessages(Issues, Messages);
}

int32 UHistoryModKitLibrary::GetLevelNavTileBounds(UWorld* World, const FString& LevelPackage, FVector& Min, FVector& Max)
{
	FBox Box;
	const int32 Tiles = FHistoryModKitTools::GetLevelNavTileBounds(FindLevel(World, LevelPackage), Box);
	Min = Box.IsValid ? Box.Min : FVector::ZeroVector;
	Max = Box.IsValid ? Box.Max : FVector::ZeroVector;
	return Tiles;
}

TArray<FString> UHistoryModKitLibrary::DescribeLevelPlacement(UWorld* World, const FString& LevelPackage)
{
	TArray<FString> Lines;
	ULevel* Level = FindLevel(World, LevelPackage);
	if (!Level) return Lines;
	auto V = [](const FVector& P) { return FString::Printf(TEXT("%.1f %.1f %.1f"), P.X, P.Y, P.Z); };
	for (AActor* A : Level->Actors)
	{
		if (!IsValid(A)) continue;
		if (ALandscapeProxy* L = Cast<ALandscapeProxy>(A))
		{
			FBox B(ForceInit);
			for (ULandscapeComponent* C : L->LandscapeComponents) if (C) B += C->Bounds.GetBox();
			Lines.Add(FString::Printf(TEXT("LANDSCAPE %s %s"), *A->GetName(), *V(B.IsValid ? B.GetCenter() : A->GetActorLocation())));
		}
		else if (AInstancedFoliageActor* IFA = Cast<AInstancedFoliageActor>(A))
		{
			IFA->ForEachFoliageInfo([&](UFoliageType*, FFoliageInfo& Info)
			{
				for (const FFoliageInstance& I : Info.Instances) Lines.Add(FString::Printf(TEXT("FOLIAGE data %s"), *V(I.Location)));
				return true;
			});
			TArray<UInstancedStaticMeshComponent*> Ism;
			IFA->GetComponents(Ism);
			for (UInstancedStaticMeshComponent* C : Ism)
			{
				for (int32 i = 0; i < C->GetInstanceCount(); ++i)
				{
					FTransform T;
					C->GetInstanceTransform(i, T, true);
					Lines.Add(FString::Printf(TEXT("FOLIAGE ism %s"), *V(T.GetLocation())));
				}
			}
		}
		else if (A->IsA<ANavMeshBoundsVolume>())
		{
			Lines.Add(FString::Printf(TEXT("NAVBOUNDS %s %s"), *A->GetName(), *V(A->GetActorLocation())));
		}
		else if (A->IsA<AHistoryModMarker>())
		{
			Lines.Add(FString::Printf(TEXT("MARKER %s %s"), *A->GetClass()->GetName(), *V(A->GetActorLocation())));
		}
	}
	FBox Box;
	const int32 Tiles = FHistoryModKitTools::GetLevelNavTileBounds(Level, Box);
	Lines.Add(FString::Printf(TEXT("NAVTILES %d %s %s"), Tiles, *V(Box.IsValid ? Box.Min : FVector::ZeroVector), *V(Box.IsValid ? Box.Max : FVector::ZeroVector)));
	return Lines;
}

FString UHistoryModKitLibrary::AddTestLandscapeAndFoliage(UWorld* World, const FString& LevelPackage, const FVector& LandscapeCenter, const FVector& FoliageLocation)
{
	FString Error;
	return FHistoryModKitTools::AddTestLandscapeAndFoliage(FindLevel(World, LevelPackage), LandscapeCenter, FoliageLocation, Error) ? FString() : Error;
}

int32 UHistoryModKitLibrary::CheckBattlefieldJson(const FString& ModName, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::CheckBattlefieldJsonLevels(ModName, Issues);
	return ToMessages(Issues, Messages);
}

int32 UHistoryModKitLibrary::RemoveDeletedBattlefieldRows(const FString& ModName, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::RemoveDeletedBattlefieldRows(ModName, Issues);
	return ToMessages(Issues, Messages);
}

void UHistoryModKitLibrary::FindUneditedTemplates(const FString& ModName, TArray<FString>& Messages)
{
	TArray<FHistoryMarkerIssue> Issues;
	FHistoryModKitTools::WarnUneditedTemplates(ModName, Issues);
	ToMessages(Issues, Messages);
}

FString UHistoryModKitLibrary::DescribeTemplateDifference(const FString& LevelPackage)
{
	const UWorld* World = LoadObject<UWorld>(nullptr, *(LevelPackage + TEXT(".") + FPackageName::GetShortName(LevelPackage)));
	FString Difference = TEXT("cannot load the level");
	if (World) FHistoryModKitTools::IsUneditedTemplate(World->PersistentLevel, &Difference);
	return Difference;
}

FString UHistoryModKitLibrary::WriteTemplateDescription(const FString& LevelPackage, const FString& Version)
{
	const UWorld* World = LoadObject<UWorld>(nullptr, *(LevelPackage + TEXT(".") + FPackageName::GetShortName(LevelPackage)));
	FString File;
	return World && FHistoryModKitTools::WriteTemplateDescription(World->PersistentLevel, Version, File) ? File : FString();
}

FString UHistoryModKitLibrary::CopyAssetsWithRemap(const TArray<FString>& SourcePackages, const FString& DestFolder, TArray<FString>& Created)
{
	FString Error;
	return FHistoryModKitTools::CopyAssetsWithRemap(SourcePackages, DestFolder, {}, Created, Error) ? FString() : Error;
}

FString UHistoryModKitLibrary::LocalizeCheckMessage(const FString& Code, const FString& Message)
{
	return FHistoryModKitTools::LocalizeIssueMessage(Code, Message);
}

FString UHistoryModKitLibrary::AddMannequinSkeletonToMod(const FString& ModName)
{
	FString Message;
	return FHistoryModKitTools::AddMannequinSkeletonToMod(ModName, Message) ? FString() : Message;
}

int32 UHistoryModKitLibrary::PrepareWorkingLevel(UWorld* World)
{
	return FHistoryModKitWorkspace::PrepareWorld(World);
}

TArray<FString> UHistoryModKitLibrary::ListWorkingActors(UWorld* World)
{
	TArray<FString> Out;
	if (!World) return Out;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(FHistoryModKitWorkspace::PreviewTag) || It->IsA<ANavigationData>())
		{
			Out.Add(FString::Printf(TEXT("%s %s %s %s"), *It->GetClass()->GetName(), *It->GetName(), *It->GetLevel()->GetOutermost()->GetName(),
				It->HasAnyFlags(RF_Transient) ? TEXT("transient") : TEXT("saved")));
		}
	}
	return Out;
}

int32 UHistoryModKitLibrary::BakeNavmeshOfLevel(const FString& LevelPackage, bool bReopen, FString& Message)
{
	int32 Tiles = 0;
	return FHistoryModKitWorkspace::BakeNavmesh(LevelPackage, bReopen, Message, &Tiles) ? Tiles : 0;
}

bool UHistoryModKitLibrary::IsContinentLevel(const FString& LevelPackage)
{
	return FHistoryModKitTools::IsContinentLevelPackage(LevelPackage);
}

bool UHistoryModKitLibrary::SetNavigationAutoUpdate(bool bEnable)
{
	return FHistoryModKitWorkspace::SetNavigationAutoUpdate(bEnable);
}

TArray<FString> UHistoryModKitLibrary::DescribeLevelOnDisk(const FString& LevelPackage)
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("LOADED_BEFORE %d"), FindPackage(nullptr, *LevelPackage) != nullptr ? 1 : 0));
	UPackage* Pkg = LoadPackage(nullptr, *LevelPackage, LOAD_None);
	UWorld* W = Pkg ? UWorld::FindWorldInPackage(Pkg) : nullptr;
	if (!W || !W->PersistentLevel)
	{
		Lines.Add(TEXT("NOWORLD"));
		return Lines;
	}
	for (AActor* A : W->PersistentLevel->Actors)
	{
		if (A)
		{
			Lines.Add(FString::Printf(TEXT("ACTOR %s %s%s"), *A->GetClass()->GetName(), *A->GetName(), A->ActorHasTag(FHistoryModKitWorkspace::PreviewTag) ? TEXT(" WORKING") : TEXT("")));
		}
	}
	FBox Box;
	Lines.Add(FString::Printf(TEXT("NAVTILES %d"), FHistoryModKitTools::GetLevelNavTileBounds(W->PersistentLevel, Box)));
	return Lines;
}

TArray<FString> UHistoryModKitLibrary::GetMarkerEditorShapes(AActor* Marker)
{
	TArray<FString> Out;
	if (Marker)
	{
		// 12/10: the marker's range box (RANGEBOX centre xyz, half size xyz in world units), as the author sees it.
		TInlineComponentArray<UBoxComponent*> Boxes(Marker);
		for (const UBoxComponent* B : Boxes)
		{
			if (!B->GetName().Contains(TEXT("RangeBox"))) continue;
			const FVector P = B->GetComponentLocation();
			const FVector H = B->GetScaledBoxExtent();
			Out.Add(FString::Printf(TEXT("RANGEBOX %.1f %.1f %.1f %.1f %.1f %.1f"), P.X, P.Y, P.Z, H.X, H.Y, H.Z));
		}
	}
	const UHistoryMarkerLinesComponent* C = Marker ? Marker->FindComponentByClass<UHistoryMarkerLinesComponent>() : nullptr;
	if (!C) return Out;
	for (const FHistoryMarkerLine& L : C->GetLines())
	{
		Out.Add(FString::Printf(TEXT("LINE %.1f %.1f %.1f %.1f %.1f %.1f %.2f %.2f %.2f"), L.Start.X, L.Start.Y, L.Start.Z, L.End.X, L.End.Y, L.End.Z, L.Color.R, L.Color.G, L.Color.B));
	}
	for (const FHistoryMarkerSolidBox& B : C->GetBoxes())
	{
		const FVector P = B.Transform.GetLocation();
		Out.Add(FString::Printf(TEXT("BOX %.1f %.1f %.1f %.1f %.1f %.1f %.2f %.2f %.2f %.2f"), P.X, P.Y, P.Z, B.HalfExtent.X, B.HalfExtent.Y, B.HalfExtent.Z, B.Color.R, B.Color.G, B.Color.B, B.Color.A));
	}
	return Out;
}

void UHistoryModKitLibrary::MoveActorLikeEditor(AActor* Actor, const FVector& Delta)
{
	if (!Actor || !GEditor) return;
	Actor->Modify();
	GEditor->ApplyDeltaToActor(Actor, true, &Delta, nullptr, nullptr);
	Actor->PostEditMove(false);
	Actor->PostEditMove(true);
}

bool UHistoryModKitLibrary::PrepareTestPart(USkeletalMesh* Mesh, USkeleton* Skeleton)
{
	if (!Mesh || !Skeleton)
	{
		return false;
	}
	Mesh->Modify();
	Mesh->SetSkeleton(Skeleton);
	Mesh->SetPhysicsAsset(nullptr);
	Mesh->SetShadowPhysicsAsset(nullptr);
	for (FSkeletalMaterial& M : Mesh->GetMaterials())
	{
		M.MaterialInterface = nullptr;
	}
	Mesh->MarkPackageDirty();
	return true;
}

void UHistoryModKitLibrary::SetVehicleRefsForTest(const TArray<FString>& Lines)
{
	UHistoryModKitSettings* S = GetMutableDefault<UHistoryModKitSettings>();
	S->VehicleRefs.Reset();
	for (const FString& L : Lines)
	{
		TArray<FString> F;
		L.ParseIntoArray(F, TEXT("|"), false);
		if (F.Num() < 7) continue;
		FHistoryKitVehicleRef R;
		R.TypeName = F[0];
		R.Mesh = F[1];
		R.Size = FVector(FCString::Atod(*F[2]), FCString::Atod(*F[3]), FCString::Atod(*F[4]));
		R.Scale = FCString::Atof(*F[5]);
		R.Yaw = FCString::Atof(*F[6]);
		S->VehicleRefs.Add(R);
	}
}

bool UHistoryModKitLibrary::OpenNewModDialogForShot(int32 Contents, const FString& Name)
{
	return HistoryModKitDialogs::OpenContentsDialogForShot(true, FString(), Contents, Name);
}

int32 UHistoryModKitLibrary::OpenPackagePrecheckForShot(const FString& ModName, TArray<FString>& Lines)
{
	return HistoryModKitDialogs::OpenPackagePrecheckForShot(ModName, Lines);
}

bool UHistoryModKitLibrary::OpenPackageDialogForShot(const FString& ModName)
{
	return HistoryModKitDialogs::OpenPackageDialogForShot(ModName);
}

bool UHistoryModKitLibrary::OpenCheckAssetsDialogForShot(const FString& ModName)
{
	return HistoryModKitDialogs::OpenCheckAssetsDialogForShot(ModName);
}

FString UHistoryModKitLibrary::ShootNewModDialog(const FString& PngPath)
{
	FString Error;
	return HistoryModKitDialogs::ShootContentsDialog(PngPath, Error) ? FString() : Error;
}

bool UHistoryModKitLibrary::FocusLevelEditor()
{
	if (!FSlateApplication::IsInitialized()) return false;
	const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("LevelEditor")));
	if (!Tab.IsValid()) return false;
	Tab->ActivateInParent(ETabActivationCause::SetDirectly);
	if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
	{
		if (const TSharedPtr<FTabManager> Tabs = LevelEditor->GetLevelEditorTabManager())
		{
			Tabs->TryInvokeTab(FTabId(TEXT("LevelEditorViewport")));
		}
	}
	return true;
}

FString UHistoryModKitLibrary::ShootLevelViewport(const FString& PngPath)
{
	FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	TSharedPtr<SLevelViewport> Viewport = LevelEditor ? LevelEditor->GetFirstActiveLevelViewport() : nullptr;
	if (!Viewport.IsValid())
	{
		return TEXT("No level viewport");
	}
	FString Error;
	return HistoryModKitDialogs::ShootWidget(StaticCastSharedRef<SWidget>(Viewport.ToSharedRef()), PngPath, Error) ? FString() : Error;
}

void UHistoryModKitLibrary::SetLevelViewportsShowNavigation(bool bShow)
{
	if (!GEditor) return;
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client)
		{
			Client->EngineShowFlags.SetNavigation(bShow);
			Client->Invalidate();
		}
	}
	if (UWorld* World = GEditor->GetEditorWorldContext().World())
	{
		for (TActorIterator<ANavigationData> It(World); It; ++It)
		{
			It->MarkComponentsRenderStateDirty();
		}
	}
}

FString UHistoryModKitLibrary::GetNavAreaClassAt(UWorld* World, const FVector& Location)
{
	if (!World) return FString();
	for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
	{
		const NavNodeRef Poly = It->FindNearestPoly(Location, FVector(50.f, 50.f, 200.f));
		if (Poly == INVALID_NAVNODEREF) continue;
		const UClass* Area = It->GetAreaClass(It->GetPolyAreaID(Poly));
		return Area ? Area->GetName() : FString(TEXT("(unknown)"));
	}
	return FString();
}

FString UHistoryModKitLibrary::MakeBattlements(const TArray<AActor*>& Actors, int32& OutBoxes)
{
	FString Message;
	OutBoxes = FHistoryModKitTools::MakeBattlements(Actors, Message);
	return Message;
}

FString UHistoryModKitLibrary::LookEditorCommand(const FString& CommandLine)
{
	TArray<FString> Args;
	CommandLine.ParseIntoArray(Args, TEXT("|"), false);
	return HistoryModLookEditor::ShotCommand(Args);
}

FString UHistoryModKitLibrary::ShootLookEditor(const FString& PngPath, bool bFacePicker)
{
	return HistoryModLookEditor::Shoot(PngPath, bFacePicker);
}

FString UHistoryModKitLibrary::ShootMainWindow(const FString& PngPath)
{
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	if (!Root.IsValid()) return TEXT("No main window");
	FString Error;
	return HistoryModKitDialogs::ShootWidget(StaticCastSharedRef<SWidget>(Root.ToSharedRef()), PngPath, Error) ? FString() : Error;
}

static TSharedPtr<SDockTab> HistoryInvokeLevelEditorTab(const FString& TabName)
{
	FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	const TSharedPtr<FTabManager> Tabs = LevelEditor ? LevelEditor->GetLevelEditorTabManager() : nullptr;
	return Tabs.IsValid() ? Tabs->TryInvokeTab(FTabId(*TabName)) : nullptr;
}

static TSharedPtr<SWidget> HistoryFindWidgetOfType(const TSharedRef<SWidget>& Root, const FName Type)
{
	if (Root->GetType() == Type) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 i = 0; Children && i < Children->Num(); ++i)
	{
		if (TSharedPtr<SWidget> Found = HistoryFindWidgetOfType(Children->GetChildAt(i), Type)) return Found;
	}
	return nullptr;
}

bool UHistoryModKitLibrary::OpenLevelEditorTabForShot(const FString& TabName, const FString& SearchText, float WidthShare)
{
	const TSharedPtr<SDockTab> Tab = HistoryInvokeLevelEditorTab(TabName);
	if (!Tab.IsValid()) return false;
	Tab->ActivateInParent(ETabActivationCause::SetDirectly);
	if (WidthShare > 0.f && WidthShare < 1.f)
	{
		// The first side-by-side splitter above the tab's content: give the slot holding it WidthShare of the width.
		TSharedPtr<SWidget> Child = Tab->GetContent();
		for (TSharedPtr<SWidget> W = Child->GetParentWidget(); W.IsValid(); Child = W, W = W->GetParentWidget())
		{
			if (W->GetType() != TEXT("SSplitter")) continue;
			const TSharedPtr<SSplitter> S = StaticCastSharedPtr<SSplitter>(W);
			if (S->GetOrientation() != Orient_Horizontal) continue;
			FChildren* Children = S->GetChildren();
			float Others = 0.f;
			int32 Mine = INDEX_NONE;
			for (int32 i = 0; i < Children->Num(); ++i)
			{
				if (Children->GetChildAt(i) == Child) Mine = i;
				else Others += S->SlotAt(i).GetSizeValue();
			}
			if (Mine != INDEX_NONE) S->SlotAt(Mine).SetSizeValue(Others * WidthShare / (1.f - WidthShare));
			break;
		}
	}
	if (!SearchText.IsEmpty())
	{
		// The outliner has an SFilterSearchBox, Place Actors a plain SSearchBox.
		if (const TSharedPtr<SWidget> Filter = HistoryFindWidgetOfType(Tab->GetContent(), TEXT("SFilterSearchBox")))
		{
			StaticCastSharedPtr<SFilterSearchBox>(Filter)->SetText(FText::FromString(SearchText));
		}
		else
		{
			const TSharedPtr<SWidget> Box = HistoryFindWidgetOfType(Tab->GetContent(), TEXT("SSearchBox"));
			if (!Box.IsValid()) return false;
			StaticCastSharedPtr<SEditableTextBox>(Box)->SetText(FText::FromString(SearchText));
		}
	}
	return true;
}

FString UHistoryModKitLibrary::ShootLevelEditorTab(const FString& TabName, const FString& PngPath)
{
	const TSharedPtr<SDockTab> Tab = HistoryInvokeLevelEditorTab(TabName);
	if (!Tab.IsValid()) return TEXT("The tab did not open: ") + TabName;
	FString Error;
	return HistoryModKitDialogs::ShootWidget(Tab->GetContent(), PngPath, Error) ? FString() : Error;
}

bool UHistoryModKitLibrary::OpenKitMenuForShot()
{
	return HistoryModKitDialogs::OpenKitMenuWindow();
}

FString UHistoryModKitLibrary::ShootKitMenu(const FString& PngPath)
{
	FString Error;
	return HistoryModKitDialogs::ShootKitMenuWindow(PngPath, Error) ? FString() : Error;
}

void UHistoryModKitLibrary::SetLevelViewportsViewMode(const FString& Mode)
{
	if (!GEditor) return;
	const EViewModeIndex M = Mode == TEXT("unlit") ? VMI_Unlit : Mode == TEXT("wireframe") ? VMI_Wireframe
		: Mode == TEXT("collision_pawn") ? VMI_CollisionPawn : Mode == TEXT("collision_visibility") ? VMI_CollisionVisibility : VMI_Lit;
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client)
		{
			Client->SetViewMode(M);
			Client->Invalidate();
		}
	}
}

void UHistoryModKitLibrary::RunLevelCheckForShot(bool bExport)
{
	HistoryModKitDialogs::RunLevelCheck(bExport);
	// Unattended, the Message Log tab is not brought up by FMessageLog::Open: invoke it (for the guide screenshot).
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("MessageLog")));
}

FString UHistoryModKitLibrary::ShootWindowByTitle(const FString& TitleContains, const FString& PngPath)
{
	for (const TSharedRef<SWindow>& W : FSlateApplication::Get().GetTopLevelWindows())
	{
		if (W->GetTitle().ToString().Contains(TitleContains))
		{
			FString Error;
			return HistoryModKitDialogs::ShootWidget(StaticCastSharedRef<SWidget>(W), PngPath, Error) ? FString() : Error;
		}
	}
	return TEXT("No window titled ") + TitleContains;
}

TArray<FString> UHistoryModKitLibrary::ListWindowTitles()
{
	TArray<FString> Out;
	for (const TSharedRef<SWindow>& W : FSlateApplication::Get().GetTopLevelWindows())
	{
		Out.Add(FString::Printf(TEXT("%s (%.0f x %.0f)"), *W->GetTitle().ToString(), W->GetSizeInScreen().X, W->GetSizeInScreen().Y));
	}
	return Out;
}

void UHistoryModKitLibrary::ResizeWindows(int32 Width, int32 Height, const FString& AlsoTitle)
{
	const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
	for (const TSharedRef<SWindow>& W : FSlateApplication::Get().GetTopLevelWindows())
	{
		if (W == Root || (!AlsoTitle.IsEmpty() && W->GetTitle().ToString().Contains(AlsoTitle)))
		{
			W->Resize(FVector2D(Width, Height));
		}
	}
}

bool UHistoryModKitLibrary::SetLevelViewportsShowFlag(const FString& FlagName, bool bOn)
{
	const int32 Index = FEngineShowFlags::FindIndexByName(*FlagName);
	if (Index == INDEX_NONE || !GEditor) return false;
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client)
		{
			Client->EngineShowFlags.SetSingleFlag(Index, bOn);
			Client->Invalidate();
		}
	}
	return true;
}

void UHistoryModKitLibrary::SetLevelViewportsCamera(const FVector& Location, const FRotator& Rotation)
{
	for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
	{
		if (Client && Client->IsPerspective())
		{
			Client->SetViewLocation(Location);
			Client->SetViewRotation(Rotation);
			Client->Invalidate();
		}
	}
}

void UHistoryModKitLibrary::SetLevelViewportTopView(bool bTop, const FVector& Center, float WidthUU)
{
	FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
	TSharedPtr<SLevelViewport> Viewport = LevelEditor ? LevelEditor->GetFirstActiveLevelViewport() : nullptr;
	if (!Viewport.IsValid())
	{
		return;
	}
	FLevelEditorViewportClient& Client = Viewport->GetLevelViewportClient();
	if (!bTop)
	{
		Client.SetViewportType(LVT_Perspective);
		Client.Invalidate();
		return;
	}
	Client.SetViewportType(LVT_OrthoXY);
	Client.SetViewLocation(FVector(Center.X, Center.Y, Client.GetViewLocation().Z));
	const float SizeX = Client.Viewport ? FMath::Max(1.f, (float)Client.Viewport->GetSizeXY().X) : 1600.f;
	// Units per pixel = OrthoZoom / (SizeX * 15) * factor, factor = SizeX / 500 with r.Editor.AlignedOrthoZoom (the default), else 1.
	const IConsoleVariable* Aligned = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Editor.AlignedOrthoZoom"));
	const float Factor = (Aligned && Aligned->GetInt() != 0) ? SizeX / 500.f : 1.f;
	Client.SetOrthoZoom(WidthUU / SizeX * SizeX * 15.f / Factor);
	Client.Invalidate();
}

FString UHistoryModKitLibrary::ShootMessageLog(const FString& PngPath)
{
	const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(TEXT("MessageLog")));
	if (!Tab.IsValid())
	{
		return TEXT("The Message Log tab did not open");
	}
	// Unattended runs never get the main frame's go-ahead to show the Message Log (a normal editor has it already).
	FMessageLogModule& MessageLog = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	MessageLog.EnableMessageLogDisplay(true);
	MessageLog.OpenMessageLog(TEXT("HistoryModKit"));
	const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Tab.ToSharedRef());
	FString Error;
	const TSharedRef<SWidget> What = Window.IsValid() ? StaticCastSharedRef<SWidget>(Window.ToSharedRef()) : Tab->GetContent();
	return HistoryModKitDialogs::ShootWidget(What, PngPath, Error) ? FString() : (Window.IsValid() ? Error : TEXT("(no window) ") + Error);
}
