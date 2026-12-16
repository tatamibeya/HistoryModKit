#include "HistoryModKitWorkspace.h"
#include "HistoryModKitTools.h"
#include "HistoryModKitSettings.h"
#include "HistoryModMarker.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Misc/ScopedSlowTask.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/Package.h"
#include "Settings/LevelEditorMiscSettings.h"

const FName FHistoryModKitWorkspace::PreviewTag(TEXT("HistoryKitWorking"));
const TCHAR* FHistoryModKitWorkspace::HostBattlefield = TEXT("/HistoryModKit/Maps/KitHost_Battlefield");
const TCHAR* FHistoryModKitWorkspace::HostWorld = TEXT("/HistoryModKit/Maps/KitHost_World");
bool FHistoryModKitWorkspace::bKitSwitchingMaps = false;

namespace
{
	bool HasOwnNavBounds(const ULevel* Level)
	{
		for (const AActor* A : Level->Actors)
		{
			if (IsValid(A) && A->IsA<ANavMeshBoundsVolume>()) return true;
		}
		return false;
	}

	/** Clears the dirty flag of the host map and of every level in it except Keep (the host is never saved). */
	void CleanHost(UWorld* Host, const UPackage* Keep)
	{
		if (!Host) return;
		for (ULevel* L : Host->GetLevels())
		{
			if (L && L->GetOutermost() != Keep) L->GetOutermost()->SetDirtyFlag(false);
		}
		Host->GetOutermost()->SetDirtyFlag(false);
	}
}

bool FHistoryModKitWorkspace::IsModLevelWorld(const UWorld* World)
{
	return World && World->PersistentLevel && !FHistoryModKitTools::GetModNameOfPackage(World->GetOutermost()->GetName()).IsEmpty();
}

bool FHistoryModKitWorkspace::IsWorldLevel(const ULevel* Level)
{
	if (!Level || FHistoryModKitTools::FindBattleBounds(Level)) return false;
	for (const AActor* A : Level->Actors)
	{
		if (const AHistoryModMarker* M = Cast<AHistoryModMarker>(A))
		{
			if (M->GetMarkerKind() >= EHistoryMarkerKind::WorldStart) return true;
		}
	}
	return false;
}

int32 FHistoryModKitWorkspace::PrepareWorld(UWorld* World)
{
	if (!IsModLevelWorld(World) || World->WorldType != EWorldType::Editor || bKitSwitchingMaps)
	{
		return 0;
	}
	ULevel* Level = World->PersistentLevel;
	UPackage* Package = Level->GetOutermost();
	const bool bWasDirty = Package->IsDirty();
	for (AActor* A : Level->Actors)
	{
		if (IsValid(A) && A->ActorHasTag(PreviewTag))
		{
			return 0; // already prepared
		}
	}
	// Navigation data the engine (or an old kit) put into this level is never saved with it.
	StripBeforeSave(World);

	const bool bWorld = IsWorldLevel(Level);
	const FVector C(0.f, 0.f, UHistoryModKitSettings::Get()->SlotGroundZ);
	FActorSpawnParameters P;
	P.OverrideLevel = Level;
	P.ObjectFlags = RF_Transient;
	P.bNoFail = true;
#if WITH_EDITOR
	P.bHideFromSceneOutliner = true;
#endif
	int32 Count = 0;
	auto Spawn = [&](UClass* Class, const FVector& Loc, const FRotator& Rot, const TCHAR* Label) -> AActor*
	{
		// The author's own sun / sky / fog (saved in the level) wins: no second one from the kit.
		for (AActor* Own : Level->Actors)
		{
			if (IsValid(Own) && Own->IsA(Class) && !Own->HasAnyFlags(RF_Transient))
			{
				return nullptr;
			}
		}
		AActor* A = World->SpawnActor(Class, &Loc, &Rot, P);
		if (A)
		{
			A->Tags.Add(PreviewTag);
			A->SetActorLabel(FString::Printf(TEXT("Kit working %s (not saved)"), Label), false);
			++Count;
		}
		return A;
	};
	if (ADirectionalLight* Sun = Cast<ADirectionalLight>(Spawn(ADirectionalLight::StaticClass(), C + FVector(0, 0, 5000), FRotator(-45.f, 30.f, 0.f), TEXT("sun"))))
	{
		if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			L->SetAtmosphereSunLight(true);
		}
	}
	Spawn(ASkyAtmosphere::StaticClass(), C, FRotator::ZeroRotator, TEXT("sky"));
	if (ASkyLight* Sky = Cast<ASkyLight>(Spawn(ASkyLight::StaticClass(), C + FVector(0, 0, 1000), FRotator::ZeroRotator, TEXT("sky light"))))
	{
		Sky->GetLightComponent()->SetRealTimeCapture(true);
	}
	Spawn(AExponentialHeightFog::StaticClass(), C, FRotator::ZeroRotator, TEXT("fog"));
	Spawn(AVolumetricCloud::StaticClass(), C, FRotator::ZeroRotator, TEXT("cloud"));

	// Navmesh for working and for "Check This Level": built live in memory (the project does not create navigation data
	// by itself). The navmesh saved in the level is written only by "Bake Navmesh" (see BakeNavmesh).
	ARecastNavMesh* Nav = nullptr;
	for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
	{
		Nav = *It;
		break;
	}
	if (!Nav && HasOwnNavBounds(Level))
	{
		Nav = Cast<ARecastNavMesh>(Spawn(ARecastNavMesh::StaticClass(), C, FRotator::ZeroRotator, TEXT("navmesh")));
	}
	if (Nav)
	{
		// The navigation system registers new navigation data on its next tick; build it then (Build() would also throw away
		// the chunks saved in this level, so it is not used here).
		TWeakObjectPtr<ARecastNavMesh> Weak(Nav);
		const double Until = FPlatformTime::Seconds() + 30.0;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Until](float)
		{
			ARecastNavMesh* N = Weak.Get();
			if (!N || FPlatformTime::Seconds() > Until) return false;
			if (!N->IsRegistered()) return true;
			N->RebuildAll();
			return false;
		}));
	}
	if (!bWasDirty)
	{
		Package->SetDirtyFlag(false);
	}
	UE_LOG(LogTemp, Log, TEXT("HistoryModKit: prepared %s for working (%s, %d transient actors)"), *Package->GetName(), bWorld ? TEXT("continent") : TEXT("battlefield"), Count);
	return Count;
}

