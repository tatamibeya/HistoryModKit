#include "HistoryModKitWorkspace.h"
#include "HistoryModKitTools.h"
#include "HistoryModKitSettings.h"
#include "HistoryModMarker.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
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
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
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
bool FHistoryModKitWorkspace::bWorkingNavPending = false;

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
		// 12/18: counted in ticks, not seconds. A message box (Bake Navmesh's "Baked ... tiles") stops the ticks for as long as
		// it is open; with a time limit the build was never asked for after it, and the navmesh stayed empty (nothing with P).
		TWeakObjectPtr<ARecastNavMesh> Weak(Nav);
		TSharedRef<int32> Ticks = MakeShared<int32>(0);
		bWorkingNavPending = true;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Ticks](float)
		{
			ARecastNavMesh* N = Weak.Get();
			if (!N || ++*Ticks > 600)
			{
				bWorkingNavPending = false;
				return false;
			}
			if (!N->IsRegistered()) return true;
			N->RebuildAll();
			bWorkingNavPending = false;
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

// --- Package MOD: check the levels that are not open ------------------------------------------------------------------

namespace
{
	FString LevelCheckFile(const FString& LevelPackage)
	{
		return FPaths::ProjectSavedDir() / TEXT("KitPrecheck") / (LevelPackage.Replace(TEXT("/"), TEXT("_")) + TEXT(".json"));
	}

	/**
	 * What the result of a level check depends on: the level and the MOD's JSON files (by content: packaging writes them again
	 * without a change), every asset of the MOD the level uses (size and time), and the kit itself.
	 */
	FString LevelCheckKey(const FString& LevelPackage)
	{
		FString Text;
		auto AddFile = [&Text](const FString& File, bool bContent)
		{
			if (bContent)
			{
				Text += FString::Printf(TEXT("%s|%s\n"), *FPaths::GetCleanFilename(File), *LexToString(FMD5Hash::HashFile(*File)));
			}
			else
			{
				const FFileStatData S = IFileManager::Get().GetStatData(*File);
				Text += FString::Printf(TEXT("%s|%lld|%lld\n"), *FPaths::GetCleanFilename(File), S.FileSize, S.ModificationTime.GetTicks());
			}
		};
		FString File;
		if (!FPackageName::DoesPackageExist(LevelPackage, &File)) return FString();
		AddFile(File, true);
		AddFile(FModuleManager::Get().GetModuleFilename(TEXT("HistoryModKitEditor")), false);
		AddFile(FModuleManager::Get().GetModuleFilename(TEXT("HistoryModMarkers")), false);

		const FString Mod = FHistoryModKitTools::GetModNameOfPackage(LevelPackage);
		TArray<FString> ModFiles;
		IFileManager::Get().FindFilesRecursive(ModFiles, *FHistoryModKitTools::GetModFilesDir(Mod), TEXT("*"), true, false);
		ModFiles.Sort();
		for (const FString& F : ModFiles) AddFile(F, FPaths::GetExtension(F).Equals(TEXT("json"), ESearchCase::IgnoreCase));

		const FString Root = TEXT("/") + Mod + TEXT("/");
		IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
		AR.ScanPathsSynchronous({ TEXT("/") + Mod }, true);
		TSet<FName> Seen = { FName(*LevelPackage) };
		TArray<FName> Queue = Seen.Array();
		while (Queue.Num() > 0)
		{
			TArray<FName> Deps;
			AR.GetDependencies(Queue.Pop(EAllowShrinking::No), Deps);
			for (const FName& D : Deps)
			{
				if (Seen.Contains(D) || !D.ToString().StartsWith(Root)) continue;
				Seen.Add(D);
				Queue.Add(D);
			}
		}
		TArray<FString> Names;
		for (const FName& N : Seen) Names.Add(N.ToString());
		Names.Sort();
		for (const FString& N : Names)
		{
			FString F;
			if (N == LevelPackage) continue;
			if (FPackageName::DoesPackageExist(N, &F)) AddFile(F, false); else Text += N + TEXT("|missing\n");
		}
		return FMD5::HashBytes(reinterpret_cast<const uint8*>(*Text), Text.Len() * sizeof(TCHAR));
	}

	void SaveLevelCheck(const FHistoryLevelCheck& Check, const FString& Key)
	{
		TArray<TSharedPtr<FJsonValue>> List;
		for (int32 i = 0; i < Check.Issues.Num(); ++i)
		{
			const FHistoryMarkerIssue& I = Check.Issues[i];
			TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetNumberField(TEXT("Severity"), static_cast<int32>(I.Severity));
			O->SetStringField(TEXT("Code"), I.Code);
			O->SetStringField(TEXT("Message"), I.Message);
			O->SetStringField(TEXT("Asset"), I.Asset.ToString());
			O->SetStringField(TEXT("Label"), Check.Labels[i]);
			O->SetStringField(TEXT("Actor"), Check.ActorPaths[i].ToString());
			List.Add(MakeShared<FJsonValueObject>(O));
		}
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("Key"), Key);
		Root->SetArrayField(TEXT("Issues"), List);
		FString Text;
		FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *LevelCheckFile(Check.LevelPackage), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
}

namespace
{
	/**
	 * Saved: findings with the navmesh saved in the level; Rebuilt: with one built from the ground as it is now.
	 * What is about the saved navmesh itself comes from Saved. A battlefield's saved navmesh must be right too (step 2 of
	 * PackageMod stops for it), a continent's only after step 3 has baked it again.
	 */
	TArray<FHistoryMarkerIssue> MergeLevelChecks(const TArray<FHistoryMarkerIssue>& Saved, const TArray<FHistoryMarkerIssue>& Rebuilt, bool bWorld)
	{
		auto IsAboutSaved = [](const FHistoryMarkerIssue& I)
		{
			for (const TCHAR* End : { TEXT("-NAV-LOST"), TEXT("-NAV-REBUILT"), TEXT("-NAV-NOCHUNK"), TEXT("-NAV-NOTILES"), TEXT("-NAV-TILES") })
			{
				if (I.Code.EndsWith(End)) return true;
			}
			return false;
		};
		TArray<FHistoryMarkerIssue> Out;
		for (const FHistoryMarkerIssue& I : Saved)
		{
			if (!bWorld || IsAboutSaved(I)) Out.Add(I);
		}
		for (const FHistoryMarkerIssue& I : Rebuilt)
		{
			if (IsAboutSaved(I)) continue;
			const bool bThere = !bWorld && Saved.ContainsByPredicate([&I](const FHistoryMarkerIssue& S) { return S.Code == I.Code && S.Message == I.Message && S.Actor == I.Actor; });
			if (!bThere) Out.Add(I);
		}
		return Out;
	}
}

bool FHistoryModKitWorkspace::LoadLevelCheck(FHistoryLevelCheck& Check)
{
	FString Text, Key;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!FFileHelper::LoadFileToString(Text, *LevelCheckFile(Check.LevelPackage)) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)
		|| !Root.IsValid() || !Root->TryGetStringField(TEXT("Key"), Key) || Key.IsEmpty() || !Root->TryGetArrayField(TEXT("Issues"), List)
		|| Key != LevelCheckKey(Check.LevelPackage))
	{
		return false;
	}
	TArray<FHistoryMarkerIssue> Issues;
	TArray<FString> Labels;
	TArray<FSoftObjectPath> ActorPaths;
	for (const TSharedPtr<FJsonValue>& V : *List)
	{
		const TSharedPtr<FJsonObject>* O = nullptr;
		int32 Severity = 0;
		FHistoryMarkerIssue I;
		FString Asset, Label, Actor;
		if (!V.IsValid() || !V->TryGetObject(O) || !(*O)->TryGetNumberField(TEXT("Severity"), Severity) || !(*O)->TryGetStringField(TEXT("Code"), I.Code)
			|| !(*O)->TryGetStringField(TEXT("Message"), I.Message))
		{
			return false;
		}
		(*O)->TryGetStringField(TEXT("Asset"), Asset);
		(*O)->TryGetStringField(TEXT("Label"), Label);
		(*O)->TryGetStringField(TEXT("Actor"), Actor);
		I.Severity = static_cast<EHistoryIssueSeverity>(Severity);
		if (!Asset.IsEmpty()) I.Asset = FSoftObjectPath(Asset);
		Issues.Add(I);
		Labels.Add(Label);
		ActorPaths.Add(FSoftObjectPath(Actor));
	}
	Check.Issues = MoveTemp(Issues);
	Check.Labels = MoveTemp(Labels);
	Check.ActorPaths = MoveTemp(ActorPaths);
	Check.bChecked = true;
	Check.bFromCache = true;
	return true;
}

