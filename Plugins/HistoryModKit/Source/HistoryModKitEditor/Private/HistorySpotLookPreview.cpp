#include "HistorySpotLookPreview.h"
#include "HistoryModKitTools.h"
#include "HistoryModMarker.h"

#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "glTFRuntimeAsset.h"
#include "glTFRuntimeFunctionLibrary.h"

namespace HistorySpotLookPreview
{
namespace
{
	const FName PreviewName(TEXT("LookPreview"));

	struct FCached
	{
		FDateTime Stamp;
		int64 Size = -1;
		TStrongObjectPtr<UStaticMesh> Mesh;
		FString Error;
	};
	TMap<FString, FCached> GCache;                                 // absolute path -> the last read
	TMap<TWeakObjectPtr<const AHistorySpotMarker>, FString> GErrors; // marker -> why its look is not shown
	FDelegateHandle GPropHandle, GAddedHandle, GMapHandle, GUndoHandle;
	FTSTicker::FDelegateHandle GTicker;

	/** The game's loader settings (HistoryModGltf.cpp MakeLoaderConfig). */
	FglTFRuntimeConfig MakeLoaderConfig()
	{
		FglTFRuntimeConfig C;
		C.bAllowExternalFiles = false;
		C.bNoArchive = true;
		C.bSearchContentDir = false;
		C.TransformBaseType = EglTFRuntimeTransformBaseType::BasisMatrix;
		C.BasisVectorMatrix.XAxis = FVector(1, 0, 0); // UE.X = glTF.X
		C.BasisVectorMatrix.YAxis = FVector(0, 0, 1); // UE.Y = glTF.Z
		C.BasisVectorMatrix.ZAxis = FVector(0, 1, 0); // UE.Z = glTF.Y
		C.SceneScale = 100;
		return C;
	}

	/** The mesh of a .glb, read again when its date or size changed. */
	UStaticMesh* LoadMesh(const FString& Abs, FString& OutError)
	{
		IFileManager& FM = IFileManager::Get();
		const FDateTime Stamp = FM.GetTimeStamp(*Abs);
		const int64 Size = FM.FileSize(*Abs);
		if (Size < 0)
		{
			OutError = FString::Printf(TEXT("file not found: %s"), *FPaths::GetCleanFilename(Abs));
			return nullptr;
		}
		FCached& C = GCache.FindOrAdd(Abs);
		if (C.Stamp == Stamp && C.Size == Size && (C.Mesh.IsValid() || !C.Error.IsEmpty()))
		{
			OutError = C.Error;
			return C.Mesh.Get();
		}
		C = FCached();
		C.Stamp = Stamp;
		C.Size = Size;
		TArray<uint8> Data;
		if (!FFileHelper::LoadFileToArray(Data, *Abs))
		{
			C.Error = TEXT("cannot read the file");
		}
		else if (UglTFRuntimeAsset* Asset = UglTFRuntimeFunctionLibrary::glTFLoadAssetFromData(Data, MakeLoaderConfig()))
		{
			TStrongObjectPtr<UglTFRuntimeAsset> Keep(Asset);
			FglTFRuntimeStaticMeshConfig SC;
			SC.Outer = GetTransientPackage();
			SC.MaterialsConfig.bGeneratesMipMaps = true;
			UStaticMesh* Mesh = Asset->LoadStaticMeshRecursive(TEXT(""), TArray<FString>(), SC);
			if (Mesh)
			{
				C.Mesh.Reset(Mesh);
			}
			else
			{
				TArray<FString> Errors = Asset->GetErrors();
				if (Errors.Num() > 2) Errors.SetNum(2);
				C.Error = FString::Printf(TEXT("no mesh in the .glb (%s)"), Errors.Num() ? *FString::Join(Errors, TEXT(" / ")) : TEXT("no detail"));
			}
		}
		else
		{
			C.Error = TEXT("glTFRuntime could not read it (export it again as glTF Binary .glb)");
		}
		OutError = C.Error;
		return C.Mesh.Get();
	}

	UStaticMeshComponent* FindPreview(AHistorySpotMarker* Marker)
	{
		TInlineComponentArray<UStaticMeshComponent*> Comps(Marker);
		for (UStaticMeshComponent* C : Comps)
		{
			if (C->GetFName() == PreviewName) return C;
		}
		return nullptr;
	}

	void RemovePreview(AHistorySpotMarker* Marker)
	{
		if (UStaticMeshComponent* C = FindPreview(Marker))
		{
			C->DestroyComponent();
		}
	}

	FString ModOf(const AHistorySpotMarker* Marker)
	{
		const ULevel* Level = Marker ? Marker->GetLevel() : nullptr;
		return Level ? FHistoryModKitTools::GetModNameOfPackage(Level->GetOutermost()->GetName()) : FString();
	}

	bool IsEditorMarker(const AHistorySpotMarker* Marker)
	{
		if (!IsValid(Marker) || Marker->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)) return false;
		const UWorld* World = Marker->GetWorld();
		return World && !World->IsGameWorld() && World->WorldType != EWorldType::Inactive;
	}