void FHistoryModKitWorkspace::StripBeforeSave(UWorld* World)
{
	if (!IsModLevelWorld(World))
	{
		return;
	}
	for (AActor* A : World->PersistentLevel->Actors)
	{
		if (IsValid(A) && !A->HasAnyFlags(RF_Transient) && (A->IsA<ANavigationData>() || A->ActorHasTag(PreviewTag)))
		{
			A->SetFlags(RF_Transient);
			UE_LOG(LogTemp, Log, TEXT("HistoryModKit: %s is not saved with the MOD level (navigation data / kit working actor)"), *A->GetName());
		}
	}
}

bool FHistoryModKitWorkspace::BakeNavmesh(const FString& LevelPackage, bool bReopen, FString& OutMessage, int32* OutTiles)
{
	if (!GEditor || GEditor->PlayWorld)
	{
		OutMessage = TEXT("Stop Play-in-Editor first.");
		return false;
	}
	if (FHistoryModKitTools::GetModNameOfPackage(LevelPackage).IsEmpty())
	{
		OutMessage = FString::Printf(TEXT("%s is not a level of a MOD."), *LevelPackage);
		return false;
	}
	FScopedSlowTask Task(4.f, FText::Format(NSLOCTEXT("HistoryModKit", "BakingOf", "Baking the navmesh of {0}"), FText::FromString(FPackageName::GetShortName(LevelPackage))));
	Task.MakeDialog();

	// 1. The level is read from disk into the host: save the author's edits first (the save strips the working actors).
	bool bWorld = false;
	bool bKnown = false;
	if (UPackage* Pkg = FindPackage(nullptr, *LevelPackage))
	{
		if (UWorld* W = UWorld::FindWorldInPackage(Pkg))
		{
			bWorld = IsWorldLevel(W->PersistentLevel);
			bKnown = true;
		}
		if (Pkg->IsDirty() && !UEditorLoadingAndSavingUtils::SavePackages({ Pkg }, true))
		{
			OutMessage = FString::Printf(TEXT("Could not save %s before baking."), *LevelPackage);
			return false;
		}
	}
	if (!bKnown)
	{
		bWorld = FHistoryModKitTools::IsContinentLevelPackage(LevelPackage); // 12/10: by its content
	}

	// 2. The internal host map with the level as a sublevel (as the game and PackageMod load it).
	Task.EnterProgressFrame(1.f, NSLOCTEXT("HistoryModKit", "BakeStep1", "Loading the level as a sublevel"));
	UWorld* Host = nullptr;
	ULevel* Level = nullptr;
	{
		TGuardValue<bool> Guard(bKitSwitchingMaps, true);
		for (int32 Attempt = 0; Attempt < 2 && !Level; ++Attempt)
		{
			Host = UEditorLoadingAndSavingUtils::LoadMap(bWorld ? HostWorld : HostBattlefield);
			if (!Host)
			{
				OutMessage = TEXT("Could not open the kit's host map.");
				return false;
			}
			ULevelStreaming* S = UEditorLevelUtils::AddLevelToWorld(Host, *LevelPackage, ULevelStreamingAlwaysLoaded::StaticClass());
			ULevel* L = S ? S->GetLoadedLevel() : nullptr;
			if (!L)
			{
				CleanHost(Host, nullptr);
				OutMessage = FString::Printf(TEXT("Could not load %s as a sublevel."), *LevelPackage);
				return false;
			}
			if (IsWorldLevel(L) != bWorld)
			{
				// Guessed the kind from the name and it was wrong: use the other host.
				bWorld = !bWorld;
				UEditorLevelUtils::RemoveLevelFromWorld(L);
				CleanHost(Host, nullptr);
				continue;
			}
			Level = L;
		}
	}
	if (!Level)
	{
		OutMessage = FString::Printf(TEXT("Could not load %s as a sublevel."), *LevelPackage);
		return false;
	}

	// 3. Bounds and build.
	Task.EnterProgressFrame(1.f, NSLOCTEXT("HistoryModKit", "BakeStep2", "Building the navmesh"));
	bool bOk = true;
	if (!bWorld)
	{
		FString FitMessage;
		if (!FHistoryModKitTools::FitNavBoundsToMarker(Level, FitMessage))
		{
			OutMessage = FitMessage;
			bOk = false;
		}
	}
	else if (!HasOwnNavBounds(Level))
	{
		OutMessage = TEXT("This continent level has no NavMeshBoundsVolume. Place one around the walkable land and bake again.");
		bOk = false;
	}
	else
	{
		FString OffRoad;
		FHistoryModKitTools::FitOffRoadArea(Level, OffRoad); // the ground off the roads: NavArea_Obstacle
	}
	int32 Tiles = 0;
	if (bOk)
	{
		if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Host))
		{
			Nav->Build(); // blocks until the tiles are built
			// Writing the tiles into the sublevel's chunk normally happens on a later tick: do it now.
			for (TActorIterator<ARecastNavMesh> It(Host); It; ++It)
			{
				It->OnNavMeshGenerationFinished();
			}
		}
		FBox Box;
		Tiles = FHistoryModKitTools::GetLevelNavTileBounds(Level, Box);
		if (Tiles == 0)
		{
			OutMessage = TEXT("The bake made no navmesh tiles in this level. Make sure the NavMeshBoundsVolume covers ground that blocks navigation.");
			bOk = false;
		}
	}

	// 4. Save only the level; the host is never saved.
	Task.EnterProgressFrame(1.f, NSLOCTEXT("HistoryModKit", "BakeStep3", "Saving the level"));
	UPackage* LevelPkg = Level->GetOutermost();
	if (bOk && !UEditorLoadingAndSavingUtils::SavePackages({ LevelPkg }, false))
	{
		OutMessage = FString::Printf(TEXT("Could not save %s."), *LevelPackage);
		bOk = false;
	}
	if (bOk)
	{
		FHistoryModKitTools::RecordNavBake(Level); // the check then notices if this navmesh is lost or rebuilt another way
	}
	if (!bOk)
	{
		LevelPkg->SetDirtyFlag(false); // the bake failed: drop the fitted volume (the level on disk is unchanged)
	}
	{
		TGuardValue<bool> Guard(bKitSwitchingMaps, true);
		UEditorLevelUtils::RemoveLevelFromWorld(Level);
		CleanHost(Host, nullptr);
	}
	if (OutTiles) *OutTiles = Tiles;
	if (bOk)
	{
		OutMessage = FString::Printf(TEXT("Baked %d navmesh tiles into %s and saved it."), Tiles, *FPackageName::GetShortName(LevelPackage));
	}

	// 5. Back to the author's level, opened directly.
	Task.EnterProgressFrame(1.f, NSLOCTEXT("HistoryModKit", "BakeStep4", "Opening the level again"));
	if (bReopen)
	{
		UEditorLoadingAndSavingUtils::LoadMap(LevelPackage);
	}
	return bOk;
}

bool FHistoryModKitWorkspace::SetNavigationAutoUpdate(bool bEnable)
{
	ULevelEditorMiscSettings* Misc = GetMutableDefault<ULevelEditorMiscSettings>();
	const bool bWas = Misc->bNavigationAutoUpdate;
	Misc->bNavigationAutoUpdate = bEnable; // session only: not SaveConfig()
	if (GEditor)
	{
		if (UWorld* W = GEditor->GetEditorWorldContext().World())
		{
			UNavigationSystemV1::SetNavigationAutoUpdateEnabled(bEnable, W->GetNavigationSystem());
		}
	}
	UE_LOG(LogTemp, Log, TEXT("HistoryModKit: Update Navigation Automatically %s (was %s)"), bEnable ? TEXT("on") : TEXT("off"), bWas ? TEXT("on") : TEXT("off"));
	return bWas;
}