void FHistoryModKitWorkspace::CheckLevels(const TArray<FHistoryLevelCheck*>& Checks, const FString& Reopen)
{
	if (!GEditor || GEditor->PlayWorld || Checks.Num() == 0) return;
	FScopedSlowTask Task(Checks.Num() + 1.f, NSLOCTEXT("HistoryModKit", "PrecheckLevels", "Checking every level of the MOD"));
	Task.MakeDialog();
	// Off before the host opens: a level then keeps the navmesh it was baked with (that is what is checked). With auto update on,
	// the host starts building an empty navmesh of its own when it opens, and finishing that throws the level's tiles away.
	const bool bAutoBefore = SetNavigationAutoUpdate(false);
	int32 Index = 0;
	for (FHistoryLevelCheck* Check : Checks)
	{
		const FString Short = FPackageName::GetShortName(Check->LevelPackage);
		Task.EnterProgressFrame(1.f, FText::Format(NSLOCTEXT("HistoryModKit", "PrecheckLevelStep", "Checking the MOD's levels: {0} ({1} of {2})"),
			FText::FromString(Short), FText::AsNumber(++Index), FText::AsNumber(Checks.Num())));
		const double Start = FPlatformTime::Seconds();
		const FString Key = LevelCheckKey(Check->LevelPackage);
		TGuardValue<bool> Guard(bKitSwitchingMaps, true);
		const bool bWorld = FHistoryModKitTools::IsContinentLevelPackage(Check->LevelPackage);
		UWorld* Host = UEditorLoadingAndSavingUtils::LoadMap(bWorld ? HostWorld : HostBattlefield);
		if (!Host) continue;
		ULevelStreaming* S = UEditorLevelUtils::AddLevelToWorld(Host, *Check->LevelPackage, ULevelStreamingAlwaysLoaded::StaticClass());
		if (ULevel* Level = S ? S->GetLoadedLevel() : nullptr)
		{
			FAssetCompilingManager::Get().FinishAllCompilation(); // collision of meshes still being built
			// The host's navmesh is registered on a tick of the navigation system; then the level's tiles go into it.
			if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Host))
			{
				for (int32 i = 0; i < 3; ++i) Nav->Tick(0.1f);
			}
			for (TActorIterator<ARecastNavMesh> It(Host); It; ++It) It->OnStreamingLevelAdded(Level, Host);
			const FString SpotJson = FHistoryModKitTools::GetModFilesDir(FHistoryModKitTools::GetModNameOfPackage(Check->LevelPackage)) / TEXT("Json") / TEXT("DT_SpotList.json");
			auto Run = [&](TArray<FHistoryMarkerIssue>& Out)
			{
				if (bWorld) FHistoryModKitTools::CheckWorldLevel(Host, Level, FPaths::FileExists(SpotJson) ? SpotJson : FString(), Out);
				else FHistoryModKitTools::CheckBattlefieldLevel(Host, Level, Out);
			};
			TArray<FHistoryMarkerIssue> Saved, Rebuilt;
			Run(Saved);
			// Again with a navmesh built from the ground as it is now: step 3 of PackageMod bakes a new one, so the saved one (it can
			// be older than the author's last changes) must not decide alone. In memory only, the level is not saved.
			if (UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Host))
			{
				Nav->Build();
				for (TActorIterator<ARecastNavMesh> It(Host); It; ++It) It->OnNavMeshGenerationFinished();
			}
			Run(Rebuilt);
			Check->Issues = MergeLevelChecks(Saved, Rebuilt, bWorld);
			for (FHistoryMarkerIssue& I : Check->Issues)
			{
				const AActor* A = I.Actor.Get();
				Check->Labels.Add(A ? A->GetActorLabel() : FString());
				Check->ActorPaths.Add(FSoftObjectPath(A));
				I.Actor = nullptr; // gone with the host map
			}
			Check->bChecked = true;
			if (!Key.IsEmpty()) SaveLevelCheck(*Check, Key);
			UEditorLevelUtils::RemoveLevelFromWorld(Level);
		}
		CleanHost(Host, nullptr);
		UE_LOG(LogTemp, Log, TEXT("HistoryModKit: pre-check of %s: %s, %.1f s"), *Check->LevelPackage, Check->bChecked ? TEXT("checked") : TEXT("could not load"), FPlatformTime::Seconds() - Start);
	}
	SetNavigationAutoUpdate(bAutoBefore);
	Task.EnterProgressFrame(1.f, NSLOCTEXT("HistoryModKit", "BakeStep4", "Opening the level again"));
	if (FPackageName::DoesPackageExist(Reopen)) UEditorLoadingAndSavingUtils::LoadMap(Reopen);
	else UEditorLoadingAndSavingUtils::NewBlankMap(false);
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