	void OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		AHistorySpotMarker* Marker = Cast<AHistorySpotMarker>(Object);
		if (!Marker || !IsEditorMarker(Marker))
		{
			return;
		}
		const FName Member = Event.MemberProperty ? Event.MemberProperty->GetFName() : NAME_None;
		if (Member != GET_MEMBER_NAME_CHECKED(AHistorySpotMarker, LookGlb) && Member != NAME_None)
		{
			return;
		}
		// The file picker gives an absolute path: keep it relative to ModFiles (as SpotLooks.json writes it).
		const FString Mod = ModOf(Marker);
		FString Rel, Abs, Err;
		if (!Mod.IsEmpty() && !Marker->LookGlb.FilePath.IsEmpty() && FHistoryModKitTools::ResolveLookGlb(Mod, Marker->LookGlb.FilePath, Rel, Abs, Err) && Rel != Marker->LookGlb.FilePath)
		{
			Marker->LookGlb.FilePath = Rel;
		}
		RefreshMarker(Marker);
	}

	bool Tick(float)
	{
		// The author re-exports the .glb from Blender: show the new file (date or size changed).
		if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
		{
			for (TActorIterator<AHistorySpotMarker> It(World); It; ++It)
			{
				if (It->LookGlb.FilePath.IsEmpty()) continue;
				const FString Mod = ModOf(*It);
				FString Rel, Abs, Err;
				if (Mod.IsEmpty() || !FHistoryModKitTools::ResolveLookGlb(Mod, It->LookGlb.FilePath, Rel, Abs, Err)) continue;
				const FCached* C = GCache.Find(Abs);
				const bool bChanged = !C || C->Stamp != IFileManager::Get().GetTimeStamp(*Abs) || C->Size != IFileManager::Get().FileSize(*Abs);
				if (bChanged || (C->Mesh.IsValid() && !FindPreview(*It)))
				{
					RefreshMarker(*It);
				}
			}
		}
		return true;
	}
}

void RefreshMarker(AHistorySpotMarker* Marker)
{
	if (!IsEditorMarker(Marker))
	{
		return;
	}
	GErrors.Remove(Marker);
	const FString Raw = Marker->LookGlb.FilePath.TrimStartAndEnd();
	if (Raw.IsEmpty())
	{
		RemovePreview(Marker);
		return;
	}
	const FString Mod = ModOf(Marker);
	FString Rel, Abs, Err;
	UStaticMesh* Mesh = nullptr;
	if (Mod.IsEmpty())
	{
		Err = TEXT("this level is not in a MOD");
	}
	else if (FHistoryModKitTools::ResolveLookGlb(Mod, Raw, Rel, Abs, Err))
	{
		Mesh = LoadMesh(Abs, Err);
	}
	if (!Mesh)
	{
		RemovePreview(Marker);
		GErrors.Add(Marker, Err);
		return;
	}
	UStaticMeshComponent* C = FindPreview(Marker);
	if (!C)
	{
		// Transient: never saved with the level, never copied with the actor, never cooked.
		C = NewObject<UStaticMeshComponent>(Marker, PreviewName, RF_Transient | RF_TextExportTransient | RF_DuplicateTransient | RF_NonPIEDuplicateTransient);
		C->bIsEditorOnly = true;
		C->SetMobility(EComponentMobility::Movable);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		C->SetCanEverAffectNavigation(false); // the baked navmesh stays as without the preview (the marker cuts the spot's holes)
		C->SetGenerateOverlapEvents(false);
		C->CastShadow = true;
		C->SetupAttachment(Marker->GetRootComponent());
		C->RegisterComponent();
	}
	// Marker origin = .glb origin, marker yaw only (as the game places SpotLooks meshes).
	C->SetUsingAbsoluteScale(true);
	C->SetWorldScale3D(FVector::OneVector);
	C->SetWorldLocationAndRotation(Marker->GetLayoutTransform().GetLocation(), Marker->GetLayoutTransform().GetRotation());
	C->SetStaticMesh(Mesh);
	C->MarkRenderStateDirty();
}

void RefreshAll(UWorld* World)
{
	if (!World) return;
	for (TActorIterator<AHistorySpotMarker> It(World); It; ++It)
	{
		RefreshMarker(*It);
	}
}

FString GetLookError(const AHistorySpotMarker* Marker)
{
	const FString* E = GErrors.Find(Marker);
	return E ? *E : FString();
}

bool GetLookBounds(const FString& AbsPath, FBox& OutBox, FString& OutError)
{
	UStaticMesh* Mesh = LoadMesh(AbsPath, OutError);
	if (!Mesh) return false;
	OutBox = Mesh->GetBoundingBox();
	return true;
}

void Register()
{
	GPropHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&OnPropertyChanged);
	if (GEditor)
	{
		GAddedHandle = GEditor->OnLevelActorAdded().AddLambda([](AActor* A) { if (AHistorySpotMarker* M = Cast<AHistorySpotMarker>(A)) RefreshMarker(M); });
	}
	GMapHandle = FEditorDelegates::OnMapOpened.AddLambda([](const FString&, bool)
	{
		// Markers finish loading after the event: refresh on the next tick.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
		{
			if (GEditor) RefreshAll(GEditor->GetEditorWorldContext().World());
			return false;
		}), 0.2f);
	});
	GUndoHandle = FEditorDelegates::PostUndoRedo.AddLambda([] { if (GEditor) RefreshAll(GEditor->GetEditorWorldContext().World()); });
	GTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), 2.0f);
}

void Unregister()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(GPropHandle);
	if (GEditor) GEditor->OnLevelActorAdded().Remove(GAddedHandle);
	FEditorDelegates::OnMapOpened.Remove(GMapHandle);
	FEditorDelegates::PostUndoRedo.Remove(GUndoHandle);
	FTSTicker::GetCoreTicker().RemoveTicker(GTicker);
	GCache.Empty();
	GErrors.Empty();
}
}
