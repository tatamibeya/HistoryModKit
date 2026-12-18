#include "HistoryModKitTools.h"
#include "HistoryModKitWorkspace.h"
#include "HistoryMarkerNaming.h"
#include "HistoryModKitSettings.h"
#include "HistoryModMarker.h"
#include "HistoryMarkerRules.h"
#include "HistoryRoadNavSpline.h"
#include "HistoryRoadFromLandscape.h"
#include "HistorySpotLookPreview.h"
#include "HistorySpotNav.h"
#include "HistoryBattlementCollision.h"
#include "Components/BoxComponent.h"
#include "Engine/CollisionProfile.h"
#include "ScopedTransaction.h"
#include "Engine/OverlapResult.h"
#include "Components/SplineComponent.h"
#include "NavAreas/NavArea.h"

#include "AI/NavigationSystemBase.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "IO/IoDispatcher.h"
#include "IPlatformFilePak.h"
#include "Animation/AnimSequence.h"
#include "Components/LightComponentBase.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/Light.h"
#include "Engine/SkeletalMesh.h"
#include "FileHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavModifierVolume.h"
#include "NavAreas/NavArea_Obstacle.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshDataChunk.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Animation/Skeleton.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Builders/CubeBuilder.h"
#include "Engine/Brush.h"
#include "Components/BrushComponent.h"
#include "Model.h"
#include "Engine/Polys.h"
#include "Editor.h"
#include "BSPOps.h"
#include "LevelUtils.h"
#include "Landscape.h"
#include "LandscapeProxy.h"
#include "LandscapeInfo.h"
#include "InstancedFoliageActor.h"
#include "InstancedFoliage.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "Engine/Texture2D.h"
#include "Detour/DetourNavMesh.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialParameterCollection.h"
#include "TextureCompiler.h"
#include "Internationalization/Regex.h"
#include "Internationalization/Culture.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogHistoryModKit, Log, All);

namespace HistoryKit
{
	const TCHAR* KitPluginName = TEXT("HistoryModKit");

	void Add(TArray<FHistoryMarkerIssue>& Out, EHistoryIssueSeverity Sev, const TCHAR* Code, const FString& Msg, const AActor* Actor = nullptr)
	{
		Out.Emplace(Sev, Code, Msg, Actor);
	}

	// Addendum 34 (defined at the end of this file).
	void CheckSpotLookGlbs(ULevel* Level, const FString& Mod, TArray<FHistoryMarkerIssue>& Out, bool bAtPackage);
	void CheckSandbox(ULevel* Level, const FString& Mod, const FString& SpotJsonPath, TArray<FHistoryMarkerIssue>& Out);
	void CheckSpotMeshNav(ULevel* Level, TArray<FHistoryMarkerIssue>& Out);

	bool LoadJsonObject(const FString& Path, TSharedPtr<FJsonObject>& OutObj, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("Cannot read: %s"), *Path);
			return false;
		}
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, OutObj) || !OutObj.IsValid())
		{
			OutError = FString::Printf(TEXT("The JSON is not written correctly: %s (%s)"), *Path, *Reader->GetErrorMessage());
			return false;
		}
		return true;
	}

	/** 12/9: "World.json, line 22 column 14: ..." with the hint for the usual mistake (a \ in a path). */
	FString JsonParseMessage(const FString& Path, const FString& LoadError)
	{
		FString Why = LoadError;
		int32 Open = INDEX_NONE;
		if (LoadError.FindLastChar(TEXT('('), Open) && LoadError.EndsWith(TEXT(")"))) Why = LoadError.Mid(Open + 1, LoadError.Len() - Open - 2);
		return FString::Printf(TEXT("%s is not written correctly, so nothing in it was read (%s). In JSON a \\ starts a special character: write paths with / (Map/MyMap.png) or double the \\ (Map\\\\MyMap.png)."), *FPaths::GetCleanFilename(Path), *Why);
	}

	bool IsUtf16File(const FString& Path)
	{
		TArray<uint8> Head;
		if (!FFileHelper::LoadFileToArray(Head, *Path) || Head.Num() < 2)
		{
			return false;
		}
		return (Head[0] == 0xFF && Head[1] == 0xFE) || (Head[0] == 0xFE && Head[1] == 0xFF);
	}

	FString ToJsonString(const TSharedRef<FJsonObject>& Obj)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Obj, Writer);
		return Out;
	}

	FString ToJsonString(const TArray<TSharedPtr<FJsonValue>>& Arr)
	{
		FString Out;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Arr, Writer);
		return Out;
	}

	bool SaveText(const FString& Path, const FString& Text, bool bUtf16 = false)
	{
		return FFileHelper::SaveStringToFile(Text, *Path, bUtf16 ? FFileHelper::EEncodingOptions::ForceUnicode : FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	TSharedRef<FJsonObject> Vec(const FVector& V)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("X"), V.X);
		O->SetNumberField(TEXT("Y"), V.Y);
		O->SetNumberField(TEXT("Z"), V.Z);
		return O;
	}

	TSharedRef<FJsonObject> Quat(const FQuat& Q)
	{
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("X"), Q.X);
		O->SetNumberField(TEXT("Y"), Q.Y);
		O->SetNumberField(TEXT("Z"), Q.Z);
		O->SetNumberField(TEXT("W"), Q.W);
		return O;
	}

	bool ReadVec(const TSharedPtr<FJsonObject>& O, FVector& Out)
	{
		double X, Y, Z;
		if (O.IsValid() && O->TryGetNumberField(TEXT("X"), X) && O->TryGetNumberField(TEXT("Y"), Y) && O->TryGetNumberField(TEXT("Z"), Z))
		{
			Out = FVector(X, Y, Z);
			return true;
		}
		return false;
	}

	bool IsValidModName(const FString& Name)
	{
		if (Name.Len() < 3 || Name.Len() > 48 || !FChar::IsAlpha(Name[0]))
		{
			return false;
		}
		for (TCHAR C : Name)
		{
			if (!(FChar::IsAlnum(C) || C == TEXT('_')) || C > 127)
			{
				return false;
			}
		}
		return Name != KitPluginName;
	}

	/** History body skeleton definition (71 bones: the UE4 Mannequin's 68 + breast_l, breast_r, belly of the game body SKEL_CC_Male; names + parents), from Config/HistoryModKit/MannequinSkeleton.json (decision 38 A:
	    humanoid MOD parts are skinned to the UE4 Mannequin and follow the soldier by Leader Pose, bone names must match). */
	struct FBoneDef { FName Name; FName Parent; };
	const TArray<FBoneDef>* GetMannequinDef()
	{
		static TArray<FBoneDef> Def;
		static bool bLoaded = false;
		if (!bLoaded)
		{
			bLoaded = true;
			const FString Path = FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("MannequinSkeleton.json");
			TSharedPtr<FJsonObject> Obj;
			FString Err;
			if (FPaths::FileExists(Path) && LoadJsonObject(Path, Obj, Err))
			{
				const TArray<TSharedPtr<FJsonValue>>* Bones;
				if (Obj->TryGetArrayField(TEXT("Bones"), Bones))
				{
					for (const TSharedPtr<FJsonValue>& V : *Bones)
					{
						const TSharedPtr<FJsonObject> B = V->AsObject();
						if (B.IsValid())
						{
							Def.Add({ FName(*B->GetStringField(TEXT("Name"))), FName(*B->GetStringField(TEXT("Parent"))) });
						}
					}
				}
			}
		}
		return Def.Num() > 0 ? &Def : nullptr;
	}

	/** Bones refused even if listed in the definition. None since 12/7: breast_l / breast_r / belly of the game body (SKEL_CC_Male) are allowed (68 -> 71). */
	bool IsRefusedBoneName(const FName& Name)
	{
		return false;
	}

	/** Bone name -> parent name (NAME_None for the root) of the UE4 Mannequin. Empty when the definition file is missing. */
	const TMap<FName, FName>& GetMannequinParentMap()
	{
		static TMap<FName, FName> Map;
		static bool bBuilt = false;
		if (!bBuilt)
		{
			bBuilt = true;
			if (const TArray<FBoneDef>* Def = GetMannequinDef())
			{
				for (const FBoneDef& B : *Def)
				{
					if (!IsRefusedBoneName(B.Name))
					{
						Map.Add(B.Name, B.Parent);
					}
				}
			}
		}
		return Map;
	}

	/** Pure subset rule on a bone list (Names[i] has parent Parents[i], NAME_None for a root). Used by the skeleton check and its self-test. */
	bool AreBonesMannequinSubset(const TArray<FName>& Names, const TArray<FName>& Parents, const TMap<FName, FName>& Mannequin, FString& OutWhy)
	{
		for (int32 i = 0; i < Names.Num(); ++i)
		{
			const FName& Name = Names[i];
			const FName& Parent = Parents.IsValidIndex(i) ? Parents[i] : NAME_None;
			const FName* Expected = IsRefusedBoneName(Name) ? nullptr : Mannequin.Find(Name);
			if (!Expected)
			{
				OutWhy = FString::Printf(TEXT("Bone %s is not in the History body skeleton (the 71 bones of HistoryBody_Reference.glb)"), *Name.ToString());
				return false;
			}
			if (Parent != *Expected)
			{
				OutWhy = FString::Printf(TEXT("The parent of bone %s is %s (in the History body skeleton: %s)"), *Name.ToString(),
					Parent.IsNone() ? TEXT("none") : *Parent.ToString(), Expected->IsNone() ? TEXT("none") : *Expected->ToString());
				return false;
			}
		}
		return true;
	}

	/**
	 * Subset rule (spec 7th ed. addendum, decision 38 A): every bone of the skeleton must be one of the History body's 71 bones (UE4 Mannequin
	 * + breast_l / breast_r / belly) with the same name and the same parent. Fewer bones are fine (e.g. no ik_* bones).
	 */
	bool IsMannequinCompatible(const USkeleton* Skeleton, FString& OutWhy)
	{
		const TMap<FName, FName>& Mannequin = GetMannequinParentMap();
		if (Mannequin.Num() == 0)
		{
			OutWhy = TEXT("The History body skeleton definition (Config/HistoryModKit/MannequinSkeleton.json) is missing from the kit. Get the kit again or restore that file.");
			return false;
		}
		if (!Skeleton)
		{
			OutWhy = TEXT("No skeleton");
			return false;
		}
		const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
		TArray<FName> Names, Parents;
		for (int32 i = 0; i < Ref.GetRawBoneNum(); ++i)
		{
			const int32 ParentIndex = Ref.GetRawParentIndex(i);
			Names.Add(Ref.GetBoneName(i));
			Parents.Add(ParentIndex == INDEX_NONE ? NAME_None : Ref.GetBoneName(ParentIndex));
		}
		return AreBonesMannequinSubset(Names, Parents, Mannequin, OutWhy);
	}

	UNavigationSystemV1* GetNav(UWorld* World)
	{
		return World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	}

	bool OnNav(UNavigationSystemV1* Nav, const FVector& P, const FVector& Extent)
	{
		FNavLocation Out;
		return Nav && Nav->ProjectPointToNavigation(P, Out, Extent);
	}

	/**
	 * 12/18: where a walking path leaves the green ground. On a continent the ground off the roads is NavArea_Obstacle (cost
	 * DefaultCost of the area, 1,000,000 per cm in the engine), roads and the ground around the spots are NavArea_Default, so a
	 * path keeps to green ground wherever green ground joins its two ends. Returns the length (cm) walked on NavArea_Obstacle, from
	 * the cost of each polygon of the path's corridor (cost = distance x area cost), and the stretches (first and last point
	 * on NavArea_Obstacle, sampled every 2 m along the path), the longest first.
	 */
	struct FOffRoadStretch
	{
		FVector From = FVector::ZeroVector;
		FVector To = FVector::ZeroVector;
		double Length = 0.0;
	};
	double OffRoadLength(const ARecastNavMesh* Recast, const FNavigationPath& Path, TArray<FOffRoadStretch>* OutStretches)
	{
		const FNavMeshPath* MP = Path.CastPath<FNavMeshPath>();
		const double ObstacleCost = FMath::Max(2.0, (double)GetDefault<UNavArea_Obstacle>()->DefaultCost);
		if (!MP || !Recast || MP->PathCorridor.Num() != MP->PathCorridorCost.Num())
		{
			return 0.0;
		}
		double Off = 0.0;
		for (int32 i = 0; i < MP->PathCorridor.Num(); ++i)
		{
			const UClass* Area = Recast->GetAreaClass(Recast->GetPolyAreaID(MP->PathCorridor[i]));
			if (Area && Area->IsChildOf(UNavArea_Obstacle::StaticClass()))
			{
				Off += MP->PathCorridorCost[i] / ObstacleCost;
			}
		}
		if (OutStretches && Off > 0.0)
		{
			const TArray<FNavPathPoint>& Pts = Path.GetPathPoints();
			const FVector Ext(50.f, 50.f, 300.f);
			bool bIn = false;
			FVector Last = FVector::ZeroVector;
			for (int32 i = 0; i + 1 < Pts.Num(); ++i)
			{
				const FVector A = Pts[i].Location, B = Pts[i + 1].Location;
				const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector::Dist(A, B) / 200.0));
				for (int32 s = 0; s <= Steps; ++s)
				{
					const FVector P = FMath::Lerp(A, B, (double)s / Steps);
					const NavNodeRef Ref = Recast->FindNearestPoly(P, Ext);
					const UClass* Area = Ref != INVALID_NAVNODEREF ? Recast->GetAreaClass(Recast->GetPolyAreaID(Ref)) : nullptr;
					const bool bOff = Area && Area->IsChildOf(UNavArea_Obstacle::StaticClass());
					if (bOff && !bIn)
					{
						OutStretches->Add({ P, P, 0.0 });
					}
					else if (bOff)
					{
						OutStretches->Last().Length += FVector::Dist(Last, P);
						OutStretches->Last().To = P;
					}
					bIn = bOff;
					Last = P;
				}
			}
			OutStretches->Sort([](const FOffRoadStretch& X, const FOffRoadStretch& Y) { return X.Length > Y.Length; });
		}
		return Off;
	}

	bool HasGround(UWorld* World, const FVector& P)
	{
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitGround), true);
		return World->LineTraceSingleByChannel(Hit, P + FVector(0, 0, HistoryMarkerConstants::SpawnTraceUp), P - FVector(0, 0, HistoryMarkerConstants::SpawnTraceDown), ECC_Visibility, Params);
	}

	/** A hit counts as a floor when the navmesh lies on it (tight vertical extent, so a ceiling above a floor is not taken). */
	const FVector FloorNavExtent(50.f, 50.f, 100.f);

	/**
	 * Walks a Visibility ray from From to To through everything that has no navmesh on it (a ceiling, roof, beam or awning)
	 * and gives the navmesh point of the first floor hit (bLast: of the last one, the one nearest To).
	 */
	bool FindNavFloor(UWorld* World, UNavigationSystemV1* Nav, const FVector& From, const FVector& To, bool bLast, FVector& OutPoint)
	{
		if (!Nav)
		{
			return false;
		}
		FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitGround), true);
		const FVector Dir = (To - From).GetSafeNormal();
		FVector Start = From;
		bool bFound = false;
		for (int32 i = 0; i < 32; ++i)
		{
			FHitResult Hit;
			if (!World->LineTraceSingleByChannel(Hit, Start, To, ECC_Visibility, Params))
			{
				break;
			}
			FNavLocation NavLoc;
			if (Nav->ProjectPointToNavigation(Hit.ImpactPoint, NavLoc, FloorNavExtent))
			{
				OutPoint = NavLoc.Location;
				bFound = true;
				if (!bLast)
				{
					return true;
				}
			}
			Start = Hit.ImpactPoint + Dir;  // pass through and go on (a ray that starts inside a body does not hit it again)
		}
		return bFound;
	}

	/**
	 * Where soldiers of a spawn marker stand: the marker may float above the floor and the soldiers fall onto it. In a
	 * layered scene the floor is the nearest one with navmesh below the marker (down to 50 m, the base's range); anything
	 * without navmesh on the way (a ceiling, a roof) is passed through. Only when there is none below, the 5 m above the
	 * marker is searched (a marker sunk into the floor), taking the floor nearest the marker. With no navmesh floor at all
	 * the first ground hit is returned (BF-NAV-OFF then reports it; no ground at all is BF-NOGROUND).
	 */
	FVector SpawnGroundPoint(UWorld* World, const FVector& P)
	{
		UNavigationSystemV1* Nav = GetNav(World);
		FVector Floor;
		if (FindNavFloor(World, Nav, P, P - FVector(0, 0, HistoryMarkerConstants::SpawnTraceDown), false, Floor)
			|| FindNavFloor(World, Nav, P + FVector(0, 0, HistoryMarkerConstants::SpawnTraceUp), P, true, Floor))
		{
			return Floor;
		}
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitGround), true);
		if (World->LineTraceSingleByChannel(Hit, P + FVector(0, 0, HistoryMarkerConstants::SpawnTraceUp), P - FVector(0, 0, HistoryMarkerConstants::SpawnTraceDown), ECC_Visibility, Params))
		{
			return Hit.ImpactPoint;
		}
		return P;
	}

	/**
	 * Navmesh point of a placed point (defence area, archer point, gate attack point, duel position) in a layered scene:
	 * the nearest navmesh floor at or below P (down to Down; anything without navmesh on the way, a ceiling or a roof, is
	 * passed through), else the one nearest P within Up above (a point sunk into the floor). A floor above is never taken
	 * while there is one below. False when neither is found (the caller then falls back to a plain projection).
	 */
	bool PlacedNavPoint(UWorld* World, UNavigationSystemV1* Nav, const FVector& P, float Down, float Up, FVector& OutPoint)
	{
		const FVector Tol(0.f, 0.f, 20.f); // a point drawn on the floor surface (or a hair under it) still finds that floor
		return FindNavFloor(World, Nav, P + Tol, P - FVector(0.f, 0.f, Down), false, OutPoint)
			|| FindNavFloor(World, Nav, P + FVector(0.f, 0.f, Up), P + Tol, true, OutPoint);
	}

	ARecastNavMesh* FindRecast(UWorld* World)
	{
		for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}

	/** Tiles actually baked into this level: the sum of GetNumTiles() over its Recast nav data chunks (not an estimate). */
	int32 CountLevelNavTiles(const ULevel* Level, int32* OutChunks = nullptr)
	{
		int32 Tiles = 0, Chunks = 0;
		for (const UNavigationDataChunk* C : Level->NavDataChunks)
		{
			if (const URecastNavMeshDataChunk* R = Cast<URecastNavMeshDataChunk>(C))
			{
				Tiles += R->GetNumTiles();
				++Chunks;
			}
		}
		if (OutChunks) *OutChunks = Chunks;
		return Tiles;
	}

	/** The level's own NavMeshBoundsVolume (a volume in the host map bakes into the host, leaving the level's chunk empty). */
	bool LevelHasNavBounds(const ULevel* Level)
	{
		for (const AActor* A : Level->Actors)
		{
			if (IsValid(A) && A->IsA<ANavMeshBoundsVolume>()) return true;
		}
		return false;
	}

	float GetNavTileSize(UWorld* World)
	{
		if (const ARecastNavMesh* R = FindRecast(World)) return R->TileSizeUU;
		return GetDefault<ARecastNavMesh>()->TileSizeUU;
	}

	// --- Record of the last "Bake Navmesh" (U6): finds a baked navmesh that was lost or rebuilt another way afterwards -----

	/** Where the kit keeps its bake records for a MOD (on this PC, not shipped): Plugins/<MOD>/Saved/HistoryModKit/NavBake.json. */
	FString NavBakeRecordPath(const FString& ModName)
	{
		return FHistoryModKitTools::GetModPluginDir(ModName) / TEXT("Saved") / TEXT("HistoryModKit") / TEXT("NavBake.json");
	}

	/**
	 * Fingerprint of the navmesh saved in the level: each tile's grid cell, layer, polygon / vertex counts and bounds (to the
	 * cm). Not a hash of the raw tile bytes: Detour writes the links between tiles into them when they are attached.
	 */
	FString NavChunkFingerprint(const ULevel* Level, int32& OutTiles)
	{
		TArray<FString> Parts;
		for (const UNavigationDataChunk* C : Level->NavDataChunks)
		{
			const URecastNavMeshDataChunk* R = Cast<URecastNavMeshDataChunk>(C);
			if (!R) continue;
			for (const FRecastTileData& T : R->GetTiles())
			{
				if (!T.TileRawData.IsValid() || !T.TileRawData->RawData) continue;
				const dtMeshHeader* H = reinterpret_cast<const dtMeshHeader*>(T.TileRawData->RawData);
				Parts.Add(FString::Printf(TEXT("%d,%d,%d,%d,%d,%d,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f"), H->x, H->y, H->layer, H->polyCount, H->vertCount, H->detailMeshCount,
					H->bmin[0], H->bmin[1], H->bmin[2], H->bmax[0], H->bmax[1], H->bmax[2]));
			}
		}
		Parts.Sort();
		OutTiles = Parts.Num();
		return FString::Printf(TEXT("%08X"), FCrc::StrCrc32(*FString::Join(Parts, TEXT(";"))));
	}

	/** The record of this level's last bake with the kit's menu, if any. */
	bool FindNavBakeRecord(const FString& LevelPackage, FString& OutFingerprint, int32& OutTiles, FString& OutWhen)
	{
		const FString Mod = FHistoryModKitTools::GetModNameOfPackage(LevelPackage);
		TSharedPtr<FJsonObject> Root;
		FString Err;
		if (Mod.IsEmpty() || !FPaths::FileExists(NavBakeRecordPath(Mod)) || !LoadJsonObject(NavBakeRecordPath(Mod), Root, Err)) return false;
		const TSharedPtr<FJsonObject>* Rec = nullptr;
		if (!Root->TryGetObjectField(LevelPackage, Rec)) return false;
		(*Rec)->TryGetStringField(TEXT("Fingerprint"), OutFingerprint);
		double N = 0; (*Rec)->TryGetNumberField(TEXT("Tiles"), N); OutTiles = (int32)N;
		(*Rec)->TryGetStringField(TEXT("Baked"), OutWhen);
		return !OutFingerprint.IsEmpty();
	}

	/** U6: the navmesh in the level is not the one "Bake Navmesh" saved (lost, or rebuilt by Build Paths / another bake). */
	/** Returns true when it reported NAV-LOST (then the plain NAV-NOCHUNK / NAV-NOTILES error is not repeated). */
	bool CheckNavBakeRecord(ULevel* Level, const TCHAR* Prefix, int32 Chunks, TArray<FHistoryMarkerIssue>& Out)
	{
		if (FHistoryModKitTools::bPackageCheck) return false; // PackageMod rebakes the moved copy on purpose
		const FString Package = Level->GetOutermost()->GetName();
		FString Want, When;
		int32 WantTiles = 0;
		if (!FindNavBakeRecord(Package, Want, WantTiles, When)) return false;
		int32 Tiles = 0;
		const FString Have = NavChunkFingerprint(Level, Tiles);
		if (Chunks == 0 || Tiles == 0)
		{
			Add(Out, EHistoryIssueSeverity::Error, *FString::Printf(TEXT("%s-NAV-LOST"), Prefix), FString::Printf(TEXT("The navmesh you baked with \"Bake Navmesh\" (%s, %d tiles) is no longer saved in this level. It is lost when the level is saved after the navmesh was cleared or rebuilt in another way (for example Build > Build Paths, or Build All). The game has no navmesh for this level now. Run \"Bake Navmesh\" again."), *When, WantTiles));
			return true;
		}
		else if (Have != Want)
		{
			Add(Out, EHistoryIssueSeverity::Warning, *FString::Printf(TEXT("%s-NAV-REBUILT"), Prefix), FString::Printf(TEXT("The navmesh saved in this level is not the one you baked with \"Bake Navmesh\" (%s, %d tiles; now %d tiles). It was rebuilt or overwritten afterwards, for example by Build > Build Paths, which bakes without the kit's bounds. The game uses what is saved. Run \"Bake Navmesh\" again (it is also needed after you change the ground or walls)."), *When, WantTiles, Tiles));
		}
		return false;
	}

	/** Shared by both level kinds: bounds in the level, chunk present, tiles > 0. Returns the tile count. */
	int32 CheckLevelNavChunk(ULevel* Level, const TCHAR* Prefix, const TCHAR* BakeHint, TArray<FHistoryMarkerIssue>& Out)
	{
		int32 Chunks = 0;
		const int32 Tiles = CountLevelNavTiles(Level, &Chunks);
		if (!LevelHasNavBounds(Level))
		{
			Add(Out, EHistoryIssueSeverity::Error, *FString::Printf(TEXT("%s-NAV-NOBOUNDS"), Prefix), FString::Printf(TEXT("This level has no NavMeshBoundsVolume. Without one no navmesh is baked into it. Put a NavMeshBoundsVolume in this level (%s) and bake again."), BakeHint));
		}
		const bool bLost = CheckNavBakeRecord(Level, Prefix, Chunks, Out);
		if (bLost)
		{
			// NAV-LOST already says what happened and what to do.
		}
		else if (Chunks == 0)
		{
			Add(Out, EHistoryIssueSeverity::Error, *FString::Printf(TEXT("%s-NAV-NOCHUNK"), Prefix), TEXT("No navmesh baked into this level is saved. Run the menu item \"Bake Navmesh\" and save the level."));
		}
		else if (Tiles == 0)
		{
			Add(Out, EHistoryIssueSeverity::Error, *FString::Printf(TEXT("%s-NAV-NOTILES"), Prefix), TEXT("The navmesh saved in this level has 0 tiles. Make sure this level has a NavMeshBoundsVolume around walkable ground, then bake again and save."));
		}
		return Tiles;
	}

	bool IsAllowedLevelActor(const AActor* Actor, FString& OutWhy)
	{
		if (Actor->IsA<AHistoryModMarker>() || Actor->IsA<AWorldSettings>())
		{
			return true;
		}
		const UClass* Class = Actor->GetClass();
		if (Class->ClassGeneratedBy != nullptr || !Class->HasAnyClassFlags(CLASS_Native))
		{
			OutWhy = TEXT("Blueprint actors are not allowed (a MOD cannot contain its own Blueprints)");
			return false;
		}
		if (Actor->IsA<ALight>() || Actor->FindComponentByClass<ULightComponentBase>())
		{
			OutWhy = TEXT("Lights are not allowed (the game's own light and sky are used)");
			return false;
		}
		if (const ABrush* Brush = Cast<ABrush>(Actor))
		{
			if (Brush->IsA<ANavMeshBoundsVolume>())
			{
				return true;
			}
			if (Actor->GetLevel() && Actor->GetLevel()->GetDefaultBrush() == Brush)
			{
				return true; // every level has its builder brush
			}
		}
		for (UClass* C = const_cast<UClass*>(Class); C; C = C->GetSuperClass())
		{
			if (UHistoryModKitSettings::Get()->AllowedLevelActorClasses.Contains(C->GetName()))
			{
				return true;
			}
		}
		OutWhy = FString::Printf(TEXT("Actors of this class (%s) cannot be placed in a MOD battlefield or continent"), *Class->GetName());
		return false;
	}

	/**
	 * The base game's battlement / arrow-cover collision (Battle_CityWall001 BoxTopSmall*, Battle_Spot001 *_Coll_Yagakure):
	 * Custom, object type WorldDynamic, Visibility and ArrowGunBullet (GameTraceChannel3) ignored, everything else blocked.
	 * It lets AI sight through on purpose, so it is not reported by LV-COLL-VIS.
	 */
	bool IsBattlementCollision(const UPrimitiveComponent* C)
	{
		return C->GetCollisionObjectType() == ECC_WorldDynamic
			&& C->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Ignore
			&& C->GetCollisionResponseToChannel(ECC_GameTraceChannel3) == ECR_Ignore
			&& C->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block
			&& C->GetCollisionResponseToChannel(ECC_WorldStatic) == ECR_Block;
	}

	/** A component that makes a defender's arrow vanish: the arrow (ArrowGunBullet) blocks WorldStatic and overlaps WorldDynamic, and is destroyed by either unless the component ignores ArrowGunBullet (addendum 22b). */
	bool StopsArrows(const UPrimitiveComponent* C)
	{
		if (!C || C->GetCollisionEnabled() == ECollisionEnabled::NoCollision) return false;
		const ECollisionChannel T = C->GetCollisionObjectType();
		return (T == ECC_WorldStatic || T == ECC_WorldDynamic) && C->GetCollisionResponseToChannel(ECC_GameTraceChannel3) != ECR_Ignore;
	}

	/**
	 * Battlements (addendum 23). The base game's merlons are boxes that ignore arrows (Battle_CityWall001 BoxTopSmall); the visible
	 * mesh has no collision. Warns about what makes the defenders unable to shoot:
	 *  BF-BATTLEMENT-ARROW: a mesh rising more than 80 cm above the wall walk at a History Battlement Collision box still stops
	 *    arrows (a battlement mesh with collision, a wall and battlements as one BlockAll mesh, or Complex collision battlements).
	 *  BF-ARCHER-BLOCKED: at an archer point, something that stops arrows is where the defender's arrow appears
	 *    (soldier centre 88 cm above the floor, + 100 cm forward + 25 cm up, sphere r 32; also 80 cm further out).
	 */
	void CheckBattlements(UWorld* World, ULevel* Level, const TArray<AHistoryModMarker*>& Markers, TArray<FHistoryMarkerIssue>& Out)
	{
		TArray<const AHistoryBattlementCollision*> Boxes;
		for (AActor* A : Level->Actors)
		{
			if (const AHistoryBattlementCollision* B = Cast<AHistoryBattlementCollision>(A)) Boxes.Add(B);
		}
		TSet<const UPrimitiveComponent*> Reported;
		for (const AHistoryBattlementCollision* B : Boxes)
		{
			if (!B->Box) continue;
			const FBox BB = B->Box->Bounds.GetBox();
			const float WalkZ = BB.Min.Z + AHistoryBattlementCollision::GetDefaultBottomBelowWalk();
			for (AActor* A : Level->Actors)
			{
				if (!IsValid(A) || A == B || A->IsA<AHistoryBattlementCollision>() || A->IsA<AHistoryModMarker>() || A->HasAnyFlags(RF_Transient)) continue;
				TInlineComponentArray<UStaticMeshComponent*> Meshes(A);
				for (UStaticMeshComponent* C : Meshes)
				{
					if (Reported.Contains(C) || C->IsEditorOnly() || !StopsArrows(C)) continue;
					const FBox MB = C->Bounds.GetBox();
					if (!MB.Intersect(BB.ExpandBy(FVector(20.f, 20.f, 0.f))) || MB.Max.Z < WalkZ + 80.f) continue;
					Reported.Add(C);
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-BATTLEMENT-ARROW"), FString::Printf(TEXT("%s rises above the wall walk at a battlement collision box and still stops arrows (collision %s, not ignoring ArrowGunBullet). The defenders' arrows and bullets appear just outside the battlements and would vanish there, so the defenders could not shoot. Give the battlement mesh No Collision (the History Battlement Collision boxes are its collision) with the menu \"Make Selected Meshes Battlements\". If the wall and the battlements are one mesh, or the battlements use Complex collision, split the battlements into their own mesh."),
						*A->GetActorLabel(), *C->GetCollisionProfileName().ToString()), A);
				}
			}
		}
		for (AHistoryModMarker* M : Markers)
		{
			const AHistoryArcherPointMarker* AP = Cast<AHistoryArcherPointMarker>(M);
			if (!AP) continue; // addendum 37 B: every archer point as a defender's (Side is no longer shown)
			FVector Floor = AP->GetActorLocation();
			if (UNavigationSystemV1* Nav = GetNav(World))
			{
				FVector F;
				if (PlacedNavPoint(World, Nav, Floor, 500.f, 500.f, F)) Floor = F;
			}
			const FVector Fwd = AP->GetFacing2D();
			for (const float Ahead : { 100.f, 180.f })
			{
				const FVector P = Floor + FVector(0.f, 0.f, 88.f + 25.f) + Fwd * Ahead;
				TArray<FOverlapResult> Hits;
				FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitArrow), false);
				World->OverlapMultiByChannel(Hits, P, FQuat::Identity, ECC_GameTraceChannel3, FCollisionShape::MakeSphere(32.f), Params);
				const UPrimitiveComponent* Hit = nullptr;
				for (const FOverlapResult& H : Hits)
				{
					const UPrimitiveComponent* C = H.GetComponent();
					if (C && C->GetOwner() && !C->GetOwner()->IsA<AHistoryModMarker>() && !C->GetOwner()->HasAnyFlags(RF_Transient) && StopsArrows(C)) { Hit = C; break; }
				}
				if (Hit)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-ARCHER-BLOCKED"), FString::Printf(TEXT("A defender at this archer point could not shoot: %s (%s) stops arrows %.0f cm in front, at the height where the arrow appears (%.0f cm above the floor). Keep anything that stops arrows lower than about 80 cm above the wall walk in front of archers, and give battlements No Collision with History Battlement Collision boxes on top (menu \"Make Selected Meshes Battlements\")."),
						*Hit->GetOwner()->GetActorLabel(), *Hit->GetName(), Ahead, 113.f), AP);
					break;
				}
			}
		}
	}

	void CheckLevelActorsAndCollision(ULevel* Level, TArray<FHistoryMarkerIssue>& Out)
	{
		const TArray<FName>& Presets = UHistoryModKitSettings::Get()->CollisionPresetNames;
		for (AActor* Actor : Level->Actors)
		{
			// Transient actors (DefaultPhysicsVolume and other helpers the engine spawns in the current level) are never saved or cooked.
			if (!IsValid(Actor) || Actor->HasAnyFlags(RF_Transient))
			{
				continue;
			}
			FString Why;
			if (!IsAllowedLevelActor(Actor, Why))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("LV-ACTOR"), Why + TEXT(". The game refuses this level with it. Delete it from this level."), Actor);
				continue;
			}
			if (const AHistoryRoadNavSpline* Road = Cast<AHistoryRoadNavSpline>(Actor))
			{
				// 42A: the road area must be an engine NavArea (the game has it; a Blueprint area cannot be referenced or shipped by a MOD).
				const UClass* Area = Road->AreaClass.Get();
				if (Area && (Area->ClassGeneratedBy != nullptr || !Area->HasAnyClassFlags(CLASS_Native) || !Area->GetPathName().StartsWith(TEXT("/Script/NavigationSystem."))))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("RD-AREA"), FString::Printf(TEXT("The road's Area Class (%s) is not an engine navigation area. Use NavArea_Default (as the base game's roads) or another engine NavArea."), *Area->GetName()), Actor);
				}
				if (!Road->Spline || Road->Spline->GetNumberOfSplinePoints() < 2 || Road->Spline->GetSplineLength() < 100.f)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("RD-SHORT"), TEXT("The road spline has fewer than 2 points or is shorter than 1 m: it marks no road. Add points (Alt + drag a point) or delete this road actor."), Actor);
				}
				else if (Road->GetTightestRadius() < Road->RoadWidth * 0.5f)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("RD-TIGHT"), FString::Printf(TEXT("The road bends tighter (radius %.0f cm) than half its width (%.0f cm), shown in red: the inner edge folds there and the marked area differs from the preview. Widen the bend or narrow the road."), Road->GetTightestRadius(), Road->RoadWidth * 0.5f), Actor);
				}
				HistoryRoadFromLandscape::CheckRoad(Road, Out); // addendum 35A: made from a landscape spline that moved or was deleted since
			}
			TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
			for (UStaticMeshComponent* C : Meshes)
			{
				if (C->IsEditorOnly() || C->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
				{
					continue;
				}
				if (C->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block && !IsBattlementCollision(C))
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("LV-COLL-VIS"), FString::Printf(TEXT("%s has collision but does not block Visibility. Ground and buildings must block Visibility (soldier spawn positions and AI sight). Set its Collision Presets (Details panel > Collision) to BlockAll, or to NoCollision if soldiers should pass through it."), *C->GetName()), Actor);
				}
				if (Presets.Num() > 0 && !Presets.Contains(C->GetCollisionProfileName()) && !IsBattlementCollision(C)) // battlements are Custom on purpose (B9)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("LV-COLL-PRESET"), FString::Printf(TEXT("The collision of %s (%s) is not one of the kit's presets, so the game may treat it differently. Set its Collision Presets (Details panel > Collision) to one of: %s."), *C->GetName(), *C->GetCollisionProfileName().ToString(), *FString::JoinBy(Presets, TEXT(", "), [](const FName& N) { return N.ToString(); })), Actor);
				}
			}
		}
		// Level Blueprint must be empty.
		if (ULevelScriptBlueprint* LSB = Level->GetLevelScriptBlueprint(true))
		{
			for (UEdGraph* Graph : LSB->UbergraphPages)
			{
				for (UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<TObjectPtr<UEdGraphNode>>())
				{
					if (Node && !Node->IsAutomaticallyPlacedGhostNode())
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("LV-LEVELBP"), TEXT("The Level Blueprint has nodes. A MOD cannot use the Level Blueprint. Delete its contents."));
						return;
					}
				}
			}
		}
	}

	/** Kit template file (Plugins/HistoryModKit/Templates/<Name>), empty when the kit plugin is not found. */
	FString KitTemplatePath(const TCHAR* Name)
	{
		const TSharedPtr<IPlugin> Kit = IPluginManager::Get().FindPlugin(KitPluginName);
		return Kit.IsValid() ? FPaths::ConvertRelativePathToFull(Kit->GetBaseDir() / TEXT("Templates") / Name) : FString();
	}

	/**
	 * Addendum 30: a new DT_SpotList row: the first row of the kit template (the base game's empty-row defaults) without its
	 * sample values for the columns Export writes.
	 */
	TSharedRef<FJsonObject> SpotRowDefaults()
	{
		FString Text;
		TArray<TSharedPtr<FJsonValue>> Tpl;
		const FString TplPath = KitTemplatePath(TEXT("DT_SpotList_Template.json"));
		if (!TplPath.IsEmpty() && FFileHelper::LoadFileToString(Text, *TplPath))
		{
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			if (FJsonSerializer::Deserialize(Reader, Tpl) && Tpl.Num() > 0 && Tpl[0].IsValid() && Tpl[0]->AsObject().IsValid())
			{
				// Deep copy (the template rows are shared objects).
				FString Copy;
				TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Copy);
				FJsonSerializer::Serialize(Tpl[0]->AsObject().ToSharedRef(), W);
				TSharedPtr<FJsonObject> O;
				TSharedRef<TJsonReader<>> R2 = TJsonReaderFactory<>::Create(Copy);
				if (FJsonSerializer::Deserialize(R2, O) && O.IsValid())
				{
					return O.ToSharedRef();
				}
			}
		}
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("SpotType"), TEXT("City"));
		O->SetArrayField(TEXT("ConnectionSpots"), {});
		return O;
	}

	FString MannequinSkeletonPackage(const FString& ModName) { return FString::Printf(TEXT("/%s/Mannequin/UE4_Mannequin_Skeleton"), *ModName); }

	FString ReadModId(const FString& ModName)
	{
		TSharedPtr<FJsonObject> Obj;
		FString Err;
		if (LoadJsonObject(FHistoryModKitTools::GetModFilesDir(ModName) / TEXT("ModKit.json"), Obj, Err))
		{
			return Obj->GetStringField(TEXT("ModID"));
		}
		return FString();
	}

	FString Sha1OfFile(const FString& Path, int64& OutSize)
	{
		TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileReader(*Path));
		OutSize = 0;
		if (!Ar)
		{
			return FString();
		}
		OutSize = Ar->TotalSize();
		FSHA1 Sha;
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(1024 * 1024);
		int64 Left = OutSize;
		while (Left > 0)
		{
			const int64 Chunk = FMath::Min<int64>(Left, Buffer.Num());
			Ar->Serialize(Buffer.GetData(), Chunk);
			Sha.Update(Buffer.GetData(), (uint64)Chunk);
			Left -= Chunk;
		}
		Sha.Final();
		uint8 Digest[FSHA1::DigestSize];
		Sha.GetHash(Digest);
		return BytesToHex(Digest, FSHA1::DigestSize);
	}
}

using namespace HistoryKit;

// =====================================================================================================================
// MOD folders
// =====================================================================================================================

FString FHistoryModKitTools::GetModPluginDir(const FString& ModName)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectPluginsDir() / ModName);
}

FString FHistoryModKitTools::GetModFilesDir(const FString& ModName)
{
	return GetModPluginDir(ModName) / TEXT("ModFiles");
}

FString FHistoryModKitTools::GetModOutputDir(const FString& ModName)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("ModOutput") / ModName);
}

FString FHistoryModKitTools::GetModNameOfPackage(const FString& PackageName)
{
	FString Root = PackageName;
	Root.RemoveFromStart(TEXT("/"));
	int32 Slash;
	if (Root.FindChar(TEXT('/'), Slash))
	{
		Root.LeftInline(Slash);
	}
	if (Root == TEXT("Game") || Root == TEXT("Engine") || Root == KitPluginName || Root.IsEmpty())
	{
		return FString();
	}
	return ListMods().Contains(Root) ? Root : FString();
}

TArray<FString> FHistoryModKitTools::ListMods()
{
	TArray<FString> Out;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project && Plugin->CanContainContent() && Plugin->GetName() != KitPluginName)
		{
			Out.Add(Plugin->GetName());
		}
	}
	Out.Sort();
	return Out;
}

bool FHistoryModKitTools::CreateNewMod(const FString& ModName, FString& OutError)
{
	// Script / test entry: the MOD with its own mannequin skeleton and no maps (what every MOD got before the content choice).
	return CreateNewMod(ModName, EHistoryModContent::Looks, OutError);
}

bool FHistoryModKitTools::CreateNewMod(const FString& ModName, uint32 Contents, FString& OutError, TArray<FString>* OutCreated)
{
	if (!IsValidModName(ModName))
	{
		OutError = TEXT("A MOD name is 3 to 48 letters, digits and _, starting with a letter (e.g. Author_HillField).");
		return false;
	}
	const FString PluginDir = GetModPluginDir(ModName);
	if (IFileManager::Get().DirectoryExists(*PluginDir) || IPluginManager::Get().FindPlugin(ModName).IsValid())
	{
		OutError = FString::Printf(TEXT("A MOD with the same name (%s) already exists."), *ModName);
		return false;
	}

	// Content-only plugin: no Modules, so no code can ever ship in a MOD.
	TSharedRef<FJsonObject> Desc = MakeShared<FJsonObject>();
	Desc->SetNumberField(TEXT("FileVersion"), 3);
	Desc->SetNumberField(TEXT("Version"), 1);
	Desc->SetStringField(TEXT("VersionName"), TEXT("1.0"));
	Desc->SetStringField(TEXT("FriendlyName"), ModName);
	Desc->SetStringField(TEXT("Description"), TEXT("The End of History 3D MOD"));
	Desc->SetStringField(TEXT("Category"), TEXT("HistoryMod"));
	Desc->SetBoolField(TEXT("CanContainContent"), true);
	Desc->SetBoolField(TEXT("ExplicitlyLoaded"), false);
	const FString UpluginPath = PluginDir / (ModName + TEXT(".uplugin"));
	if (!SaveText(UpluginPath, ToJsonString(Desc)))
	{
		OutError = FString::Printf(TEXT("Cannot write: %s"), *UpluginPath);
		return false;
	}
	IFileManager::Get().MakeDirectory(*(PluginDir / TEXT("Content") / TEXT("Maps")), true);
	IFileManager::Get().MakeDirectory(*(PluginDir / TEXT("ModFiles") / TEXT("Json")), true);

	// Fixed ModID (decision: separate from folder and display names).
	TSharedRef<FJsonObject> Kit = MakeShared<FJsonObject>();
	Kit->SetStringField(TEXT("ModID"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	Kit->SetStringField(TEXT("ModName"), ModName);
	Kit->SetStringField(TEXT("CreatedWithKit"), UHistoryModKitSettings::Get()->KitVersion);
	Kit->SetStringField(TEXT("Note"), TEXT("Do not edit or copy this file to another MOD. ModID identifies this MOD forever."));
	SaveText(GetModFilesDir(ModName) / TEXT("ModKit.json"), ToJsonString(Kit));

	TSharedRef<FJsonObject> ModJson = MakeShared<FJsonObject>();
	ModJson->SetStringField(TEXT("title"), ModName);
	ModJson->SetStringField(TEXT("description"), TEXT(""));
	SaveText(GetModFilesDir(ModName) / TEXT("mod.json"), ToJsonString(ModJson));

	TSharedRef<FJsonObject> Bf = MakeShared<FJsonObject>();
	// Weight of the base game's own field battlefields in this MOD's draw (written by hand; 0 = only this MOD's fields).
	Bf->SetNumberField(TEXT("DefaultBattlefieldWeight"), 0);
	Bf->SetArrayField(TEXT("Battlefields"), TArray<TSharedPtr<FJsonValue>>());
	SaveText(GetModFilesDir(ModName) / TEXT("Battlefield.json"), ToJsonString(Bf));

	// The look templates start empty (addendum 18): the game reads these files as they are, so a sample here would be loaded.
	// The samples live only in the kit's Templates (SoldierLookTemplate_Template.json, UnitLookTemplate_Template.json). No Soldiers.json (12/6).
	SaveText(GetModFilesDir(ModName) / TEXT("SoldierLookTemplate.json"), TEXT("[]\n"));
	SaveText(GetModFilesDir(ModName) / TEXT("UnitLookTemplate.json"), TEXT("[]\n"));

	FText Fail;
	if (!IPluginManager::Get().AddToPluginsList(UpluginPath, &Fail))
	{
		UE_LOG(LogHistoryModKit, Warning, TEXT("AddToPluginsList: %s (restart the editor to see the MOD)"), *Fail.ToString());
	}
	else
	{
		IPluginManager::Get().MountNewlyCreatedPlugin(ModName);
		// Only what the author chose: template copies under MOD names, the mannequin skeleton only for looks.
		TArray<FString> Created;
		FString AddError;
		if (!AddContentToMod(ModName, Contents, Created, AddError))
		{
			UE_LOG(LogHistoryModKit, Warning, TEXT("CreateNewMod: %s"), *AddError);
			OutError = AddError;
		}
		if (OutCreated) OutCreated->Append(Created);
	}
	return true;
}

namespace
{
	struct FCheckMessageRow
	{
		FString Pattern;          // regex made from the English printf format
		TMap<FString, FString> Tr; // culture -> translation with {0} {1} ...
	};

	FString RegexEscape(const FString& S)
	{
		static const FString Special = TEXT("\\^$.|?*+()[]{}");
		FString Out;
		for (TCHAR C : S)
		{
			int32 Idx;
			if (Special.FindChar(C, Idx)) Out.AppendChar(TEXT('\\'));
			Out.AppendChar(C);
		}
		return Out;
	}

	/** English printf format -> regex: %s %d %u %i %f %.Nf %lld ... become (.*?) groups; %% stays a percent sign. */
	FString FormatToRegex(const FString& Format)
	{
		FString Out = TEXT("^");
		FString Lit;
		for (int32 i = 0; i < Format.Len(); ++i)
		{
			if (Format[i] == TEXT('%') && i + 1 < Format.Len())
			{
				if (Format[i + 1] == TEXT('%')) { Lit.AppendChar(TEXT('%')); ++i; continue; }
				int32 j = i + 1;
				while (j < Format.Len() && (FChar::IsDigit(Format[j]) || Format[j] == TEXT('.') || Format[j] == TEXT('-') || Format[j] == TEXT('l') || Format[j] == TEXT('+'))) ++j;
				if (j < Format.Len() && FChar::IsAlpha(Format[j]))
				{
					Out += RegexEscape(Lit) + TEXT("([\\s\\S]*?)");
					Lit.Reset();
					i = j;
					continue;
				}
			}
			Lit.AppendChar(Format[i]);
		}
		return Out + RegexEscape(Lit) + TEXT("$");
	}

	FString UnescapeCpp(const FString& S)
	{
		return S.Replace(TEXT("\\n"), TEXT("\n")).Replace(TEXT("\\\""), TEXT("\"")).Replace(TEXT("\\\\"), TEXT("\\"));
	}

	const TMultiMap<FString, FCheckMessageRow>& CheckMessageTable()
	{
		static TMultiMap<FString, FCheckMessageRow> Table;
		static bool bLoaded = false;
		if (bLoaded) return Table;
		bLoaded = true;
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(KitPluginName);
		if (!Plugin.IsValid()) return Table;
		TArray<FString> Lines;
		FFileHelper::LoadFileToStringArray(Lines, *(Plugin->GetBaseDir() / TEXT("Config/Localization/check_messages.tsv")));
		static const TCHAR* Cultures[] = { TEXT("ja"), TEXT("zh-Hans"), TEXT("zh-Hant") };
		for (int32 L = 1; L < Lines.Num(); ++L)
		{
			TArray<FString> Cols;
			Lines[L].ParseIntoArray(Cols, TEXT("\t"), false);
			if (Cols.Num() < 5 || Cols[0].IsEmpty()) continue;
			FCheckMessageRow Row;
			Row.Pattern = FormatToRegex(UnescapeCpp(Cols[1]));
			for (int32 C = 0; C < 3; ++C) Row.Tr.Add(Cultures[C], UnescapeCpp(Cols[2 + C]));
			Table.Add(Cols[0], Row);
		}
		return Table;
	}
}

FString FHistoryModKitTools::LocalizeIssueMessage(const FString& Code, const FString& Message)
{
	FString Culture = FInternationalization::Get().GetCurrentLanguage()->GetName();
	if (Culture.StartsWith(TEXT("zh")))
	{
		// zh-Hant also for zh-TW / zh-HK, zh-Hans otherwise.
		Culture = (Culture.Contains(TEXT("Hant")) || Culture.Contains(TEXT("TW")) || Culture.Contains(TEXT("HK")) || Culture.Contains(TEXT("MO"))) ? TEXT("zh-Hant") : TEXT("zh-Hans");
	}
	else if (Culture.StartsWith(TEXT("ja")))
	{
		Culture = TEXT("ja");
	}
	else
	{
		return Message;
	}
	TArray<const FCheckMessageRow*> Rows;
	CheckMessageTable().MultiFindPointer(Code, Rows);
	// 12/10: a message of several lines (a finding plus "Delete: ..." / "Change: ...") is translated line by line.
	if (Message.Contains(TEXT("\n")))
	{
		TArray<FString> Lines;
		Message.ParseIntoArray(Lines, TEXT("\n"), false);
		for (FString& L : Lines) L = LocalizeIssueMessage(Code, L);
		return FString::Join(Lines, TEXT("\n"));
	}
	for (const FCheckMessageRow* Row : Rows)
	{
		const FString* Tr = Row->Tr.Find(Culture);
		if (!Tr || Tr->IsEmpty()) continue;
		FRegexMatcher M(FRegexPattern(Row->Pattern), Message);
		if (!M.FindNext()) continue;
		FString Out = *Tr;
		for (int32 G = 1; G <= 9; ++G)
		{
			const int32 B = M.GetCaptureGroupBeginning(G);
			if (B == INDEX_NONE) break;
			Out = Out.Replace(*FString::Printf(TEXT("{%d}"), G - 1), *Message.Mid(B, M.GetCaptureGroupEnding(G) - B));
		}
		return Out;
	}
	return Message;
}

bool FHistoryModKitTools::CopyAssetsWithRemap(const TArray<FString>& SourcePackages, const FString& DestFolder, const TArray<UPackage*>& ExtraPackages, TArray<FString>& OutCreated, FString& OutError)
{
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	TMap<UObject*, UObject*> Map;
	TArray<UObject*> Copies;
	for (const FString& Src : SourcePackages)
	{
		TArray<FAssetData> Found;
		AR.GetAssetsByPackageName(FName(*Src), Found);
		UObject* Source = Found.Num() ? Found[0].GetAsset() : nullptr;
		if (!Source)
		{
			OutError = FString::Printf(TEXT("Cannot load %s."), *Src);
			return false;
		}
		const FString Name = FPackageName::GetShortName(Src);
		const FString Dest = DestFolder / Name;
		UObject* Copy = nullptr;
		if (FPackageName::DoesPackageExist(Dest))
		{
			Copy = LoadObject<UObject>(nullptr, *(Dest + TEXT(".") + Name));
		}
		else
		{
			Copy = Tools.DuplicateAsset(Name, DestFolder, Source);
			if (Copy) OutCreated.Add(Dest);
		}
		if (!Copy)
		{
			OutError = FString::Printf(TEXT("Could not copy %s to %s."), *Src, *Dest);
			return false;
		}
		Map.Add(Source, Copy);
		Copies.Add(Copy);
	}
	// Textures compile asynchronously after DuplicateAsset; finish before touching anything (TextureCompiler fatal error otherwise).
	FTextureCompilingManager::Get().FinishAllCompilation();
	TArray<UPackage*> Packages = ExtraPackages;
	for (UObject* C : Copies) Packages.AddUnique(C->GetOutermost());
	for (UPackage* P : Packages)
	{
		TArray<UObject*> Objects;
		GetObjectsWithPackage(P, Objects, true);
		for (UObject* O : Objects)
		{
			FArchiveReplaceObjectRef<UObject> Replace(O, Map, EArchiveReplaceObjectFlags::IgnoreOuterRef | EArchiveReplaceObjectFlags::IgnoreArchetypeRef);
		}
		P->MarkPackageDirty();
	}
	// Functions first, then materials: recompile with the new references.
	for (UObject* C : Copies) if (C->IsA<UMaterialFunctionInterface>()) C->PostEditChange();
	for (UObject* C : Copies) if (C->IsA<UMaterialInterface>()) C->PostEditChange();
	FTextureCompilingManager::Get().FinishAllCompilation();
	for (UObject* C : Copies)
	{
		UPackage* P = C->GetOutermost();
		const FString FileName = FPackageName::LongPackageNameToFilename(P->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		if (!UPackage::SavePackage(P, C, *FileName, Args))
		{
			OutError = FString::Printf(TEXT("Could not save %s."), *FileName);
			return false;
		}
		AR.ScanFilesSynchronous({ FPaths::ConvertRelativePathToFull(FileName) }, true);
	}
	return true;
}

bool FHistoryModKitTools::MoveLevelAside(const FString& LevelPackage, FString& OutMovedTo, FString& OutError)
{
	const FString Mod = GetModNameOfPackage(LevelPackage);
	FString Root, Rel;
	const FString MountPoint = FString::Printf(TEXT("/%s/"), *Mod);
	if (Mod.IsEmpty() || !LevelPackage.StartsWith(MountPoint) || !FPackageName::TryConvertLongPackageNameToFilename(MountPoint, Root))
	{
		OutError = FString::Printf(TEXT("%s is not a level of a MOD."), *LevelPackage);
		return false;
	}
	Rel = LevelPackage.RightChop(MountPoint.Len()); // Maps/<Name>
	Root = FPaths::ConvertRelativePathToFull(Root); // .../Plugins/<MOD>/Content/
	// The level must not stay loaded: open a blank map when it is the open level or a level streamed into it, then collect.
	if (GEditor)
	{
		bool bLoaded = false;
		if (UWorld* W = GEditor->GetEditorWorldContext().World())
		{
			bLoaded = W->GetOutermost()->GetName() == LevelPackage;
			for (const ULevel* L : W->GetLevels())
			{
				if (L && L->GetOutermost()->GetName() == LevelPackage) bLoaded = true;
			}
		}
		if (bLoaded)
		{
			UEditorLoadingAndSavingUtils::NewBlankMap(false);
		}
	}
	if (UPackage* P = FindPackage(nullptr, *LevelPackage))
	{
		ResetLoaders(P);
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (FindPackage(nullptr, *LevelPackage))
	{
		OutError = FString::Printf(TEXT("%s is still loaded in the editor. Open another level, then try again."), *LevelPackage);
		return false;
	}
	const FString Dest = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ReplacedLevels") / Mod / FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	IFileManager& FM = IFileManager::Get();
	TArray<FString> Files;
	for (const TCHAR* Ext : { TEXT(".umap"), TEXT("_BuiltData.uasset") })
	{
		const FString F = Root / Rel + Ext;
		if (FM.FileExists(*F)) Files.Add(F);
	}
	for (const TCHAR* Dir : { TEXT("__ExternalActors__"), TEXT("__ExternalObjects__") })
	{
		TArray<FString> Found;
		FM.FindFilesRecursive(Found, *(Root / Dir / Rel), TEXT("*.*"), true, false);
		Files.Append(Found);
	}
	if (!Files.Num())
	{
		OutError = FString::Printf(TEXT("No file of %s was found."), *LevelPackage);
		return false;
	}
	TArray<FString> Moved;
	for (const FString& F : Files)
	{
		FString R = F;
		FPaths::MakePathRelativeTo(R, *Root);
		if (!FM.Move(*(Dest / R), *F, true, true))
		{
			OutError = FString::Printf(TEXT("Could not move %s to %s."), *F, *(Dest / R));
			return false;
		}
		Moved.Add(F);
	}
	FAssetRegistryModule::GetRegistry().ScanFilesSynchronous(Moved, true);
	OutMovedTo = Dest;
	return true;
}

bool FHistoryModKitTools::AddContentToMod(const FString& ModName, uint32 Contents, TArray<FString>& OutCreated, FString& OutError, const FAskExistingLevel& AskExisting)
{
	if (!ListMods().Contains(ModName))
	{
		OutError = FString::Printf(TEXT("There is no MOD \"%s\"."), *ModName);
		return false;
	}
	struct FTemplateCopy { uint32 Flag; const TCHAR* Template; const TCHAR* Suffix; const TCHAR* OldSuffix; };
	static const FTemplateCopy Copies[] = {
		{ EHistoryModContent::World, TEXT("W_Template_World"), TEXT("World"), nullptr },
		{ EHistoryModContent::Field, TEXT("BF_Template_Field"), TEXT("Field"), nullptr },
		{ EHistoryModContent::CityCastle, TEXT("BF_Template_Spot"), TEXT("CityCastle"), TEXT("TownCastle") }, // 12/11 (owner): was _TownCastle; levels made before keep their names (the old name only counts as "already there")
		{ EHistoryModContent::Village, TEXT("BF_Template_Village"), TEXT("Village"), nullptr },
	};
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	for (const FTemplateCopy& C : Copies)
	{
		if (!(Contents & C.Flag))
		{
			continue;
		}
		const FString SrcPath = FString::Printf(TEXT("/%s/Templates/%s.%s"), KitPluginName, C.Template, C.Template);
		UWorld* Source = LoadObject<UWorld>(nullptr, *SrcPath);
		if (!Source)
		{
			OutError = FString::Printf(TEXT("Cannot read the kit template %s."), *SrcPath);
			return false;
		}
		const FString Folder = FString::Printf(TEXT("/%s/Maps"), *ModName);
		const FString BaseName = FString::Printf(TEXT("%s_%s"), *ModName, C.Suffix);
		FString Name = BaseName;
		for (int32 i = 2; FPackageName::DoesPackageExist(Folder / Name) || FindPackage(nullptr, *(Folder / Name)); ++i)
		{
			Name = FString::Printf(TEXT("%s_%s_%d"), *ModName, C.Suffix, i);
		}
		// 12/11: a level of the old name (<MOD>_TownCastle, made before the rename) counts as the same battlefield already there,
		// so the author is asked rather than getting a second town battlefield unnoticed. Only the new name is ever made.
		FString Existing = Name != BaseName ? Folder / BaseName : FString();
		if (Existing.IsEmpty() && C.OldSuffix)
		{
			const FString Old = Folder / FString::Printf(TEXT("%s_%s"), *ModName, C.OldSuffix);
			if (FPackageName::DoesPackageExist(Old) || FindPackage(nullptr, *Old)) Existing = Old;
		}
		// 12/10 (owner): the level already exists: ask (another name / overwrite / skip). Without a question: another name.
		if (!Existing.IsEmpty() && AskExisting)
		{
			const EExistingLevel Choice = AskExisting(Existing, Name);
			if (Choice == EExistingLevel::Skip)
			{
				continue;
			}
			if (Choice == EExistingLevel::Overwrite)
			{
				FString MovedTo;
				if (!MoveLevelAside(Existing, MovedTo, OutError))
				{
					return false;
				}
				UE_LOG(LogHistoryModKit, Display, TEXT("AddContentToMod: the old %s was moved to %s"), *Existing, *MovedTo);
				Name = BaseName;
			}
		}
		UObject* Copy = Tools.DuplicateAsset(Name, Folder, Source);
		if (!Copy)
		{
			OutError = FString::Printf(TEXT("Could not copy %s to %s/%s."), *SrcPath, *Folder, *Name);
			return false;
		}
		UPackage* Package = Copy->GetOutermost();
		// Addendum 30/33: kit materials the template uses are copied into the MOD (/<MOD>/Materials) and the level copy points at
		// them: a MOD must not reference kit content (AS-DEP-KIT). Today that is only the ground's M_KitWorldGrid (one file, no
		// dependencies: built from plain expression nodes, no engine content); the walk below also follows any further kit dependency.
		{
			TArray<FString> KitDeps;
			const FString KitMaterials = FString::Printf(TEXT("/%s/Materials/"), KitPluginName);
			TArray<FName> Direct;
			FAssetRegistryModule::GetRegistry().GetDependencies(FName(*FString::Printf(TEXT("/%s/Templates/%s"), KitPluginName, C.Template)), Direct);
			TArray<FName> Queue = Direct;
			for (int32 Q = 0; Q < Queue.Num(); ++Q)
			{
				const FString Dep = Queue[Q].ToString();
				if (!Dep.StartsWith(KitMaterials) || KitDeps.Contains(Dep)) continue;
				KitDeps.Add(Dep);
				TArray<FName> More;
				FAssetRegistryModule::GetRegistry().GetDependencies(Queue[Q], More);
				Queue.Append(More);
			}
			if (KitDeps.Num())
			{
				TArray<FString> MatCreated;
				if (!CopyAssetsWithRemap(KitDeps, FString::Printf(TEXT("/%s/Materials"), *ModName), { Package }, MatCreated, OutError))
				{
					return false;
				}
				OutCreated.Append(MatCreated);
			}
		}
		const FString FileName = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetMapPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		if (!UPackage::SavePackage(Package, Copy, *FileName, Args))
		{
			OutError = FString::Printf(TEXT("Could not save %s: %s"), *Package->GetName(), *FileName);
			return false;
		}
		FAssetRegistryModule::GetRegistry().ScanFilesSynchronous({ FPaths::ConvertRelativePathToFull(FileName) }, true);
		OutCreated.Add(Package->GetName());
	}
	if (Contents & EHistoryModContent::Looks)
	{
		// The MOD's own copy of the mannequin skeleton: MOD parts must not reference the kit (AS-DEP-KIT-MANNEQUIN).
		const bool bHad = FPackageName::DoesPackageExist(MannequinSkeletonPackage(ModName));
		FString SkelMessage;
		if (!AddMannequinSkeletonToMod(ModName, SkelMessage))
		{
			OutError = SkelMessage;
			return false;
		}
		if (!bHad) OutCreated.Add(MannequinSkeletonPackage(ModName));
	}
	return true;
}

bool FHistoryModKitTools::AddMannequinSkeletonToMod(const FString& ModName, FString& OutMessage)
{
	const FString DestPkg = MannequinSkeletonPackage(ModName);
	if (!ListMods().Contains(ModName))
	{
		OutMessage = FString::Printf(TEXT("There is no MOD \"%s\"."), *ModName);
		return false;
	}
	if (FPackageName::DoesPackageExist(DestPkg))
	{
		OutMessage = FString::Printf(TEXT("%s already exists (use it as it is)."), *DestPkg);
		return true;
	}
	const FString SrcPath = FString::Printf(TEXT("/%s/Mannequin/UE4_Mannequin_Skeleton.UE4_Mannequin_Skeleton"), KitPluginName);
	USkeleton* Source = LoadObject<USkeleton>(nullptr, *SrcPath);
	if (!Source)
	{
		OutMessage = FString::Printf(TEXT("Cannot read the kit's mannequin skeleton %s."), *SrcPath);
		return false;
	}
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	USkeleton* Copy = Cast<USkeleton>(Tools.DuplicateAsset(TEXT("UE4_Mannequin_Skeleton"), FPaths::GetPath(DestPkg), Source));
	if (!Copy)
	{
		OutMessage = FString::Printf(TEXT("Could not create %s."), *DestPkg);
		return false;
	}
	// Only the skeleton: drop every reference back to the kit's mesh (preview mesh, extra preview meshes, attached preview assets,
	// retarget source meshes). Bones, sockets and virtual bones stay.
	Copy->SetPreviewMesh(nullptr, false);
	Copy->SetAdditionalPreviewSkeletalMeshes(nullptr);
	Copy->PreviewAttachedAssetContainer.ClearAllAttachedObjects();
	for (TPair<FName, FReferencePose>& Pose : Copy->AnimRetargetSources)
	{
		Pose.Value.SourceReferenceMesh.Reset();
	}
	Copy->MarkPackageDirty();
	UPackage* Package = Copy->GetOutermost();
	const FString FileName = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Copy, *FileName, Args))
	{
		OutMessage = FString::Printf(TEXT("Could not save %s: %s"), *DestPkg, *FileName);
		return false;
	}
	// The copy must not point back into the kit.
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	AR.ScanFilesSynchronous({ FPaths::ConvertRelativePathToFull(FileName) }, true);
	TArray<FName> Deps;
	AR.GetDependencies(FName(*DestPkg), Deps, UE::AssetRegistry::EDependencyCategory::Package);
	TArray<FString> KitDeps;
	for (const FName& D : Deps)
	{
		if (D.ToString().StartsWith(FString(TEXT("/")) + KitPluginName + TEXT("/"))) KitDeps.Add(D.ToString());
	}
	if (KitDeps.Num() > 0)
	{
		OutMessage = FString::Printf(TEXT("%s still references the kit: %s"), *DestPkg, *FString::Join(KitDeps, TEXT(", ")));
		return false;
	}
	OutMessage = FString::Printf(TEXT("Created %s. Import your character parts onto this skeleton (no mesh, physics asset or material was copied)."), *DestPkg);
	return true;
}

AHistoryBattleBoundsMarker* FHistoryModKitTools::FindBattleBounds(const ULevel* Level)
{
	if (!Level)
	{
		return nullptr;
	}
	for (AActor* Actor : Level->Actors)
	{
		if (AHistoryBattleBoundsMarker* B = Cast<AHistoryBattleBoundsMarker>(Actor))
		{
			return B;
		}
	}
	return nullptr;
}

bool FHistoryModKitTools::CheckBonesAgainstMannequin(const TArray<FName>& Names, const TArray<FName>& Parents, FString& OutWhy)
{
	const TMap<FName, FName>& Mannequin = GetMannequinParentMap();
	if (Mannequin.Num() == 0)
	{
		OutWhy = TEXT("The History body skeleton definition (Config/HistoryModKit/MannequinSkeleton.json) is missing from the kit. Get the kit again or restore that file.");
		return false;
	}
	return AreBonesMannequinSubset(Names, Parents, Mannequin, OutWhy);
}

bool FHistoryModKitTools::CheckSkeletonAgainstMannequin(const USkeleton* Skeleton, FString& OutWhy)
{
	return IsMannequinCompatible(Skeleton, OutWhy);
}

void FHistoryModKitTools::GetMannequinBones(TArray<FName>& OutNames, TArray<FName>& OutParents)
{
	if (const TArray<FBoneDef>* Def = GetMannequinDef())
	{
		for (const FBoneDef& B : *Def)
		{
			if (!IsRefusedBoneName(B.Name))
			{
				OutNames.Add(B.Name);
				OutParents.Add(B.Parent);
			}
		}
	}
}

int32 FHistoryModKitTools::CountIssues(const TArray<FHistoryMarkerIssue>& Issues, EHistoryIssueSeverity Severity)
{
	return Issues.FilterByPredicate([Severity](const FHistoryMarkerIssue& I) { return I.Severity == Severity; }).Num();
}

// =====================================================================================================================
// Stage 1: assets
// =====================================================================================================================

namespace HistoryKit
{
	/**
	 * Packages in the game release the MODs are cooked against (Releases/<BasedOnRelease>/Windows/AssetRegistry.bin).
	 * Read once per editor session and reused. Returns nullptr when the file is missing or unreadable.
	 */
	const TSet<FName>* GetReleasePackages(FString* OutPath = nullptr)
	{
		static FString LoadedPath;
		static TOptional<TSet<FName>> Packages;
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Releases") / UHistoryModKitSettings::Get()->BasedOnRelease / TEXT("Windows") / TEXT("AssetRegistry.bin"));
		if (OutPath) *OutPath = Path;
		if (LoadedPath != Path)
		{
			LoadedPath = Path;
			Packages.Reset();
			FAssetRegistryState State;
			if (FPaths::FileExists(Path) && FAssetRegistryState::LoadFromDisk(*Path, FAssetRegistryLoadOptions(), State))
			{
				TSet<FName> Set;
				for (const TPair<FName, const FAssetPackageData*>& P : State.GetAssetPackageDataMap())
				{
					Set.Add(P.Key);
				}
				State.EnumerateAllAssets([&Set](const FAssetData& A) { Set.Add(A.PackageName); });
				UE_LOG(LogTemp, Display, TEXT("HistoryModKit: release list %s: %d packages"), *Path, Set.Num());
				Packages = MoveTemp(Set);
			}
		}
		return Packages.IsSet() ? &Packages.GetValue() : nullptr;
	}

	/**
	 * 34c (package fail 12/9): packages the project settings add to every DLC cook (default maps and game mode, game
	 * instance, touch interface, maps and folders to always cook). The engine's own default assets ([/Script/Engine.Engine]:
	 * debug materials, fonts) are not added to a DLC cook (a package with the game's real release has none of them), so
	 * that section is not read. The cook puts one that is not in
	 * the game's release into the MOD, and step 6 refuses the pak (PK-FILE-OUTSIDE-MOD) only after the whole cook.
	 * Every object path in those sections is checked against the release list; editor-only keys are skipped.
	 */
	void CheckProjectCookDefaults(const TSet<FName>& Release, const FString& ModRoot, TArray<FHistoryMarkerIssue>& Out)
	{
		struct FSection { const TCHAR* Name; const FString* Ini; };
		const FSection Sections[] = {
			{ TEXT("/Script/EngineSettings.GameMapsSettings"), &GEngineIni },
			{ TEXT("/Script/Engine.InputSettings"), &GInputIni },
			{ TEXT("/Script/UnrealEd.ProjectPackagingSettings"), &GGameIni },
		};
		IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
		const FRegexPattern PathPattern(TEXT("(/[A-Za-z0-9_]+(?:/[A-Za-z0-9_-]+)+)(?:[.][A-Za-z0-9_]+)?"));
		TSet<FString> Done;
		int32 Checked = 0;
		for (const FSection& S : Sections)
		{
			const FConfigSection* Sec = GConfig->GetSection(S.Name, false, *S.Ini);
			if (!Sec) continue;
			for (const TPair<FName, FConfigValue>& KV : *Sec)
			{
				const FString Key = KV.Key.ToString();
				// Editor-only settings never reach the game cook.
				if (Key.Contains(TEXT("Editor")) || Key == TEXT("DirectoriesToNeverCook") || Key == TEXT("TestDirectoriesToNotSearch")
					|| Key == TEXT("DirectoriesToAlwaysStageAsUFS") || Key == TEXT("DirectoriesToAlwaysStageAsNonUFS")
					|| Key == TEXT("DirectoriesToAlwaysStageAsUFSServer") || Key == TEXT("DirectoriesToAlwaysStageAsNonUFSServer")
					|| Key == TEXT("StagingDirectory") || Key == TEXT("BuildConfiguration"))
				{
					continue;
				}
				const bool bDir = Key == TEXT("DirectoriesToAlwaysCook");
				const FString Value = KV.Value.GetValue();
				FRegexMatcher M(PathPattern, Value);
				while (M.FindNext())
				{
					const FString Pkg = M.GetCaptureGroup(1);
					if (Pkg.StartsWith(TEXT("/Script/")) || Pkg.StartsWith(TEXT("/Temp/")) || Pkg.StartsWith(TEXT("/Memory/"))
						|| Pkg.StartsWith(ModRoot + TEXT("/")) || Pkg == ModRoot || Done.Contains(Key + Pkg))
					{
						continue;
					}
					Done.Add(Key + Pkg);
					++Checked;
					TArray<FString> Missing;
					if (bDir)
					{
						TArray<FAssetData> InDir;
						AR.GetAssetsByPath(FName(*Pkg), InDir, true);
						for (const FAssetData& A : InDir)
						{
							if (!Release.Contains(A.PackageName)) Missing.AddUnique(A.PackageName.ToString());
						}
						if (InDir.Num() == 0 && !Pkg.StartsWith(TEXT("/Game/")) && !Pkg.StartsWith(TEXT("/Engine/"))) Missing.Add(Pkg);
					}
					else if (!Release.Contains(FName(*Pkg)))
					{
						Missing.Add(Pkg);
					}
					for (const FString& Miss : Missing)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-PROJECT-DEFAULT"), FString::Printf(TEXT("The kit's project settings add %s (%s in Config/%s) to every MOD's cook, but the game does not have it, so it would be cooked into your MOD and the finished package refused (PK-FILE-OUTSIDE-MOD) after the whole cook. Put the kit's Config files back as they come with the kit (the kit has DefaultTouchInterface=None and the game's own GameDefaultMap)."),
							*Miss, *Key, *FPaths::GetCleanFilename(*S.Ini)));
					}
				}
			}
		}
		UE_LOG(LogTemp, Display, TEXT("HistoryModKit: project cook defaults checked against the release: %d paths"), Checked);
	}

	// 12/9 (owner): a big flat surface (sea / water plane) that has collision and Walkable Slope Behavior = Unwalkable:
	// units cannot stop on it and keep sliding. The game's seas have no collision and Blocking Volumes along the coast.
	void CheckUnwalkablePlanes(ULevel* Level, TArray<FHistoryMarkerIssue>& Out)
	{
		if (!Level) return;
		TArray<FString> Names;
		AActor* First = nullptr;
		for (AActor* A : Level->Actors)
		{
			if (!IsValid(A) || A->IsA<AHistoryModMarker>()) continue;
			TArray<UPrimitiveComponent*> Comps;
			A->GetComponents(Comps);
			for (const UPrimitiveComponent* C : Comps)
			{
				if (!IsValid(C) || !C->IsCollisionEnabled()) continue;
				if (C->GetWalkableSlopeOverride().GetWalkableSlopeBehavior() != EWalkableSlopeBehavior::WalkableSlope_Unwalkable) continue;
				const FVector E = C->Bounds.BoxExtent;
				const double Side = FMath::Min(E.X, E.Y);
				if (Side < 5000.0 || E.Z > FMath::Max(200.0, Side * 0.02)) continue; // at least 100 m x 100 m and flat
				Names.AddUnique(A->GetActorLabel());
				if (!First) First = A;
				break;
			}
		}
		if (Names.Num() == 0) return;
		Names.Sort();
		const int32 Shown = FMath::Min(Names.Num(), 10);
		FString List = FString::Join(TArrayView<const FString>(Names.GetData(), Shown), TEXT(", "));
		if (Names.Num() > Shown) List += FString::Printf(TEXT(", ... +%d"), Names.Num() - Shown);
		Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-WATER-UNWALKABLE"), FString::Printf(TEXT("%d large flat surfaces have collision and Walkable Slope Behavior = Unwalkable (%s). Units cannot stop on such a surface and keep sliding. Set sea and water planes to NoCollision."), Names.Num(), *List), First);
	}

	TSharedPtr<IPlugin> FindEnginePluginForPackage(const FString& PackagePath);

	/**
	 * 34c: everything the cook would pull into the MOD from outside its folder, followed through every level of
	 * references (game references only; stops at packages the game's release has). bDirectToo false: the first step from
	 * a MOD package is reported by the asset check's own codes (AS-DEP-*), only the deeper ones here.
	 */
	void CheckModDependencyChains(const FString& ModRoot, const TSet<FName>& Release, bool bDirectToo, TArray<FHistoryMarkerIssue>& Out, TMap<FName, TArray<FString>>* OutPulled = nullptr)
	{
		IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
		TArray<FAssetData> Assets;
		AR.GetAssetsByPath(FName(*ModRoot), Assets, true);
		TMap<FName, FName> Parent;   // outside package -> who pulled it in
		TMap<FName, int32> Depth;
		TArray<FName> Queue;
		for (const FAssetData& A : Assets)
		{
			if (!Depth.Contains(A.PackageName)) { Depth.Add(A.PackageName, 0); Queue.Add(A.PackageName); }
		}
		auto Outside = [&ModRoot](const FString& P) { return !P.StartsWith(ModRoot + TEXT("/")) && !P.StartsWith(TEXT("/Script/")); };
		int32 Reported = 0, Extra = 0;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const FName Cur = Queue[Head];
			const int32 D = Depth[Cur];
			TArray<FName> Deps;
			AR.GetDependencies(Cur, Deps, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
			for (const FName& Dep : Deps)
			{
				const FString S = Dep.ToString();
				if (Depth.Contains(Dep)) continue;
				if (!Outside(S)) { Depth.Add(Dep, D == 0 ? 0 : D + 1); Queue.Add(Dep); continue; }
				Depth.Add(Dep, D + 1);
				Parent.Add(Dep, Cur);
				if (Release.Contains(Dep)) continue; // the game has it (12/10: engine plugin content the game lacks is followed too)
				Queue.Add(Dep);
				if (D + 1 < 2 && !bDirectToo) continue;
				if (OutPulled && D + 1 >= 2)
				{
					// 12/10 (owner): pulled in through a first step that has its own error: listed under that error.
					FName First = Dep;
					for (const FName* Up = Parent.Find(First); Up && Outside(Up->ToString()); Up = Parent.Find(First)) First = *Up;
					OutPulled->FindOrAdd(First).AddUnique(S);
					continue;
				}
				if (Reported >= 20) { ++Extra; continue; }
				++Reported;
				TArray<FString> Chain;
				for (FName P = Dep; ; )
				{
					Chain.Insert(P.ToString(), 0);
					const FName* Up = Parent.Find(P);
					if (!Up) break;
					P = *Up;
					if (!Outside(P.ToString())) { Chain.Insert(P.ToString(), 0); break; }
				}
				Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-CHAIN"), FString::Printf(TEXT("%s would be cooked into your MOD (pulled in by %s), but the game does not have it, so the finished package would be refused (PK-FILE-OUTSIDE-MOD). Remove the reference at the start of this chain from your MOD's asset, or duplicate the asset into your MOD's folder and use the copy."),
					*S, *FString::Join(Chain, TEXT(" -> "))));
			}
		}
		if (Extra > 0)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-CHAIN-MORE"), FString::Printf(TEXT("%d more packages from outside your MOD would be cooked into it (not listed)."), Extra));
		}
	}

	/**
	 * 12/9: package step 6 takes the cooked files out of the pak under a temporary drive letter ("Y:/History_Game/Plugins/
	 * <MOD>/Content/.../<name>.uheader"). A file whose path is still past Windows' 260-character limit there cannot be
	 * taken out, and the last check stops (the pak itself is fine).
	 */
	void CheckModPathLengths(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
	{
		TArray<FAssetData> Assets;
		FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*(TEXT("/") + ModName)), Assets, true);
		const FString Prefix = FString::Printf(TEXT("Y:/History_Game/Plugins/%s/Content"), *ModName);
		const int32 Limit = 259;
		FString Longest;
		int32 LongestLen = 0, Over = 0;
		for (const FAssetData& A : Assets)
		{
			const FString Pkg = A.PackageName.ToString();
			const int32 Len = Prefix.Len() + (Pkg.Len() - ModName.Len() - 1) + 8; // "\<path>" + ".uheader"
			if (Len > LongestLen) { LongestLen = Len; Longest = Pkg; }
			if (Len > Limit) ++Over;
		}
		if (Over > 0)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("PK-PATH-LONG"), FString::Printf(TEXT("%d asset(s) of this MOD have folder paths too long for the last check of Package MOD (the longest is %s, %d characters where Windows allows %d). The package itself is made, but the last check would stop. Shorten the deepest folders (for example move them up out of _MigratedContents/...) or give them shorter names."),
				Over, *Longest, LongestLen, Limit));
		}
	}

	/**
	 * 12/10 (addendum 37): the base game's Material Parameter Collections. The game's Blueprints write their values every frame
	 * (camera position, winter, wind...), and the renderer finds a collection by its StateId only: a copy in a MOD with the same
	 * StateId (Migrate keeps it) replaces the game's buffer while the MOD's materials are loaded, and the game's values stop
	 * reaching any material (the clouds over the camera, the winter snow). So MODs reference these (the kit has copies at the
	 * same path: the first 3 in every kit, the market ones only in the trial kit), and a copy with one of these StateIds stops
	 * packaging (AS-MPC-GAME-COPY). StateId: the 4 uint32 of the GUID.
	 */
	struct FGameMpc { const TCHAR* Path; uint32 A, B, C, D; };
	const FGameMpc GameMpcs[] = {
		{ TEXT("/Game/_MyContents/Materials/MPC/MyMaterialParamCollection"), 0xFCCDA684, 0x45DF0B93, 0xBE51B987, 0x490D6123 },
		{ TEXT("/Game/_MyContents/Materials/MPC/DitherMatParamCollection"), 0x4E7215A0, 0x4DBF9BA7, 0xAFA61B9D, 0xB1CE4F3A },
		{ TEXT("/Game/_MyContents/Materials/MPC/MyLandscapeMatParamCollection"), 0x3F25D063, 0x48CC0D3A, 0x8C463FA3, 0x2340D450 },
		// Market assets the game uses (copies only in the trial kit; listed here so a MOD with its own copy from the store is caught too)
		{ TEXT("/Game/_MyContents/Materials/MPC/UltraDynamicWeather_Parameters"), 0xBDA4FC8C, 0x4C674FDB, 0x98AB54B2, 0x8E797C5D },
		{ TEXT("/Game/Brushify/Materials/Landscape/Collections/PlayerPosition"), 0xA676781F, 0x46944CB0, 0xE9B0CD82, 0x3266BF20 },
		{ TEXT("/Game/Brushify/Materials/Wind/MPC_Wind"), 0x496BD189, 0x424D7275, 0x440A6DB8, 0xAB81B6DF },
		{ TEXT("/Game/_MyContents/Materials/MPC/MPC_Terrain"), 0x15BC83DD, 0x418470DB, 0x227EAFBE, 0x77D8BAE4 },
		{ TEXT("/Game/TreePackPoplar/Materials/MP_WindParameters"), 0x3D97634B, 0x4186C39D, 0x7CA9D393, 0x224BEC58 },
	};

	/** The game MPC with this StateId (the kit's /Game copies count too, read from their files), or nullptr. */
	const TCHAR* FindGameMpcByStateId(const FGuid& Id, FString& OutPath)
	{
		for (const FGameMpc& M : GameMpcs)
		{
			if (FGuid(M.A, M.B, M.C, M.D) == Id) { OutPath = M.Path; return M.Path; }
		}
		static TMap<FGuid, FString> KitCopies;
		static bool bRead = false;
		if (!bRead)
		{
			bRead = true;
			TArray<FAssetData> Mpcs;
			FAssetRegistryModule::GetRegistry().GetAssetsByClass(UMaterialParameterCollection::StaticClass()->GetClassPathName(), Mpcs);
			for (const FAssetData& A : Mpcs)
			{
				if (!A.PackageName.ToString().StartsWith(TEXT("/Game/"))) continue;
				if (const UMaterialParameterCollection* C = Cast<UMaterialParameterCollection>(A.GetAsset()))
				{
					KitCopies.Add(C->StateId, A.PackageName.ToString());
					UE_LOG(LogTemp, Log, TEXT("HistoryModKit: game MPC copy %s StateId %08X %08X %08X %08X"), *A.PackageName.ToString(), C->StateId.A, C->StateId.B, C->StateId.C, C->StateId.D);
				}
			}
		}
		if (const FString* P = KitCopies.Find(Id)) { OutPath = *P; return **P; }
		return nullptr;
	}

	/** The game MPC path when this MOD asset is a Material Parameter Collection with one of the game's StateIds, else empty. */
	FString FindGameMpcCopy(const FAssetData& A)
	{
		FString GamePath;
		if (A.AssetClassPath == UMaterialParameterCollection::StaticClass()->GetClassPathName())
		{
			if (const UMaterialParameterCollection* Mpc = Cast<UMaterialParameterCollection>(A.GetAsset()))
			{
				FindGameMpcByStateId(Mpc->StateId, GamePath);
			}
		}
		return GamePath;
	}

	/** 12/10 (owner): base game assets MODs may reference (copies at the same path in the kit's Content). */
	bool IsGameAssetForMods(const FString& Package)
	{
		if (Package == TEXT("/Game/_MyContents/Environment/PhysMaterial/PM_CanDash")) return true;
		for (const FGameMpc& M : GameMpcs)
		{
			if (Package == M.Path) return true; // addendum 37: the game's MPCs (see above)
		}
		return false;
	}

	/**
	 * 12/10 (owner): the line under a reference error that says what to do with the MOD asset: "Delete: ..." when nothing in
	 * the MOD uses it (packaging takes every asset of the MOD folder, used or not), else "Change: ... (used by ...)".
	 */
	FString FixLine(const FString& ModName, const FString& Pkg)
	{
		TArray<FName> Refs;
		FAssetRegistryModule::GetRegistry().GetReferencers(FName(*Pkg), Refs, UE::AssetRegistry::EDependencyCategory::Package);
		TArray<FString> Users;
		for (const FName& R : Refs)
		{
			const FString S = R.ToString();
			if (S != Pkg && S.StartsWith(TEXT("/") + ModName + TEXT("/"))) Users.AddUnique(S);
		}
		if (Users.Num() == 0)
		{
			FString File;
			FPackageName::DoesPackageExist(Pkg, &File);
			FString Rel = FPaths::ConvertRelativePathToFull(File);
			FPaths::MakePathRelativeTo(Rel, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
			return FString::Printf(TEXT("\nDelete: %s (file %s). Nothing in the MOD uses it."), *Pkg, *Rel.Replace(TEXT("/"), TEXT("\\")));
		}
		Users.Sort();
		const int32 Shown = FMath::Min(Users.Num(), 5);
		FString List = FString::Join(TArrayView<const FString>(Users.GetData(), Shown), TEXT(", "));
		if (Users.Num() > Shown) List += FString::Printf(TEXT(", ... +%d"), Users.Num() - Shown);
		return FString::Printf(TEXT("\nChange: %s (used by %s)."), *Pkg, *List);
	}

	/**
	 * 12/10 (owner): the first step out of the MOD for every MOD asset (AS-DEP-GAME / -KIT / -KIT-MANNEQUIN / -ENGINE / -OTHER,
	 * AS-DEP-RELEASE info when bInfo). Check MOD Assets, the check before Package MOD and Check This Level all call this, so
	 * a reference that stops packaging is also an error in Check This Level.
	 */
	void CheckModDirectReferences(const FString& ModName, const TArray<FAssetData>& Assets, const TSet<FName>* Release, bool bInfo, TArray<FHistoryMarkerIssue>& Out, const TMap<FName, TArray<FString>>* Pulled = nullptr)
	{
		IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
		const FString Root = TEXT("/") + ModName;
		TMap<FString, TArray<FString>> EnginePluginDeps; // engine plugin name -> "MOD package -> dependency" (one warning per plugin)
		auto PulledLine = [Pulled](const FName& Dep)
		{
			const TArray<FString>* L = Pulled ? Pulled->Find(Dep) : nullptr;
			if (!L || L->Num() == 0) return FString();
			return FString::Printf(TEXT("\nIt also pulls in %d more files from outside the MOD (e.g. %s); they go away with this one fix."), L->Num(), *(*L)[0]);
		};
		for (const FAssetData& A : Assets)
		{
			const FString Pkg = A.PackageName.ToString();
			const FString GameMpc = FindGameMpcCopy(A);
			if (!GameMpc.IsEmpty())
			{
				// Addendum 37: the renderer finds a collection by its StateId only, so this copy takes the place of the game's one.
				Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-MPC-GAME-COPY"), FString::Printf(TEXT("%s is a copy of the base game's Material Parameter Collection %s (same StateId). While your MOD's materials are loaded, the game's own values (camera position, winter, wind...) stop reaching every material, the game's too (for example the clouds over the camera stay). Make your materials use the game's collection %s instead (the kit has it at the same path; right-click the copy > Asset Actions > Replace References), then delete the copy."), *Pkg, *GameMpc, *GameMpc) + FixLine(ModName, Pkg));
			}
			TArray<FName> Deps;
			AR.GetDependencies(A.PackageName, Deps, UE::AssetRegistry::EDependencyCategory::Package);
			// Addendum 28: only references the game build uses go into the cook (editor-only ones do not reach the pak).
			TArray<FName> GameDepList;
			AR.GetDependencies(A.PackageName, GameDepList, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
			const TSet<FName> GameDeps(GameDepList);
			for (const FName& D : Deps)
			{
				const FString Dep = D.ToString();
				if (Dep.StartsWith(Root + TEXT("/")) || Dep.StartsWith(TEXT("/Script/")))
				{
					continue;
				}
				if (IsGameAssetForMods(Dep))
				{
					// 12/10 (owner): base game assets a MOD may use by reference (the kit has a copy at the same path; the game
					// has the original, so the cook leaves it out). PM_CanDash: roads where units sprint.
					if (bInfo) Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-DEP-RELEASE"), FString::Printf(TEXT("%s -> %s (in the game, so it can be used)"), *Pkg, *Dep));
				}
				else if (Dep.StartsWith(TEXT("/Game/")))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-GAME"), FString::Printf(TEXT("%s references the base game asset %s. A MOD cannot reference base game assets (borrow base looks with From in SoldierLookTemplate.json)."), *Pkg, *Dep));
				}
				else if (Dep.StartsWith(FString(TEXT("/")) + KitPluginName + TEXT("/Mannequin/")))
				{
					// 12/5: the kit's mannequin is not in the game. Each MOD has its own copy of the skeleton (the game follows bones by name).
					const FString Own = MannequinSkeletonPackage(ModName);
					const bool bSkeleton = Dep == FString(TEXT("/")) + KitPluginName + TEXT("/Mannequin/UE4_Mannequin_Skeleton");
					const bool bHasOwn = Assets.ContainsByPredicate([&Own](const FAssetData& X) { return X.PackageName.ToString() == Own; });
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-KIT-MANNEQUIN"), FString::Printf(TEXT("%s references the kit's mannequin %s. A MOD cannot reference the kit's mannequin. %s%s"), *Pkg, *Dep,
						bSkeleton ? *FString::Printf(TEXT("Change the mesh's skeleton to %s."), *Own) : *FString::Printf(TEXT("Import the parts onto the skeleton %s (do not use the kit's materials, textures or physics assets; put your own in your MOD)."), *Own),
						bHasOwn ? TEXT("") : TEXT(" This MOD has no skeleton yet. Add it with the menu \"History MOD Kit\" > \"Add to This MOD...\" > \"Character / soldier looks\".")));
				}
				else if (Dep.StartsWith(FString(TEXT("/")) + KitPluginName + TEXT("/")))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-KIT"), FString::Printf(TEXT("%s references the kit sample %s. Kit samples do not go into a MOD. Duplicate it into your MOD's folder and use the copy."), *Pkg, *Dep));
				}
				else if (Release && Release->Contains(D))
				{
					// In the game's release (engine content and engine plugins included): the game has it, so the MOD can use it.
					if (bInfo) Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-DEP-RELEASE"), FString::Printf(TEXT("%s -> %s (in the game, so it can be used)"), *Pkg, *Dep));
				}
				else if (Dep.StartsWith(TEXT("/Engine/")))
				{
					// Addendum 28: the cook copies an engine asset that is not in the game's release list into the MOD's pak, and the
					// game refuses a MOD with files outside its own folder (PK-FILE-OUTSIDE-MOD after packaging). Editor-only
					// references are not cooked. Without a release list this stays a warning (AS-RELEASE-MISSING says why).
					if (!GameDeps.Contains(D))
					{
						continue;
					}
					if (Release)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-ENGINE"), FString::Printf(TEXT("%s references the engine asset %s, which is not in the game's release list. Packaging would put that engine file into your MOD's package, and the game refuses a MOD that contains files outside its own folder. Do not use that engine asset; duplicate it into your MOD's folder and use the copy, or remove the reference."), *Pkg, *Dep) + FixLine(ModName, Pkg) + PulledLine(D));
					}
					else
					{
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("AS-DEP-ENGINE"), FString::Printf(TEXT("%s references the engine asset %s (works if the game also has it, but this is not certain)."), *Pkg, *Dep));
					}
				}
				else if (Release && Dep.StartsWith(TEXT("/InterchangeAssets/")) && GameDeps.Contains(D))
				{
					// 12/10 (owner): a material that importing an FBX / glTF made: its parent is in the engine's Interchange plugin.
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-IMPORTED"), FString::Printf(TEXT("%s is a material made when a file (FBX and so on) was imported, and its parent is an outside material the game cannot use (%s). Make your own master material in your MOD's folder (/%s/ in the Content Browser; the files are in Plugins/%s/Content/) and change this material's Parent to it."), *Pkg, *Dep, *ModName, *ModName) + FixLine(ModName, Pkg) + PulledLine(D));
				}
				else if (const TSharedPtr<IPlugin> EnginePlugin = FindEnginePluginForPackage(Dep))
				{
					if (GameDeps.Contains(D) && Release)
					{
						// 12/10 (owner): one error per MOD asset, naming it and what to do with it.
						Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-ENGINE"), FString::Printf(TEXT("%s references the engine asset %s, which is not in the game's release list. Packaging would put that engine file into your MOD's package, and the game refuses a MOD that contains files outside its own folder. Do not use that engine asset; duplicate it into your MOD's folder and use the copy, or remove the reference."), *Pkg, *Dep) + FixLine(ModName, Pkg) + PulledLine(D));
					}
					else if (GameDeps.Contains(D))
					{
						EnginePluginDeps.FindOrAdd(EnginePlugin->GetName()).AddUnique(FString::Printf(TEXT("%s → %s"), *Pkg, *Dep));
					}
				}
				else
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-DEP-OTHER"), FString::Printf(TEXT("%s references another MOD or an unknown location: %s. A MOD can only use its own assets and the game's: duplicate that asset into your MOD's folder and use the copy."), *Pkg, *Dep));
				}
			}
		}
		// References into engine plugins that are not in the release list: one warning per plugin for this MOD.
		for (const TPair<FString, TArray<FString>>& P : EnginePluginDeps)
		{
			// Addendum 28: like engine assets, the cook copies them into the MOD's pak and the game refuses the MOD.
			Add(Out, Release ? EHistoryIssueSeverity::Error : EHistoryIssueSeverity::Warning, TEXT("AS-DEP-ENGINE"), Release
				? FString::Printf(TEXT("References assets of the engine plugin \"%s\" (%d, e.g. %s), which are not in the game's release list. Packaging would put those engine files into your MOD's package, and the game refuses a MOD that contains files outside its own folder. Do not use them; duplicate them into your MOD's folder and use the copies, or remove the references."), *P.Key, P.Value.Num(), *P.Value[0])
				: FString::Printf(TEXT("References assets of the engine plugin \"%s\" (%d, e.g. %s). It is not in the game's release list, so it works only if the game also has it; this is not certain."), *P.Key, P.Value.Num(), *P.Value[0]));
		}
	}

	/** 34c: the two cook checks that need only the asset registry (Check This Level and the start of Package MOD). */
	void CheckCookOutsideMod(const FString& ModName, bool bDirectToo, TArray<FHistoryMarkerIssue>& Out)
	{
		if (ModName.IsEmpty()) return;
		CheckModPathLengths(ModName, Out);
		if (const TSet<FName>* Release = GetReleasePackages())
		{
			const FString Root = TEXT("/") + ModName;
			CheckProjectCookDefaults(*Release, Root, Out);
		}
		if (bDirectToo)
		{
			// 12/10 (owner): the same first-step check as Check MOD Assets / the check before Package MOD.
			TMap<FName, TArray<FString>> Pulled;
			if (const TSet<FName>* Release = GetReleasePackages()) CheckModDependencyChains(TEXT("/") + ModName, *Release, false, Out, &Pulled);
			TArray<FAssetData> Assets;
			FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*(TEXT("/") + ModName)), Assets, true);
			CheckModDirectReferences(ModName, Assets, GetReleasePackages(), false, Out, &Pulled);
		}
		else if (const TSet<FName>* Release = GetReleasePackages())
		{
			CheckModDependencyChains(TEXT("/") + ModName, *Release, false, Out);
		}
	}

	/** Engine plugin that mounts this package path ("/ACLPlugin/..." -> ACLPlugin), or nullptr. */
	TSharedPtr<IPlugin> FindEnginePluginForPackage(const FString& PackagePath)
	{
		FString Mount = PackagePath.Mid(1);
		int32 Slash;
		if (Mount.FindChar(TEXT('/'), Slash)) Mount.LeftInline(Slash);
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Mount);
		return (Plugin.IsValid() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine && Plugin->GetMountedAssetPath() == TEXT("/") + Mount + TEXT("/")) ? Plugin : nullptr;
	}

	void AddAsset(TArray<FHistoryMarkerIssue>& Out, EHistoryIssueSeverity Sev, const TCHAR* Code, const FString& Msg, const FAssetData& A)
	{
		FHistoryMarkerIssue& I = Out.Emplace_GetRef(Sev, Code, Msg);
		I.Asset = A.GetSoftObjectPath();
	}

	/**
	 * Team colour materials (12/5): MI_X_Ally and MI_X_Enemy next to MI_X are used for allies / enemies on every MOD part.
	 * Names compare without case, like FName and the loader. MAT-TEAM-PAIR (one of the pair missing), MAT-TEAM-NOBASE
	 * (pair without the base material), MAT-TEAM-CASE (suffix spelled other than _Ally / _Enemy).
	 */
	void CheckTeamMaterialPairs(const TArray<FAssetData>& Assets, TArray<FHistoryMarkerIssue>& Out)
	{
		TMap<FString, TSet<FString>> NamesByFolder; // lower-case folder -> lower-case material names
		TArray<const FAssetData*> Materials;
		for (const FAssetData& A : Assets)
		{
			const UClass* C = A.GetClass();
			if (C && C->IsChildOf(UMaterialInterface::StaticClass()))
			{
				Materials.Add(&A);
				NamesByFolder.FindOrAdd(A.PackagePath.ToString().ToLower()).Add(A.AssetName.ToString().ToLower());
			}
		}
		struct FSuffix { const TCHAR* Proper; const TCHAR* Other; };
		static const FSuffix Suffixes[] = { { TEXT("_Ally"), TEXT("_Enemy") }, { TEXT("_Enemy"), TEXT("_Ally") } };
		for (const FAssetData* A : Materials)
		{
			const FString Name = A->AssetName.ToString();
			const TSet<FString>& Folder = NamesByFolder.FindChecked(A->PackagePath.ToString().ToLower());
			for (const FSuffix& S : Suffixes)
			{
				if (!Name.EndsWith(S.Proper, ESearchCase::IgnoreCase))
				{
					continue;
				}
				const FString Base = Name.LeftChop(FCString::Strlen(S.Proper));
				const FString Partner = Base + S.Other;
				if (!Name.EndsWith(S.Proper, ESearchCase::CaseSensitive))
				{
					AddAsset(Out, EHistoryIssueSeverity::Warning, TEXT("MAT-TEAM-CASE"), FString::Printf(TEXT("%s: the suffix's upper/lower case differs from %s. It works, but writing _Ally / _Enemy is recommended."), *A->PackageName.ToString(), S.Proper), *A);
				}
				if (!Folder.Contains(Partner.ToLower()))
				{
					AddAsset(Out, EHistoryIssueSeverity::Error, TEXT("MAT-TEAM-PAIR"), FString::Printf(TEXT("%s: put team-colour materials as a pair, _Ally and _Enemy. With only one of them, both teams use the original material in the game (%s is missing in the same folder)."), *A->PackageName.ToString(), *Partner), *A);
				}
				else if (FCString::Strcmp(S.Proper, TEXT("_Ally")) == 0 && !Folder.Contains(Base.ToLower()))
				{
					// One warning per pair (reported on the _Ally side).
					AddAsset(Out, EHistoryIssueSeverity::Warning, TEXT("MAT-TEAM-NOBASE"), FString::Printf(TEXT("%s: there is a pair %s / %s, but the original material %s is not in the same folder. If no part uses %s, the pair is never used."), *A->PackagePath.ToString(), *Name, *Partner, *Base, *Base), *A);
				}
				break;
			}
		}
	}

	// ---- .glb (read like the game's loader: header, JSON chunk, BIN chunk; nothing decoded) -----------------------------

	uint32 GlbLE32(const uint8* P) { return uint32(P[0]) | (uint32(P[1]) << 8) | (uint32(P[2]) << 16) | (uint32(P[3]) << 24); }
	uint32 GlbBE32(const uint8* P) { return (uint32(P[0]) << 24) | (uint32(P[1]) << 16) | (uint32(P[2]) << 8) | uint32(P[3]); }
	uint32 GlbBE16(const uint8* P) { return (uint32(P[0]) << 8) | uint32(P[1]); }

	/** Width / height from a PNG or JPEG header (sniffed from the bytes). False for other formats. */
	bool ImageHeaderSize(const uint8* P, int64 N, int32& W, int32& H)
	{
		W = H = 0;
		static const uint8 PngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
		if (N >= 24 && FMemory::Memcmp(P, PngSig, 8) == 0 && FMemory::Memcmp(P + 12, "IHDR", 4) == 0)
		{
			W = (int32)FMath::Min<uint32>(GlbBE32(P + 16), MAX_int32);
			H = (int32)FMath::Min<uint32>(GlbBE32(P + 20), MAX_int32);
			return true;
		}
		if (N >= 4 && P[0] == 0xFF && P[1] == 0xD8)
		{
			int64 i = 2;
			while (i + 9 < N)
			{
				if (P[i] != 0xFF) { ++i; continue; }
				const uint8 M = P[i + 1];
				if (M == 0xFF) { ++i; continue; }
				if (M == 0xD8 || M == 0x01 || (M >= 0xD0 && M <= 0xD7)) { i += 2; continue; }
				const int64 Len = GlbBE16(P + i + 2);
				if (Len < 2) return false;
				if (M >= 0xC0 && M <= 0xCF && M != 0xC4 && M != 0xC8 && M != 0xCC)
				{
					H = (int32)GlbBE16(P + i + 5);
					W = (int32)GlbBE16(P + i + 7);
					return true;
				}
				i += 2 + Len;
			}
		}
		return false;
	}

	struct FGlbInfo
	{
		FString Error;                       // empty = read
		bool bHasSkin = false;
		TArray<FName> Joints, JointParents;  // parent = nearest ancestor node that is a joint (NAME_None = root)
		TArray<FIntPoint> Images;            // embedded PNG / JPEG sizes (images that are not, are left out)
		bool bHasBounds = false;
		/** POSITION min/max of every mesh (node transforms ignored), in UE axes as the game loader turns them (12/7, the same as UE's own glTF export): UE X = glTF X, UE Y = glTF Z, UE Z = glTF Y, x100 (cm). */
		FVector Size = FVector::ZeroVector;
	};

	FGlbInfo ReadGlb(const FString& AbsPath)
	{
		FGlbInfo I;
		TArray<uint8> D;
		if (!FFileHelper::LoadFileToArray(D, *AbsPath))
		{
			I.Error = TEXT("Cannot read the file");
			return I;
		}
		if (D.Num() < 20 || GlbLE32(D.GetData()) != 0x46546C67u || GlbLE32(&D[4]) != 2u)
		{
			I.Error = TEXT("Not a glTF 2.0 .glb");
			return I;
		}
		const int64 JsonLen = GlbLE32(&D[12]);
		if (GlbLE32(&D[16]) != 0x4E4F534Au || 20 + JsonLen > D.Num())
		{
			I.Error = TEXT("The file is broken (JSON part)");
			return I;
		}
		int64 BinStart = -1, BinLen = 0;
		const int64 Next = 20 + JsonLen;
		if (Next + 8 <= D.Num() && GlbLE32(&D[Next + 4]) == 0x004E4942u)
		{
			BinLen = GlbLE32(&D[Next]);
			BinStart = Next + 8;
			if (BinStart + BinLen > D.Num())
			{
				I.Error = TEXT("The file is broken (BIN part)");
				return I;
			}
		}
		FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(&D[20]), (int32)JsonLen);
		const FString JsonText(Conv.Length(), Conv.Get());
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid())
		{
			I.Error = TEXT("The file is broken (cannot read the JSON)");
			return I;
		}
		auto Arr = [](const TSharedPtr<FJsonObject>& O, const TCHAR* F) -> const TArray<TSharedPtr<FJsonValue>>&
		{
			static const TArray<TSharedPtr<FJsonValue>> Empty;
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			return (O.IsValid() && O->TryGetArrayField(F, A)) ? *A : Empty;
		};
		auto ObjAt = [](const TArray<TSharedPtr<FJsonValue>>& A, int64 Index) -> TSharedPtr<FJsonObject>
		{
			return (Index >= 0 && Index < A.Num() && A[Index].IsValid()) ? A[Index]->AsObject() : nullptr;
		};
		auto Num = [](const TSharedPtr<FJsonObject>& O, const TCHAR* F, int64 Default) -> int64
		{
			double V;
			return (O.IsValid() && O->TryGetNumberField(F, V)) ? (int64)V : Default;
		};
		const TArray<TSharedPtr<FJsonValue>>& Nodes = Arr(Root, TEXT("nodes"));
		const TArray<TSharedPtr<FJsonValue>>& Views = Arr(Root, TEXT("bufferViews"));
		const TArray<TSharedPtr<FJsonValue>>& Accessors = Arr(Root, TEXT("accessors"));

		// Skins and joints.
		TArray<int32> Parent;
		Parent.Init(INDEX_NONE, Nodes.Num());
		for (int32 n = 0; n < Nodes.Num(); ++n)
		{
			for (const TSharedPtr<FJsonValue>& C : Arr(ObjAt(Nodes, n), TEXT("children")))
			{
				const int64 Ci = C.IsValid() ? (int64)C->AsNumber() : -1;
				if (Ci >= 0 && Ci < Nodes.Num() && Ci != n) Parent[Ci] = n;
			}
		}
		TArray<int32> JointOrder;
		TSet<int32> JointSet;
		for (const TSharedPtr<FJsonValue>& S : Arr(Root, TEXT("skins")))
		{
			for (const TSharedPtr<FJsonValue>& J : Arr(S.IsValid() ? S->AsObject() : nullptr, TEXT("joints")))
			{
				const int64 Ji = J.IsValid() ? (int64)J->AsNumber() : -1;
				if (Ji >= 0 && Ji < Nodes.Num() && !JointSet.Contains((int32)Ji))
				{
					JointSet.Add((int32)Ji);
					JointOrder.Add((int32)Ji);
				}
			}
		}
		I.bHasSkin = JointOrder.Num() > 0;
		auto NodeName = [&](int32 n) { FString Nm; const TSharedPtr<FJsonObject> O = ObjAt(Nodes, n); if (O.IsValid()) O->TryGetStringField(TEXT("name"), Nm); return FName(*Nm); };
		for (int32 J : JointOrder)
		{
			int32 P = Parent[J];
			int32 Guard = 0;
			while (P != INDEX_NONE && !JointSet.Contains(P) && Guard++ <= Nodes.Num()) P = Parent[P];
			I.Joints.Add(NodeName(J));
			I.JointParents.Add(P == INDEX_NONE || !JointSet.Contains(P) ? NAME_None : NodeName(P));
		}

		// Embedded images.
		for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("images")))
		{
			const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
			const TSharedPtr<FJsonObject> View = ObjAt(Views, Num(O, TEXT("bufferView"), -1));
			if (!View.IsValid() || BinStart < 0) continue;
			const int64 Off = Num(View, TEXT("byteOffset"), 0), Len = Num(View, TEXT("byteLength"), -1);
			if (Off < 0 || Len <= 0 || Off + Len > BinLen) continue;
			int32 W, H;
			if (ImageHeaderSize(&D[BinStart + Off], Len, W, H)) I.Images.Add(FIntPoint(W, H));
		}

		// Bounds from the POSITION accessors' min / max.
		FBox Box(ForceInit);
		for (const TSharedPtr<FJsonValue>& M : Arr(Root, TEXT("meshes")))
		{
			for (const TSharedPtr<FJsonValue>& Prim : Arr(M.IsValid() ? M->AsObject() : nullptr, TEXT("primitives")))
			{
				const TSharedPtr<FJsonObject> PO = Prim.IsValid() ? Prim->AsObject() : nullptr;
				const TSharedPtr<FJsonObject>* Attr = nullptr;
				if (!PO.IsValid() || !PO->TryGetObjectField(TEXT("attributes"), Attr)) continue;
				const TSharedPtr<FJsonObject> Acc = ObjAt(Accessors, Num(*Attr, TEXT("POSITION"), -1));
				const TArray<TSharedPtr<FJsonValue>>& Mn = Arr(Acc, TEXT("min"));
				const TArray<TSharedPtr<FJsonValue>>& Mx = Arr(Acc, TEXT("max"));
				if (Mn.Num() == 3 && Mx.Num() == 3)
				{
					Box += FVector(Mn[0]->AsNumber(), Mn[1]->AsNumber(), Mn[2]->AsNumber());
					Box += FVector(Mx[0]->AsNumber(), Mx[1]->AsNumber(), Mx[2]->AsNumber());
				}
			}
		}
		if (Box.IsValid)
		{
			const FVector S = Box.GetSize();
			I.bHasBounds = true;
			I.Size = FVector(S.X, S.Z, S.Y) * 100.0;
		}
		return I;
	}

	bool IsGlbPath(const FString& Path) { return Path.TrimEnd().EndsWith(TEXT(".glb"), ESearchCase::IgnoreCase); }
	bool IsGltfTextPath(const FString& Path) { return Path.TrimEnd().EndsWith(TEXT(".gltf"), ESearchCase::IgnoreCase); }

	// ---- .glb limits of the game (addendum 18). Same reading and the same limits as the loader's HistoryModGltf.cpp InspectFile /
	//      InspectFolder with FLimits' defaults (DefaultGame.ini [HistoryModGltf] can change them in the game; the kit uses the defaults).
	//      One violation refuses the whole MOD in the game, so each is an error here.
	namespace GlbLimits
	{
		// 12/14 (owner): no limits per MOD (file count, total bytes, total image pixels); only the limits per file remain.
		constexpr int64 MaxFileBytes = 64ll * 1024 * 1024;
		constexpr int64 MaxTrianglesPerFile = 150000;
		constexpr int64 MaxVerticesPerFile = 200000;
		constexpr int32 MaxJointsPerSkin = 256;
		constexpr int32 MaxSkinsPerFile = 1;
		constexpr int32 MaxNodesPerFile = 1024;
		constexpr int32 MaxMaterialsPerFile = 16;
		constexpr int32 MaxImagesPerFile = 16;
		constexpr int32 MaxTextureSize = 8192;
		constexpr int32 WarnTextureSize = 2048;
		constexpr int64 SoldierPartTriangleWarning = 20000;
	}

	struct FGlbLimitStats
	{
		int64 Bytes = 0, Triangles = 0, Vertices = 0, Pixels = 0;
		bool bAlly = false, bEnemy = false;
		TArray<FString> LargeImages; // "<index> <w>x<h>" (2048 or more)
	};

	FString Commas(int64 V)
	{
		FString S = FString::Printf(TEXT("%lld"), V);
		for (int32 i = S.Len() - 3; i > (V < 0 ? 1 : 0); i -= 3) S.InsertAt(i, TEXT(','));
		return S;
	}

	/** HistoryModGltf.cpp InspectFile. Violations "<file>: <why>" (at most 8 per file, as the loader). True = no violation. */
	bool InspectGlbLimits(const FString& File, FGlbLimitStats& Out, TArray<FString>& OutBad)
	{
		using namespace GlbLimits;
		Out = FGlbLimitStats();
		const FString Name = FPaths::GetCleanFilename(File);
		const int32 Before = OutBad.Num();
		auto Bad = [&](const FString& Why) { if (OutBad.Num() - Before < 8) OutBad.Add(FString::Printf(TEXT("%s: %s"), *Name, *Why)); };
		auto Obj = [](const TSharedPtr<FJsonValue>& V) -> TSharedPtr<FJsonObject> { return (V.IsValid() && V->Type == EJson::Object) ? V->AsObject() : nullptr; };
		auto Arr = [](const TSharedPtr<FJsonObject>& O, const TCHAR* F) -> const TArray<TSharedPtr<FJsonValue>>&
		{
			static const TArray<TSharedPtr<FJsonValue>> Empty;
			const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
			return (O.IsValid() && O->TryGetArrayField(F, A)) ? *A : Empty;
		};
		auto Num = [](const TSharedPtr<FJsonObject>& O, const TCHAR* F, int64 Default) -> int64
		{
			double V;
			return (O.IsValid() && O->TryGetNumberField(F, V)) ? (int64)V : Default;
		};

		const int64 Size = IFileManager::Get().FileSize(*File);
		Out.Bytes = FMath::Max<int64>(Size, 0);
		if (Size <= 0) { Bad(TEXT("Cannot read the file")); return false; }
		if (Size > MaxFileBytes) { Bad(FString::Printf(TEXT("The file is too large (%s bytes / limit %s)"), *Commas(Size), *Commas(MaxFileBytes))); return false; }
		TArray<uint8> Data;
		if (!FFileHelper::LoadFileToArray(Data, *File)) { Bad(TEXT("Cannot read the file")); return false; }
		const uint8* P = Data.GetData();
		const int64 N = Data.Num();
		if (N < 20 || GlbLE32(P) != 0x46546C67u) { Bad(TEXT("Not a binary glTF (.glb)")); return false; }
		if (GlbLE32(P + 4) != 2) { Bad(TEXT("Not glTF 2.0")); return false; }
		if (GlbLE32(P + 8) != (uint32)N) { Bad(TEXT("The file is broken (length mismatch)")); return false; }
		const int64 JsonLen = GlbLE32(P + 12);
		if (GlbLE32(P + 16) != 0x4E4F534Au || 20 + JsonLen > N) { Bad(TEXT("The file is broken (JSON chunk)")); return false; }
		int64 BinOffset = 0, BinLen = 0;
		{
			const int64 C1 = 20 + JsonLen;
			if (C1 + 8 <= N)
			{
				BinLen = GlbLE32(P + C1);
				if (GlbLE32(P + C1 + 4) != 0x004E4942u || C1 + 8 + BinLen > N) { Bad(TEXT("The file is broken (BIN chunk)")); return false; }
				BinOffset = C1 + 8;
			}
		}
		FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(P + 20), (int32)JsonLen);
		const FString JsonText(Conv.Length(), Conv.Get());
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid()) { Bad(TEXT("The file is broken (cannot read the JSON)")); return false; }
		{
			const TSharedPtr<FJsonObject>* A = nullptr; FString Ver;
			if (!Root->TryGetObjectField(TEXT("asset"), A) || !(*A)->TryGetStringField(TEXT("version"), Ver) || !Ver.StartsWith(TEXT("2."))) Bad(TEXT("Not glTF 2.0"));
			static const TCHAR* Allowed[] = { TEXT("KHR_texture_transform"), TEXT("KHR_mesh_quantization"), TEXT("KHR_materials_emissive_strength") };
			for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("extensionsRequired")))
			{
				const FString E = V.IsValid() ? V->AsString() : FString();
				bool bOk = false; for (const TCHAR* X : Allowed) bOk |= E == X;
				if (!bOk) Bad(FString::Printf(TEXT("Extension %s is not supported (turn compression off in the Blender export)"), *E));
			}
		}
		TArray<int64> BufferLen;
		for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("buffers")))
		{
			const TSharedPtr<FJsonObject> B = Obj(V);
			if (B.IsValid() && B->HasField(TEXT("uri"))) Bad(TEXT("It references external files (export a .glb with everything embedded)"));
			BufferLen.Add(Num(B, TEXT("byteLength"), -1));
		}
		if (BufferLen.Num() > 1) Bad(TEXT("There are several buffers (embed everything in one .glb)"));
		if (BufferLen.Num() == 1 && (BufferLen[0] < 0 || BufferLen[0] > BinLen)) Bad(TEXT("The file is broken (buffer length)"));
		if (OutBad.Num() > Before) return false;

		struct FView { int64 Offset = 0, Length = 0, Stride = 0; bool bOk = false; };
		TArray<FView> Views;
		for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("bufferViews")))
		{
			const TSharedPtr<FJsonObject> O = Obj(V);
			FView W; const int64 Buf = Num(O, TEXT("buffer"), -1);
			W.Offset = Num(O, TEXT("byteOffset"), 0); W.Length = Num(O, TEXT("byteLength"), -1); W.Stride = Num(O, TEXT("byteStride"), 0);
			W.bOk = Buf == 0 && BufferLen.Num() == 1 && W.Offset >= 0 && W.Length >= 0 && W.Offset + W.Length <= BufferLen[0] && W.Stride >= 0 && W.Stride <= 252;
			if (!W.bOk) Bad(FString::Printf(TEXT("The file is broken (bufferView %d)"), Views.Num()));
			Views.Add(W);
		}
		auto ComponentBytes = [](int64 C) -> int64 { return (C == 5120 || C == 5121) ? 1 : (C == 5122 || C == 5123) ? 2 : (C == 5125 || C == 5126) ? 4 : 0; };
		auto TypeComponents = [](const FString& T) -> int64
		{
			return T == TEXT("SCALAR") ? 1 : T == TEXT("VEC2") ? 2 : T == TEXT("VEC3") ? 3 : T == TEXT("VEC4") ? 4 : T == TEXT("MAT2") ? 4 : T == TEXT("MAT3") ? 9 : T == TEXT("MAT4") ? 16 : 0;
		};
		struct FAccessor { int64 Count = 0; bool bOk = false; };
		TArray<FAccessor> Accessors;
		for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("accessors")))
		{
			const TSharedPtr<FJsonObject> O = Obj(V);
			FAccessor A; A.Count = Num(O, TEXT("count"), -1);
			FString Type; if (O.IsValid()) O->TryGetStringField(TEXT("type"), Type);
			const int64 Elem = ComponentBytes(Num(O, TEXT("componentType"), 0)) * TypeComponents(Type);
			A.bOk = A.Count >= 0 && A.Count <= 50000000 && Elem > 0;
			const int64 ViewIdx = Num(O, TEXT("bufferView"), -1);
			if (A.bOk && ViewIdx >= 0)
			{
				if (ViewIdx >= Views.Num() || !Views[ViewIdx].bOk) A.bOk = false;
				else if (A.Count > 0)
				{
					const FView& W = Views[ViewIdx];
					const int64 Stride = W.Stride > 0 ? W.Stride : Elem;
					A.bOk = Num(O, TEXT("byteOffset"), 0) + Stride * (A.Count - 1) + Elem <= W.Length;
				}
			}
			const TSharedPtr<FJsonObject>* Sparse = nullptr;
			if (A.bOk && O->TryGetObjectField(TEXT("sparse"), Sparse) && Num(*Sparse, TEXT("count"), -1) > A.Count) A.bOk = false;
			if (!A.bOk) Bad(FString::Printf(TEXT("The file is broken (accessor %d)"), Accessors.Num()));
			Accessors.Add(A);
		}
		auto AccCount = [&](int64 Idx) -> int64 { return (Idx >= 0 && Idx < Accessors.Num() && Accessors[Idx].bOk) ? Accessors[Idx].Count : -1; };

		const TArray<TSharedPtr<FJsonValue>>& Images = Arr(Root, TEXT("images"));
		if (Images.Num() > MaxImagesPerFile) Bad(FString::Printf(TEXT("Too many images (%d / limit %d)"), Images.Num(), MaxImagesPerFile));
		for (int32 i = 0; i < Images.Num(); ++i)
		{
			const TSharedPtr<FJsonObject> O = Obj(Images[i]);
			FString Mime; if (O.IsValid()) O->TryGetStringField(TEXT("mimeType"), Mime);
			if (O.IsValid() && O->HasField(TEXT("uri"))) { Bad(TEXT("An image is an external file (embed the images in the .glb too)")); continue; }
			if (Mime != TEXT("image/png") && Mime != TEXT("image/jpeg")) { Bad(FString::Printf(TEXT("Image %d has an unsupported format %s (PNG or JPEG)"), i, *Mime)); continue; }
			const int64 VI = Num(O, TEXT("bufferView"), -1);
			if (VI < 0 || VI >= Views.Num() || !Views[VI].bOk) { Bad(FString::Printf(TEXT("The file is broken (image %d)"), i)); continue; }
			int32 W = 0, H = 0;
			if (!ImageHeaderSize(P + BinOffset + Views[VI].Offset, Views[VI].Length, W, H)) { Bad(FString::Printf(TEXT("Image %d is broken"), i)); continue; }
			if (W > MaxTextureSize || H > MaxTextureSize) Bad(FString::Printf(TEXT("Image %d is too large (%dx%d / limit %d)"), i, W, H, MaxTextureSize));
			Out.Pixels += (int64)W * H;
			if (FMath::Max(W, H) >= WarnTextureSize) Out.LargeImages.Add(FString::Printf(TEXT("%d %dx%d"), i, W, H));
		}
		for (const TSharedPtr<FJsonValue>& V : Arr(Root, TEXT("textures")))
		{
			if (Num(Obj(V), TEXT("source"), -1) >= Images.Num()) Bad(TEXT("The file is broken (texture source)"));
		}
		const int32 NumMaterials = Arr(Root, TEXT("materials")).Num();
		if (NumMaterials > MaxMaterialsPerFile) Bad(FString::Printf(TEXT("Too many materials (%d / limit %d)"), NumMaterials, MaxMaterialsPerFile));
		TArray<FString> VariantNames;
		{
			const TSharedPtr<FJsonObject>* RootExt = nullptr; const TSharedPtr<FJsonObject>* VarExt = nullptr;
			if (Root->TryGetObjectField(TEXT("extensions"), RootExt) && (*RootExt)->TryGetObjectField(TEXT("KHR_materials_variants"), VarExt))
			{
				for (const TSharedPtr<FJsonValue>& V : Arr(*VarExt, TEXT("variants")))
				{
					FString VName; const TSharedPtr<FJsonObject> VO = Obj(V);
					VariantNames.Add(VO.IsValid() && VO->TryGetStringField(TEXT("name"), VName) ? VName : FString());
				}
			}
			Out.bAlly = VariantNames.Contains(TEXT("Ally"));
			Out.bEnemy = VariantNames.Contains(TEXT("Enemy"));
		}
		const TArray<TSharedPtr<FJsonValue>>& Meshes = Arr(Root, TEXT("meshes"));
		TArray<int64> MeshTris, MeshVerts;
		for (int32 m = 0; m < Meshes.Num(); ++m)
		{
			int64 T = 0, Vx = 0;
			for (const TSharedPtr<FJsonValue>& PV : Arr(Obj(Meshes[m]), TEXT("primitives")))
			{
				const TSharedPtr<FJsonObject> Prim = Obj(PV);
				if (Num(Prim, TEXT("mode"), 4) != 4) { Bad(FString::Printf(TEXT("Mesh %d has primitives other than triangles (points, lines ...)"), m)); continue; }
				const TSharedPtr<FJsonObject>* Attr = nullptr;
				const int64 Pos = (Prim.IsValid() && Prim->TryGetObjectField(TEXT("attributes"), Attr)) ? AccCount(Num(*Attr, TEXT("POSITION"), -1)) : -1;
				if (Pos < 0) { Bad(FString::Printf(TEXT("Mesh %d has no vertices (POSITION)"), m)); continue; }
				const TSharedPtr<FJsonObject>* E = nullptr;
				if (Prim->TryGetObjectField(TEXT("extensions"), E))
				{
					if ((*E)->HasField(TEXT("KHR_draco_mesh_compression"))) Bad(TEXT("Draco compression is not supported (turn compression off in the export)"));
					const TSharedPtr<FJsonObject>* PV2 = nullptr;
					if ((*E)->TryGetObjectField(TEXT("KHR_materials_variants"), PV2))
					{
						for (const TSharedPtr<FJsonValue>& MV : Arr(*PV2, TEXT("mappings")))
						{
							const int64 Mat = Num(Obj(MV), TEXT("material"), -1);
							if (Mat < 0 || Mat >= NumMaterials) Bad(FString::Printf(TEXT("The file is broken (material variants of mesh %d)"), m));
							for (const TSharedPtr<FJsonValue>& VI : Arr(Obj(MV), TEXT("variants")))
							{
								double D = -1;
								if (!VI.IsValid() || !VI->TryGetNumber(D) || D < 0 || D >= VariantNames.Num()) Bad(FString::Printf(TEXT("The file is broken (material variants of mesh %d)"), m));
							}
						}
					}
				}
				const int64 IdxAcc = Num(Prim, TEXT("indices"), -1);
				const int64 Idx = IdxAcc >= 0 ? AccCount(IdxAcc) : Pos;
				if (Idx < 0) { Bad(FString::Printf(TEXT("The file is broken (indices of mesh %d)"), m)); continue; }
				T += Idx / 3; Vx += Pos;
			}
			MeshTris.Add(T); MeshVerts.Add(Vx);
		}
		const TArray<TSharedPtr<FJsonValue>>& Skins = Arr(Root, TEXT("skins"));
		const TArray<TSharedPtr<FJsonValue>>& Nodes = Arr(Root, TEXT("nodes"));
		if (Skins.Num() > MaxSkinsPerFile) Bad(FString::Printf(TEXT("Too many armatures (skins) (%d / limit %d)"), Skins.Num(), MaxSkinsPerFile));
		for (const TSharedPtr<FJsonValue>& SV : Skins)
		{
			const TArray<TSharedPtr<FJsonValue>>& J = Arr(Obj(SV), TEXT("joints"));
			if (J.Num() > MaxJointsPerSkin) Bad(FString::Printf(TEXT("Too many bones (%d / limit %d)"), J.Num(), MaxJointsPerSkin));
			for (const TSharedPtr<FJsonValue>& JV : J) { const int64 Ni = JV.IsValid() ? (int64)JV->AsNumber() : -1; if (Ni < 0 || Ni >= Nodes.Num()) { Bad(TEXT("The file is broken (skin joints)")); break; } }
		}
		if (Nodes.Num() > MaxNodesPerFile) { Bad(FString::Printf(TEXT("Too many nodes (%d / limit %d)"), Nodes.Num(), MaxNodesPerFile)); return false; }
		TArray<int32> Parent; Parent.Init(INDEX_NONE, Nodes.Num());
		for (int32 n = 0; n < Nodes.Num(); ++n)
		{
			const TSharedPtr<FJsonObject> O = Obj(Nodes[n]);
			if (Num(O, TEXT("mesh"), -1) >= Meshes.Num() || Num(O, TEXT("skin"), -1) >= Skins.Num()) Bad(FString::Printf(TEXT("The file is broken (node %d)"), n));
			for (const TSharedPtr<FJsonValue>& CV : Arr(O, TEXT("children")))
			{
				const int64 C = CV.IsValid() ? (int64)CV->AsNumber() : -1;
				if (C < 0 || C >= Nodes.Num() || C == n || Parent[C] != INDEX_NONE) { Bad(FString::Printf(TEXT("The file is broken (hierarchy of node %d)"), n)); continue; }
				Parent[C] = n;
			}
		}
		for (int32 n = 0; n < Nodes.Num(); ++n)
		{
			int32 Cur = n, Steps = 0;
			while (Cur != INDEX_NONE && Steps <= Nodes.Num()) { Cur = Parent[Cur]; ++Steps; }
			if (Cur != INDEX_NONE) { Bad(TEXT("The file is broken (the node hierarchy loops)")); break; }
		}
		const TArray<TSharedPtr<FJsonValue>>& Scenes = Arr(Root, TEXT("scenes"));
		if (Scenes.Num() == 0) { Bad(TEXT("No scene")); return false; }
		if (OutBad.Num() > Before) return false;
		TArray<int32> Stack;
		for (const TSharedPtr<FJsonValue>& RV : Arr(Obj(Scenes[0]), TEXT("nodes")))
		{
			const int64 R = RV.IsValid() ? (int64)RV->AsNumber() : -1;
			if (R < 0 || R >= Nodes.Num()) { Bad(TEXT("The file is broken (scene nodes)")); return false; }
			Stack.Add((int32)R);
		}
		int32 MeshNodes = 0;
		while (Stack.Num())
		{
			const int32 n = Stack.Pop(EAllowShrinking::No);
			const TSharedPtr<FJsonObject> O = Obj(Nodes[n]);
			const int64 Mi = Num(O, TEXT("mesh"), -1);
			if (Mi >= 0) { Out.Triangles += MeshTris[Mi]; Out.Vertices += MeshVerts[Mi]; ++MeshNodes; }
			for (const TSharedPtr<FJsonValue>& CV : Arr(O, TEXT("children"))) Stack.Add((int32)CV->AsNumber());
			if (Out.Triangles > MaxTrianglesPerFile * 4) break;
		}
		if (MeshNodes == 0) Bad(TEXT("The scene has no mesh"));
		if (Out.Triangles > MaxTrianglesPerFile) Bad(FString::Printf(TEXT("Too many triangles (%s / limit %s)"), *Commas(Out.Triangles), *Commas(MaxTrianglesPerFile)));
		if (Out.Vertices > MaxVerticesPerFile) Bad(FString::Printf(TEXT("Too many vertices (%s / limit %s)"), *Commas(Out.Vertices), *Commas(MaxVerticesPerFile)));
		return OutBad.Num() == Before;
	}

	/** Designated face name (HistoryModCharacters.cpp DesignatedFaceName): "<name>_T_CMP_<digits>" / "<name>_T_Portrait_<digits>" -> "<name>" (case-sensitive). */
	FString DesignatedFaceName(const FString& TextureName)
	{
		for (const TCHAR* Mark : { TEXT("_T_CMP_"), TEXT("_T_Portrait_") })
		{
			const int32 At = TextureName.Find(Mark, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			if (At <= 0) continue;
			const FString Digits = TextureName.Mid(At + FCString::Strlen(Mark));
			if (!Digits.IsEmpty() && Digits.IsNumeric() && !Digits.Contains(TEXT(".")) && !Digits.Contains(TEXT("-"))) return TextureName.Left(At);
		}
		return TextureName;
	}

	/** The 9 base TypeNames (HistoryModLoaderSubsystem.cpp FindBaseSoldierTypeName). */
	bool IsBaseTypeName(const FString& TypeName)
	{
		static const TCHAR* Names[] = { TEXT("歩兵"), TEXT("弓兵"), TEXT("騎兵"), TEXT("銃兵"), TEXT("銃騎兵"), TEXT("砲兵"), TEXT("砲戦車"), TEXT("飛行戦艦"), TEXT("担夫") };
		const FString T = TypeName.TrimStartAndEnd();
		for (const TCHAR* N : Names) if (T == N) return true;
		return false;
	}

	/** Rows of a look template file: [{"RowName": ..}, ..] or {"<RowName>": {..}} (HistoryModSoldiersJson.cpp ReadTemplateRows). Warn = shape messages. */
	bool ReadTemplateRows(const FString& Path, TArray<TPair<FString, TSharedPtr<FJsonObject>>>& Out, TArray<FString>& Warn, TArray<FString>& Dup)
	{
		Out.Reset();
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) return false;
		TMap<FString, int32> Seen;
		auto AddRow = [&](const FString& Name, const TSharedPtr<FJsonObject>& O)
		{
			if (const int32* At = Seen.Find(Name)) { Dup.Add(Name); Out[*At].Value = O; return; }
			Seen.Add(Name, Out.Num());
			Out.Emplace(Name, O);
		};
		TArray<TSharedPtr<FJsonValue>> Rows;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Rows))
		{
			for (int32 i = 0; i < Rows.Num(); ++i)
			{
				const TSharedPtr<FJsonObject> O = (Rows[i].IsValid() && Rows[i]->Type == EJson::Object) ? Rows[i]->AsObject() : nullptr;
				FString Name;
				if (!O.IsValid()) { Warn.Add(FString::Printf(TEXT("[%d]: write the row as an object"), i)); continue; }
				if (!O->TryGetStringField(TEXT("RowName"), Name) || Name.TrimStartAndEnd().IsEmpty()) { Warn.Add(FString::Printf(TEXT("[%d]: \"RowName\" is missing"), i)); continue; }
				AddRow(Name.TrimStartAndEnd(), O);
			}
			return true;
		}
		TSharedPtr<FJsonObject> Root;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid())
		{
			for (const auto& KV : Root->Values)
			{
				if (KV.Key.IsEmpty() || !KV.Value.IsValid() || KV.Value->Type != EJson::Object) { Warn.Add(FString::Printf(TEXT("%s: write it as an object"), *KV.Key)); continue; }
				AddRow(KV.Key, KV.Value->AsObject());
			}
			return true;
		}
		return true; // JS-SYNTAX reports it
	}

	// ---- SoldierLookTemplate.json / UnitLookTemplate.json (addendum 18, 12/6) and SpotLooks.json (spec 2nd ed., 12/5) ----
	//   Every mesh is {"Mesh": path, "Materials": [paths]} (Materials optional); every animation is {"Anim": path, "Rate", "Start",
	//   "Duration"} (all but Anim optional). Path = the MOD's own asset (/<MOD>/.../Name.Name) or a .glb relative to the MOD folder
	//   (ModFiles, which PackageMod copies next to the pak). Keys starting with "_" are comments.

	/** Strict JSON types (FJsonValue converts numbers / bools to strings and anything to an empty object). */
	TSharedPtr<FJsonObject> AsObj(const TSharedPtr<FJsonValue>& V)
	{
		return (V.IsValid() && V->Type == EJson::Object) ? V->AsObject() : nullptr;
	}
	bool StrField(const TSharedPtr<FJsonObject>& O, const TCHAR* F, FString& Out)
	{
		const TSharedPtr<FJsonValue>* V = O.IsValid() ? O->Values.Find(F) : nullptr;
		if (!V || !V->IsValid() || (*V)->Type != EJson::String) return false;
		Out = (*V)->AsString();
		return true;
	}
	bool StrValue(const TSharedPtr<FJsonValue>& V, FString& Out)
	{
		if (!V.IsValid() || V->Type != EJson::String) return false;
		Out = V->AsString();
		return true;
	}

	class FLooksJsonChecker
	{
	public:
		enum class EKind { HumanPart, Skinned, Static, Hair, Weapon, Shield };

		struct FMesh
		{
			UObject* Asset = nullptr;   // USkeletalMesh / UStaticMesh
			bool bGlb = false;
			FGlbInfo Glb;
			FString Path;
			FString Abs;                // .glb: the resolved file
			TArray<FString> Materials;  // JSON Materials per slot that load ("" = the mesh's own material)
		};

		FLooksJsonChecker(const FString& InMod, const TArray<FAssetData>& InAssets, TArray<FHistoryMarkerIssue>& InOut)
			: Mod(InMod), Root(TEXT("/") + InMod), Files(FHistoryModKitTools::GetModFilesDir(InMod)), Assets(InAssets), Out(InOut)
		{
			const FName SkelPkg(*MannequinSkeletonPackage(Mod));
			bHasModSkeleton = Assets.ContainsByPredicate([&SkelPkg](const FAssetData& A) { return A.PackageName == SkelPkg; });
			// Base soldier types (Config/HistoryModKit/SoldierTypes.json: {"<RowName or FinalNameID>": "<TypeName>"}, from the game's DT_SoldierTypeList).
			FString Text;
			TSharedPtr<FJsonObject> T;
			if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("SoldierTypes.json")))
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), T) && T.IsValid())
			{
				for (const auto& KV : T->Values)
				{
					FString Ty;
					if (!KV.Key.StartsWith(TEXT("_")) && StrValue(KV.Value, Ty)) BaseTypes.Add(KV.Key, Ty);
				}
			}
		}

		/**
		 * Addendum 18 (12/6): the looks JSON as the game reads it. The .glb limits of each file in the MOD folder (one violation refuses the MOD),
		 * the soldier type rows of every DT_SoldierTypeList*.json (TypeName, SoldierLookOverride), SoldierLookTemplate.json and
		 * UnitLookTemplate.json at the MOD root (ModFiles).
		 */
		void CheckLookTemplates()
		{
			CheckGlbFolder();
			ReadSoldierTypeLists();
			const FString SPath = Files / TEXT("SoldierLookTemplate.json");
			if (FPaths::FileExists(SPath)) CheckSoldierLookTemplate(SPath);
			CheckOverrideTargets();
			const FString UPath = Files / TEXT("UnitLookTemplate.json");
			if (FPaths::FileExists(UPath)) CheckUnitLookTemplate(UPath);
		}

		/** HistoryModGltf.cpp InspectFolder: every .glb under the MOD folder, .gltf refused. Stats kept for the soldier part triangle warning. */
		void CheckGlbFolder()
		{
			using namespace GlbLimits;
			TArray<FString> Glb, Gltf;
			IFileManager::Get().FindFilesRecursive(Glb, *Files, TEXT("*.glb"), true, false);
			IFileManager::Get().FindFilesRecursive(Gltf, *Files, TEXT("*.gltf"), true, false);
			Glb.Sort();
			const TCHAR* Refused = TEXT(" (the game refuses to load this whole MOD)");
			for (const FString& F : Gltf)
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-GLTF"), FString::Printf(TEXT("%s: .gltf cannot be used. In Blender choose \"glTF Binary (.glb)\" when exporting%s."), *RelToFiles(F), Refused));
			}
			for (const FString& F : Glb)
			{
				FGlbLimitStats S;
				TArray<FString> Bad;
				const bool bOk = InspectGlbLimits(F, S, Bad);
				for (const FString& B : Bad)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-LIMIT"), FString::Printf(TEXT("%s: %s%s."), *RelToFiles(F), *B.RightChop(B.Find(TEXT(": ")) + 2), Refused));
				}
				if (!bOk) continue;
				GlbStats.Add(GlbKey(F), S);
				if (S.bAlly != S.bEnemy)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-GLB-VARIANT"), FString::Printf(TEXT("%s: only one of the material variants Ally / Enemy exists (%s); both teams use the original colours. Make both to use team colours."),
						*RelToFiles(F), S.bAlly ? TEXT("Ally") : TEXT("Enemy")));
				}
				if (S.LargeImages.Num())
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-GLB-TEXSIZE"), FString::Printf(TEXT("%s: large image (%s). 1024 or less is recommended. The game shrinks images larger than 2048 to 2048 when it loads them (larger than %d cannot be loaded)."),
						*RelToFiles(F), *FString::Join(S.LargeImages, TEXT(", ")), MaxTextureSize));
				}
			}
		}

		/** Every DT_SoldierTypeList*.json of the MOD (sub folders too, not *_disabled.json, name order), as HistoryModSoldiersJson.cpp / CollectInvalidSoldierRows read them. */
		void ReadSoldierTypeLists()
		{
			TArray<FString> Found;
			IFileManager::Get().FindFilesRecursive(Found, *Files, TEXT("DT_SoldierTypeList*.json"), true, false);
			Found.Sort();
			for (const FString& Path : Found)
			{
				if (Path.EndsWith(TEXT("_disabled.json"))) continue;
				FString Text;
				TArray<TSharedPtr<FJsonValue>> Rows;
				if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Rows)) continue;
				const FString Clean = FPaths::GetCleanFilename(Path);
				const bool bFullReplace = FPaths::GetBaseFilename(Path).EndsWith(TEXT("_fullReplace"));
				for (const TSharedPtr<FJsonValue>& V : Rows)
				{
					const TSharedPtr<FJsonObject>* O = nullptr;
					if (!V.IsValid() || !V->TryGetObject(O)) continue;
					FTypeRow R;
					(*O)->TryGetStringField(TEXT("RowName"), R.Row);
					(*O)->TryGetStringField(TEXT("FinalNameID"), R.FinalId);
					const bool bHasType = (*O)->HasField(TEXT("TypeName"));
					(*O)->TryGetStringField(TEXT("TypeName"), R.TypeName);
					// A row without TypeName in a normal (merge) file patches a base row; a _fullReplace file is checked row by row.
					if ((bFullReplace || bHasType) && !IsBaseTypeName(R.TypeName))
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-TYPENAME"), FString::Printf(TEXT("%s: %s TypeName=%s: TypeName must be one of the 9 base types (歩兵 弓兵 騎兵 銃兵 銃騎兵 砲兵 砲戦車 飛行戦艦 担夫)%s. The game refuses to load this whole MOD (invalid type name)."),
							*Clean, R.FinalId.IsEmpty() ? *R.Row : *R.FinalId, *R.TypeName, bHasType ? TEXT("") : TEXT(" (in a _fullReplace file every row needs a TypeName)")));
					}
					const TSharedPtr<FJsonObject>* GM = nullptr;
					if ((*O)->TryGetObjectField(TEXT("GeneralStringMap"), GM))
					{
						(*GM)->TryGetStringField(TEXT("SoldierLookOverride"), R.Template);
						R.Template.TrimStartAndEndInline();
					}
					TypeRows.Add(R);
				}
			}
		}

		/** SoldierLookOverride naming a template this MOD does not have (another MOD may have it, so a warning). */
		void CheckOverrideTargets()
		{
			TSet<FString> Done;
			for (const FTypeRow& R : TypeRows)
			{
				if (R.Template.IsEmpty() || TemplateNames.Contains(R.Template)) continue;
				const FString Key = R.Row + TEXT("|") + R.Template;
				if (Done.Contains(Key)) continue;
				Done.Add(Key);
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-LOOK-OVERRIDE"), FString::Printf(TEXT("DT_SoldierTypeList %s: the template of SoldierLookOverride \"%s\" is not in this MOD's SoldierLookTemplate.json (unless another MOD has it, the original look is kept)."),
					R.Row.IsEmpty() ? *R.FinalId : *R.Row, *R.Template));
			}
		}

		void CheckSoldierLookTemplate(const FString& Path)
		{
			File = TEXT("SoldierLookTemplate.json");
			TArray<TPair<FString, TSharedPtr<FJsonObject>>> Rows;
			TArray<FString> Warn, Dup;
			ReadTemplateRows(Path, Rows, Warn, Dup);
			for (const TPair<FString, TSharedPtr<FJsonObject>>& R : Rows) TemplateNames.Add(R.Key);
			if (IsUnchangedTemplate(Path, TEXT("SoldierLookTemplate_Template.json")))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-SAMPLE"), TEXT("SoldierLookTemplate.json is still the sample. If you do not change soldier looks, make its content [] (the sample paths /MyMod/... are not in this MOD)."));
				return;
			}
			RowShapeIssues(Warn, Dup);
			bStrictKeys = true;
			for (const TPair<FString, TSharedPtr<FJsonObject>>& R : Rows) CheckTemplate(R.Key, R.Value);
			bStrictKeys = false;
		}

		void CheckUnitLookTemplate(const FString& Path)
		{
			File = TEXT("UnitLookTemplate.json");
			if (IsUnchangedTemplate(Path, TEXT("UnitLookTemplate_Template.json")))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-SAMPLE"), TEXT("UnitLookTemplate.json is still the sample. If you do not change character looks, make its content [] (the sample paths /MyMod/... are not in this MOD)."));
				return;
			}
			TArray<TPair<FString, TSharedPtr<FJsonObject>>> Rows;
			TArray<FString> Warn, Dup;
			ReadTemplateRows(Path, Rows, Warn, Dup);
			RowShapeIssues(Warn, Dup);

			// Designated face names: the base game's (Config/HistoryModKit/FaceIDs.json from Integration/face_catalog, key = designated name)
			// and the Texture2D assets of this MOD under the same rule.
			TSet<FString> FaceIds;
			{
				FString Text;
				TSharedPtr<FJsonObject> F;
				TArray<TSharedPtr<FJsonValue>> Bare;
				if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("FaceIDs.json"))))
				{
					const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
					if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), F) && F.IsValid())
					{
						if (!F->TryGetArrayField(TEXT("FaceIDs"), List))
						{
							for (const auto& KV : F->Values) if (!KV.Key.StartsWith(TEXT("_"))) FaceIds.Add(KV.Key);
						}
					}
					else if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Bare)) List = &Bare;
					if (List)
					{
						for (const TSharedPtr<FJsonValue>& V : *List)
						{
							FString Id;
							if (StrValue(V, Id) && !Id.IsEmpty()) FaceIds.Add(Id);
						}
					}
				}
			}
			TSet<FString> ModFaces;
			for (const FAssetData& A : Assets)
			{
				if (A.AssetClassPath.GetAssetName() == TEXT("Texture2D")) ModFaces.Add(DesignatedFaceName(A.AssetName.ToString()));
			}
			bool bInfo = false;
			bStrictKeys = true;
			for (const TPair<FString, TSharedPtr<FJsonObject>>& Row : Rows)
			{
				const FString& Key = Row.Key;
				const FString Where = FString::Printf(TEXT("UnitLookTemplate.json %s"), *Key);
				const FString Designated = DesignatedFaceName(Key);
				if (Designated != Key)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-FACE-REALNAME"), FString::Printf(TEXT("%s: write the designated name \"%s\", not the texture's real name (the game does not use this row)."), *Where, *Designated));
					continue; // the game skips the row
				}
				if (FaceIds.Num() == 0)
				{
					if (!bInfo)
					{
						bInfo = true;
						Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-FACE-NOLIST"), TEXT("The list of the base game's face names (Config/HistoryModKit/FaceIDs.json) is empty, so the row names of UnitLookTemplate.json were not checked."));
					}
				}
				else if (!FaceIds.Contains(Key) && !ModFaces.Contains(Key))
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-FACE-KEY"), FString::Printf(TEXT("%s: not a face texture name (neither in the base list nor among this MOD's face textures). %sUnless it is another MOD's face, it is a typo (the game does not use this row)."),
						*Where, Key.StartsWith(TEXT("Face_")) ? TEXT("The Face_M_001 form can no longer be used. Write the designated name from the face list in the MOD guide. ") : TEXT("")));
				}
				const TSharedPtr<FJsonObject>& C = Row.Value;
				UnknownKeys(C, { TEXT("RowName"), TEXT("Hair"), TEXT("Parts") }, Where);
				CheckParts(C, Where, true);
				if (C->HasField(TEXT("Hair")))
				{
					const FString HWhere = Where + TEXT("/Hair");
					if (const TSharedPtr<FJsonObject> H = ObjectOrShape(C->Values[TEXT("Hair")], HWhere, TEXT("Write Hair as {\"Mesh\": \"Meshes/MyHood.glb\"} (a .glb on the History body bones; hair and hood together), {\"Mesh\": \"Meshes/Empty.glb\"} for none, or {\"Mesh\": \"SM_Hair_F_01\", \"Color\": \"#5A3A22\"} for a base game hair (Color works only with a base game hair).")))
					{
						UnknownKeys(H, { TEXT("Mesh"), TEXT("Materials"), TEXT("Color") }, HWhere);
						FMesh R;
						ReadMeshFields(H, HWhere, EKind::Hair, false, R);
						if (H->HasField(TEXT("Color")))
						{
							FString Color;
							bool bOk = StrField(H, TEXT("Color"), Color);
							Color.TrimStartAndEndInline();
							bOk = bOk && (Color.IsEmpty() || (Color.Len() == 7 && Color[0] == TEXT('#')));
							for (int32 i = 1; bOk && i < Color.Len(); ++i) bOk = FChar::IsHexDigit(Color[i]);
							if (!bOk)
							{
								Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-HAIR-COLOR"), FString::Printf(TEXT("%s: write Color as \"#RRGGBB\" (6 hex digits, e.g. \"#5A3A22\")."), *HWhere));
							}
							// B17 (12/6): Color tints only the base game's hair (a hair name). A MOD mesh (StaticMesh path or .glb) keeps its own colours.
							FString HairMesh;
							StrField(H, TEXT("Mesh"), HairMesh);
							HairMesh.TrimStartAndEndInline();
							if (bOk && !Color.IsEmpty() && (HairMesh.Contains(TEXT("/")) || HairMesh.Contains(TEXT("\\")) || HairMesh.EndsWith(TEXT(".glb"), ESearchCase::IgnoreCase)))
							{
								Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-HAIR-COLOR-MOD"), FString::Printf(TEXT("%s: Color works only with the base game's hair (a hair name). With a MOD mesh (%s) it is not used: colour the mesh's own material instead."), *HWhere, *HairMesh));
							}
						}
					}
				}
			}
			bStrictKeys = false;
		}

		void CheckSpotLooks(const FString& Path)
		{
			File = TEXT("SpotLooks.json");
			TSharedPtr<FJsonObject> Obj;
			FString Err;
			if (!LoadJsonObject(Path, Obj, Err))
			{
				return;
			}
			UnknownKeys(Obj, { TEXT("Spots") }, File);
			const TArray<TSharedPtr<FJsonValue>>* Spots = nullptr;
			if (!Obj->TryGetArrayField(TEXT("Spots"), Spots))
			{
				Shape(File, TEXT("Write SpotLooks.json as {\"Spots\": [ {\"SpotType\": \"Village\", \"Meshes\": [ {\"Mesh\": ...} ]} ]}."));
				return;
			}
			for (int32 i = 0; i < Spots->Num(); ++i)
			{
				const FString Where = FString::Printf(TEXT("SpotLooks.json Spots[%d]"), i);
				const TSharedPtr<FJsonObject> S = AsObj((*Spots)[i]);
				if (!S.IsValid())
				{
					Shape(Where, TEXT("Each element of Spots is an object {\"SpotType\" or \"SpotID\", \"Meshes\": [...]}."));
					continue;
				}
				UnknownKeys(S, { TEXT("SpotID"), TEXT("SpotType"), TEXT("Meshes") }, Where);
				FString Id, Type;
				StrField(S, TEXT("SpotID"), Id);
				StrField(S, TEXT("SpotType"), Type);
				Id.TrimStartAndEndInline();
				Type.TrimStartAndEndInline();
				if (Id.IsEmpty() == Type.IsEmpty())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SPOT-ID"), FString::Printf(TEXT("%s: write exactly one of SpotID (one spot) or SpotType (Village / City / Fort)."), *Where));
				}
				else if (!Type.IsEmpty() && !(Type.Equals(TEXT("Village"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("City"), ESearchCase::IgnoreCase)
					|| Type.Equals(TEXT("Fort"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("Castle"), ESearchCase::IgnoreCase)))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SPOT-TYPE"), FString::Printf(TEXT("%s: SpotType \"%s\" cannot be used (Village / City / Fort; Castle = Fort)."), *Where, *Type));
				}
				const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
				if (!S->TryGetArrayField(TEXT("Meshes"), Meshes) || Meshes->Num() == 0)
				{
					Shape(Where, TEXT("Meshes is an array of one or more meshes: [ {\"Mesh\": path, \"Materials\": [paths...], \"Location\": [x,y,z], \"Rotation\": [pitch,yaw,roll], \"Scale\": [x,y,z]} ]."));
					continue;
				}
				for (int32 m = 0; m < Meshes->Num(); ++m)
				{
					const FString MWhere = FString::Printf(TEXT("%s Meshes[%d]"), *Where, m);
					const TSharedPtr<FJsonObject> MO = AsObj((*Meshes)[m]);
					if (!MO.IsValid())
					{
						MeshShape(MWhere, TEXT("SM_MyHouse"));
						continue;
					}
					UnknownKeys(MO, { TEXT("Mesh"), TEXT("Materials"), TEXT("Location"), TEXT("Rotation"), TEXT("Scale") }, MWhere);
					FMesh R;
					ReadMeshFields(MO, MWhere, EKind::Static, true, R);
					for (const TCHAR* F : { TEXT("Location"), TEXT("Rotation"), TEXT("Scale") })
					{
						if (!MO->HasField(F)) continue;
						const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
						double V[3] = { 0, 0, 0 };
						bool bOk = MO->TryGetArrayField(F, A) && A->Num() == 3;
						for (int32 k = 0; bOk && k < 3; ++k) bOk = (*A)[k].IsValid() && (*A)[k]->Type == EJson::Number && (*A)[k]->TryGetNumber(V[k]);
						if (!bOk)
						{
							Shape(MWhere, FString::Printf(TEXT("Write %s as an array of 3 numbers (e.g. \"%s\": [0, 0, 0])."), F, F));
						}
						else if (FCString::Strcmp(F, TEXT("Scale")) == 0 && (V[0] == 0 || V[1] == 0 || V[2] == 0))
						{
							Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SPOT-SCALE"), FString::Printf(TEXT("%s: Scale cannot be 0 (write 1 for the original size)."), *MWhere));
						}
					}
				}
			}
		}

	private:
		FString Mod, Root, Files, File;
		const TArray<FAssetData>& Assets;
		TArray<FHistoryMarkerIssue>& Out;
		bool bHasModSkeleton = false;
		TSet<FString> GlbReported;
		bool bVehicleRefInfo = false;
		bool bStrictKeys = false;            // the look templates: the game warns on "_..." keys too
		struct FTypeRow { FString Row, FinalId, TypeName, Template; };
		TArray<FTypeRow> TypeRows;           // rows of this MOD's DT_SoldierTypeList*.json, file name order
		TSet<FString> TemplateNames;         // RowNames of this MOD's SoldierLookTemplate.json
		TMap<FString, FGlbLimitStats> GlbStats;
		TMap<FString, FString> BaseTypes;    // base RowName / FinalNameID -> TypeName
		TSet<FString> TriWarned;
		TMap<FString, FString> ModMats;      // lower-case package name -> package name (materials of this MOD)
		bool bModMatsBuilt = false;
		TSet<FString> SlotTeamReported;      // mesh|slot|material already reported (B16)

		static FString GlbKey(const FString& Abs)
		{
			FString K = FPaths::ConvertRelativePathToFull(Abs);
			FPaths::NormalizeFilename(K);
			return K.ToLower();
		}

		FString RelToFiles(const FString& Abs) const
		{
			FString R = Abs, Base = Files;
			FPaths::NormalizeFilename(R);
			FPaths::NormalizeDirectoryName(Base);
			return R.StartsWith(Base + TEXT("/")) ? R.RightChop(Base.Len() + 1) : FPaths::GetCleanFilename(R);
		}

		void RowShapeIssues(const TArray<FString>& Warn, const TArray<FString>& Dup)
		{
			for (const FString& W : Warn)
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-ROW"), FString::Printf(TEXT("%s %s (this row is not used). An array is written as [ {\"RowName\": \"Name\", ...} ]."), *File, *W));
			}
			for (const FString& D : Dup)
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-ROW-DUP"), FString::Printf(TEXT("%s %s: the same RowName appears twice (the later row is used). Delete one of the rows or rename it."), *File, *D));
			}
		}

		/** TypeName of a soldier type: this MOD's rows first (the last row that writes one), then the base list. */
		FString TypeNameOf(const FString& Id) const
		{
			if (Id.IsEmpty()) return FString();
			FString Found;
			for (const FTypeRow& R : TypeRows)
			{
				if ((R.Row == Id || R.FinalId == Id) && !R.TypeName.IsEmpty()) Found = R.TypeName;
			}
			if (Found.IsEmpty())
			{
				if (const FString* B = BaseTypes.Find(Id)) Found = *B;
			}
			return Found;
		}

		bool IsKnownSoldierType(const FString& Id) const
		{
			return BaseTypes.Contains(Id) || TypeRows.ContainsByPredicate([&Id](const FTypeRow& R) { return R.Row == Id || R.FinalId == Id; });
		}

		FString SkeletonHint() const
		{
			return bHasModSkeleton ? FString() : FString::Printf(TEXT(" This MOD has no %s. Add it with the menu \"History MOD Kit\" > \"Add to This MOD...\" > \"Character / soldier looks\", then import the parts onto that skeleton."), *MannequinSkeletonPackage(Mod));
		}

		bool IsUnchangedTemplate(const FString& Path, const TCHAR* TemplateName) const
		{
			FString A, B;
			const FString T = KitTemplatePath(TemplateName);
			if (T.IsEmpty() || !FFileHelper::LoadFileToString(A, *Path) || !FFileHelper::LoadFileToString(B, *T)) return false;
			auto Squash = [](const FString& S) { FString R; R.Reserve(S.Len()); for (TCHAR C : S) if (!FChar::IsWhitespace(C)) R.AppendChar(C); return R; };
			return Squash(A) == Squash(B);
		}

		void Shape(const FString& Where, const FString& Msg)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SHAPE"), FString::Printf(TEXT("%s: %s"), *Where, *Msg));
		}

		void MeshShape(const FString& Where, const TCHAR* ExampleName)
		{
			Shape(Where, FString::Printf(TEXT("Write a mesh as an object {\"Mesh\": path, \"Materials\": [paths...]} (Materials is optional). Example: {\"Mesh\": \"/%s/Meshes/%s.%s\"} or {\"Mesh\": \"Meshes/%s.glb\"}"),
				*Mod, ExampleName, ExampleName, ExampleName));
		}

		void AnimShape(const FString& Where)
		{
			Shape(Where, FString::Printf(TEXT("Write an animation as an object {\"Anim\": path, \"Rate\": 1, \"Start\": 0, \"Duration\": seconds} (all but Anim are optional). Example: {\"Anim\": \"/%s/Anims/A_Idle.A_Idle\"}"), *Mod));
		}

		void UnknownKeys(const TSharedPtr<FJsonObject>& O, std::initializer_list<const TCHAR*> Known, const FString& Where)
		{
			for (const auto& P : O->Values)
			{
				if (!bStrictKeys && P.Key.StartsWith(TEXT("_"))) continue;
				bool bKnown = false;
				for (const TCHAR* K : Known) bKnown |= P.Key == K;
				if (!bKnown)
				{
					FString List;
					for (const TCHAR* K : Known) List += (List.IsEmpty() ? TEXT("") : TEXT(", ")) + FString(K);
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-KEY"), FString::Printf(TEXT("%s: unknown key %s (allowed: %s; this key is not read). Check the spelling (upper/lower case counts) or delete the key."), *Where, *P.Key, *List));
				}
			}
		}

		UObject* LoadModAsset(const FString& Path, const FString& Where, UClass* Want, UClass* Want2 = nullptr)
		{
			// Only the parts of Looks, Vehicle, Hair and the UnitLookTemplate parts take a .glb (spec 2.3); those never come here with one.
			if (IsGlbPath(Path))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-NOTHERE"), FString::Printf(TEXT("%s: %s: a .glb cannot be used here (only this MOD's assets /%s/.../Name.Name; .glb works for Looks parts, Vehicle, and character hair and parts). The game does not use this entry."), *Where, *Path, *Mod));
				return nullptr;
			}
			if (IsGltfTextPath(Path))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-GLTF"), FString::Printf(TEXT("%s: %s: .gltf cannot be used (a .glb cannot be used here either; write this MOD's asset /%s/.../Name.Name)."), *Where, *Path, *Mod));
				return nullptr;
			}
			if (!Path.StartsWith(Root + TEXT("/")) || Path.Contains(TEXT("..")))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PATH-OUTSIDE"), FString::Printf(TEXT("%s: %s is outside your MOD (use an asset starting with /%s/ or a .glb path relative to the MOD folder). Borrow base game parts with From."), *Where, *Path, *Mod));
				return nullptr;
			}
			// The game takes only "/<MOD>/.../Name.Name" (HistoryModSoldiersJson.cpp ResolveAuthorPath: the last segment must be "Pkg.Obj").
			{
				FString Pkg, ObjName;
				const FString Last = FPaths::GetCleanFilename(Path);
				if (!Last.Split(TEXT("."), &Pkg, &ObjName) || Pkg.IsEmpty() || ObjName.IsEmpty())
				{
					const FString Name = Last.Replace(TEXT("."), TEXT(""));
					const FString Fixed = Name.IsEmpty() ? FString() : FString::Printf(TEXT("for this path: %s/%s.%s"), *FPaths::GetPath(Path), *Name, *Name);
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PATH-FORM"), FString::Printf(TEXT("%s: add .Name at the end of %s (e.g. /%s/Meshes/SK_Helm.SK_Helm%s%s)."),
						*Where, *Path, *Mod, Fixed.IsEmpty() ? TEXT("") : TEXT("; "), *Fixed));
					return nullptr;
				}
			}
			UObject* Obj = StaticLoadObject(UObject::StaticClass(), nullptr, *Path);
			if (!Obj)
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PATH-MISSING"), FString::Printf(TEXT("%s: %s was not found (write it as /%s/Folder/Name.Name)."), *Where, *Path, *Mod));
				return nullptr;
			}
			if (Want && !Obj->IsA(Want) && !(Want2 && Obj->IsA(Want2)))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PATH-CLASS"), FString::Printf(TEXT("%s: %s is not a %s%s (it is a %s). Write the path of an asset of the right kind."), *Where, *Path, *Want->GetName(), Want2 ? *(TEXT(" or ") + Want2->GetName()) : TEXT(""), *Obj->GetClass()->GetName()));
				return nullptr;
			}
			return Obj;
		}

		bool ResolveGlb(const FString& Raw, const FString& Where, FGlbInfo& OutInfo, FString& OutAbs)
		{
			FString Rel = Raw.TrimStartAndEnd();
			Rel.ReplaceInline(TEXT("\\"), TEXT("/"));
			int32 BadAt = INDEX_NONE;
			bool bBadChar = false;
			for (TCHAR C : { TEXT('*'), TEXT('?'), TEXT('"'), TEXT('<'), TEXT('>'), TEXT('|') }) bBadChar |= Rel.FindChar(C, BadAt);
			if (Rel.StartsWith(TEXT("/")) || Rel.Contains(TEXT(":")) || Rel.Contains(TEXT("..")) || Rel.Contains(TEXT("//")) || bBadChar)
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-PATH"), FString::Printf(TEXT("%s: write %s as a path relative to the MOD folder (ModFiles) (no leading /, and no : .. * ? \" < > |)."), *Where, *Raw));
				return false;
			}
			FString Abs = FPaths::ConvertRelativePathToFull(Files / Rel);
			FPaths::NormalizeFilename(Abs);
			FString Base = Files;
			FPaths::NormalizeDirectoryName(Base);
			if (!Abs.StartsWith(Base + TEXT("/")) || !FPaths::FileExists(Abs))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-MISSING"), FString::Printf(TEXT("%s: %s is not in the MOD folder (%s). Put the file there, or correct the path (relative to that folder, / separators)."), *Where, *Raw, *Files));
				return false;
			}
			OutInfo = ReadGlb(Abs);
			const bool bFirst = !GlbReported.Contains(Abs);
			GlbReported.Add(Abs);
			OutAbs = Abs;
			if (!OutInfo.Error.IsEmpty())
			{
				if (bFirst) Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-BAD"), FString::Printf(TEXT("%s: %s: %s"), *Where, *Raw, *OutInfo.Error));
				return false;
			}
			// Image sizes, team colour variants and the game's limits: CheckGlbFolder (every .glb of the MOD, once).
			return true;
		}

		void CheckMannequinBones(const FString& Where, bool bOk, const FString& Why)
		{
			if (!bOk)
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-LOOKS-SKEL"), FString::Printf(TEXT("%s: make character parts on the History body skeleton (HistoryBody_Reference.glb / the MOD's Mannequin skeleton: only the bones you need of its 71, names and parents as there) (%s).%s"), *Where, *Why, *SkeletonHint()));
			}
		}

		/** Mesh / Materials of an object that is a mesh (a part, or Horse / Creature / Vehicle / Hair itself), then its slots' team colours. */
		bool ReadMeshFields(const TSharedPtr<FJsonObject>& O, const FString& Where, EKind Kind, bool bNeedMesh, FMesh& R)
		{
			const bool bOk = ReadMeshFieldsOnly(O, Where, Kind, bNeedMesh, R);
			if (bOk && R.Asset && !R.bGlb) CheckSlotTeamMaterials(Where, R);
			return bOk;
		}

		/** Lower-case package name -> package name of every material of this MOD (team colour lookup). */
		const TMap<FString, FString>& ModMaterials()
		{
			if (!bModMatsBuilt)
			{
				bModMatsBuilt = true;
				for (const FAssetData& A : Assets)
				{
					const UClass* C = A.GetClass();
					if (C && C->IsChildOf(UMaterialInterface::StaticClass())) ModMats.Add(A.PackageName.ToString().ToLower(), A.PackageName.ToString());
				}
			}
			return ModMats;
		}

		/**
		 * B16 (12/7): team colours per slot, as the game decides them (HistoryModNodes.cpp ApplyModMaterials + FindTeamMaterial):
		 * the slot's material is the JSON Materials[i] when written, else the mesh's own material; then <that material>_Ally and
		 * <that material>_Enemy in the same folder of this MOD are used for allies / enemies. Only this MOD's materials can change.
		 * MAT-TEAM-SLOT: the slot's material has only one of the pair (both sides use the original). MAT-TEAM-OUTSIDE: the slot uses a
		 * material outside this MOD while this MOD has a pair of the same name (the game never uses that pair for this slot).
		 * One message per mesh, slot and material.
		 */
		void CheckSlotTeamMaterials(const FString& Where, const FMesh& R)
		{
			TArray<TPair<FName, UMaterialInterface*>> Slots;
			if (const UStaticMesh* SM = Cast<UStaticMesh>(R.Asset))
			{
				for (const FStaticMaterial& M : SM->GetStaticMaterials()) Slots.Emplace(M.MaterialSlotName, M.MaterialInterface.Get());
			}
			else if (const USkeletalMesh* KM = Cast<USkeletalMesh>(R.Asset))
			{
				for (const FSkeletalMaterial& M : KM->GetMaterials()) Slots.Emplace(M.MaterialSlotName, M.MaterialInterface.Get());
			}
			const TMap<FString, FString>& Mats = ModMaterials();
			const FString Prefix = (Root + TEXT("/")).ToLower();
			for (int32 i = 0; i < Slots.Num(); ++i)
			{
				FString Pkg;
				if (R.Materials.IsValidIndex(i) && !R.Materials[i].IsEmpty())
				{
					Pkg = R.Materials[i];
					int32 Dot = INDEX_NONE;
					if (Pkg.FindLastChar(TEXT('.'), Dot)) Pkg.LeftInline(Dot);
				}
				else if (Slots[i].Value)
				{
					Pkg = Slots[i].Value->GetOutermost()->GetName();
				}
				if (Pkg.IsEmpty()) continue;
				const FString Key = FString::Printf(TEXT("%s|%d|%s"), *R.Path, i, *Pkg).ToLower();
				if (SlotTeamReported.Contains(Key)) continue;
				SlotTeamReported.Add(Key);
				const FString Slot = FString::Printf(TEXT("slot %d (%s)"), i, *Slots[i].Key.ToString());
				const FString Short = FPackageName::GetShortName(Pkg);
				const FString L = Pkg.ToLower();
				if (L.StartsWith(Prefix))
				{
					const FString* A = Mats.Find(L + TEXT("_ally"));
					const FString* E = Mats.Find(L + TEXT("_enemy"));
					if ((A != nullptr) != (E != nullptr))
					{
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("MAT-TEAM-SLOT"), FString::Printf(TEXT("%s: %s of %s uses %s, but only %s is next to it. Both sides use %s in the game (add both _Ally and _Enemy)."),
							*Where, *Slot, *R.Path, *Short, *FPackageName::GetShortName(A ? *A : *E), *Short));
					}
					continue;
				}
				// Outside this MOD (base game, engine, kit): a pair named after it in this MOD is never used.
				const FString WantA = Short.ToLower() + TEXT("_ally");
				for (const TPair<FString, FString>& M : Mats)
				{
					if (FPackageName::GetShortName(M.Key) == WantA)
					{
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("MAT-TEAM-OUTSIDE"), FString::Printf(TEXT("%s: %s of %s uses %s, which is not in this MOD. Team colours replace only this MOD's materials, so %s is not used here. Put a material of this MOD next to the pair and use it on the slot (Materials in the JSON or the mesh's own material)."),
							*Where, *Slot, *R.Path, *Pkg, *M.Value));
						break;
					}
				}
			}
		}

		/**
		 * Facing of a weapon / shield in the mesh's own axes (UE axes; a .glb as the loader reads it: UE X = glTF X, Y = glTF Z, Z = glTF Y).
		 * Swords, spears: grip at the origin, blade along -Z, guard along X, thickness along Y. Guns: muzzle along -Y. Bows: length along Z.
		 * Shield: face in the XZ plane, so Y is the thinnest. Warnings only (the shield front and the bow front are still estimates).
		 */
		void CheckEquipFacing(const FString& Where, const FString& Path, const FVector& Size, bool bShield)
		{
			if (Size.IsNearlyZero()) return;
			if (!bShield && Size.X > Size.Y && Size.X > Size.Z)
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-WEAPON-AXIS"), FString::Printf(TEXT("%s: %s is longest along X (X %.0f, Y %.0f, Z %.0f cm). Weapons are long along Z (swords, spears, bows: blade / length along -Z or Z) or along Y (guns: muzzle toward -Y); X is the guard's width. In Blender: Blender X = UE X, Blender -Y = UE +Y, Blender Z = UE Z."),
					*Where, *Path, Size.X, Size.Y, Size.Z));
			}
			if (bShield && !(Size.Y < Size.X && Size.Y < Size.Z))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-SHIELD-AXIS"), FString::Printf(TEXT("%s: %s is not thinnest along Y (X %.0f, Y %.0f, Z %.0f cm). A shield's face lies in the XZ plane (front toward -Y), so Y should be the thickness. In Blender: Blender X = UE X, Blender -Y = UE +Y, Blender Z = UE Z."),
					*Where, *Path, Size.X, Size.Y, Size.Z));
			}
		}

		bool ReadMeshFieldsOnly(const TSharedPtr<FJsonObject>& O, const FString& Where, EKind Kind, bool bNeedMesh, FMesh& R)
		{
			const TCHAR* Example = (Kind == EKind::Static || Kind == EKind::Weapon || Kind == EKind::Shield) ? TEXT("SM_MyMesh") : TEXT("SK_MyMesh");
			if (O->HasField(TEXT("Materials")))
			{
				const TArray<TSharedPtr<FJsonValue>>* Mats = nullptr;
				if (!O->TryGetArrayField(TEXT("Materials"), Mats))
				{
					Shape(Where, FString::Printf(TEXT("Write Materials as an array of paths (e.g. \"Materials\": [\"/%s/Materials/MI_Steel.MI_Steel\"])."), *Mod));
				}
				else
				{
					R.Materials.SetNum(Mats->Num());
					for (int32 i = 0; i < Mats->Num(); ++i)
					{
						FString MP;
						if (!StrValue((*Mats)[i], MP))
						{
							Shape(Where, FString::Printf(TEXT("Write Materials[%d] as a path string."), i));
							continue;
						}
						if (MP.TrimStartAndEnd().IsEmpty()) continue; // "" = that slot keeps the mesh's own material
						// Only a material that loads replaces the slot (the game keeps the mesh's own otherwise).
						if (LoadModAsset(MP.TrimStartAndEnd(), FString::Printf(TEXT("%s Materials[%d]"), *Where, i), UMaterialInterface::StaticClass())) R.Materials[i] = MP.TrimStartAndEnd();
					}
				}
			}
			if (!O->HasField(TEXT("Mesh")))
			{
				if (bNeedMesh) MeshShape(Where, Example);
				return false;
			}
			if (!StrField(O, TEXT("Mesh"), R.Path) || R.Path.TrimStartAndEnd().IsEmpty())
			{
				MeshShape(Where, Example);
				return false;
			}
			R.Path.TrimStartAndEndInline();
			if (Kind == EKind::Hair && !R.Path.StartsWith(TEXT("/")) && !IsGlbPath(R.Path))
			{
				// 12/11 (looks thread): still taken (the game puts it in its own SM_Hair; Color works). The base game's hair by name only (HistoryModCharacters.cpp: "/", "." and "\" are refused; the name itself is not checked).
				if (R.Path.Contains(TEXT(".")) || R.Path.Contains(TEXT("/")) || R.Path.Contains(TEXT("\\")))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-HAIR-NAME"), FString::Printf(TEXT("%s: %s: write original hair by name only (e.g. SM_Hair_F_01; no . / \\; your own hair is /%s/.../Name.Name or a .glb). The game does not use this hair."),
						*Where, *R.Path, *Mod));
				}
				return false;
			}
			if (IsGltfTextPath(R.Path))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-GLTF"), FString::Printf(TEXT("%s: %s: .gltf cannot be used. In Blender choose \"glTF Binary (.glb)\" when exporting, and write the .glb path."), *Where, *R.Path));
				return false;
			}
			if (IsGlbPath(R.Path) && Kind == EKind::Skinned)
			{
				// Horse / Creature bring their own skeleton and animations: the game takes only a SkeletalMesh in the pak.
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-NOTHERE"), FString::Printf(TEXT("%s: %s: a .glb cannot be used here (only this MOD's skeletal meshes /%s/.../Name.Name). The game does not use this mesh."), *Where, *R.Path, *Mod));
				return false;
			}
			if (IsGlbPath(R.Path))
			{
				R.bGlb = true;
				if (!ResolveGlb(R.Path, Where, R.Glb, R.Abs)) return false;
				if (Kind == EKind::Hair)
				{
					// 12/11: Meshes/Empty.glb = no hair and no hood. As the game (HistoryModCharacters.cpp) it is a skinned .glb with one
					// tiny triangle, so it is checked like any hair below; a .glb with no mesh at all is refused by the game
					// (Gltf_NoMesh, JS-GLB-LIMIT here), so it is not taken as "no hair".
					if (!R.Glb.bHasSkin)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-HAIR-CLASS"), FString::Printf(TEXT("%s: %s has no bones (armature). Hair needs a mesh skinned to the History body bones (the game wears it like a helmet, in place of its own hair). For no hair or hood write Meshes/Empty.glb.%s"), *Where, *R.Path, *SkeletonHint()));
						return false;
					}
					Kind = EKind::HumanPart; // the bones and triangles are checked as a character part
				}
				if ((Kind == EKind::Weapon || Kind == EKind::Shield) && R.Glb.bHasSkin)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-EQUIP-BONES"), FString::Printf(TEXT("%s: %s has bones (an armature). Weapons and shields must have no bones: with bones the game cannot attach them to the hand and they stay frozen at the left hand. In Blender, export the mesh without the armature."), *Where, *R.Path));
					return false;
				}
				if (Kind == EKind::Weapon || Kind == EKind::Shield)
				{
					CheckEquipFacing(Where, R.Path, R.Glb.bHasBounds ? R.Glb.Size : FVector::ZeroVector, Kind == EKind::Shield);
				}
				if (Kind == EKind::Static && R.Glb.bHasSkin)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-BONES"), FString::Printf(TEXT("%s: %s has bones (an armature). Use a .glb without bones here (in Blender, export without the armature)."), *Where, *R.Path));
					return false;
				}
				if (Kind == EKind::HumanPart && !R.Glb.bHasSkin)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-GLB-BONES"), FString::Printf(TEXT("%s: %s has no bones (armature). A mesh driven by bones is needed here.%s"), *Where, *R.Path, *SkeletonHint()));
					return false;
				}
				if (Kind == EKind::HumanPart)
				{
					FString Why;
					CheckMannequinBones(Where, FHistoryModKitTools::CheckBonesAgainstMannequin(R.Glb.Joints, R.Glb.JointParents, Why), Why);
					// HistoryModLoaderSubsystem.cpp LoadModAsset: a soldier part over 20,000 triangles (no LOD) is logged; one warning per file here.
					const FGlbLimitStats* S = GlbStats.Find(GlbKey(R.Abs));
					if (S && S->Triangles > GlbLimits::SoldierPartTriangleWarning && !TriWarned.Contains(GlbKey(R.Abs)))
					{
						TriWarned.Add(GlbKey(R.Abs));
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-GLB-TRIS"), FString::Printf(TEXT("%s: %s has %s triangles (%s or less is recommended for soldier parts; there are no LODs, so many soldiers make battles slow)."),
							*Where, *R.Path, *Commas(S->Triangles), *Commas(GlbLimits::SoldierPartTriangleWarning)));
					}
				}
				return true;
			}
			if (Kind == EKind::Hair)
			{
				// 12/11 (owner): this MOD's Skeletal Mesh on the History body bones, as a Helmet part (the game wears it in the Helmet component).
				UObject* Obj = LoadModAsset(R.Path, Where, nullptr);
				if (Obj && !Obj->IsA<USkeletalMesh>())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-HAIR-CLASS"), FString::Printf(TEXT("%s: %s is a %s. Hair must be a Skeletal Mesh on the History body bones or a .glb with those bones (a Static Mesh cannot be used). For no hair or hood write Meshes/Empty.glb."), *Where, *R.Path, *Obj->GetClass()->GetName()));
					return false;
				}
				Kind = EKind::HumanPart;
			}
			if (Kind == EKind::Weapon || Kind == EKind::Shield)
			{
				// Weapon / Shield: a StaticMesh only (12/7). A SkeletalMesh is not attached to the hand by the game and stays at the left hand.
				UObject* Obj = LoadModAsset(R.Path, Where, nullptr);
				if (Obj && Obj->IsA<USkeletalMesh>())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-EQUIP-BONES"), FString::Printf(TEXT("%s: %s is a Skeletal Mesh. Weapons and shields must be Static Meshes (no bones): with bones the game cannot attach them to the hand and they stay frozen at the left hand. Import it as a Static Mesh."), *Where, *R.Path));
					return false;
				}
				if (Obj && !Obj->IsA<UStaticMesh>())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-LOOKS-CLASS"), FString::Printf(TEXT("%s: %s is a %s. A %s must be a Static Mesh or a .glb without bones."), *Where, *R.Path, *Obj->GetClass()->GetName(), Kind == EKind::Shield ? TEXT("shield") : TEXT("weapon")));
					return false;
				}
				R.Asset = Obj;
				if (const UStaticMesh* SM = Cast<UStaticMesh>(Obj)) CheckEquipFacing(Where, R.Path, SM->GetBoundingBox().GetSize(), Kind == EKind::Shield);
				return R.Asset != nullptr;
			}
			UClass* Want = Kind == EKind::Static ? UStaticMesh::StaticClass() : USkeletalMesh::StaticClass();
			R.Asset = LoadModAsset(R.Path, Where, Want);
			if (Kind == EKind::HumanPart)
			{
				if (const USkeletalMesh* Mesh = Cast<USkeletalMesh>(R.Asset))
				{
					const USkeleton* Skel = Mesh->GetSkeleton();
					if (Skel && Skel->GetPathName().StartsWith(FString(TEXT("/")) + KitPluginName + TEXT("/")))
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-LOOKS-SKEL"), FString::Printf(TEXT("%s: the skeleton of %s is the kit's %s. A MOD cannot reference the kit's mannequin. Change the mesh's skeleton to %s.%s"),
							*Where, *R.Path, *Skel->GetPathName(), *MannequinSkeletonPackage(Mod), *SkeletonHint()));
					}
					else
					{
						FString Why;
						CheckMannequinBones(Where, IsMannequinCompatible(Skel, Why), Why);
					}
				}
			}
			return R.Asset != nullptr;
		}

		bool ReadMeshValue(const TSharedPtr<FJsonValue>& V, const FString& Where, EKind Kind, FMesh& R, bool bKeyCheck = true)
		{
			const TSharedPtr<FJsonObject> O = AsObj(V);
			if (!O.IsValid())
			{
				MeshShape(Where, Kind == EKind::Static ? TEXT("SM_MyMesh") : TEXT("SK_MyHelm"));
				return false;
			}
			if (bKeyCheck) UnknownKeys(O, { TEXT("Mesh"), TEXT("Materials") }, Where);
			return ReadMeshFields(O, Where, Kind, true, R);
		}

		/** Parts of SoldierLookTemplate.json Looks (bUnit false) or of a UnitLookTemplate.json row (bUnit true: Head = head and neck (CharacterMesh0; was Body until 12/11, B15); Hair goes in Hair). */
		void CheckParts(const TSharedPtr<FJsonObject>& Owner, const FString& Where, bool bUnit = false)
		{
			if (!Owner->HasField(TEXT("Parts"))) return;
			const TSharedPtr<FJsonObject>* Parts = nullptr;
			if (!Owner->TryGetObjectField(TEXT("Parts"), Parts))
			{
				Shape(Where + TEXT("/Parts"), FString::Printf(TEXT("Write Parts as {\"Helmet\": {\"Mesh\": \"/%s/Meshes/SK_MyHelm.SK_MyHelm\"}, ...}."), *Mod));
				return;
			}
			static const TCHAR* SoldierParts[] = { TEXT("Head"), TEXT("Helmet"), TEXT("Chest"), TEXT("Pants"), TEXT("Boots"), TEXT("Hands"), TEXT("Arms"), TEXT("Cape"), TEXT("Weapon"), TEXT("Shield") };
			// 12/11 (owner): one head piece per template. A person wears it in Hair (no Helmet); a soldier in Helmet (no Hair).
			static const TCHAR* UnitParts[] = { TEXT("Head"), TEXT("Chest"), TEXT("Pants"), TEXT("Boots"), TEXT("Cape"), TEXT("Hands"), TEXT("Arms"), TEXT("Weapon"), TEXT("Shield") };
			const TCHAR* List = bUnit ? TEXT("Head (head and neck), Chest, Pants, Boots, Cape, Hands, Arms, Weapon, Shield; headwear and hair go in Hair") : TEXT("Head, Helmet, Chest, Pants, Boots, Hands, Arms, Cape, Weapon, Shield");
			for (const auto& P : (*Parts)->Values)
			{
				const FString PWhere = Where + TEXT("/Parts/") + P.Key;
				if (bUnit && P.Key == TEXT("Hair"))
				{
					// The game still reads Parts.Hair as a Hair without Color; the integration thread is removing it (12/6). Write it in Hair.
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-UNIT-PARTHAIR"), FString::Printf(TEXT("%s: write hair in Hair (Parts.Hair is not used)."), *PWhere));
					continue;
				}
				bool bKnown = false;
				for (const TCHAR* N : SoldierParts) bKnown |= !bUnit && P.Key == N;
				for (const TCHAR* N : UnitParts) bKnown |= bUnit && P.Key == N;
				if (!bKnown)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-LOOKS-PART"), FString::Printf(TEXT("%s: unknown part name %s (allowed: %s). This part is not used."), *PWhere, *P.Key, List));
					continue; // the game drops this part
				}
				const EKind Kind = P.Key == TEXT("Weapon") ? EKind::Weapon : P.Key == TEXT("Shield") ? EKind::Shield : EKind::HumanPart;
				FMesh R;
				ReadMeshValue(P.Value, PWhere, Kind, R, !bUnit); // the game warns on extra keys of a soldier part, not of a person's part
			}
		}

		UAnimSequence* ReadAnim(const TSharedPtr<FJsonValue>& V, const FString& Where)
		{
			const TSharedPtr<FJsonObject> O = AsObj(V);
			FString Path;
			if (!O.IsValid() || !StrField(O, TEXT("Anim"), Path) || Path.IsEmpty())
			{
				AnimShape(Where);
				return nullptr;
			}
			UnknownKeys(O, { TEXT("Anim"), TEXT("Rate"), TEXT("Start"), TEXT("Duration") }, Where);
			for (const TCHAR* F : { TEXT("Rate"), TEXT("Start"), TEXT("Duration") })
			{
				const TSharedPtr<FJsonValue>* NV = O->Values.Find(F);
				if (NV && (!NV->IsValid() || (*NV)->Type != EJson::Number))
				{
					Shape(Where, FString::Printf(TEXT("Write %s as a number (e.g. \"%s\": 1)."), F, F));
				}
			}
			return Cast<UAnimSequence>(LoadModAsset(Path, Where, UAnimSequence::StaticClass()));
		}

		void CheckAnims(const TSharedPtr<FJsonObject>& Owner, const FString& Where, const FMesh& Mesh, std::initializer_list<const TCHAR*> Names)
		{
			const TSharedPtr<FJsonObject>* Anims = nullptr;
			if (!Owner->HasField(TEXT("Anims")) || !Owner->TryGetObjectField(TEXT("Anims"), Anims))
			{
				if (Owner->HasField(TEXT("Anims")))
				{
					Shape(Where + TEXT("/Anims"), FString::Printf(TEXT("Write Anims as {\"Idle\": {\"Anim\": \"/%s/Anims/A_Idle.A_Idle\"}, ...}."), *Mod));
				}
				else
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-ANIM-NEED"), FString::Printf(TEXT("%s: Anims is missing (Idle is required). Add an Anims entry with at least Idle (Look Template Editor: drop an Animation Sequence on Idle)."), *Where));
				}
				return;
			}
			FString List;
			for (const TCHAR* N : Names) List += (List.IsEmpty() ? TEXT("") : TEXT(", ")) + FString(N);
			if (!(*Anims)->HasField(TEXT("Idle")))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-ANIM-NEED"), FString::Printf(TEXT("%s/Anims: Idle is required. Add Idle (Look Template Editor: drop an Animation Sequence on Idle)."), *Where));
			}
			const USkeletalMesh* SkMesh = Cast<USkeletalMesh>(Mesh.Asset);
			bool bGlbInfo = false;
			for (const auto& P : (*Anims)->Values)
			{
				if (!bStrictKeys && P.Key.StartsWith(TEXT("_"))) continue;
				const FString AWhere = Where + TEXT("/Anims/") + P.Key;
				bool bKnown = false;
				for (const TCHAR* N : Names) bKnown |= P.Key == N;
				if (!bKnown)
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-ANIM-NAME"), FString::Printf(TEXT("%s: unknown animation name %s (allowed: %s). This animation is not used."), *AWhere, *P.Key, *List));
				}
				const UAnimSequence* Anim = ReadAnim(P.Value, AWhere);
				if (Anim && SkMesh && Anim->GetSkeleton() != SkMesh->GetSkeleton())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-ANIM-SKEL"), FString::Printf(TEXT("%s: the animation's skeleton (%s) differs from the mesh's skeleton (%s). The animation does not play. Import the animation again and choose the mesh's skeleton."), *AWhere,
						Anim->GetSkeleton() ? *Anim->GetSkeleton()->GetPathName() : TEXT("none"), SkMesh->GetSkeleton() ? *SkMesh->GetSkeleton()->GetPathName() : TEXT("none")));
				}
				if (Anim && Mesh.bGlb && !bGlbInfo)
				{
					bGlbInfo = true;
					Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-ANIM-GLB"), FString::Printf(TEXT("%s: the mesh is a .glb, so whether the animation's skeleton matches the mesh was not checked."), *Where));
				}
			}
		}

		/** "From" of Looks / Horse: a soldier type's RowName or FinalNameID (base list or this MOD's rows). The game only logs a wrong one. */
		void CheckFromString(const TSharedPtr<FJsonObject>& O, const FString& Where, bool bHorse)
		{
			FString S;
			if (!O->HasField(TEXT("From"))) return;
			if (!StrField(O, TEXT("From"), S) || S.TrimStartAndEnd().IsEmpty())
			{
				Shape(Where + TEXT("/From"), TEXT("Write From as a soldier type's row name or FinalNameID string (e.g. \"From\": \"ルシュ歩兵\")."));
				return;
			}
			S.TrimStartAndEndInline();
			if (BaseTypes.Num() == 0) return; // no base list: not checked
			if (!IsKnownSoldierType(S))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-LOOKS-FROM"), FString::Printf(TEXT("%s/From: soldier type \"%s\" is neither a base soldier type nor in this MOD's DT_SoldierTypeList (unless it is another MOD's type, it is a typo; the look cannot be borrowed)."), *Where, *S));
				return;
			}
			const FString Type = TypeNameOf(S);
			if (bHorse && !Type.IsEmpty() && Type != TEXT("騎兵") && Type != TEXT("銃騎兵"))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-LOOKS-FROM"), FString::Printf(TEXT("%s/From: \"%s\" is %s. Horses can be borrowed only from soldier types whose TypeName is 騎兵 or 銃騎兵 (the game does not borrow the horse)."), *Where, *S, *Type));
			}
		}

		TSharedPtr<FJsonObject> ObjectOrShape(const TSharedPtr<FJsonValue>& V, const FString& Where, const TCHAR* Hint)
		{
			const TSharedPtr<FJsonObject> O = AsObj(V);
			if (!O.IsValid()) Shape(Where, Hint);
			return O;
		}

		/** One row of SoldierLookTemplate.json (spec 2.2 - 2.9). */
		void CheckTemplate(const FString& Id, const TSharedPtr<FJsonObject>& S)
		{
			const FString Where = FString::Printf(TEXT("SoldierLookTemplate.json %s"), *Id);
			UnknownKeys(S, { TEXT("RowName"), TEXT("Looks"), TEXT("Horse"), TEXT("Creature"), TEXT("AttackSkill"), TEXT("Vehicle") }, Where);

			if (S->HasField(TEXT("Looks")))
			{
				const FString LWhere = Where + TEXT("/Looks");
				if (const TSharedPtr<FJsonObject> L = ObjectOrShape(S->Values[TEXT("Looks")], LWhere, TEXT("Write Looks as {\"From\": soldier type, \"Parts\": {...}, \"Male\": {\"Parts\": {...}}, \"Female\": {\"Parts\": {...}}}.")))
				{
					UnknownKeys(L, { TEXT("From"), TEXT("Parts"), TEXT("Male"), TEXT("Female") }, LWhere);
					CheckFromString(L, LWhere, false);
					CheckParts(L, LWhere);
					for (const TCHAR* Sex : { TEXT("Male"), TEXT("Female") })
					{
						if (!L->HasField(Sex)) continue;
						const FString SWhere = LWhere + TEXT("/") + Sex;
						if (const TSharedPtr<FJsonObject> SO = ObjectOrShape(L->Values[Sex], SWhere, TEXT("Write Male / Female as {\"Parts\": {...}}.")))
						{
							UnknownKeys(SO, { TEXT("Parts") }, SWhere);
							CheckParts(SO, SWhere);
						}
					}
				}
			}
			if (S->HasField(TEXT("Horse")))
			{
				const FString HWhere = Where + TEXT("/Horse");
				if (const TSharedPtr<FJsonObject> H = ObjectOrShape(S->Values[TEXT("Horse")], HWhere, *FString::Printf(TEXT("Write Horse as {\"From\": soldier type} or {\"Mesh\": \"/%s/Horse/SKM_MyHorse.SKM_MyHorse\", \"Anims\": {...}}."), *Mod)))
				{
					UnknownKeys(H, { TEXT("From"), TEXT("Mesh"), TEXT("Materials"), TEXT("Anims") }, HWhere);
					CheckFromString(H, HWhere, true);
					if (!H->HasField(TEXT("From")) && !H->HasField(TEXT("Mesh")))
					{
						Shape(HWhere, TEXT("Horse needs From (borrow the horse of a 騎兵 or 銃騎兵 soldier type) or Mesh."));
					}
					if (H->HasField(TEXT("Mesh")))
					{
						FMesh R;
						ReadMeshFields(H, HWhere, EKind::Skinned, true, R);
						if (!IsGlbPath(R.Path)) // a .glb horse is not used at all
						{
							CheckAnims(H, HWhere, R, { TEXT("Idle"), TEXT("Walk"), TEXT("Run"), TEXT("Charge"), TEXT("Hurt"), TEXT("Death") });
						}
					}
				}
			}
			if (S->HasField(TEXT("Creature")))
			{
				const FString CWhere = Where + TEXT("/Creature");
				if (const TSharedPtr<FJsonObject> C = ObjectOrShape(S->Values[TEXT("Creature")], CWhere, *FString::Printf(TEXT("Write Creature as {\"Mesh\": \"/%s/Wolf/SKM_Wolf.SKM_Wolf\", \"Anims\": {\"Idle\": {...}, ...}}."), *Mod)))
				{
					UnknownKeys(C, { TEXT("Mesh"), TEXT("Materials"), TEXT("Anims") }, CWhere);
					FMesh R;
					ReadMeshFields(C, CWhere, EKind::Skinned, true, R);
					if (!IsGlbPath(R.Path)) // a .glb creature is not used at all
					{
						CheckAnims(C, CWhere, R, { TEXT("Idle"), TEXT("Move"), TEXT("Attack"), TEXT("Hurt"), TEXT("Death") });
					}
				}
				if (S->HasField(TEXT("Looks")))
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-SOLDIER-BOTH"), FString::Printf(TEXT("%s: has both Creature and Looks. In a template with Creature, Looks is not used. Delete one of them."), *Where));
				}
			}
			if (S->HasField(TEXT("Vehicle")))
			{
				const FString VWhere = Where + TEXT("/Vehicle");
				if (const TSharedPtr<FJsonObject> Vh = ObjectOrShape(S->Values[TEXT("Vehicle")], VWhere, *FString::Printf(TEXT("Write Vehicle as {\"Mesh\": \"/%s/Tank/SM_MyTank.SM_MyTank\"}."), *Mod)))
				{
					UnknownKeys(Vh, { TEXT("Mesh"), TEXT("Materials") }, VWhere);
					FMesh R;
					if (ReadMeshFields(Vh, VWhere, EKind::Static, true, R))
					{
						CheckVehicleOrientation(Id, VWhere, R);
					}
				}
			}
			if (S->HasField(TEXT("AttackSkill")))
			{
				// Decision 49A: the name of a base game attack skill (asset MyDA_AISkill_<Name>), from Config/HistoryModKit/AttackSkills.json.
				FString Skill;
				const TArray<FString> Skills = FHistoryModKitTools::GetBaseAttackSkills();
				const FString List = FString::Join(Skills, TEXT(", "));
				if (!StrField(S, TEXT("AttackSkill"), Skill) || Skill.TrimStartAndEnd().IsEmpty())
				{
					Shape(Where + TEXT("/AttackSkill"), FString::Printf(TEXT("Write AttackSkill as the name of a base game attack skill (e.g. \"AttackSkill\": \"ArrowAttack\"; one of: %s)."), *List));
				}
				else
				{
					Skill.TrimStartAndEndInline();
					bool bNameOk = true;
					for (const TCHAR C : Skill) bNameOk &= (C < 128 && (FChar::IsAlnum(C) || C == TEXT('_')));
					if (!bNameOk)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SKILL-NAME"), FString::Printf(TEXT("%s/AttackSkill: \"%s\" cannot be used. Write only the name of a base game attack skill (letters, digits and _; e.g. ArrowAttack). A MOD's own skill asset cannot be used. One of: %s."), *Where, *Skill, *List));
					}
					else if (Skills.Num() == 0)
					{
						Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-SKILL-NOLIST"), FString::Printf(TEXT("%s/AttackSkill: the list of the base game's attack skills (Config/HistoryModKit/AttackSkills.json) is missing, so \"%s\" was not checked."), *Where, *Skill));
					}
					else if (!Skills.ContainsByPredicate([&Skill](const FString& N) { return N.Equals(Skill, ESearchCase::IgnoreCase); }))
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SKILL-NAME"), FString::Printf(TEXT("%s/AttackSkill: the base game has no attack skill \"%s\" (one of: %s). The game keeps the soldier type's own attack."), *Where, *Skill, *List));
					}
				}
			}
		}

		/**
		 * JS-VEH-ORIENT (warning). Vehicle is part of a template, so the soldier types come from SoldierLookOverride: every row of this MOD's
		 * DT_SoldierTypeList*.json naming the template, its TypeName from the MOD's rows or else the base list (Config/HistoryModKit/SoldierTypes.json).
		 * The loader sets the vehicle component's relative scale to 1 when it puts a MOD mesh in (the tank's 3.5 goes away): MOD authors build the
		 * mesh at the size seen in the game. The component's Yaw (-90) applies to both meshes alike, so it is left out. Compared: the base mesh's
		 * local bounds * the component scale (DefaultHistoryModKit.ini VehicleRefs) against the MOD mesh's local bounds. Warn when the longer
		 * horizontal side is X on one and Y on the other (each at least 1.2 times the other side), or when the size (bounds diagonal) is outside
		 * 1/3 to 3 times.
		 */
		void CheckVehicleOrientation(const FString& Template, const FString& Where, const FMesh& R)
		{
			TArray<FString> Ids;
			for (const FTypeRow& T : TypeRows)
			{
				if (!T.Template.IsEmpty() && T.Template == Template) Ids.AddUnique(T.Row.IsEmpty() ? T.FinalId : T.Row);
			}
			if (Ids.Num() == 0)
			{
				Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-VEH-NOTYPE"), FString::Printf(TEXT("%s: no soldier type in this MOD's DT_SoldierTypeList*.json points to template %s with SoldierLookOverride, so the facing and size comparison was skipped."), *Where, *Template));
				return;
			}
			const TArray<FHistoryKitVehicleRef>& Refs = UHistoryModKitSettings::Get()->VehicleRefs;
			TSet<FString> DoneTypes;
			for (const FString& Id : Ids)
			{
				const FString Type = TypeNameOf(Id);
				if (Type.IsEmpty())
				{
					Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-VEH-NOTYPE"), FString::Printf(TEXT("%s: the TypeName of soldier type %s is unknown (neither in this MOD's rows nor in the base list), so the facing and size comparison was skipped."), *Where, *Id));
					continue;
				}
				if (Type != TEXT("砲兵") && Type != TEXT("砲戦車") && Type != TEXT("飛行戦艦"))
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-VEH-TYPE"), FString::Printf(TEXT("%s: soldier type %s is %s. Vehicle is used only for cannons, tanks and airships (TypeName 砲兵 / 砲戦車 / 飛行戦艦). Delete Vehicle from this template, or use the template only for such types."), *Where, *Id, *Type));
					continue;
				}
				if (DoneTypes.Contains(Type)) continue;
				DoneTypes.Add(Type);
				if (Refs.Num() == 0)
				{
					if (!bVehicleRefInfo)
					{
						bVehicleRefInfo = true;
						Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-VEH-NOREF"), TEXT("The base game's vehicle mesh sizes are not in the kit settings yet (VehicleRefs in DefaultHistoryModKit.ini), so the Vehicle facing and size comparison was skipped."));
					}
					return;
				}
				const FHistoryKitVehicleRef* Ref = Refs.FindByPredicate([&Type](const FHistoryKitVehicleRef& V) { return V.TypeName == Type; });
				if (!Ref)
				{
					Add(Out, EHistoryIssueSeverity::Info, TEXT("JS-VEH-NOTYPE"), FString::Printf(TEXT("%s: the kit settings have no base vehicle mesh for TypeName \"%s\", so the facing and size comparison was skipped."), *Where, *Type));
					continue;
				}
				CompareVehicle(Where, R, *Ref);
			}
		}

		void CompareVehicle(const FString& Where, const FMesh& R, const FHistoryKitVehicleRef& Ref)
		{
			FVector Mine = FVector::ZeroVector;
			if (const UStaticMesh* SM = Cast<UStaticMesh>(R.Asset)) Mine = SM->GetBoundingBox().GetSize();
			else if (R.bGlb && R.Glb.bHasBounds) Mine = R.Glb.Size;
			if (Mine.IsNearlyZero() || Ref.Size.IsNearlyZero())
			{
				return;
			}
			// Both in the mesh's own axes; Yaw is the same for both (the component keeps it), so it is not applied.
			const FVector Base = Ref.Size * Ref.Scale;
			auto LongX = [](const FVector& V) { return V.X > V.Y * 1.2; };
			auto LongY = [](const FVector& V) { return V.Y > V.X * 1.2; };
			TArray<FString> Why;
			if ((LongX(Base) && LongY(Mine)) || (LongY(Base) && LongX(Mine)))
			{
				Why.Add(FString::Printf(TEXT("the long side is swapped between X and Y (base X %.0f x Y %.0f cm, this mesh X %.0f x Y %.0f cm). Make it face the same way as the base mesh (long side along %s)"),
					Base.X, Base.Y, Mine.X, Mine.Y, LongY(Base) ? TEXT("Y") : TEXT("X")));
			}
			const double Ratio = Mine.Size() / FMath::Max(Base.Size(), 1.0);
			if (Ratio < 1.0 / 3.0 || Ratio > 3.0)
			{
				Why.Add(FString::Printf(TEXT("its size is %.2f times the base (outside 1/3 to 3 times; the base is X %.0f x Y %.0f x Z %.0f cm in the game. MOD meshes are not scaled up, so make them at the size seen in the game)"),
					Ratio, Base.X, Base.Y, Base.Z));
			}
			if (Why.Num() > 0)
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-VEH-ORIENT"), FString::Printf(TEXT("%s: %s, compared with the base %s (%s): %s.%s"),
					*Where, *R.Path, *Ref.Mesh, *Ref.TypeName, *FString::Join(Why, TEXT("; ")), R.bGlb ? TEXT(" (a .glb is read like the game does: UE X = glTF X, UE Y = glTF Z, UE Z = glTF Y, times 100; in Blender: UE X = Blender X, UE Y = Blender -Y, UE Z = Blender Z, so the front (UE +Y) is Blender -Y)") : TEXT("")));
			}
		}
	};
}

void FHistoryModKitTools::CheckModAssets(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	const UHistoryModKitSettings* S = UHistoryModKitSettings::Get();
	const FString Root = TEXT("/") + ModName;
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	AR.ScanPathsSynchronous({ Root }, true);

	TArray<FAssetData> Assets;
	AR.GetAssetsByPath(FName(*Root), Assets, true);
	Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-COUNT"), FString::Printf(TEXT("%s: %d assets"), *ModName, Assets.Num()));
	if (HasContinentLevel(ModName))
	{
		CheckContinentDataTables(ModName, Out);
	}

	TMap<FString, bool> SkeletonIsMannequin; // skeleton path -> compatible
	FString ReleasePath;
	const TSet<FName>* Release = GetReleasePackages(&ReleasePath);
	TMap<FName, TArray<FString>> Pulled; // 12/10: first step out of the MOD -> what it pulls in further
	if (!Release)
	{
		Add(Out, EHistoryIssueSeverity::Warning, TEXT("AS-RELEASE-MISSING"), FString::Printf(TEXT("Cannot read the game's release list: %s (cannot check whether referenced engine / plugin content is in the game)"), *ReleasePath));
	}
	if (Release)
	{
		CheckProjectCookDefaults(*Release, Root, Out); // 34c: what the project settings add to every cook
		CheckModDependencyChains(Root, *Release, false, Out, &Pulled); // 34c / 12/10: references of references, listed under the first step's AS-DEP-*
	}
	CheckModPathLengths(ModName, Out); // 12/9
	for (const FAssetData& A : Assets)
	{
		const FString ClassName = A.AssetClassPath.GetAssetName().ToString();
		const FString Pkg = A.PackageName.ToString();
		if (!S->AllowedAssetClasses.Contains(ClassName))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-CLASS"), FString::Printf(TEXT("The type of %s (%s) cannot be in a MOD. Allowed are meshes, materials, textures, levels, skeletons and animations (mannequin compatible or your own skeleton) and similar."), *Pkg, *ClassName));
		}
		else if (ClassName == TEXT("MaterialParameterCollection"))
		{
			if (!FindGameMpcCopy(A).IsEmpty()) continue; // AS-MPC-GAME-COPY (an error from CheckModDirectReferences)
			// Addendum 30: a copy in the MOD is a different asset; the base game's Blueprints set values on their own collection only.
			Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-MPC"), FString::Printf(TEXT("%s is a Material Parameter Collection. Its values stay at the defaults saved in the MOD: the base game's Blueprints do not change a collection copied into a MOD."), *Pkg));
		}
		else if (ClassName == TEXT("TextureRenderTarget2D"))
		{
			Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-RENDERTARGET"), FString::Printf(TEXT("%s is a Render Target. Nothing draws into it in the game unless something in the MOD does, so a render target meant to be filled by a Blueprint stays empty."), *Pkg));
		}

		if (ClassName == TEXT("AnimSequence"))
		{
			if (const UAnimSequence* Anim = Cast<UAnimSequence>(A.GetAsset()))
			{
				if (Anim->Notifies.Num() > 0)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-ANIM-NOTIFY"), FString::Printf(TEXT("%s has notifies. MOD animations cannot contain notifies. Delete them."), *Pkg));
				}
			}
		}
		else if (ClassName == TEXT("Skeleton"))
		{
			if (const USkeleton* Skel = Cast<USkeleton>(A.GetAsset()))
			{
				FString Why;
				const bool bMannequin = IsMannequinCompatible(Skel, Why);
				SkeletonIsMannequin.Add(Skel->GetPathName(), bMannequin);
				Add(Out, EHistoryIssueSeverity::Info, TEXT("AS-SKELETON"), FString::Printf(TEXT("%s: %s"), *Pkg, bMannequin ? TEXT("History body skeleton (same bones as HistoryBody_Reference.glb)") : *FString::Printf(TEXT("own skeleton (%s)"), *Why)));
			}
		}
		else if (ClassName == TEXT("SkeletalMesh"))
		{
			if (USkeletalMesh* Mesh = Cast<USkeletalMesh>(A.GetAsset()))
			{
				TSet<const UMaterial*> Seen;
				for (const FSkeletalMaterial& M : Mesh->GetMaterials())
				{
					if (!M.MaterialInterface)
					{
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("AS-MAT-EMPTY"), FString::Printf(TEXT("%s has an empty material slot (it draws with the default grey material). Open the mesh and give every slot a material."), *Pkg));
						continue;
					}
					const UMaterial* Base = M.MaterialInterface->GetMaterial();
					if (!Base || Seen.Contains(Base) || Base->GetPathName().StartsWith(TEXT("/Engine/EngineMaterials/")))
					{
						continue;
					}
					Seen.Add(Base);
					if (!Base->bUsedWithSkeletalMesh)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("AS-MAT-SKEL"), FString::Printf(TEXT("Material %s of %s does not have \"Used with Skeletal Mesh\". It shows grey in the shipped game. Open the material and tick it."), *Pkg, *Base->GetPathName()));
					}
				}
				FString SkelWhy;
				if (!Mesh->GetPhysicsAsset() && !IsMannequinCompatible(Mesh->GetSkeleton(), SkelWhy)) // on the History body skeleton the game supplies one
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("AS-NOPHYS"), FString::Printf(TEXT("%s is on its own skeleton and has no physics asset, so it does not ragdoll when it falls (on the History body skeleton the game supplies one). To fix: make a Physics Asset for the mesh (right-click the mesh > Create > Physics Asset) and save."), *Pkg));
				}
			}
		}
	}

	CheckModDirectReferences(ModName, Assets, Release, true, Out, &Pulled); // 12/10: shared with Check This Level

	CheckTeamMaterialPairs(Assets, Out);

	// JSON next to the pak.
	const FString Files = GetModFilesDir(ModName);
	if (!FPaths::FileExists(Files / TEXT("ModKit.json")))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-NOMODKIT"), TEXT("ModFiles/ModKit.json is missing (no ModID). Use a MOD made with the kit's menu item \"New MOD\"."));
	}
	TArray<FString> JsonFiles;
	IFileManager::Get().FindFilesRecursive(JsonFiles, *Files, TEXT("*.json"), true, false);
	for (const FString& J : JsonFiles)
	{
		TSharedPtr<FJsonObject> Obj;
		FString Err;
		FString Text;
		FFileHelper::LoadFileToString(Text, *J);
		TArray<TSharedPtr<FJsonValue>> Arr;
		TSharedRef<TJsonReader<>> R1 = TJsonReaderFactory<>::Create(Text);
		TSharedRef<TJsonReader<>> R2 = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(R1, Obj) && !FJsonSerializer::Deserialize(R2, Arr))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-SYNTAX"), FString::Printf(TEXT("The JSON is not written correctly: %s. Open the file in a text editor and fix it near the place shown (often a missing comma, a comma after the last item, or a missing quote)."), *J));
		}
	}

	// Looks (addendum 18, 12/6): SoldierLookTemplate.json / UnitLookTemplate.json at the MOD root, SoldierLookOverride in DT_SoldierTypeList*.json.
	// The old files are not read by the game (same message as HistoryModSoldiersJson.cpp WarnOldSoldierFiles, which names the first three).
	{
		TArray<FString> Old;
		for (const TCHAR* N : { TEXT("Soldiers.json"), TEXT("SoldierLooks.json"), TEXT("SoldierOverrides.json"), TEXT("Replacements.json"), TEXT("Monsters.json") })
		{
			if (FPaths::FileExists(Files / N)) Old.Add(N);
		}
		if (Old.Num())
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-OLD-FILE"), FString::Printf(TEXT("%s are not read. Write soldier looks in SoldierLookTemplate.json and character looks in UnitLookTemplate.json"), *FString::Join(Old, TEXT(" / "))));
		}
		for (const TCHAR* N : { TEXT("SoldierLookTemplate.json"), TEXT("UnitLookTemplate.json") })
		{
			if (FPaths::FileExists(Files / TEXT("Json") / N))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("JS-LOOK-PLACE"), FString::Printf(TEXT("Json/%s is not read. Put it directly in ModFiles (after packaging: directly in the MOD folder)."), N));
			}
		}
	}
	FLooksJsonChecker Looks(ModName, Assets, Out);
	Looks.CheckLookTemplates();
	if (FPaths::FileExists(Files / TEXT("SpotLooks.json")))
	{
		Looks.CheckSpotLooks(Files / TEXT("SpotLooks.json"));
	}
}

// =====================================================================================================================
// Stage 2: battlefield level
// =====================================================================================================================

namespace HistoryKit
{
	/** The game bakes the slot area with the same tile grid: the slot centre should sit on a tile corner (warning only). */
	void CheckSlotTileAlignment(UWorld* World, TArray<FHistoryMarkerIssue>& Out)
	{
		const FVector C = UHistoryModKitSettings::Get()->SlotCenter;
		const double Tile = GetNavTileSize(World);
		if (Tile <= 0.0) return;
		auto OffGrid = [Tile](double V)
		{
			const double R = FMath::Fmod(FMath::Abs(V), Tile);
			return FMath::Min(R, Tile - R) > 1.0;
		};
		if (OffGrid(C.X) || OffGrid(C.Y))
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-SLOT-GRID"), FString::Printf(TEXT("The centre of the MOD slot (X=%.0f, Y=%.0f) is not a multiple of the navmesh tile size %.0f cm. Tile borders may not line up with the base game (a problem of the kit setting SlotCenter, not something authors fix)."), C.X, C.Y, Tile));
		}
	}
}

void FHistoryModKitTools::CheckBattlefieldLevel(UWorld* World, ULevel* Level, TArray<FHistoryMarkerIssue>& Out, const FVector& SlotOrigin)
{
	if (!World || !Level)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NOLEVEL"), TEXT("The battlefield level is not loaded."));
		return;
	}
	CheckCookOutsideMod(GetModNameOfPackage(Level->GetOutermost()->GetName()), true, Out); // 34c
	const UHistoryModKitSettings* S = UHistoryModKitSettings::Get();
	const FString LevelPath = Level->GetOutermost()->GetName();
	if (GetModNameOfPackage(LevelPath).IsEmpty())
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NOTINMOD"), FString::Printf(TEXT("Level %s is not in a MOD folder. Make battlefields in your MOD (menu \"New MOD\" or \"Add to This MOD\" copies the templates into /<MOD>/Maps/)."), *LevelPath));
	}
	// Addendum 22 (B12): the level is open directly (the usual way) or as a sublevel (the kit's host map in PackageMod / the self-test).

	TArray<AHistoryModMarker*> Markers;
	UHistoryMarkerRules::GatherMarkers(Level, Markers);
	UHistoryMarkerRules::CheckBattlefieldMarkers(Markers, Out);
	HistoryKit::CheckUnwalkablePlanes(Level, Out);

	for (const AHistoryModMarker* M : Markers) // 12/9: a marker attached to another actor (it still counts where it is)
	{
		if (M && M->GetAttachParentActor())
		{
			Add(Out, EHistoryIssueSeverity::Info, TEXT("MK-ATTACHED"), FString::Printf(TEXT("%s is attached to %s. Its place in the world is used, so this works, but markers are best left unattached (drag it out from under %s in the Outliner)."), *M->GetActorLabel(), *M->GetAttachParentActor()->GetActorLabel(), *M->GetAttachParentActor()->GetActorLabel()), M);
		}
	}

	// The battlefield must fit in the game's MOD slot. Authors build around the origin; PackageMod moves the level to
	// SlotCenter at package time (and checks it again there with SlotOrigin = the offset).
	if (const AHistoryBattleBoundsMarker* B = FindBattleBounds(Level))
	{
		const FTransform T(FRotator(0.f, B->GetActorRotation().Yaw, 0.f), B->GetActorLocation());
		const FBox Slot(SlotOrigin - S->SlotHalfExtent, SlotOrigin + S->SlotHalfExtent);
		for (int32 i = 0; i < 8; ++i)
		{
			const FVector Corner = T.TransformPositionNoScale(FVector((i & 1) ? B->HalfExtent.X : -B->HalfExtent.X, (i & 2) ? B->HalfExtent.Y : -B->HalfExtent.Y, (i & 4) ? B->HalfExtent.Z : -B->HalfExtent.Z));
			if (!Slot.IsInsideOrOn(Corner))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-SLOT"), FString::Printf(TEXT("The battle bounds stick out of the MOD slot (centre %s, half size %s). Build the battlefield around the origin (at package time it is moved to the game's slot automatically)."), *SlotOrigin.ToCompactString(), *S->SlotHalfExtent.ToCompactString()), B);
				break;
			}
		}
	}

	// Ground under every spawn area (base: ray 5 m above to 50 m below).
	for (AHistoryModMarker* M : Markers)
	{
		if (const AHistoryArmySpawnMarker* Sp = Cast<AHistoryArmySpawnMarker>(M))
		{
			// Addendum 36 H: from the box centre (pivot on the ground: half the box height above it, so a pivot a little
			// inside the ground still finds that ground).
			if (!HasGround(World, Sp->GetGroundBoxCenter()))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NOGROUND"), TEXT("There is no ground blocking Visibility right below the spawn point (5 m above to 50 m below). Soldiers cannot spawn. Move the marker over the ground, or give the ground mesh collision (for example BlockAll)."), Sp);
			}
			const FTransform T(FRotator(0.f, Sp->GetActorRotation().Yaw, 0.f), Sp->GetGroundBoxCenter());
			const FVector SH = Sp->HalfExtent * Sp->GetActorScale3D().GetAbs(); // addendum 37 I-20: the game scales the area
			for (int32 i = 0; i < 4; ++i)
			{
				const FVector Corner = T.TransformPositionNoScale(FVector((i & 1) ? SH.X : -SH.X, (i & 2) ? SH.Y : -SH.Y, 0.f));
				if (!HasGround(World, Corner))
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-NOGROUND-EDGE"), TEXT("There is no ground under a corner of the spawn area. Keep the area over the ground."), Sp);
					break;
				}
			}
		}
	}

	// Addendum 37 H, BF-BOX-HEIGHT-DIFF: the floor height under the 4 corners and a grid (about every 2 m, at most 15 x 15 points)
	// of every spawn area and defence area (first Visibility hit from 10 m above the box centre height to 50 m below). The game's FindSpawnFloor looks only 5 m above to 50 m below each soldier's point, so where the
	// floor inside the box rises or falls more than 5 m, soldiers can end up under the ground or on another floor.
	for (AHistoryModMarker* M : Markers)
	{
		FVector H;
		if (const AHistoryArmySpawnMarker* Sp = Cast<AHistoryArmySpawnMarker>(M)) H = Sp->HalfExtent;
		else if (const AHistoryDefenceAreaMarker* Da = Cast<AHistoryDefenceAreaMarker>(M)) H = Da->HalfExtent;
		else continue;
		H *= M->GetActorScale3D().GetAbs(); // as the game (scale x HalfExtent)
		const FTransform T(FRotator(0.f, M->GetActorRotation().Yaw, 0.f), M->GetGroundBoxCenter());
		const int32 NX = FMath::Clamp(FMath::CeilToInt(2.f * H.X / 200.f), 1, 14);
		const int32 NY = FMath::Clamp(FMath::CeilToInt(2.f * H.Y / 200.f), 1, 14);
		float MinZ = TNumericLimits<float>::Max(), MaxZ = -TNumericLimits<float>::Max();
		for (int32 ix = 0; ix <= NX; ++ix)
		{
			for (int32 iy = 0; iy <= NY; ++iy)
			{
				const FVector P = T.TransformPositionNoScale(FVector(-H.X + 2.f * H.X * ix / NX, -H.Y + 2.f * H.Y * iy / NY, 0.f));
				FHitResult Hit;
				FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitBoxHeight), true);
				Params.AddIgnoredActor(M);
				// From 10 m above (not the game's 5 m): a floor that rises more than 5 m above the box must be seen to be reported.
				if (World->LineTraceSingleByChannel(Hit, P + FVector(0, 0, 1000.f), P - FVector(0, 0, HistoryMarkerConstants::SpawnTraceDown), ECC_Visibility, Params))
				{
					MinZ = FMath::Min(MinZ, static_cast<float>(Hit.ImpactPoint.Z));
					MaxZ = FMath::Max(MaxZ, static_cast<float>(Hit.ImpactPoint.Z));
				}
			}
		}
		if (MaxZ - MinZ > 500.f)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-BOX-HEIGHT-DIFF"), FString::Printf(TEXT("The ground inside this box rises and falls by %.1f m. Keep it within 5 m (the game looks for the floor only 5 m above to 50 m below each soldier, so soldiers can end up under the ground or on another floor). Make the box smaller or move it to flatter ground."), (MaxZ - MinZ) / 100.f), M);
		}
	}

	// 12/10 BF-MARKER-FLOATING: a ground marker (pivot on the ground) whose pivot is more than 50 cm above the first floor below
	// it (e.g. a floating old box that the conversion script left in place). The game still drops onto that floor.
	for (AHistoryModMarker* M : Markers)
	{
		if (!M || !M->IsPivotOnGround())
		{
			continue;
		}
		const FVector P = M->GetActorLocation();
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitFloating), true);
		Params.AddIgnoredActor(M);
		// From 60 cm above the pivot, so a pivot sunk a little into the floor (or into a wall walk) finds that floor.
		if (World->LineTraceSingleByChannel(Hit, P + FVector(0, 0, 60.f), P - FVector(0, 0, HistoryMarkerConstants::SpawnTraceDown), ECC_Visibility, Params))
		{
			const float Gap = P.Z - Hit.ImpactPoint.Z;
			if (Gap > 50.f)
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-MARKER-FLOATING"), FString::Printf(TEXT("The marker's pivot floats %.0f cm above the floor. Move it down onto the floor (in the game the soldiers drop to the floor below, but the box you see here is not where they stand)."), Gap), M);
			}
		}
	}

	// Navmesh: baked into this level (counted from its saved chunks), and every place soldiers must reach is on it.
	UNavigationSystemV1* Nav = GetNav(World);
	const int32 BfTiles = CheckLevelNavChunk(Level, TEXT("BF"), TEXT("the menu item \"Bake Navmesh\" places it"), Out);
	Add(Out, EHistoryIssueSeverity::Info, TEXT("BF-NAV-TILES"), FString::Printf(TEXT("Navmesh tiles baked into this level: %d (one tile is %.0f cm square)"), BfTiles, GetNavTileSize(World)));
	CheckSlotTileAlignment(World, Out);
	if (!Nav || !FindRecast(World))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-NONE"), TEXT("There is no navmesh to check against. Open your battlefield level from the Content Browser (the kit builds a working navmesh when it opens) and make sure it has a NavMeshBoundsVolume."));
	}
	else
	{
		const FVector Ext = HistoryMarkerConstants::NavProjectExtent;
		const bool bFieldLevel = FindBattleBounds(Level) && FindBattleBounds(Level)->BattlefieldType == EHistoryBattlefieldType::Field;
		for (AHistoryModMarker* M : Markers)
		{
			auto Need = [&](const FVector& P, const TCHAR* What)
			{
				// Layered scenes: the nearest navmesh floor below the point counts (never one above while one below exists).
				FVector Floor;
				if (PlacedNavPoint(World, Nav, P, Ext.Z, Ext.Z, Floor))
				{
					return;
				}
				if (!OnNav(Nav, P, Ext))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-OFF"), FString::Printf(TEXT("%s is not on the navmesh. Soldiers cannot reach it (bake the navmesh again or move it)."), What), M);
				}
			};
			// Soldiers drop from the spawn marker onto the ground below it (B10), so the navmesh is checked where they land.
			if (Cast<AHistoryArmySpawnMarker>(M))
			{
				Need(SpawnGroundPoint(World, M->GetGroundBoxCenter()), TEXT("Spawn point (the ground under it)"));
				// Field: the game moves an army 20 m back from the spawn point when it has 30 or more soldiers (10 or fewer: 0 m).
				if (bFieldLevel)
				{
					const FVector Back = SpawnGroundPoint(World, M->GetGroundBoxCenter()) - M->GetFacing2D() * 2000.f;
					FVector Floor;
					if (!PlacedNavPoint(World, Nav, Back + FVector(0.f, 0.f, 300.f), HistoryMarkerConstants::SpawnBackSearchZ + 300.f, HistoryMarkerConstants::SpawnBackSearchZ, Floor) && !OnNav(Nav, Back, FVector(Ext.X, Ext.Y, HistoryMarkerConstants::SpawnBackSearchZ)))
					{
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-SPAWN-BACK"), TEXT("There is no navmesh 20 m behind this spawn point. In a field battle the game moves an army of 30 or more soldiers 20 m back from the spawn point (10 or fewer stay on it), so a large army would be placed off the navmesh. Extend the ground and navmesh behind the marker, or move the marker forward."), M);
					}
				}
			}
			else if (Cast<AHistoryDefenceAreaMarker>(M)) Need(M->GetActorLocation(), TEXT("Defence area"));
			else if (Cast<AHistoryArcherPointMarker>(M)) Need(M->GetActorLocation(), TEXT("Archer point on the wall"));
			else if (const AHistoryGateMarker* G = Cast<AHistoryGateMarker>(M))
			{
				// 12/10 (BF-NAV-OFF on a resistance base): the loader puts the base gate's attack points at Xf.TransformPosition
				// (the marker's scale included, d5d00bf), so they are checked there, not unscaled. The game does not move them
				// (as the base: its gates stand in open passages, so their points on the centre line are on the navmesh). A point
				// off the navmesh stays an error; the text says how far forward (+X, the green arrow) the navmesh is, found by
				// stepping forward 20 cm at a time, so the author can fix it: move the point / marker (still within the sword's
				// reach, as MK-GATE-ATTACKPOINT-FAR), else the whole gate; with nothing ahead, the nearest navmesh.
				const FTransform T = G->GetActorTransform();
				const FVector GS = T.GetScale3D().GetAbs();
				const FVector Fwd = T.GetRotation().GetForwardVector().GetSafeNormal2D();
				const float Reach = HistoryMarkerConstants::GateDamageBaseHalf.X * GS.X + 100.f; // = MK-GATE-ATTACKPOINT-FAR
				auto OnNavHere = [&](const FVector& Q) { FVector Floor; return PlacedNavPoint(World, Nav, Q, Ext.Z, Ext.Z, Floor) || OnNav(Nav, Q, Ext); };
				for (int32 i = 0; i < G->AttackPoints.Num(); ++i)
				{
					const FVector Local = G->AttackPoints[i];
					const FVector P = T.TransformPosition(Local);
					if (OnNavHere(P)) continue;
					float Ahead = -1.f;
					for (float d = 20.f; d <= 2000.f; d += 20.f)
					{
						if (OnNavHere(P + Fwd * d)) { Ahead = d; break; }
					}
					if (Ahead > 0.f && FMath::Abs(Local.X * GS.X + Ahead) <= Reach)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-OFF"), FString::Printf(TEXT("Attack point %d of %d of this gate is off the navmesh, so soldiers cannot reach it. Move the gate marker or this attack point (its diamond) forward (toward the green arrow) by about %.0f cm."), i + 1, G->AttackPoints.Num(), Ahead), M);
					}
					else if (Ahead > 0.f)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-OFF"), FString::Printf(TEXT("Attack point %d of %d of this gate is off the navmesh, so soldiers cannot reach it. The navmesh starts about %.0f cm in front of it, farther than a soldier's sword reaches from the gate. Move the whole gate marker forward (toward the green arrow) by about %.0f cm, to the edge of your wall or building."), i + 1, G->AttackPoints.Num(), Ahead, Ahead), M);
					}
					else
					{
						FNavLocation Near;
						if (Nav->ProjectPointToNavigation(P, Near, FVector(1000.f, 1000.f, Ext.Z)))
						{
							const FVector L = T.InverseTransformVectorNoScale(Near.Location - P);
							Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-OFF"), FString::Printf(TEXT("Attack point %d of %d of this gate is off the navmesh, so soldiers cannot reach it, and there is no navmesh straight in front of it. The nearest navmesh is %.0f cm away: %.0f cm toward the front (the green arrow), %.0f cm along the gate (+Y), %.0f cm up. Move the gate marker there, or turn it so the green arrow points to the attackers' ground."), i + 1, G->AttackPoints.Num(), FVector(L.X, L.Y, 0.f).Size(), L.X, L.Y, L.Z), M);
						}
						else
						{
							Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-OFF"), FString::Printf(TEXT("Attack point %d of %d of this gate is off the navmesh, so soldiers cannot reach it, and there is no navmesh within 10 m of it. Bake the navmesh again, or move the gate marker onto ground the soldiers can walk on."), i + 1, G->AttackPoints.Num()), M);
						}
					}
				}
			}
			else if (const AHistoryDuelMarker* D = Cast<AHistoryDuelMarker>(M))
			{
				Need(D->GetPointTransform(0).GetLocation(), TEXT("Duel position A"));
				Need(D->GetPointTransform(1).GetLocation(), TEXT("Duel position B"));
			}
		}
		// Attackers must be able to walk to the gates / defenders.
		// Field (one kind of spawn marker): every spawn must reach the first one (any two can be picked).
		const bool bFieldPaths = FindBattleBounds(Level) && FindBattleBounds(Level)->BattlefieldType == EHistoryBattlefieldType::Field;
		TArray<const AHistoryArmySpawnMarker*> Attackers;
		TArray<FVector> Targets;
		for (AHistoryModMarker* M : Markers)
		{
			if (const AHistoryArmySpawnMarker* Sp = Cast<AHistoryArmySpawnMarker>(M))
			{
				if (bFieldPaths)
				{
					if (Attackers.Num() == 0) Attackers.Add(Sp);
					else Targets.Add(SpawnGroundPoint(World, Sp->GetGroundBoxCenter()));
				}
				else if (Sp->Side == EHistoryBattleSide::Attacking) Attackers.Add(Sp);
				else if (FindBattleBounds(Level) && FindBattleBounds(Level)->BattlefieldType != EHistoryBattlefieldType::Spot) Targets.Add(SpawnGroundPoint(World, Sp->GetGroundBoxCenter()));
			}
			else if (const AHistoryGateMarker* G = Cast<AHistoryGateMarker>(M))
			{
				if (G->AttackPoints.Num() > 0)
				{
					// The floor the attack point stands on (not a wall walk above it within the projection box).
					const FVector P = G->GetActorTransform().TransformPosition(G->AttackPoints[0]); // scaled, as the loader
					FVector Floor;
					Targets.Add(PlacedNavPoint(World, Nav, P, Ext.Z, Ext.Z, Floor) ? Floor : P);
				}
			}
		}
		for (const AHistoryArmySpawnMarker* A : Attackers)
		{
			for (const FVector& Goal : Targets)
			{
				// Spawn markers float about 3 m above the floor (B10): soldiers fall to the ground below (traced 5 m up / 50 m down,
				// as the base does) and walk from there. Both ends are put on the navmesh (NavProjectExtent); a point that is not
				// on it is already reported as BF-NAV-OFF.
				FNavLocation From, To;
				if (!Nav->ProjectPointToNavigation(SpawnGroundPoint(World, A->GetGroundBoxCenter()), From, Ext) || !Nav->ProjectPointToNavigation(Goal, To, Ext)) continue;
				UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, From.Location, To.Location);
				if (!Path || !Path->IsValid() || Path->IsPartial())
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-NAV-PATH"), FString::Printf(TEXT("Soldiers cannot walk from this spawn point to %s: the navmesh between them is cut (a wall without a gate, a gap, a steep slope). Press P to find the gap, connect the ground, then run \"Bake Navmesh\"."), *Goal.ToCompactString()), A);
				}
			}
		}
	}

	CheckBattlements(World, Level, Markers, Out);
	CheckLevelActorsAndCollision(Level, Out);
}

// =====================================================================================================================
// Stage 2: continent level
// =====================================================================================================================

namespace HistoryKit
{
	const AHistoryWorldBoundsMarker* FindWorldBounds(const ULevel* Level)
	{
		for (AActor* A : Level->Actors)
		{
			if (const AHistoryWorldBoundsMarker* B = Cast<AHistoryWorldBoundsMarker>(A)) return B;
		}
		return nullptr;
	}

	/** The continent's bounds box as the game uses it (World.json Bounds: centre +- HalfExtent, not rotated). */
	FBox WorldBox(const AHistoryWorldBoundsMarker* B)
	{
		const FVector H = B->GetBoundsHalfExtent().GetAbs();
		return FBox(B->GetActorLocation() - H, B->GetActorLocation() + H);
	}

	const double FarLimitCm = 1050000.0;

	/**
	 * Continent offset: X so that the box ends at or before ContinentMaxX, Y so that the box centre is near Y=0, both whole
	 * navmesh tiles (the rebaked tiles keep the same grid). bForecast: stage 2 at the origin (the same values, said in advance).
	 */
	bool ContinentOffset(const FBox& Box, double Tile, FVector& OutOffset, TArray<FHistoryMarkerIssue>& Out, bool bForecast, const AActor* Marker)
	{
		const double MaxX = UHistoryModKitSettings::Get()->ContinentMaxX;
		if (Tile <= 0.0) Tile = 3990.0;
		OutOffset = FVector(FMath::FloorToDouble((MaxX - Box.Max.X) / Tile) * Tile, FMath::RoundToDouble(-Box.GetCenter().Y / Tile) * Tile, 0.0);
		const FBox Moved = Box.ShiftBy(OutOffset);
		double Far = 0.0;
		for (int32 i = 0; i < 8; ++i)
		{
			const FVector C((i & 1) ? Moved.Max.X : Moved.Min.X, (i & 2) ? Moved.Max.Y : Moved.Min.Y, (i & 4) ? Moved.Max.Z : Moved.Min.Z);
			Far = FMath::Max(Far, C.Size());
		}
		const TCHAR* When = bForecast ? TEXT("After the package-time shift, ") : TEXT("After the shift, ");
		if (Far > FarLimitCm)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-FAR"), FString::Printf(TEXT("%sa corner of the bounds box is %.0f m from the origin (guideline: within %.0f m). Physics and rendering get less precise far from the origin. Make the continent smaller or keep the bounds box near the origin."), When, Far / 100.0, FarLimitCm / 100.0), Marker);
		}
		if (Moved.Max.X > MaxX + 0.5)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MAXX"), FString::Printf(TEXT("%sthe bounds box's max X (%.0f) goes beyond the edge of the game's continent ContinentMaxX (%.0f). Make the History World Bounds Marker box smaller along X, or move the continent toward -X."), When, Moved.Max.X, MaxX), Marker);
			return false;
		}
		return true;
	}

	/** Width and height from a PNG's IHDR chunk (bytes 16..23, big endian). False if the file is not a PNG. */
	bool ReadPngSize(const FString& Path, int32& OutW, int32& OutH)
	{
		TArray<uint8> Head;
		TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileReader(*Path));
		if (!Ar || Ar->TotalSize() < 24) return false;
		Head.SetNumUninitialized(24);
		Ar->Serialize(Head.GetData(), 24);
		static const uint8 Sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
		if (FMemory::Memcmp(Head.GetData(), Sig, 8) != 0 || FMemory::Memcmp(Head.GetData() + 12, "IHDR", 4) != 0) return false;
		auto BE = [&Head](int32 At) { return (int32(Head[At]) << 24) | (int32(Head[At + 1]) << 16) | (int32(Head[At + 2]) << 8) | int32(Head[At + 3]); };
		OutW = BE(16);
		OutH = BE(20);
		return OutW > 0 && OutH > 0;
	}

	/** The game's map is square and the History World Bounds Marker are square: a non-square image is stretched. */
	void WarnIfMapNotSquare(const FString& File, int32 W, int32 H, TArray<FHistoryMarkerIssue>& Out)
	{
		if (W <= 0 || H <= 0 || W == H) return;
		Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-MAP-NOT-SQUARE"), FString::Printf(TEXT("The map image \"%s\" in World.json MapImage.File is not square (%d x %d px). The game's map and the History World Bounds Marker are square, so the image is stretched and the spots will not sit on the land drawn in it. Make the image square (about 2048 x 2048 px) and draw exactly the History World Bounds Marker square: image up = +X, image right = +Y. If the land is a rectangle, paint the rest of the square as sea."), *File, W, H));
	}

	/**
	 * World.json MapImage.File: empty = warning; "/<this MOD>/..." = a Texture2D of the MOD; else a .png path relative to the
	 * MOD folder (ModFiles is copied to the MOD folder) that exists. Other mounts, absolute paths, drives, URLs, "..": errors.
	 */
	void CheckMapImage(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
	{
		if (ModName.IsEmpty()) return;
		const FString FilesDir = FHistoryModKitTools::GetModFilesDir(ModName);
		FString File;
		TSharedPtr<FJsonObject> W;
		FString Err;
		if (FPaths::FileExists(FilesDir / TEXT("World.json")) && !LoadJsonObject(FilesDir / TEXT("World.json"), W, Err))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PARSE"), JsonParseMessage(FilesDir / TEXT("World.json"), Err)); // 12/9: not "empty"
			return;
		}
		if (W.IsValid())
		{
			const TSharedPtr<FJsonObject>* Img = nullptr;
			if (W->TryGetObjectField(TEXT("MapImage"), Img)) (*Img)->TryGetStringField(TEXT("File"), File);
			else W->TryGetStringField(TEXT("MapImage"), File);
		}
		File.TrimStartAndEndInline();
		const FString Hint = FString::Printf(TEXT("Use a MOD texture (/%s/...) or a PNG path relative to the MOD folder (ModFiles)."), *ModName);
		if (File.IsEmpty())
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-MAPIMAGE-EMPTY"), FString::Printf(TEXT("MapImage.File in World.json is empty. Give a square map image of exactly the History World Bounds Marker square (image up = +X, image right = +Y; about 2048 px on a side): %s"), *Hint));
			return;
		}
		FString F = File.Replace(TEXT("\\"), TEXT("/"));
		const FString Own = TEXT("/") + ModName + TEXT("/");
		if (F.StartsWith(Own))
		{
			FString Obj = F;
			if (!FPackageName::GetShortName(Obj).Contains(TEXT("."))) Obj += TEXT(".") + FPackageName::GetShortName(Obj);
			IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
			AR.ScanPathsSynchronous({ TEXT("/") + ModName }, false);
			const FAssetData A = AR.GetAssetByObjectPath(FSoftObjectPath(Obj));
			if (!A.IsValid() || A.AssetClassPath != UTexture2D::StaticClass()->GetClassPathName())
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MAPIMAGE-NOTEX"), FString::Printf(TEXT("The texture (Texture2D) of MapImage.File \"%s\" in World.json is not in the MOD. Put the PNG at that path in the MOD folder (ModFiles), or correct MapImage.File."), *File));
			}
			else if (const UTexture2D* Tex = Cast<UTexture2D>(A.GetAsset()))
			{
#if WITH_EDITORONLY_DATA
				WarnIfMapNotSquare(File, Tex->Source.GetSizeX(), Tex->Source.GetSizeY(), Out);
#endif
			}
			return;
		}
		const bool bAbsolute = F.StartsWith(TEXT("/")) || F.Contains(TEXT(":")) || !FPaths::IsRelative(F);
		FString Full = FPaths::ConvertRelativePathToFull(FilesDir / F);
		const FString Root = FPaths::ConvertRelativePathToFull(FilesDir) + TEXT("/");
		if (bAbsolute || !FPaths::CollapseRelativeDirectories(Full) || !Full.StartsWith(Root))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MAPIMAGE-PATH"), FString::Printf(TEXT("MapImage.File \"%s\" in World.json points outside the MOD (external and absolute paths cannot be used). %s"), *File, *Hint));
			return;
		}
		if (!F.EndsWith(TEXT(".png"), ESearchCase::IgnoreCase))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MAPIMAGE-EXT"), FString::Printf(TEXT("MapImage.File \"%s\" in World.json is not a PNG. %s"), *File, *Hint));
			return;
		}
		if (!FPaths::FileExists(Full))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MAPIMAGE-MISSING"), FString::Printf(TEXT("The file of MapImage.File \"%s\" in World.json is not in the MOD folder (%s). Put the PNG there, or correct MapImage.File."), *File, *FilesDir));
			return;
		}
		int32 Wd = 0, Ht = 0;
		if (ReadPngSize(Full, Wd, Ht))
		{
			WarnIfMapNotSquare(File, Wd, Ht, Out);
		}
	}
}

void FHistoryModKitTools::CheckWorldLevel(UWorld* World, ULevel* Level, const FString& InSpotJsonPath, TArray<FHistoryMarkerIssue>& Out, bool bAtPackagePosition)
{
	if (!World || !Level)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NOLEVEL"), TEXT("The continent level is not loaded."));
		return;
	}
	CheckCookOutsideMod(GetModNameOfPackage(Level->GetOutermost()->GetName()), true, Out); // 34c
	TArray<AHistoryModMarker*> Markers;
	UHistoryMarkerRules::GatherMarkers(Level, Markers);
	UHistoryMarkerRules::CheckWorldMarkers(Markers, Out);
	HistoryKit::CheckUnwalkablePlanes(Level, Out);

	for (const AHistoryModMarker* M : Markers) // 12/9: a marker attached to another actor (it still counts where it is)
	{
		if (M && M->GetAttachParentActor())
		{
			Add(Out, EHistoryIssueSeverity::Info, TEXT("MK-ATTACHED"), FString::Printf(TEXT("%s is attached to %s. Its place in the world is used, so this works, but markers are best left unattached (drag it out from under %s in the Outliner)."), *M->GetActorLabel(), *M->GetAttachParentActor()->GetActorLabel(), *M->GetAttachParentActor()->GetActorLabel()), M);
		}
	}
	if (GetModNameOfPackage(Level->GetOutermost()->GetName()).IsEmpty())
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NOTINMOD"), TEXT("The continent level is not in a MOD folder. Make the continent in your MOD (menu \"New MOD\" or \"Add to This MOD\" copies the template into /<MOD>/Maps/)."));
	}
	const FString ThisMod = GetModNameOfPackage(Level->GetOutermost()->GetName());
	if (!ThisMod.IsEmpty())
	{
		CheckContinentDataTables(ThisMod, Out);
	}
	const FString SpotJsonPath = !InSpotJsonPath.IsEmpty() ? InSpotJsonPath : (ThisMod.IsEmpty() ? FString() : GetModFilesDir(ThisMod) / TEXT("Json") / TEXT("DT_SpotList.json"));
	// Addendum 34: the markers' Look (.glb), the sandbox start (57A, warnings), meshes in the spots' boxes.
	CheckSpotLookGlbs(Level, ThisMod, Out, bAtPackagePosition);
	CheckSandbox(Level, ThisMod, SpotJsonPath, Out);
	CheckSpotMeshNav(Level, Out);

	// Spot markers inside the bounds box (the game's map and camera cover only the box). No start marker since addendum 28.
	if (const AHistoryWorldBoundsMarker* WB = FindWorldBounds(Level))
	{
		const FBox Box = WorldBox(WB);
		for (AHistoryModMarker* M : Markers)
		{
			if (const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M))
			{
				if (!Box.IsInsideOrOn(P->GetActorLocation()))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-OUT"), FString::Printf(TEXT("Spot \"%s\" is outside the History World Bounds Marker. Move the spot marker inside the bounds box, or make the square bigger (Map Half Size (cm) of the History World Bounds Marker)."), *P->SpotID.ToString()), P);
				}
			}
		}
		if (!bAtPackagePosition)
		{
			FVector Forecast;
			ContinentOffset(Box, GetNavTileSize(World), Forecast, Out, true, WB);
		}
	}
	CheckMapImage(ThisMod, Out);

	UNavigationSystemV1* Nav = GetNav(World);
	ARecastNavMesh* Recast = FindRecast(World);
	if (!Nav || !Recast)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NAV-NONE"), TEXT("There is no navmesh to check against. Open your continent level from the Content Browser (the kit builds a working navmesh when it opens) and make sure it has a NavMeshBoundsVolume."));
	}
	else
	{
		// Real tiles saved in this level's chunks (GetNavMeshTilesCount() would also count the host's and other levels' tiles).
		const int32 Tiles = CheckLevelNavChunk(Level, TEXT("WD"), TEXT("widen the volume of the W_Template_World copy to cover the walkable land"), Out);
		const int32 Budget = UHistoryModKitSettings::Get()->ContinentTileBudget;
		Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-NAV-TILES"), FString::Printf(TEXT("Navmesh tiles baked into this level: %d (the game allows %d for a continent; one tile is %.0f cm square)"), Tiles, Budget, Recast->TileSizeUU));
		if (Tiles > Budget)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NAV-BUDGET"), FString::Printf(TEXT("Too many navmesh tiles (%d / limit %d). Leave unwalkable sea and mountains out of the volume, or make the continent smaller."), Tiles, Budget));
		}
		// Addendum 28 (decision 43A): no start marker. A new game starts at the player's spot, which can be any spot, so every
		// spot must be reachable on foot from every other one.
		// Addendum 30: walk each connection (neighbouring spots) instead of first spot -> every spot. A long path ran out of
		// search nodes (DefaultMaxSearchNodes=2048) and came back partial, so far spots were reported although connected.
		// Then a graph search over the walkable connections (the same idea as the game loader's BFS) finds the spots that
		// cannot be reached from the others; only those are errors.
		const FVector Ext(300.f, 300.f, 1000.f);
		TArray<const AHistorySpotMarker*> OnNavSpots;
		for (AHistoryModMarker* M : Markers)
		{
			const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M);
			if (!P) continue;
			if (!OnNav(Nav, P->GetActorLocation(), Ext))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NAV-SPOT"), FString::Printf(TEXT("Spot \"%s\" is not on the navmesh. Move the spot marker onto walkable ground inside the NavMeshBoundsVolume (press P to see the navmesh), then run \"Bake Navmesh\" and check again."), *P->SpotID.ToString()), P);
				continue;
			}
			OnNavSpots.AddUnique(P);
		}
		FSharedNavQueryFilter CheckFilter;
		if (FSharedConstNavQueryFilter Default = Recast->GetDefaultQueryFilter())
		{
			CheckFilter = Default->GetCopy();
			CheckFilter->SetMaxSearchNodes(UHistoryModKitSettings::Get()->NavCheckMaxSearchNodes);
		}
		TMap<const AHistorySpotMarker*, TArray<const AHistorySpotMarker*>> Walkable;
		TSet<TPair<const AHistorySpotMarker*, const AHistorySpotMarker*>> Tried;
		int32 PairsOk = 0, PairsNg = 0;
		UE_LOG(LogHistoryModKit, Display, TEXT("Spot-to-spot paths (A, B, length m, OK/NG, off the roads m). NG = WD-NAV-LINK, long off the roads = WD-NAV-ROAD")); // W7: the heading the guide shows
		for (const AHistorySpotMarker* A : OnNavSpots)
		{
			for (const AHistorySpotMarker* B : A->ConnectedSpots)
			{
				if (!IsValid(B) || B == A || !OnNavSpots.Contains(B)) continue;
				const TPair<const AHistorySpotMarker*, const AHistorySpotMarker*> Key = A < B ? MakeTuple(A, B) : MakeTuple(B, A);
				if (Tried.Contains(Key)) continue;
				Tried.Add(Key);
				FPathFindingQuery Query(nullptr, *Recast, A->GetActorLocation(), B->GetActorLocation(), CheckFilter);
				const FPathFindingResult R = Nav->FindPathSync(Query, EPathFindingMode::Regular);
				const bool bOk = R.IsSuccessful() && !R.IsPartial() && R.Path.IsValid();
				const double Len = bOk ? R.Path->GetLength() / 100.0 : 0.0;
				// 12/18: the path's length off the green ground (roads and the ground around the spots). Armies keep to the roads
				// as far as they can; a long way over NavArea_Obstacle means the roads do not join the two spots.
				const double OffRoad = bOk ? OffRoadLength(Recast, *R.Path, nullptr) : 0.0;
				UE_LOG(LogHistoryModKit, Display, TEXT("WD-NAV-PATH  %s, %s, %.0f, %s, off the roads %.0f m"), *A->SpotID.ToString(), *B->SpotID.ToString(), Len, bOk ? TEXT("OK") : TEXT("NG"), OffRoad / 100.0);
				if (bOk)
				{
					++PairsOk;
					Walkable.FindOrAdd(A).Add(B);
					Walkable.FindOrAdd(B).Add(A);
					if (OffRoad >= UHistoryModKitSettings::Get()->OffRoadWarnCm)
					{
						TArray<FOffRoadStretch> Stretches;
						OffRoadLength(Recast, *R.Path, &Stretches);
						FString Where;
						for (int32 i = 0; i < FMath::Min(2, Stretches.Num()); ++i)
						{
							Where += FString::Printf(TEXT("%s(%.0f, %.0f) - (%.0f, %.0f) %.0f m"), i ? TEXT(", ") : TEXT(""), Stretches[i].From.X, Stretches[i].From.Y, Stretches[i].To.X, Stretches[i].To.Y, Stretches[i].Length / 100.0);
						}
						Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-NAV-ROAD"), FString::Printf(TEXT("Between spots \"%s\" and \"%s\" the walking path leaves the green ground (roads and the ground around the spots) for %.0f m: %s. Off the roads the ground is NavArea_Obstacle, so armies and people walking between these spots may take a strange route. Join a road (green with P) to the green ground around both spots and run \"Bake Navmesh\"."), *A->SpotID.ToString(), *B->SpotID.ToString(), OffRoad / 100.0, *Where), A);
					}
				}
				else
				{
					++PairsNg;
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-NAV-LINK"), FString::Printf(TEXT("Spots \"%s\" and \"%s\" are connected, but there is no walking path between them on the navmesh. Armies march along connections, so connect the ground between them (a road or a bridge helps) and run \"Bake Navmesh\", or remove the connection. See the table \"Spot-to-spot paths\" in the Output Log."), *A->SpotID.ToString(), *B->SpotID.ToString()), A);
				}
			}
		}
		Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-NAV-PATH"), FString::Printf(TEXT("Walking paths along spot connections: %d OK, %d not walkable (the list is in the Output Log)."), PairsOk, PairsNg));
		if (OnNavSpots.Num() > 1)
		{
			TSet<const AHistorySpotMarker*> Reached;
			TArray<const AHistorySpotMarker*> Queue = { OnNavSpots[0] };
			Reached.Add(OnNavSpots[0]);
			for (int32 I = 0; I < Queue.Num(); ++I)
			{
				if (const TArray<const AHistorySpotMarker*>* Next = Walkable.Find(Queue[I]))
				{
					for (const AHistorySpotMarker* N : *Next)
					{
						if (!Reached.Contains(N))
						{
							Reached.Add(N);
							Queue.Add(N);
						}
					}
				}
			}
			for (const AHistorySpotMarker* P : OnNavSpots)
			{
				if (!Reached.Contains(P))
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NAV-PATH"), FString::Printf(TEXT("Spot \"%s\" cannot be reached on foot from spot \"%s\" along the spot connections. A new game can start at any spot, so every spot must be reachable. Connect it to a reachable spot (Connected Spots), and make sure the ground between them is walkable (press P; a road or a bridge helps), then run \"Bake Navmesh\"."), *P->SpotID.ToString(), *OnNavSpots[0]->SpotID.ToString()), P);
				}
			}
		}
	}

	// (Addendum 32 check WD-ROAD-IN-SPOT removed in 34c: the spot keeps walkable navmesh around its buildings, so armies
	// walk around them even where a road runs under the building box.)

	CheckLevelActorsAndCollision(Level, Out);

	// Rows of the DT_SpotList JSON vs markers (1:1).
	if (!SpotJsonPath.IsEmpty())
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *SpotJsonPath) && !bAtPackagePosition)
		{
			// Addendum 30: Export Marker Data to JSON makes it; only Package MOD needs it.
			Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-JSON-MISSING"), TEXT("There is no ModFiles/Json/DT_SpotList.json yet. Export Marker Data to JSON makes it with one row per spot marker (ID, position, facing, connections, spot type); then write the names, population and the rest with the data editing tool of the MOD guide."));
			return;
		}
		if (Text.IsEmpty() && bAtPackagePosition)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-JSON-MISSING"), FString::Printf(TEXT("Cannot read the DT_SpotList JSON: %s (each spot marker needs one JSON row. Copy the kit's HistoryModKit/Templates/DT_SpotList_Template.json to ModFiles/Json/DT_SpotList.json and write the spot rows)"), *SpotJsonPath));
			return;
		}
		TArray<TSharedPtr<FJsonValue>> Rows;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Rows))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-JSON-SYNTAX"), FString::Printf(TEXT("The DT_SpotList JSON is not written correctly (make it an array of rows [ {\"RowName\":...}, ... ]): %s"), *Reader->GetErrorMessage()));
			return;
		}
		TSet<FString> RowNames;
		// Per-spot battlefield: GeneralStringMap["BattlefieldID"] = "<plugin>:<Battlefield.json ID>" (recommended) or "<ID>".
		TSet<FString> BattlefieldIds;
		TSet<FString> FieldBattlefieldIds; // Type=Field: drawn at random for field battles, never usable as a spot's battlefield
		{
			TSharedPtr<FJsonObject> BfObj;
			FString BfErr;
			const TArray<TSharedPtr<FJsonValue>>* BfList = nullptr;
			if (!ThisMod.IsEmpty() && LoadJsonObject(GetModFilesDir(ThisMod) / TEXT("Battlefield.json"), BfObj, BfErr) && BfObj->TryGetArrayField(TEXT("Battlefields"), BfList))
			{
				for (const TSharedPtr<FJsonValue>& E : *BfList)
				{
					FString Id, Type;
					if (E.IsValid() && E->AsObject().IsValid() && E->AsObject()->TryGetStringField(TEXT("ID"), Id))
					{
						BattlefieldIds.Add(Id);
						if (E->AsObject()->TryGetStringField(TEXT("Type"), Type) && Type == TEXT("Field")) FieldBattlefieldIds.Add(Id);
					}
				}
			}
		}
		// Columns of the kit template: a continent DT_SpotList replaces the whole base table, so a column left out is empty (default), not the base value.
		TArray<FString> TemplateColumns;
		{
			FString TplText;
			TArray<TSharedPtr<FJsonValue>> TplRows;
			const FString TplPath = KitTemplatePath(TEXT("DT_SpotList_Template.json"));
			if (!TplPath.IsEmpty() && FFileHelper::LoadFileToString(TplText, *TplPath))
			{
				TSharedRef<TJsonReader<>> TplReader = TJsonReaderFactory<>::Create(TplText);
				if (FJsonSerializer::Deserialize(TplReader, TplRows) && TplRows.Num() > 0 && TplRows[0].IsValid() && TplRows[0]->AsObject().IsValid())
				{
					static const TSet<FString> Exported = { TEXT("RowName"), TEXT("Location"), TEXT("Transform"), TEXT("SpotType"), TEXT("ConnectionSpots") }; // written by Export Marker Data to JSON
					for (const TPair<FString, TSharedPtr<FJsonValue>>& F : TplRows[0]->AsObject()->Values)
					{
						if (!Exported.Contains(F.Key)) TemplateColumns.Add(F.Key);
					}
				}
			}
		}
		TArray<FString> RowsMissingColumns;
		auto IsIdPart = [](const FString& Part)
		{
			if (Part.IsEmpty()) return false;
			for (const TCHAR C : Part)
			{
				if (!FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-')) return false;
			}
			return true;
		};
		for (const TSharedPtr<FJsonValue>& V : Rows)
		{
			const TSharedPtr<FJsonObject> R = V->AsObject();
			FString Name;
			if (!R.IsValid() || !R->TryGetStringField(TEXT("RowName"), Name) || Name.IsEmpty())
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-JSON-ROWNAME"), TEXT("The DT_SpotList JSON has a row without RowName. Give every row a RowName that is the SpotID of its spot marker."));
				continue;
			}
			if (RowNames.Contains(Name))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-JSON-DUPROW"), FString::Printf(TEXT("Row name \"%s\" appears twice in the DT_SpotList JSON. Delete one of the rows or give it another name."), *Name));
			}
			RowNames.Add(Name);
			{
				TArray<FString> Missing;
				for (const FString& Col : TemplateColumns)
				{
					if (!R->HasField(Col)) Missing.Add(Col);
				}
				if (Missing.Num() > 0)
				{
					RowsMissingColumns.Add(FString::Printf(TEXT("%s (%s)"), *Name, *FString::Join(Missing, TEXT(", "))));
				}
			}
			{
				// Addendum 31: a trading post sells only goods whose DT_TradeGoodsList ProduceInfo.SpotOrArea is the spot's
				// TradingAreaName, its name or "Global"; the base food is made only in the base trading areas.
				FString Area;
				R->TryGetStringField(TEXT("TradingAreaName"), Area);
				if (Area.TrimStartAndEnd().IsEmpty())
				{
					Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-TRADEAREA"), FString::Printf(TEXT("Spot \"%s\": TradingAreaName (trading area) is empty. With an empty trading area, the spot sells no food or other goods. Write the name of a base game trading area (as in the kit template), or make your own trading area and add it as a production place to the goods in DT_TradeGoodsList."), *Name));
				}
			}

			const TSharedPtr<FJsonObject>* Map = nullptr;
			if (!R->TryGetObjectField(TEXT("GeneralStringMap"), Map) || !(*Map)->HasField(TEXT("BattlefieldID")))
			{
				continue; // no key: the game uses the battlefield of the battle type
			}
			FString Ref;
			if (!(*Map)->TryGetStringField(TEXT("BattlefieldID"), Ref))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-BFID"), FString::Printf(TEXT("BattlefieldID in GeneralStringMap of spot \"%s\" is not a string. Write \"<MOD plugin name>:<ID in Battlefield.json>\"."), *Name));
				continue;
			}
			FString Plugin, Id;
			const bool bNamed = Ref.Split(TEXT(":"), &Plugin, &Id);
			if (!bNamed) Id = Ref;
			if ((bNamed && !IsIdPart(Plugin)) || !IsIdPart(Id))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-BFID"), FString::Printf(TEXT("Spot \"%s\": BattlefieldID \"%s\" is not written correctly. Use \"<MOD plugin name>:<ID in Battlefield.json>\" (recommended) or just \"<ID>\" (letters, digits, _ and - only, at most one :)."), *Name, *Ref));
				continue;
			}
			if (bNamed && Plugin != ThisMod)
			{
				// Pointing at another MOD's battlefield is legal, but usually a copy-paste slip; its IDs are not checked here.
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-BFID"), FString::Printf(TEXT("Spot \"%s\": BattlefieldID \"%s\" points to a battlefield of another MOD \"%s\" (this MOD is \"%s\"). Using another MOD's battlefield is possible; make sure it is intended."), *Name, *Ref, *Plugin, *ThisMod));
				continue;
			}
			if (!BattlefieldIds.Contains(Id))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-BFID"), FString::Printf(TEXT("Spot \"%s\": in BattlefieldID \"%s\", the ID \"%s\" is not in this MOD's Battlefield.json. In the battlefield level, run Export Marker Data to JSON first, then write the ID from Battlefield.json."), *Name, *Ref, *Id));
			}
			else if (FieldBattlefieldIds.Contains(Id))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-BFID-FIELD"), FString::Printf(TEXT("Spot \"%s\": BattlefieldID \"%s\" points to a field battlefield (Type=Field). Field battlefields cannot be used for spots (they are only drawn for field battles). Pick a town/castle (Spot) or village (Village) battlefield."), *Name, *Ref));
			}
		}
		if (RowsMissingColumns.Num() > 0)
		{
			const int32 Shown = FMath::Min(RowsMissingColumns.Num(), 5);
			TArray<FString> List(RowsMissingColumns.GetData(), Shown);
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-JSON-COLUMNS"), FString::Printf(TEXT("%d row(s) of the DT_SpotList JSON lack columns of the kit template: %s%s. A continent's DT_SpotList replaces the whole base table, so a column you leave out is empty (default) in the game, not the base value. Write every column of HistoryModKit/Templates/DT_SpotList_Template.json in every row (Location, Transform, SpotType and ConnectionSpots are written by Export Marker Data to JSON)."),
				RowsMissingColumns.Num(), *FString::Join(List, TEXT("; ")), RowsMissingColumns.Num() > Shown ? TEXT("; ...") : TEXT("")));
		}
		TSet<FString> MarkerIds;
		for (AHistoryModMarker* M : Markers)
		{
			if (const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M))
			{
				if (P->SpotID.IsNone()) continue;
				MarkerIds.Add(P->SpotID.ToString());
				if (!RowNames.Contains(P->SpotID.ToString()))
				{
					if (bAtPackagePosition)
					{
						Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-MARKER-NOROW"), FString::Printf(TEXT("Spot \"%s\" has a marker, but the DT_SpotList JSON has no row with that name. Run \"Export Marker Data to JSON\" (it adds the row), or correct the marker's SpotID."), *P->SpotID.ToString()), P);
					}
					else
					{
						Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-MARKER-NOROW"), FString::Printf(TEXT("Spot \"%s\" has no row in DT_SpotList.json yet. Export Marker Data to JSON adds it."), *P->SpotID.ToString()), P);
					}
				}
			}
		}
		for (const FString& Name : RowNames)
		{
			if (!MarkerIds.Contains(Name))
			{
				// Addendum 30: a warning before packaging (the row is kept; the author deletes it with the data editing tool).
				Add(Out, bAtPackagePosition ? EHistoryIssueSeverity::Error : EHistoryIssueSeverity::Warning, TEXT("WD-ROW-NOMARKER"), FString::Printf(TEXT("The DT_SpotList JSON has row \"%s\", but the continent has no marker for that spot. Place a History Spot Marker with this SpotID, or delete the row with the data editing tool of the MOD guide%s."), *Name, bAtPackagePosition ? TEXT("") : TEXT(" (Package MOD stops while it remains)")));
			}
		}
	}
}

bool FHistoryModKitTools::IsContinentLevelPackage(const FString& LevelPackage)
{
	UPackage* Pkg = FindPackage(nullptr, *LevelPackage);
	if (!Pkg && FPackageName::DoesPackageExist(LevelPackage))
	{
		Pkg = LoadPackage(nullptr, *LevelPackage, LOAD_None);
	}
	if (UWorld* W = Pkg ? UWorld::FindWorldInPackage(Pkg) : nullptr)
	{
		if (W->PersistentLevel)
		{
			return FHistoryModKitWorkspace::IsWorldLevel(W->PersistentLevel);
		}
	}
	const FString Short = FPackageName::GetShortName(LevelPackage);
	return LevelPackage.Contains(TEXT("/World/")) || Short.StartsWith(TEXT("W_")) || Short.EndsWith(TEXT("_World"));
}

bool FHistoryModKitTools::HasContinentLevel(const FString& ModName)
{
	if (FPaths::FileExists(GetModFilesDir(ModName) / TEXT("World.json")))
	{
		return true;
	}
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	const FString Root = TEXT("/") + ModName;
	AR.ScanPathsSynchronous({ Root }, true);
	TArray<FAssetData> Assets;
	AR.GetAssetsByPath(FName(*Root), Assets, true);
	for (const FAssetData& A : Assets)
	{
		// Same rule as the kit scripts use to pick the continent host map (12/10: by the level's content).
		if (A.AssetClassPath == UWorld::StaticClass()->GetClassPathName() && IsContinentLevelPackage(A.PackageName.ToString()))
		{
			return true;
		}
	}
	return false;
}

void FHistoryModKitTools::CheckContinentDataTables(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	static const TCHAR* Needed[] = { TEXT("DT_UnitList"), TEXT("DT_CountryList"), TEXT("DT_PowerList") };
	const FString JsonDir = GetModFilesDir(ModName) / TEXT("Json");
	TArray<FString> Missing;
	for (const TCHAR* Dt : Needed)
	{
		if (!FPaths::FileExists(JsonDir / FString(Dt) + TEXT("_fullReplace.json")))
		{
			Missing.Add(Dt);
		}
	}
	if (Missing.Num())
	{
		const FString Names = FString::Join(Missing, TEXT("_fullReplace.json, ")) + TEXT("_fullReplace.json");
		Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-NEED-DT"), FString::Printf(TEXT("A continent MOD needs the tables that replace the base game's characters, countries and powers. ModFiles/Json is missing %s (an empty table [] is fine)."), *Names));
	}
	else
	{
		Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-NEED-DT"), TEXT("The tables a continent MOD needs (DT_UnitList, DT_CountryList, DT_PowerList _fullReplace.json) are all there (contents not checked)."));
	}
}

void FHistoryModKitTools::CheckBattlefieldJsonLevels(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	const FString Path = GetModFilesDir(ModName) / TEXT("Battlefield.json");
	TSharedPtr<FJsonObject> Obj;
	FString Err;
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!FPaths::FileExists(Path) || !LoadJsonObject(Path, Obj, Err) || !Obj->TryGetArrayField(TEXT("Battlefields"), List))
	{
		return;
	}
	// Field draw weights (hand-written): Battlefields[i].Weight (default 1) and the top-level DefaultBattlefieldWeight
	// (weight of the base game's own fields, default 0). Only Type=Field battlefields are drawn; Spot/Village ignore it.
	auto IsBadWeight = [](const TSharedPtr<FJsonValue>& W) { return !W.IsValid() || W->Type != EJson::Number || W->AsNumber() < 0.0; };
	if (const TSharedPtr<FJsonValue> W = Obj->TryGetField(TEXT("DefaultBattlefieldWeight")); W.IsValid() && IsBadWeight(W))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-WEIGHT-NEG"), TEXT("Write DefaultBattlefieldWeight in Battlefield.json as a number of 0 or more (the weight of the base game's field battlefields; omitted = 0)."));
	}
	TArray<FString> FieldIds, ZeroFieldIds;
	for (const TSharedPtr<FJsonValue>& V : *List)
	{
		const TSharedPtr<FJsonObject> E = V.IsValid() ? V->AsObject() : nullptr;
		if (!E.IsValid()) continue;
		FString Id, Type;
		E->TryGetStringField(TEXT("ID"), Id);
		E->TryGetStringField(TEXT("Type"), Type);
		const TSharedPtr<FJsonValue> W = E->TryGetField(TEXT("Weight"));
		if (W.IsValid() && IsBadWeight(W))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-WEIGHT-NEG"), FString::Printf(TEXT("Write the Weight of battlefield \"%s\" in Battlefield.json as a number of 0 or more (omitted = 1)."), *Id));
			continue;
		}
		if (Type == TEXT("Field"))
		{
			FieldIds.Add(Id);
			if (W.IsValid() && W->AsNumber() == 0.0) ZeroFieldIds.Add(Id);
		}
		else if (W.IsValid())
		{
			Add(Out, EHistoryIssueSeverity::Info, TEXT("BF-WEIGHT-NOTFIELD"), FString::Printf(TEXT("The Weight of battlefield \"%s\" (%s) in Battlefield.json is not used. Only field battlefields (Field) are drawn."), *Id, *Type));
		}
	}
	if (FieldIds.Num() > 0 && ZeroFieldIds.Num() == FieldIds.Num())
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("BF-WEIGHT-ZERO"), TEXT("All field battlefield weights are 0. Field battlefields cannot be used by a spot's BattlefieldID, so as it is they are never used. Make one 1 or more"));
	}
	else
	{
		for (const FString& Id : ZeroFieldIds)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-WEIGHT-ZERO-SOME"), FString::Printf(TEXT("Field battlefield %s with weight 0 is never drawn and never used. Give it a Weight of 1 or more in Battlefield.json, or delete it if you do not need it."), *Id));
		}
	}

	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	AR.ScanPathsSynchronous({ TEXT("/") + ModName }, true);
	for (const TSharedPtr<FJsonValue>& V : *List)
	{
		const TSharedPtr<FJsonObject> E = V.IsValid() ? V->AsObject() : nullptr;
		FString Level, Id;
		if (!E.IsValid() || !E->TryGetStringField(TEXT("Level"), Level)) continue;
		E->TryGetStringField(TEXT("ID"), Id);
		if (!FPackageName::IsValidLongPackageName(Level) || !AR.GetAssetPackageDataCopy(FName(*Level)).IsSet())
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("BF-JSON-STALE"), FString::Printf(TEXT("Battlefield.json has a row for a level that no longer exists (ID \"%s\", Level \"%s\"). If you deleted or renamed the level, delete this row from Battlefield.json (the game cannot load this battlefield)."), *Id, *Level));
		}
	}
}

// =====================================================================================================================
// Stage 3: finished MOD folder
// =====================================================================================================================

namespace HistoryKit
{
	/** Every file path in a MOD's .pak and .utoc as the game's loader sees them (pak mount point + name, utoc names). */
	bool ListModContainerFiles(const FString& PakPath, TArray<FString>& OutFiles, FString& OutError)
	{
		TRefCountPtr<FPakFile> Pak = new FPakFile(&IPlatformFile::GetPlatformPhysical(), *PakPath, /*bIsSigned*/ false, /*bLoadIndex*/ true);
		if (!Pak->IsValid())
		{
			OutError = FString::Printf(TEXT("cannot read %s"), *PakPath);
			return false;
		}
		const FString Mount = Pak->GetMountPoint();
		for (FPakFile::FFilenameIterator It(*Pak); It; ++It)
		{
			OutFiles.Add(Mount + It.Filename());
		}
		const FString Base = FPaths::GetPath(PakPath) / FPaths::GetBaseFilename(PakPath);
		if (FPaths::FileExists(Base + TEXT(".utoc")))
		{
			FIoStoreReader Reader;
			const FIoStatus Status = Reader.Initialize(Base, TMap<FGuid, FAES::FAESKey>());
			if (!Status.IsOk())
			{
				OutError = FString::Printf(TEXT("cannot read %s.utoc (%s)"), *Base, *Status.ToString());
				return false;
			}
			TArray<FString> Toc;
			Reader.GetFilenames(Toc);
			OutFiles.Append(Toc);
		}
		return true;
	}

	/** "../../../Engine/Content/A/B.uasset" -> "/Engine/A/B"; "../../../<Project>/Plugins/<P>/Content/X.uasset" -> "/<P>/X". */
	FString PackageNameOfContainerFile(const FString& File)
	{
		FString Rel = File;
		if (!Rel.RemoveFromStart(TEXT("../../../"))) return FString();
		const FString Ext = FPaths::GetExtension(Rel, true);
		Rel = Rel.LeftChop(Ext.Len());
		auto After = [&Rel](const FString& Prefix, const FString& Root) -> FString
		{
			return Rel.StartsWith(Prefix) ? Root + Rel.RightChop(Prefix.Len()) : FString();
		};
		const FString Project = FApp::GetProjectName();
		if (FString P = After(TEXT("Engine/Content/"), TEXT("/Engine/")); !P.IsEmpty()) return P;
		if (FString P = After(Project + TEXT("/Content/"), TEXT("/Game/")); !P.IsEmpty()) return P;
		// <Project>/Plugins/<Name>/Content/... or Engine/Plugins/.../<Name>/Content/...
		const int32 C = Rel.Find(TEXT("/Content/"));
		if (C != INDEX_NONE && Rel.Contains(TEXT("Plugins/")))
		{
			const FString Before = Rel.Left(C);
			return TEXT("/") + FPaths::GetCleanFilename(Before) + TEXT("/") + Rel.RightChop(C + 9);
		}
		return FString();
	}

	/**
	 * Who pulled a package into the cook, read from the cook's DevelopmentAssetRegistry.bin: the chain up to the first
	 * package of the MOD (for example "/Engine/.../LineSetComponentMaterial, used by /MyMod/Maps/W_MyMod").
	 */
	FString DescribeReferencers(const FAssetRegistryState* State, const FString& PackageName, const FString& ModName)
	{
		if (!State || PackageName.IsEmpty()) return FString();
		TArray<FString> Lines;
		TSet<FName> Seen;
		TArray<TPair<FName, FString>> Queue; // package, chain text so far
		Queue.Emplace(FName(*PackageName), FString());
		for (int32 Head = 0; Head < Queue.Num() && Head < 64 && Lines.Num() < 3; ++Head)
		{
			const FName Pkg = Queue[Head].Key;
			const FString Chain = Queue[Head].Value;
			TArray<FAssetIdentifier> Refs;
			State->GetReferencers(FAssetIdentifier(Pkg), Refs, UE::AssetRegistry::EDependencyCategory::Package);
			for (const FAssetIdentifier& R : Refs)
			{
				if (R.PackageName.IsNone() || Seen.Contains(R.PackageName)) continue;
				Seen.Add(R.PackageName);
				const FString Name = R.PackageName.ToString();
				const FString Link = Chain.IsEmpty() ? Name : Name + TEXT(" (through ") + Chain + TEXT(")");
				if (Name.StartsWith(TEXT("/") + ModName + TEXT("/")))
				{
					Lines.AddUnique(Link);
				}
				else
				{
					Queue.Emplace(R.PackageName, Chain.IsEmpty() ? Name : Name + TEXT(", ") + Chain);
				}
			}
		}
		if (Lines.Num() == 0 && Queue.Num() > 1)
		{
			// No package of the MOD refers to it in the cook's record: name what does (e.g. the engine material that uses it).
			Lines.Add(Queue[1].Value);
		}
		return FString::Join(Lines, TEXT("; "));
	}
}

void FHistoryModKitTools::CheckPackage(const FString& ModOutputDir, TArray<FHistoryMarkerIssue>& Out)
{
	const UHistoryModKitSettings* S = UHistoryModKitSettings::Get();
	const FString Dir = FPaths::ConvertRelativePathToFull(ModOutputDir);
	const FString ModName = FPaths::GetCleanFilename(Dir);
	TArray<FString> All;
	IFileManager::Get().FindFilesRecursive(All, *Dir, TEXT("*"), true, false);
	if (All.Num() == 0)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-EMPTY"), FString::Printf(TEXT("The MOD folder is empty: %s. Package the MOD again (History MOD Kit > Package MOD...)."), *Dir));
		return;
	}
	for (const FString& F : All)
	{
		const FString Ext = FPaths::GetExtension(F, true).ToLower();
		if (!S->AllowedModFileExtensions.Contains(Ext))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-EXT"), FString::Printf(TEXT("This kind of file cannot be in a MOD: %s. Remove it from ModFiles and package again."), *F));
		}
	}

	// Exactly one pak / utoc / ucas named after the MOD.
	const FString PakDir = Dir / TEXT("Paks") / TEXT("Windows");
	for (const TCHAR* Ext : { TEXT(".pak"), TEXT(".utoc"), TEXT(".ucas") })
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *(PakDir / (FString(TEXT("*")) + Ext)), true, false);
		if (Found.Num() != 1)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-PAKCOUNT"), FString::Printf(TEXT("Paks/Windows needs exactly one %s (found %d). Package the MOD again (History MOD Kit > Package MOD...)."), Ext, Found.Num()));
		}
	}

	// Addendum 28: every file in the pak / utoc must be inside the MOD's own plugin folder, the same rule as the game's loader
	// (HistoryModLoaderSubsystem: "File outside own plugin root"). The DLC cook copies any engine (or other) package that the
	// game release list does not have into the MOD's pak, and the game then refuses the whole MOD.
	{
		TArray<FString> Paks;
		IFileManager::Get().FindFiles(Paks, *(PakDir / TEXT("*.pak")), true, false);
		if (Paks.Num() == 1)
		{
			TArray<FString> ContainerFiles;
			FString ListError;
			if (!HistoryKit::ListModContainerFiles(PakDir / Paks[0], ContainerFiles, ListError))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-FILE-LIST"), FString::Printf(TEXT("Cannot read the list of files in the MOD's package: %s. Package the MOD again (History MOD Kit > Package MOD...)."), *ListError));
			}
			else
			{
				const FString PluginRoot = FString::Printf(TEXT("../../../%s/Plugins/%s/"), FApp::GetProjectName(), *ModName);
				// Who pulled a file in: the cook's development asset registry of this MOD (absent for a copied MOD folder).
				const FString DevAR = FPaths::ConvertRelativePathToFull(FPaths::ProjectPluginsDir() / ModName / TEXT("Saved/Cooked/Windows") / FApp::GetProjectName() / TEXT("Plugins") / ModName / TEXT("Metadata/DevelopmentAssetRegistry.bin"));
				TOptional<FAssetRegistryState> CookState;
				int32 Outside = 0;
				for (const FString& F : ContainerFiles)
				{
					if (F == TEXT("../../../ue.projectstore") || F.StartsWith(PluginRoot))
					{
						continue; // ue.projectstore: staging metadata in every pak, allowed by the game
					}
					++Outside;
					if (!CookState.IsSet())
					{
						CookState.Emplace();
						if (!FPaths::FileExists(DevAR) || !FAssetRegistryState::LoadFromDisk(*DevAR, FAssetRegistryLoadOptions(), CookState.GetValue()))
						{
							CookState.Reset();
							CookState.Emplace(); // empty: no referencers
						}
					}
					const FString Pkg = HistoryKit::PackageNameOfContainerFile(F);
					const FString By = HistoryKit::DescribeReferencers(&CookState.GetValue(), Pkg, ModName);
					FString Why;
					if (!By.IsEmpty())
					{
						Why = FString::Printf(TEXT(" This file is pulled in by %s."), *By);
					}
					if (Pkg == TEXT("/Engine/EngineMaterials/LineSetComponentMaterial") || Pkg == TEXT("/Engine/Functions/Engine_MaterialFunctions02/Math/ProjectVectorOntoPlane"))
					{
						Why += TEXT(" (The engine's spline component loads this material to draw spline lines in the editor; a History Road Nav Spline no longer does this in the cook. If your MOD has another actor with a spline component, remove it from the level or make it editor-only.)");
					}
					Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-FILE-OUTSIDE-MOD"), FString::Printf(TEXT("Your MOD's package contains %s, which is not in your MOD's folder. The game refuses a MOD that contains files outside its own folder.%s Do not use that engine asset; duplicate it into your MOD's folder and use the copy, or remove the reference. Then package the MOD again (History MOD Kit > Package MOD...)."), *F, *Why));
				}
				Add(Out, EHistoryIssueSeverity::Info, TEXT("PK-FILES"), FString::Printf(TEXT("Files in the MOD's package: %d, outside the MOD's folder: %d"), ContainerFiles.Num(), Outside));
			}
		}
	}

	// .uplugin without code modules.
	const FString Uplugin = Dir / (ModName + TEXT(".uplugin"));
	TSharedPtr<FJsonObject> Desc;
	FString Err;
	if (!LoadJsonObject(Uplugin, Desc, Err))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-UPLUGIN"), FString::Printf(TEXT("%s.uplugin is missing or cannot be read. Package the MOD again (History MOD Kit > Package MOD...)."), *ModName));
	}
	else if (Desc->HasField(TEXT("Modules")))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-UPLUGIN-CODE"), TEXT("The .uplugin has code modules (Modules). A MOD cannot contain code."));
	}

	// Manifest matches the files exactly.
	TSharedPtr<FJsonObject> Manifest;
	if (!LoadJsonObject(Dir / TEXT("ModManifest.json"), Manifest, Err))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-NOMANIFEST"), TEXT("ModManifest.json is missing or cannot be read. Package the MOD again (History MOD Kit > Package MOD...)."));
		return;
	}
	TMap<FString, TPair<int64, FString>> Listed;
	const TArray<TSharedPtr<FJsonValue>>* Files;
	if (Manifest->TryGetArrayField(TEXT("Files"), Files))
	{
		for (const TSharedPtr<FJsonValue>& V : *Files)
		{
			const TSharedPtr<FJsonObject> F = V->AsObject();
			if (F.IsValid())
			{
				Listed.Add(F->GetStringField(TEXT("Path")), TPair<int64, FString>((int64)F->GetNumberField(TEXT("Size")), F->GetStringField(TEXT("SHA1"))));
			}
		}
	}
	TArray<FString> PakFiles;
	IFileManager::Get().FindFilesRecursive(PakFiles, *(Dir / TEXT("Paks")), TEXT("*"), true, false);
	for (const FString& F : PakFiles)
	{
		FString Rel = F;
		FPaths::MakePathRelativeTo(Rel, *(Dir + TEXT("/")));
		const TPair<int64, FString>* L = Listed.Find(Rel);
		if (!L)
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-MANIFEST-EXTRA"), FString::Printf(TEXT("A file is not in ModManifest.json: %s. Files must not be added after packaging: package the MOD again."), *Rel));
			continue;
		}
		int64 Size;
		const FString Sha = Sha1OfFile(F, Size);
		if (Size != L->Key || !Sha.Equals(L->Value, ESearchCase::IgnoreCase))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-MANIFEST-DIFF"), FString::Printf(TEXT("A file's content does not match ModManifest.json: %s. Files must not be changed after packaging: package the MOD again."), *Rel));
		}
		Listed.Remove(Rel);
	}
	for (const auto& Missing : Listed)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-MANIFEST-MISSING"), FString::Printf(TEXT("A file listed in ModManifest.json is missing: %s. Package the MOD again."), *Missing.Key));
	}
	if (Manifest->GetStringField(TEXT("ModID")).IsEmpty())
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("PK-MODID"), TEXT("ModManifest.json has no ModID. Package the MOD again (History MOD Kit > Package MOD...)."));
	}
}

// =====================================================================================================================
// Export
// =====================================================================================================================

bool FHistoryModKitTools::ExportBattlefield(UWorld* World, ULevel* Level, TArray<FHistoryMarkerIssue>& Out)
{
	CheckBattlefieldLevel(World, Level, Out);
	if (UHistoryMarkerRules::HasErrors(Out))
	{
		return false;
	}
	const FString LevelPath = Level->GetOutermost()->GetName();
	const FString ModName = GetModNameOfPackage(LevelPath);
	const AHistoryBattleBoundsMarker* B = FindBattleBounds(Level);
	static const TCHAR* TypeNames[] = { TEXT("Field"), TEXT("Spot"), TEXT("Village") };
	const FString Type = TypeNames[(int32)B->BattlefieldType];

	const FString Path = GetModFilesDir(ModName) / TEXT("Battlefield.json");
	TSharedPtr<FJsonObject> Obj;
	FString Err;
	if (!FPaths::FileExists(Path) || !LoadJsonObject(Path, Obj, Err))
	{
		Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("DefaultBattlefieldWeight"), 0);
	}
	TArray<TSharedPtr<FJsonValue>> List;
	const TArray<TSharedPtr<FJsonValue>>* Existing;
	if (Obj->TryGetArrayField(TEXT("Battlefields"), Existing))
	{
		List = *Existing;
	}
	TSharedPtr<FJsonObject> Entry;
	for (const TSharedPtr<FJsonValue>& V : List)
	{
		const TSharedPtr<FJsonObject> E = V->AsObject();
		if (E.IsValid() && E->GetStringField(TEXT("Level")) == LevelPath)
		{
			Entry = E;
		}
	}
	if (!Entry.IsValid())
	{
		Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("ID"), FPackageName::GetShortName(LevelPath)); // used by DT_SpotList GeneralStringMap["BattlefieldID"] = "<plugin>:<ID>"
		Entry->SetNumberField(TEXT("Weight"), 1); // field draw weight, edited by hand (existing entries keep the author's value)
		List.Add(MakeShared<FJsonValueObject>(Entry));
	}
	Entry->SetStringField(TEXT("Type"), Type);
	Entry->SetStringField(TEXT("Level"), LevelPath);
	Obj->SetArrayField(TEXT("Battlefields"), List);
	if (!SaveText(Path, ToJsonString(Obj.ToSharedRef())))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-WRITE"), FString::Printf(TEXT("Cannot write: %s"), *Path));
		return false;
	}
	Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-BATTLEFIELD"), FString::Printf(TEXT("Written to Battlefield.json: %s (%s)"), *LevelPath, *Type));
	WarnUneditedTemplate(Level, Out); // addendum 38: registered all the same (the guide has authors try the template first)
	return true;
}

namespace HistoryKit
{
	const TCHAR* MapImageNote = TEXT("Square map image (about 2048 px) of exactly the History World Bounds Marker square. Up = +X, right = +Y. A MOD texture (/<MOD>/...) or a PNG path relative to the MOD folder");

	/**
	 * Writes the DT_SpotList rows (Location / Transform / ConnectionSpots / SpotType from the markers, read from SpotIn, written to SpotOut)
	 * and World.json (read from WorldIn for the author's keys, written to WorldOut). KitOffset: the package-time move (written
	 * as "KitOffset"; the markers are already there). bBackup: keep SpotIn as .bak (stage 2 export into ModFiles).
	 */
	bool WriteWorldFiles(UWorld* World, ULevel* Level, const FString& SpotIn, const FString& SpotOut, const FString& WorldIn, const FString& WorldOut,
		const FVector* KitOffset, bool bBackup, TArray<FHistoryMarkerIssue>& Out)
	{
		const FString LevelPath = Level->GetOutermost()->GetName();
		const FString ModName = FHistoryModKitTools::GetModNameOfPackage(LevelPath);
		TArray<AHistoryModMarker*> Markers;
		UHistoryMarkerRules::GatherMarkers(Level, Markers);
		const AHistoryWorldBoundsMarker* Bounds = nullptr;
		TMap<FString, const AHistorySpotMarker*> Spots;
		TArray<const AHistoryWorldFeatureMarker*> Features;
		for (AHistoryModMarker* M : Markers)
		{
			if (const AHistoryWorldBoundsMarker* B = Cast<AHistoryWorldBoundsMarker>(M)) Bounds = B;
			if (const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M)) Spots.Add(P->SpotID.ToString(), P);
			if (const AHistoryWorldFeatureMarker* F = Cast<AHistoryWorldFeatureMarker>(M)) Features.Add(F);
		}

		// 12/9: a World.json that cannot be read is not replaced with a new one (the author's MapImage and other keys would be
		// lost): stop before anything is written.
		{
			TSharedPtr<FJsonObject> Probe;
			FString ProbeErr;
			if (FPaths::FileExists(WorldIn) && !LoadJsonObject(WorldIn, Probe, ProbeErr))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("JS-PARSE"), JsonParseMessage(WorldIn, ProbeErr));
				return false;
			}
		}

		// 1) DT_SpotList rows: write Location / Transform / ConnectionSpots / SpotType from the markers.
		FString Text;
		const bool bSpotFileExisted = FFileHelper::LoadFileToString(Text, *SpotIn);
		TArray<TSharedPtr<FJsonValue>> Rows;
		if (bSpotFileExisted)
		{
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			FJsonSerializer::Deserialize(Reader, Rows);
		}
		// Addendum 30: the kit writes only IDs and positions; names, population and the rest are written with the MOD guide's
		// data editing tool. Export Marker Data to JSON (not the package copy) makes the file when there is none and adds a row for
		// each spot marker without one (the other columns as the kit template). Rows without a marker are kept (warning).
		if (!KitOffset)
		{
			TSet<FString> Have;
			for (const TSharedPtr<FJsonValue>& V : Rows)
			{
				FString N;
				if (V.IsValid() && V->AsObject().IsValid() && V->AsObject()->TryGetStringField(TEXT("RowName"), N)) Have.Add(N);
			}
			TArray<FString> Ids;
			Spots.GetKeys(Ids);
			Ids.Sort();
			TArray<FString> AddedRows;
			for (const FString& Id : Ids)
			{
				if (Id.IsEmpty() || Id == TEXT("None") || Have.Contains(Id)) continue;
				TSharedRef<FJsonObject> R = SpotRowDefaults();
				R->SetStringField(TEXT("RowName"), Id);
				R->SetStringField(TEXT("Name"), Id);
				Rows.Add(MakeShared<FJsonValueObject>(R));
				AddedRows.Add(Id);
			}
			TArray<FString> NoMarker;
			for (const FString& N : Have)
			{
				if (!Spots.Contains(N)) NoMarker.Add(N);
			}
			NoMarker.Sort();
			if (!bSpotFileExisted)
			{
				Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-SPOTJSON-NEW"), FString::Printf(TEXT("Made ModFiles/Json/DT_SpotList.json with one row per spot marker (%d): %s. Only the ID, position, facing, connections and spot type come from the level; write the names, population and the rest with the data editing tool of the MOD guide."), AddedRows.Num(), *FString::Join(AddedRows, TEXT(", "))));
			}
			else if (AddedRows.Num())
			{
				Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-SPOTJSON-ADDED"), FString::Printf(TEXT("Added %d row(s) to DT_SpotList.json for new spot markers: %s. Write their names, population and the rest with the data editing tool of the MOD guide."), AddedRows.Num(), *FString::Join(AddedRows, TEXT(", "))));
			}
			if (NoMarker.Num())
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("EX-SPOTJSON-NOMARKER"), FString::Printf(TEXT("Rows without a spot marker: %s. The rows were kept. If you do not need them, delete them with the data editing tool of the MOD guide (Package MOD stops while they remain)."), *FString::Join(NoMarker, TEXT(", "))));
			}
		}
		for (const TSharedPtr<FJsonValue>& V : Rows)
		{
			const TSharedPtr<FJsonObject> R = V->AsObject();
			const AHistorySpotMarker* P = Spots.FindRef(R->GetStringField(TEXT("RowName")));
			if (!P) continue;
			const FVector Loc = P->GetActorLocation();
			const FQuat Rot = FRotator(0.f, P->GetActorRotation().Yaw, 0.f).Quaternion();
			FVector Old;
			if (!KitOffset && ReadVec(R->GetObjectField(TEXT("Location")), Old) && !Old.IsNearlyZero() && !Old.Equals(Loc, 1.f))
			{
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("EX-OVERWRITE"), FString::Printf(TEXT("The Location of spot \"%s\" was written in the JSON, but it was overwritten with the marker's position (the marker decides the position)."), *P->SpotID.ToString()), P);
			}
			R->SetObjectField(TEXT("Location"), Vec(Loc));
			TSharedRef<FJsonObject> T = MakeShared<FJsonObject>();
			T->SetObjectField(TEXT("Rotation"), Quat(Rot));
			T->SetObjectField(TEXT("Translation"), Vec(Loc));
			T->SetObjectField(TEXT("Scale3D"), Vec(FVector::OneVector));
			R->SetObjectField(TEXT("Transform"), T);
			TArray<TSharedPtr<FJsonValue>> Links;
			for (const AHistorySpotMarker* O : P->ConnectedSpots)
			{
				if (O) Links.Add(MakeShared<FJsonValueString>(O->SpotID.ToString()));
			}
			R->SetArrayField(TEXT("ConnectionSpots"), Links);
			// Spot type from the marker (base EnumSpotType names). Not set on the marker = keep the JSON value.
			switch (P->SpotType)
			{
			case EHistorySpotType::City: R->SetStringField(TEXT("SpotType"), TEXT("City")); break;
			case EHistorySpotType::Fort: R->SetStringField(TEXT("SpotType"), TEXT("Fort")); break;
			case EHistorySpotType::Village: R->SetStringField(TEXT("SpotType"), TEXT("Village")); break;
			default: break;
			}
		}
		const bool bUtf16 = IsUtf16File(SpotIn);
		if (bBackup && bSpotFileExisted)
		{
			IFileManager::Get().Copy(*(SpotIn + TEXT(".bak")), *SpotIn);
		}
		if (!SaveText(SpotOut, ToJsonString(Rows), bUtf16))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-WRITE"), FString::Printf(TEXT("Cannot write: %s"), *SpotOut));
			return false;
		}

		// 2) World.json (keys the author added are kept; MapImage keeps the author's File).
		TSharedPtr<FJsonObject> W;
		FString Err;
		if (!FPaths::FileExists(WorldIn) || !LoadJsonObject(WorldIn, W, Err))
		{
			W = MakeShared<FJsonObject>();
		}
		W->SetNumberField(TEXT("FormatVersion"), 1);
		W->SetStringField(TEXT("ModID"), ReadModId(ModName));
		W->SetStringField(TEXT("Level"), LevelPath);
		// 12/10 (owner): the kit's copy has the origin coordinates; say so in the file (the loader reads named fields only
		// and ignores other keys, as with KitOffset). The copy Package MOD writes for the game has no note.
		if (KitOffset)
		{
			W->RemoveField(TEXT("_note"));
			W->SetObjectField(TEXT("KitOffset"), Vec(*KitOffset));
		}
		else
		{
			W->SetStringField(TEXT("_note"), TEXT("The kit's copy, with the coordinates around the origin. Do not put it in the game's MOD folder: Package MOD writes the World.json for the game to ModOutput/<MOD>/."));
			W->RemoveField(TEXT("KitOffset"));
		}
		// Addendum 29 (decision 43A): no Start. A new game starts at the player's home spot and the game loader takes Start as
		// optional (HistoryModWorld.cpp, 12/8). A Start left in an author's World.json (or written by kit 28) is removed, so an old
		// start marker in the level is never compared with it.
		W->RemoveField(TEXT("Start"));
		TSharedRef<FJsonObject> BoundsObj = MakeShared<FJsonObject>();
		BoundsObj->SetObjectField(TEXT("Center"), Vec(Bounds->GetActorLocation()));
		BoundsObj->SetObjectField(TEXT("HalfExtent"), Vec(Bounds->GetBoundsHalfExtent()));
		W->SetObjectField(TEXT("Bounds"), BoundsObj);
		FString ImageFile;
		const TSharedPtr<FJsonObject>* OldImg = nullptr;
		if (W->TryGetObjectField(TEXT("MapImage"), OldImg)) (*OldImg)->TryGetStringField(TEXT("File"), ImageFile);
		else W->TryGetStringField(TEXT("MapImage"), ImageFile);
		TSharedRef<FJsonObject> Img = MakeShared<FJsonObject>();
		Img->SetStringField(TEXT("File"), ImageFile);
		Img->SetStringField(TEXT("Note"), MapImageNote);
		W->SetObjectField(TEXT("MapImage"), Img);
		TArray<TSharedPtr<FJsonValue>> FeatureList;
		for (const AHistoryWorldFeatureMarker* F : Features)
		{
			TSharedRef<FJsonObject> FO = MakeShared<FJsonObject>();
			FO->SetStringField(TEXT("Type"), F->FeatureType.ToString());
			FO->SetStringField(TEXT("ID"), F->FeatureID.ToString());
			FO->SetObjectField(TEXT("Location"), Vec(F->GetActorLocation()));
			FO->SetNumberField(TEXT("Yaw"), F->GetActorRotation().Yaw);
			FeatureList.Add(MakeShared<FJsonValueObject>(FO));
		}
		W->SetArrayField(TEXT("Features"), FeatureList);
		TArray<TSharedPtr<FJsonValue>> SpotIds;
		TArray<FString> Keys;
		Spots.GetKeys(Keys);
		Keys.Sort();
		for (const FString& K : Keys)
		{
			SpotIds.Add(MakeShared<FJsonValueString>(K));
		}
		W->SetArrayField(TEXT("Spots"), SpotIds);
		if (ARecastNavMesh* Recast = FindRecast(World))
		{
			TSharedRef<FJsonObject> NavObj = MakeShared<FJsonObject>();
			NavObj->SetNumberField(TEXT("TileCount"), CountLevelNavTiles(Level)); // tiles saved in the level's chunks
			NavObj->SetNumberField(TEXT("TileSizeUU"), Recast->TileSizeUU);
			W->SetObjectField(TEXT("Navmesh"), NavObj);
			// The navigation areas by the index baked into the navmesh tiles (the game maps them to its own area table).
			TSharedRef<FJsonObject> Areas = MakeShared<FJsonObject>();
			for (int32 AreaId = 0; AreaId < 64; ++AreaId)
			{
				if (const UClass* AreaClass = Recast->GetAreaClass(AreaId))
				{
					Areas->SetStringField(FString::FromInt(AreaId), AreaClass->GetPathName());
				}
			}
			W->SetObjectField(TEXT("NavAreas"), Areas);
		}
		if (!SaveText(WorldOut, ToJsonString(W.ToSharedRef())))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-WRITE"), FString::Printf(TEXT("Cannot write: %s"), *WorldOut));
			return false;
		}
		return true;
	}
}

bool FHistoryModKitTools::ExportWorld(UWorld* World, ULevel* Level, const FString& InSpotJsonPath, TArray<FHistoryMarkerIssue>& Out)
{
	const FString LevelPath = Level ? Level->GetOutermost()->GetName() : FString();
	const FString ModName = GetModNameOfPackage(LevelPath);
	const FString SpotJsonPath = !InSpotJsonPath.IsEmpty() ? InSpotJsonPath : (ModName.IsEmpty() ? FString() : GetModFilesDir(ModName) / TEXT("Json") / TEXT("DT_SpotList.json"));
	if (SpotJsonPath.IsEmpty())
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-NOSPOTJSON"), TEXT("This level is not in a MOD, so there is no place for DT_SpotList.json."));
		return false;
	}
	// Addendum 30: a missing DT_SpotList.json, spot markers without rows and rows without markers do not stop Export (it makes
	// the file / adds the rows / keeps the rows with a warning).
	// 34c: Export stops only for errors in the marker data it writes (IDs, links, the JSON it merges into). Completeness
	// findings (tables, map image, navmesh, roads, area, actors) are shown as warnings here and stay errors at Package MOD.
	static const TSet<FString> Blocking = {
		TEXT("MK-SPOT-NOID"), TEXT("MK-SPOT-NULLLINK"), TEXT("MK-SPOT-SELFLINK"), TEXT("MK-FEATURE-NOID"), TEXT("MK-WORLDBOUNDS-ROT"),
		TEXT("MK-BOUNDS-TILT"), TEXT("WD-SPOT-DUPID"), TEXT("WD-SPOT-NONE"), TEXT("WD-BOUNDS-COUNT"), TEXT("WD-BATTLEMARKER"),
		TEXT("WD-JSON-SYNTAX"), TEXT("WD-JSON-MISSING"), TEXT("WD-JSON-DUPROW"), TEXT("WD-JSON-ROWNAME"), TEXT("WD-NOTINMOD"), TEXT("WD-NOLEVEL") };
	int32 ForPackage = 0;
	{
		TArray<FHistoryMarkerIssue> Checked;
		CheckWorldLevel(World, Level, SpotJsonPath, Checked);
		for (FHistoryMarkerIssue& I : Checked)
		{
			if (I.Severity == EHistoryIssueSeverity::Error && !Blocking.Contains(I.Code))
			{
				I.Severity = EHistoryIssueSeverity::Warning;
				++ForPackage;
			}
			Out.Add(I);
		}
	}
	if (UHistoryMarkerRules::HasErrors(Out))
	{
		return false;
	}
	// Authors' files keep the origin coordinates; PackageMod writes the moved copies into the MOD folder.
	const FString WorldPath = GetModFilesDir(ModName) / TEXT("World.json");
	if (!WriteWorldFiles(World, Level, SpotJsonPath, SpotJsonPath, WorldPath, WorldPath, nullptr, true, Out))
	{
		return false;
	}
	if (!ExportSpotLooks(Level, ModName, Out)) // addendum 34: the markers' Look (.glb) into SpotLooks.json
	{
		return false;
	}
	Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-WORLD"), FString::Printf(TEXT("Written to World.json and %s (in origin coordinates; at package time the shifted values are written into the MOD folder). The original JSON was kept as .bak."), *FPaths::GetCleanFilename(SpotJsonPath)));
	Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-WORLD-DONE"), FString::Printf(TEXT("Written (0 errors). To fix before Package MOD: %d (shown as warnings above; Package MOD stops for them)."), ForPackage));
	return true;
}

bool FHistoryModKitTools::ExportWorldForPackage(UWorld* World, ULevel* Level, const FString& OutDir, const FVector& Offset, TArray<FHistoryMarkerIssue>& Out)
{
	const FString LevelPath = Level ? Level->GetOutermost()->GetName() : FString();
	const FString ModName = GetModNameOfPackage(LevelPath);
	const FString SpotIn = ModName.IsEmpty() ? FString() : GetModFilesDir(ModName) / TEXT("Json") / TEXT("DT_SpotList.json");
	if (SpotIn.IsEmpty() || !FPaths::FileExists(SpotIn))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-NOSPOTJSON"), FString::Printf(TEXT("There is no DT_SpotList JSON: %s"), *SpotIn));
		return false;
	}
	CheckWorldLevel(World, Level, SpotIn, Out, true);
	if (UHistoryMarkerRules::HasErrors(Out))
	{
		return false;
	}
	if (!WriteWorldFiles(World, Level, SpotIn, OutDir / TEXT("Json") / TEXT("DT_SpotList.json"), GetModFilesDir(ModName) / TEXT("World.json"), OutDir / TEXT("World.json"), &Offset, false, Out))
	{
		return false;
	}
	Add(Out, EHistoryIssueSeverity::Info, TEXT("OF-WORLDFILES"), FString::Printf(TEXT("Made World.json and DT_SpotList.json with shifted coordinates (KitOffset %s, navmesh tiles %d): %s"), *Offset.ToCompactString(), CountLevelNavTiles(Level), *OutDir));
	return true;
}

// =====================================================================================================================
// Package-time offset
// =====================================================================================================================

bool FHistoryModKitTools::ComputeKitOffset(UWorld* World, ULevel* Level, FVector& OutOffset, TArray<FHistoryMarkerIssue>& Out)
{
	OutOffset = FVector::ZeroVector;
	if (!Level)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-NOLEVEL"), TEXT("The level is not loaded."));
		return false;
	}
	if (FindBattleBounds(Level))
	{
		const FVector C = UHistoryModKitSettings::Get()->SlotCenter;
		OutOffset = FVector(C.X, C.Y, 0.0);
		Add(Out, EHistoryIssueSeverity::Info, TEXT("OF-OFFSET"), FString::Printf(TEXT("Moving the battlefield to the game's MOD slot: %s"), *OutOffset.ToCompactString()));
		return true;
	}
	if (const AHistoryWorldBoundsMarker* B = FindWorldBounds(Level))
	{
		const bool bOk = ContinentOffset(WorldBox(B), GetNavTileSize(World), OutOffset, Out, false, B);
		Add(Out, EHistoryIssueSeverity::Info, TEXT("OF-OFFSET"), FString::Printf(TEXT("Moving the continent outside the game's continent: %s (bounds box X %.0f to %.0f, Y %.0f to %.0f)"), *OutOffset.ToCompactString(),
			WorldBox(B).Min.X + OutOffset.X, WorldBox(B).Max.X + OutOffset.X, WorldBox(B).Min.Y + OutOffset.Y, WorldBox(B).Max.Y + OutOffset.Y));
		return bOk;
	}
	Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-NOMARKER"), TEXT("There is neither a History Battle Bounds Marker nor a History World Bounds Marker, so the shift cannot be decided."));
	return false;
}

bool FHistoryModKitTools::ApplyKitOffset(ULevel* Level, const FVector& Offset, TArray<FHistoryMarkerIssue>& Out)
{
	if (!Level)
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-NOLEVEL"), TEXT("The level is not loaded."));
		return false;
	}
	struct FBefore { TWeakObjectPtr<AActor> Actor; FVector Location; FBox Box; };
	TArray<FBefore> Before;
	TArray<TPair<TWeakObjectPtr<AInstancedFoliageActor>, TArray<FVector>>> FoliageBefore;
	for (AActor* A : Level->Actors)
	{
		if (!IsValid(A) || !A->GetRootComponent() || A->GetRootComponent()->GetAttachParent()) continue;
		Before.Add({ A, A->GetActorLocation(), A->GetComponentsBoundingBox(true) });
		if (AInstancedFoliageActor* IFA = Cast<AInstancedFoliageActor>(A))
		{
			TArray<FVector> Locs;
			IFA->ForEachFoliageInfo([&Locs](UFoliageType*, FFoliageInfo& Info) { for (const FFoliageInstance& I : Info.Instances) Locs.Add(I.Location); return true; });
			FoliageBefore.Add({ IFA, Locs });
		}
	}

	// The engine's "apply level transform" of a sublevel: moves root components, BSP model components, calls PostEditMove
	// (Landscape re-aligns its proxies) and broadcasts PostApplyLevelTransform (the foliage editor moves its instance data).
	const FTransform T(Offset);
	FLevelUtils::FApplyLevelTransformParams Params(Level, T);
	Params.bDoPostEditMove = true;
	FLevelUtils::ApplyLevelTransform(Params);
	for (AActor* A : Level->Actors)
	{
		if (IsValid(A))
		{
			A->UpdateComponentTransforms();
			A->MarkComponentsRenderStateDirty();
		}
	}
	Level->MarkPackageDirty();

	int32 Moved = 0, Landscapes = 0, Foliage = 0, NavBounds = 0, MarkerCount = 0, Bad = 0;
	for (const FBefore& B : Before)
	{
		AActor* A = B.Actor.Get();
		if (!A) continue;
		const FVector D = A->GetActorLocation() - B.Location;
		bool bOk = D.Equals(Offset, 1.0);
		const FBox NewBox = A->GetComponentsBoundingBox(true);
		if (bOk && B.Box.IsValid && NewBox.IsValid && !(NewBox.GetCenter() - B.Box.GetCenter()).Equals(Offset, 10.0))
		{
			bOk = false;
		}
		if (!bOk)
		{
			++Bad;
			Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-MOVE"), FString::Printf(TEXT("Could not shift actor %s correctly (position difference %s, shift %s)."), *A->GetActorNameOrLabel(), *D.ToCompactString(), *Offset.ToCompactString()), A);
			continue;
		}
		++Moved;
		if (A->IsA<ALandscapeProxy>()) ++Landscapes;
		if (A->IsA<ANavMeshBoundsVolume>()) ++NavBounds;
		if (A->IsA<AHistoryModMarker>()) ++MarkerCount;
	}
	for (const auto& P : FoliageBefore)
	{
		AInstancedFoliageActor* IFA = P.Key.Get();
		if (!IFA) continue;
		TArray<FVector> Locs;
		IFA->ForEachFoliageInfo([&Locs](UFoliageType*, FFoliageInfo& Info) { for (const FFoliageInstance& I : Info.Instances) Locs.Add(I.Location); return true; });
		for (int32 i = 0; i < Locs.Num() && i < P.Value.Num(); ++i)
		{
			if (!(Locs[i] - P.Value[i]).Equals(Offset, 1.0))
			{
				++Bad;
				Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-FOLIAGE"), FString::Printf(TEXT("Could not shift the foliage instances correctly (%s -> %s)."), *P.Value[i].ToCompactString(), *Locs[i].ToCompactString()), IFA);
				break;
			}
		}
		Foliage += Locs.Num();
	}
	Add(Out, EHistoryIssueSeverity::Info, TEXT("OF-MOVED"), FString::Printf(TEXT("Shifted %d level actors by %s (Landscape %d, foliage instances %d, navmesh volumes %d, markers %d)."), Moved, *Offset.ToCompactString(), Landscapes, Foliage, NavBounds, MarkerCount));
	return Bad == 0;
}

bool FHistoryModKitTools::VerifyMovedLevel(ULevel* Level, const FVector& Offset, const FString& StageDir, TArray<FHistoryMarkerIssue>& Out)
{
	if (!Level) return false;
	const double Tol = 100.0;
	int32 Bad = 0, Compared = 0;
	auto Mismatch = [&](const AActor* A, const FString& What, const FVector& Got, const FVector& Want)
	{
		++Bad;
		Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-VERIFY-MARKER"), FString::Printf(TEXT("In the shifted level, the position of the %s (%s) does not match the value written into the MOD folder (%s; %.0f cm apart)."), *What, *Got.ToCompactString(), *Want.ToCompactString(), FVector::Dist(Got, Want)), A);
	};
	TArray<AHistoryModMarker*> Markers;
	UHistoryMarkerRules::GatherMarkers(Level, Markers);
	FBox Moved(ForceInit), Original(ForceInit);
	if (FindBattleBounds(Level))
	{
		const UHistoryModKitSettings* S = UHistoryModKitSettings::Get();
		const FVector C(S->SlotCenter.X, S->SlotCenter.Y, 0.0);
		Moved = FBox(C - S->SlotHalfExtent, C + S->SlotHalfExtent);
		Original = Moved.ShiftBy(-Offset);
		for (AHistoryModMarker* M : Markers)
		{
			++Compared;
			if (!Moved.IsInsideOrOn(M->GetActorLocation()))
			{
				++Bad;
				Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-VERIFY-MARKER"), FString::Printf(TEXT("In the shifted level, marker %s (%s) is not inside the game's MOD slot."), *M->GetActorNameOrLabel(), *M->GetActorLocation().ToCompactString()), M);
			}
		}
	}
	else if (const AHistoryWorldBoundsMarker* WB = FindWorldBounds(Level))
	{
		Moved = WorldBox(WB);
		Original = Moved.ShiftBy(-Offset);
		TSharedPtr<FJsonObject> W;
		FString Err;
		TArray<TSharedPtr<FJsonValue>> Rows;
		FString Text;
		if (!LoadJsonObject(StageDir / TEXT("World.json"), W, Err) || !FFileHelper::LoadFileToString(Text, *(StageDir / TEXT("Json") / TEXT("DT_SpotList.json")))
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Rows))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-VERIFY-FILES"), FString::Printf(TEXT("Cannot read the shifted World.json / DT_SpotList.json: %s"), *StageDir));
			return false;
		}
		auto JsonVec = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Field, FVector& V)
		{
			const TSharedPtr<FJsonObject>* F = nullptr;
			return O.IsValid() && O->TryGetObjectField(Field, F) && ReadVec(*F, V);
		};
		TMap<FString, FVector> RowLoc;
		for (const TSharedPtr<FJsonValue>& V : Rows)
		{
			FVector L;
			const TSharedPtr<FJsonObject> R = V->AsObject();
			if (R.IsValid() && JsonVec(R, TEXT("Location"), L)) RowLoc.Add(R->GetStringField(TEXT("RowName")), L);
		}
		TMap<FString, FVector> FeatureLoc;
		const TArray<TSharedPtr<FJsonValue>>* Features = nullptr;
		if (W->TryGetArrayField(TEXT("Features"), Features))
		{
			for (const TSharedPtr<FJsonValue>& V : *Features)
			{
				FVector L;
				if (V->AsObject().IsValid() && JsonVec(V->AsObject(), TEXT("Location"), L)) FeatureLoc.Add(V->AsObject()->GetStringField(TEXT("ID")), L);
			}
		}
		for (AHistoryModMarker* M : Markers)
		{
			const FVector P = M->GetActorLocation();
			FVector Want;
			bool bHave = false;
			FString What;
			if (Cast<AHistoryWorldStartMarker>(M))
			{
				continue; // Addendum 29: World.json has no Start; a start marker left from an earlier kit is not compared.
			}
			else if (Cast<AHistoryWorldBoundsMarker>(M))
			{
				const TSharedPtr<FJsonObject>* Bo = nullptr;
				bHave = W->TryGetObjectField(TEXT("Bounds"), Bo) && JsonVec(*Bo, TEXT("Center"), Want);
				What = TEXT("bounds box");
			}
			else if (const AHistorySpotMarker* Sp = Cast<AHistorySpotMarker>(M))
			{
				const FVector* L = RowLoc.Find(Sp->SpotID.ToString());
				bHave = L != nullptr;
				if (L) Want = *L;
				What = FString::Printf(TEXT("spot \"%s\""), *Sp->SpotID.ToString());
			}
			else if (const AHistoryWorldFeatureMarker* F = Cast<AHistoryWorldFeatureMarker>(M))
			{
				const FVector* L = FeatureLoc.Find(F->FeatureID.ToString());
				bHave = L != nullptr;
				if (L) Want = *L;
				What = FString::Printf(TEXT("feature \"%s\""), *F->FeatureID.ToString());
			}
			else
			{
				continue;
			}
			++Compared;
			if (!bHave)
			{
				++Bad;
				Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-VERIFY-MARKER"), FString::Printf(TEXT("The %s of the shifted level is not in the JSON written into the MOD folder."), *What), M);
			}
			else if (FVector::Dist(P, Want) > Tol)
			{
				Mismatch(M, What, P, Want);
			}
		}
	}
	else
	{
		return true;
	}
	// Navmesh tiles: centre in the moved box, none left in the original box.
	FBox Nav;
	const int32 Tiles = GetLevelNavTileBounds(Level, Nav);
	const FVector2D NC(Nav.GetCenter().X, Nav.GetCenter().Y);
	const bool bNavInMoved = Nav.IsValid && NC.X >= Moved.Min.X && NC.X <= Moved.Max.X && NC.Y >= Moved.Min.Y && NC.Y <= Moved.Max.Y;
	const bool bNavInOriginal = Nav.IsValid && Nav.Min.X < Original.Max.X && Nav.Max.X > Original.Min.X && Nav.Min.Y < Original.Max.Y && Nav.Max.Y > Original.Min.Y;
	if (Tiles == 0 || !bNavInMoved || bNavInOriginal)
	{
		++Bad;
		Add(Out, EHistoryIssueSeverity::Error, TEXT("OF-VERIFY-NAV"), FString::Printf(TEXT("The navmesh tiles of the shifted level (%d, X %.0f to %.0f, Y %.0f to %.0f) are not at the shifted location."), Tiles, Nav.Min.X, Nav.Max.X, Nav.Min.Y, Nav.Max.Y));
	}
	if (Bad == 0)
	{
		Add(Out, EHistoryIssueSeverity::Info, TEXT("OF-VERIFY"), FindBattleBounds(Level)
			? FString::Printf(TEXT("Level before cook: all %d markers are inside the game's MOD slot, and the %d navmesh tiles are at the shifted location."), Compared, Tiles)
			: FString::Printf(TEXT("Level before cook: %d markers match the MOD folder values within 100 cm, and the %d navmesh tiles are at the shifted location."), Compared, Tiles));
	}
	return Bad == 0;
}

bool FHistoryModKitTools::bPackageCheck = false;

void FHistoryModKitTools::RecordNavBake(const ULevel* Level)
{
	if (!Level) return;
	const FString Package = Level->GetOutermost()->GetName();
	const FString Mod = GetModNameOfPackage(Package);
	if (Mod.IsEmpty()) return;
	const FString Path = HistoryKit::NavBakeRecordPath(Mod);
	TSharedPtr<FJsonObject> Root;
	FString Err;
	if (!FPaths::FileExists(Path) || !HistoryKit::LoadJsonObject(Path, Root, Err) || !Root.IsValid()) Root = MakeShared<FJsonObject>();
	int32 Tiles = 0;
	TSharedRef<FJsonObject> Rec = MakeShared<FJsonObject>();
	Rec->SetStringField(TEXT("Fingerprint"), HistoryKit::NavChunkFingerprint(Level, Tiles));
	Rec->SetNumberField(TEXT("Tiles"), Tiles);
	Rec->SetStringField(TEXT("Baked"), FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M")));
	Root->SetObjectField(Package, Rec);
	HistoryKit::SaveText(Path, HistoryKit::ToJsonString(Root.ToSharedRef()));
}

int32 FHistoryModKitTools::GetLevelNavTileBounds(const ULevel* Level, FBox& OutBox)
{
	OutBox.Init();
	int32 Tiles = 0;
	if (!Level) return 0;
	for (const UNavigationDataChunk* C : Level->NavDataChunks)
	{
		const URecastNavMeshDataChunk* R = Cast<URecastNavMeshDataChunk>(C);
		if (!R) continue;
		for (const FRecastTileData& T : R->GetTiles())
		{
			if (!T.TileRawData.IsValid() || !T.TileRawData->RawData) continue;
			const dtMeshHeader* H = reinterpret_cast<const dtMeshHeader*>(T.TileRawData->RawData);
			// Recast (x, y up, z) -> Unreal (-x, -z, y)
			OutBox += FVector(-H->bmin[0], -H->bmin[2], H->bmin[1]);
			OutBox += FVector(-H->bmax[0], -H->bmax[2], H->bmax[1]);
			++Tiles;
		}
	}
	return Tiles;
}

bool FHistoryModKitTools::AddTestLandscapeAndFoliage(ULevel* Level, const FVector& LandscapeCenter, const FVector& FoliageLocation, FString& OutError)
{
	UWorld* World = Level ? Level->GetWorld() : nullptr;
	if (!World)
	{
		OutError = TEXT("no level");
		return false;
	}
	// One component of 63 x 63 quads (63 m at scale 100), flat (height 32768 = 0).
	const int32 Quads = 63, Size = Quads + 1;
	FActorSpawnParameters P;
	P.OverrideLevel = Level;
	ALandscape* L = World->SpawnActor<ALandscape>(LandscapeCenter - FVector(Quads * 50.0, Quads * 50.0, 0.0), FRotator::ZeroRotator, P);
	if (!L)
	{
		OutError = TEXT("could not spawn the landscape");
		return false;
	}
	TMap<FGuid, TArray<uint16>> Heights;
	TArray<uint16> H;
	H.Init(32768, Size * Size);
	Heights.Add(FGuid(), H);
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> Layers;
	Layers.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());
	L->Import(FGuid::NewGuid(), 0, 0, Quads, Quads, 1, Quads, Heights, nullptr, Layers, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
	L->SetActorLabel(TEXT("KitTest Landscape"));

	AInstancedFoliageActor* IFA = AInstancedFoliageActor::GetInstancedFoliageActorForLevel(Level, true);
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!IFA || !Mesh)
	{
		OutError = TEXT("could not make the foliage actor");
		return false;
	}
	UFoliageType* Type = nullptr;
	FFoliageInfo* Info = IFA->AddMesh(Mesh, &Type);
	if (!Info || !Type)
	{
		OutError = TEXT("could not add the foliage mesh");
		return false;
	}
	FFoliageInstance I;
	I.Location = FoliageLocation;
	I.DrawScale3D = FVector3f(0.5f);
	Info->AddInstance(Type, I);
	Level->MarkPackageDirty();
	return true;
}

int32 FHistoryModKitTools::MakeConnectionsTwoWay(ULevel* Level)
{
	int32 Added = 0;
	TArray<AHistoryModMarker*> Markers;
	UHistoryMarkerRules::GatherMarkers(Level, Markers);
	for (AHistoryModMarker* M : Markers)
	{
		AHistorySpotMarker* P = Cast<AHistorySpotMarker>(M);
		if (!P) continue;
		for (AHistorySpotMarker* O : P->ConnectedSpots)
		{
			if (O && O != P && !O->ConnectedSpots.Contains(P))
			{
				// Both ends are recorded for Undo (addendum 30): the other end's line colour depends on this list too.
				O->Modify();
				P->Modify();
				O->ConnectedSpots.Add(P);
				++Added;
			}
		}
	}
	// Redraw every spot, not only the changed one (addendum 30): the red one-way arrow of the other end must go too.
	if (Added > 0)
	{
		AHistorySpotMarker::RefreshAllSpots(Level->GetWorld());
		Level->MarkPackageDirty();
	}
	return Added;
}

bool FHistoryModKitTools::FitNavBoundsToMarker(ULevel* Level, FString& OutMessage)
{
	AHistoryBattleBoundsMarker* B = FindBattleBounds(Level);
	if (!B)
	{
		OutMessage = TEXT("This level has no Battle Bounds Marker.");
		return false;
	}
	ANavMeshBoundsVolume* Volume = nullptr;
	for (AActor* A : Level->Actors)
	{
		if (ANavMeshBoundsVolume* V = Cast<ANavMeshBoundsVolume>(A))
		{
			Volume = V;
			break;
		}
	}
	UWorld* World = Level->GetWorld();
	if (!Volume)
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = Level;
		Volume = World->SpawnActor<ANavMeshBoundsVolume>(B->GetActorLocation(), FRotator::ZeroRotator, Params);
		if (!Volume)
		{
			OutMessage = TEXT("Could not place a NavMeshBoundsVolume.");
			return false;
		}
	}
	// Unit cube brush (200 cm) scaled to the marker. Yaw follows the marker.
	UCubeBuilder* Builder = NewObject<UCubeBuilder>();
	Builder->X = 200.f;
	Builder->Y = 200.f;
	Builder->Z = 200.f;
	Volume->Modify();
	Volume->PreEditChange(nullptr);
	// A volume spawned from code has no brush model yet (the editor's actor factory normally makes it).
	if (!Volume->Brush)
	{
		Volume->PolyFlags = 0;
		Volume->Brush = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
		Volume->Brush->Initialize(nullptr, true);
		Volume->Brush->Polys = NewObject<UPolys>(Volume->Brush, NAME_None, RF_Transactional);
		Volume->GetBrushComponent()->Brush = Volume->Brush;
	}
	Volume->BrushBuilder = Builder;
	Builder->Build(World, Volume);
	FBSPOps::csgPrepMovingBrush(Volume);
	Volume->GetBrushComponent()->Brush = Volume->Brush;
	Volume->SetActorLocationAndRotation(B->GetActorLocation(), FRotator(0.f, B->GetActorRotation().Yaw, 0.f));
	Volume->SetActorScale3D(B->HalfExtent / 100.f);
	Volume->PostEditChange();
	if (UNavigationSystemV1* Nav = GetNav(World))
	{
		Nav->OnNavigationBoundsUpdated(Volume);
	}
	OutMessage = TEXT("Fitted the NavMeshBoundsVolume to the battle bounds.");
	return true;
}

const FName FHistoryModKitTools::OffRoadTag(TEXT("HistoryKitOffRoad"));

bool FHistoryModKitTools::FitOffRoadArea(ULevel* Level, FString& OutMessage)
{
	// The base game's continent: the ground off the roads is NavArea_Obstacle (one big NavModifierVolume), roads are
	// NavArea_Default, so soldiers keep to the roads and go off them only when there is no road. The kit keeps one such volume
	// over the level's NavMeshBoundsVolumes (made and fitted on every bake; the author places nothing).
	FBox Box(ForceInit);
	ANavModifierVolume* Volume = nullptr;
	for (AActor* A : Level->Actors)
	{
		if (const ANavMeshBoundsVolume* V = Cast<ANavMeshBoundsVolume>(A))
		{
			Box += V->GetComponentsBoundingBox(true);
		}
		else if (ANavModifierVolume* M = Cast<ANavModifierVolume>(A); M && M->ActorHasTag(OffRoadTag))
		{
			Volume = M;
		}
	}
	if (!Box.IsValid)
	{
		OutMessage = TEXT("No NavMeshBoundsVolume: no off-road area.");
		return false;
	}
	Box = Box.ExpandBy(FVector(100.f, 100.f, 1000.f));
	UWorld* World = Level->GetWorld();
	if (!Volume)
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = Level;
		Volume = World->SpawnActor<ANavModifierVolume>(Box.GetCenter(), FRotator::ZeroRotator, Params);
		if (!Volume)
		{
			OutMessage = TEXT("Could not place the off-road NavModifierVolume.");
			return false;
		}
		Volume->Tags.AddUnique(OffRoadTag);
	}
	UCubeBuilder* Builder = NewObject<UCubeBuilder>();
	Builder->X = 200.f;
	Builder->Y = 200.f;
	Builder->Z = 200.f;
	Volume->Modify();
	Volume->PreEditChange(nullptr);
	if (!Volume->Brush)
	{
		Volume->PolyFlags = 0;
		Volume->Brush = NewObject<UModel>(Volume, NAME_None, RF_Transactional);
		Volume->Brush->Initialize(nullptr, true);
		Volume->Brush->Polys = NewObject<UPolys>(Volume->Brush, NAME_None, RF_Transactional);
		Volume->GetBrushComponent()->Brush = Volume->Brush;
	}
	Volume->BrushBuilder = Builder;
	Builder->Build(World, Volume);
	FBSPOps::csgPrepMovingBrush(Volume);
	Volume->GetBrushComponent()->Brush = Volume->Brush;
	Volume->SetActorLocationAndRotation(Box.GetCenter(), FRotator::ZeroRotator);
	Volume->SetActorScale3D(Box.GetExtent() / 100.f);
	Volume->SetAreaClass(UNavArea_Obstacle::StaticClass());
	Volume->SetActorLabel(TEXT("OffRoad_NavArea_Obstacle (made by Bake Navmesh)"));
	Volume->PostEditChange();
	if (UNavigationSystemV1* Nav = GetNav(World))
	{
		Nav->UpdateActorInNavOctree(*Volume);
	}
	OutMessage = TEXT("The ground off the roads is NavArea_Obstacle (as in the base game).");
	return true;
}

bool FHistoryModKitTools::WriteManifest(const FString& ModOutputDir, const FString& ModName, FString& OutError)
{
	const FString Dir = FPaths::ConvertRelativePathToFull(ModOutputDir);
	TArray<FString> PakFiles;
	IFileManager::Get().FindFilesRecursive(PakFiles, *(Dir / TEXT("Paks")), TEXT("*"), true, false);
	if (PakFiles.Num() == 0)
	{
		OutError = FString::Printf(TEXT("Paks has no files: %s"), *Dir);
		return false;
	}
	PakFiles.Sort();
	TArray<TSharedPtr<FJsonValue>> List;
	for (const FString& F : PakFiles)
	{
		FString Rel = F;
		FPaths::MakePathRelativeTo(Rel, *(Dir + TEXT("/")));
		int64 Size;
		const FString Sha = Sha1OfFile(F, Size);
		TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("Path"), Rel);
		O->SetNumberField(TEXT("Size"), (double)Size);
		O->SetStringField(TEXT("SHA1"), Sha);
		List.Add(MakeShared<FJsonValueObject>(O));
	}
	const UHistoryModKitSettings* S = UHistoryModKitSettings::Get();
	TSharedRef<FJsonObject> M = MakeShared<FJsonObject>();
	M->SetNumberField(TEXT("FormatVersion"), 1);
	M->SetStringField(TEXT("ModID"), ReadModId(ModName));
	M->SetStringField(TEXT("ModName"), ModName);
	M->SetStringField(TEXT("KitVersion"), S->KitVersion);
	M->SetNumberField(TEXT("ContentCompatibilityVersion"), S->ContentCompatibilityVersion);
	M->SetStringField(TEXT("BasedOnRelease"), S->BasedOnRelease);
	M->SetArrayField(TEXT("Files"), List);
	if (M->GetStringField(TEXT("ModID")).IsEmpty())
	{
		OutError = TEXT("Cannot read the ModID in ModFiles/ModKit.json.");
		return false;
	}
	if (!SaveText(Dir / TEXT("ModManifest.json"), ToJsonString(M)))
	{
		OutError = TEXT("Cannot write ModManifest.json.");
		return false;
	}
	return true;
}

TArray<FString> FHistoryModKitTools::GetBaseAttackSkills()
{
	TArray<FString> Out;
	FString Text;
	TSharedPtr<FJsonObject> O;
	if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("AttackSkills.json")))
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) && O.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (O->TryGetArrayField(TEXT("Skills"), A))
		{
			for (const TSharedPtr<FJsonValue>& V : *A)
			{
				FString N;
				if (V.IsValid() && V->TryGetString(N) && !N.TrimStartAndEnd().IsEmpty()) Out.AddUnique(N.TrimStartAndEnd());
			}
		}
	}
	return Out;
}

// =====================================================================================================================
// Battlements (addendum 23): one way only = the battlement mesh has no collision, History Battlement Collision boxes on top.
// =====================================================================================================================

int32 FHistoryModKitTools::MakeBattlements(const TArray<AActor*>& Actors, FString& OutMessage)
{
	const FScopedTransaction Transaction(NSLOCTEXT("HistoryModKit", "MakeBattlementsTx", "Make Battlements"));
	int32 Boxes = 0, MeshCount = 0;
	TArray<FString> Skipped;
	for (AActor* Actor : Actors)
	{
		if (!IsValid(Actor) || Actor->IsA<AHistoryModMarker>() || Actor->IsA<AHistoryBattlementCollision>()) continue;
		UWorld* World = Actor->GetWorld();
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
		for (UStaticMeshComponent* C : Meshes)
		{
			const UStaticMesh* SM = C ? C->GetStaticMesh() : nullptr;
			if (!SM || !World) continue;
			const FTransform T = C->GetComponentTransform();
			const FBox LB = SM->GetBoundingBox();
			const FVector S = T.GetScale3D().GetAbs();
			const FVector LSize = LB.GetSize() * S;           // local axes, world units
			const FBox WB = C->Bounds.GetBox();
			if (WB.GetSize().Z > 300.f)
			{
				Skipped.Add(FString::Printf(TEXT("%s: taller than 3 m, so it looks like a wall and its battlements in one mesh. Split the battlements (the part above the wall walk) into their own mesh, then use this menu on that mesh."), *Actor->GetActorLabel()));
				continue;
			}
			const bool bAlongX = LSize.X >= LSize.Y;
			const FVector LAxis = bAlongX ? FVector::XAxisVector : FVector::YAxisVector;
			const FVector LSide = bAlongX ? FVector::YAxisVector : FVector::XAxisVector;
			const double Len = bAlongX ? LSize.X : LSize.Y;
			const double Thick = FMath::Max(bAlongX ? LSize.Y : LSize.X, 30.0);
			const FVector WAxis = T.TransformVectorNoScale(LAxis).GetSafeNormal2D();
			const FVector LCentre = LB.GetCenter();
			// Height profile along the mesh (every 10 cm, on its centre line), traced against this mesh only (complex collision).
			const ECollisionEnabled::Type OldEnabled = C->GetCollisionEnabled();
			if (OldEnabled == ECollisionEnabled::NoCollision)
			{
				C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				C->RecreatePhysicsState();
			}
			const int32 N = FMath::Clamp(FMath::CeilToInt(Len / 10.0), 2, 4000);
			TArray<double> H;
			H.Init(-1.0, N);
			double Base = TNumericLimits<double>::Max();
			for (int32 i = 0; i < N; ++i)
			{
				const double U = (i + 0.5) / N; // 0..1 along
				FVector L = LCentre;
				const double Lo = bAlongX ? LB.Min.X : LB.Min.Y, Hi = bAlongX ? LB.Max.X : LB.Max.Y;
				(bAlongX ? L.X : L.Y) = FMath::Lerp(Lo, Hi, U);
				const FVector W = T.TransformPosition(L);
				FHitResult Hit;
				FCollisionQueryParams Params(SCENE_QUERY_STAT(HistoryKitBattlement), true);
				// Several lines across the thickness: the highest hit counts (merlons can be thinner than the parapet).
				double Best = -1.0;
				for (const double Across : { -0.3, 0.0, 0.3 })
				{
					const FVector Off = T.TransformVectorNoScale(LSide) * (Thick * Across);
					if (C->LineTraceComponent(Hit, FVector(W.X, W.Y, WB.Max.Z + 50.0) + Off, FVector(W.X, W.Y, WB.Min.Z - 10.0) + Off, Params))
					{
						Best = FMath::Max(Best, Hit.ImpactPoint.Z - WB.Min.Z);
					}
				}
				H[i] = Best;
				if (Best >= 0.0) Base = FMath::Min(Base, Best);
			}
			if (OldEnabled == ECollisionEnabled::NoCollision)
			{
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				C->RecreatePhysicsState();
			}
			// No hit at all (no collision data): one box over the whole mesh.
			struct FRun { int32 A, B; double Height; };
			TArray<FRun> Runs;
			bool bAny = false;
			for (double V : H) bAny |= V >= 0.0;
			if (!bAny)
			{
				Runs.Add({ 0, N - 1, WB.GetSize().Z });
			}
			else
			{
				// Runs of about the same height (merlons, crenel sills); gaps without geometry are left open.
				for (int32 i = 0; i < N; ++i)
				{
					if (H[i] < 20.0) continue;
					if (Runs.Num() > 0 && Runs.Last().B == i - 1 && FMath::Abs(H[i] - Runs.Last().Height) < 15.0)
					{
						Runs.Last().B = i;
						Runs.Last().Height = FMath::Max(Runs.Last().Height, H[i]);
					}
					else
					{
						Runs.Add({ i, i, H[i] });
					}
				}
				// Slivers (a slope between two heights) join the higher neighbour.
				for (int32 r = Runs.Num() - 1; r >= 0; --r)
				{
					if ((Runs[r].B - Runs[r].A + 1) * Len / N >= 20.0 || Runs.Num() == 1) continue;
					const int32 Nb = (r > 0 && Runs[r - 1].B == Runs[r].A - 1) ? r - 1 : ((r + 1 < Runs.Num() && Runs[r + 1].A == Runs[r].B + 1) ? r + 1 : INDEX_NONE);
					if (Nb == INDEX_NONE) continue;
					Runs[Nb].A = FMath::Min(Runs[Nb].A, Runs[r].A);
					Runs[Nb].B = FMath::Max(Runs[Nb].B, Runs[r].B);
					Runs[Nb].Height = FMath::Max(Runs[Nb].Height, Runs[r].Height);
					Runs.RemoveAt(r);
				}
			}
			ULevel* Level = Actor->GetLevel();
			int32 Made = 0;
			for (const FRun& R : Runs)
			{
				const double U0 = double(R.A) / N, U1 = double(R.B + 1) / N;
				FVector L = LCentre;
				const double Lo = bAlongX ? LB.Min.X : LB.Min.Y, Hi = bAlongX ? LB.Max.X : LB.Max.Y;
				(bAlongX ? L.X : L.Y) = FMath::Lerp(Lo, Hi, (U0 + U1) * 0.5);
				const FVector W = T.TransformPosition(L);
				// Like the base game's merlon boxes: from 1 m below the mesh's foot (the wall walk) to the top of the run.
				const double Bottom = WB.Min.Z - AHistoryBattlementCollision::GetDefaultBottomBelowWalk();
				const double Top = WB.Min.Z + R.Height;
				FActorSpawnParameters P;
				P.OverrideLevel = Level;
				P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				const FRotator Rot = WAxis.Rotation();
				AHistoryBattlementCollision* B = World->SpawnActor<AHistoryBattlementCollision>(FVector(W.X, W.Y, (Bottom + Top) * 0.5), FRotator(0.f, Rot.Yaw, 0.f), P);
				if (!B) continue;
				B->Modify();
				B->HalfExtent = FVector((U1 - U0) * Len * 0.5, Thick * 0.5, (Top - Bottom) * 0.5);
				B->Box->SetBoxExtent(B->HalfExtent);
				++Made;
				B->SetActorLabel(HistoryMarkerNaming::MakeNewLabel(B)); // addendum 36: BattlementCollision_NN
				B->SetFolderPath(TEXT("Battlements"));
				++Boxes;
			}
			C->Modify();
			C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			++MeshCount;
		}
	}
	OutMessage = MeshCount > 0
		? FString::Printf(TEXT("Made %d History Battlement Collision boxes on %d meshes (outliner folder \"Battlements\") and turned the meshes' collision off. The boxes let arrows and bullets pass and block soldiers and cannon balls (the base game's battlement collision). Adjust a box's Half Extent if needed."), Boxes, MeshCount)
		: FString(TEXT("Select the battlement meshes (Static Mesh Actors, only the part above the wall walk) in the level first."));
	if (Skipped.Num() > 0) OutMessage += TEXT("\n\nSkipped:\n") + FString::Join(Skipped, TEXT("\n"));
	return Boxes;
}

// =====================================================================================================================
// Addendum 34: spot looks on the marker (LookGlb), sandbox warnings (57A), spot meshes and the navmesh
// =====================================================================================================================

TFunction<bool(const TArray<FString>&)> FHistoryModKitTools::AskSpotLooksOverwrite;

bool FHistoryModKitTools::ResolveLookGlb(const FString& ModName, const FString& Raw, FString& OutRelative, FString& OutAbs, FString& OutError)
{
	OutRelative.Reset();
	OutAbs.Reset();
	OutError.Reset();
	FString Files = FPaths::ConvertRelativePathToFull(GetModFilesDir(ModName));
	FPaths::NormalizeDirectoryName(Files);
	FString P = Raw.TrimStartAndEnd();
	P.ReplaceInline(TEXT("\\"), TEXT("/"));
	if (P.IsEmpty())
	{
		OutError = TEXT("no file");
		return false;
	}
	auto Full = [](const FString& In)
	{
		FString A = FPaths::ConvertRelativePathToFull(In);
		FPaths::NormalizeFilename(A);
		FPaths::CollapseRelativeDirectories(A);
		return A;
	};
	// Stored form: relative to ModFiles. A path the file picker gave (absolute, or relative to the editor's folder) also works.
	FString Abs = FPaths::IsRelative(P) ? Full(Files / P) : Full(P);
	if (FPaths::IsRelative(P) && !FPaths::IsUnderDirectory(Abs, Files))
	{
		const FString FromBase = Full(P);
		if (FPaths::IsUnderDirectory(FromBase, Files)) Abs = FromBase;
	}
	if (!FPaths::IsUnderDirectory(Abs, Files))
	{
		OutError = TEXT("the .glb is outside this MOD's ModFiles folder");
		return false;
	}
	if (!Abs.EndsWith(TEXT(".glb"), ESearchCase::IgnoreCase))
	{
		OutError = TEXT("not a .glb file");
		return false;
	}
	OutAbs = Abs;
	OutRelative = Abs.RightChop(Files.Len());
	while (OutRelative.StartsWith(TEXT("/"))) OutRelative.RightChopInline(1);
	return true;
}

namespace HistoryKit
{
	/** Spot markers of the level with a SpotID, sorted by SpotID. */
	TArray<AHistorySpotMarker*> SpotMarkersOf(ULevel* Level)
	{
		TArray<AHistorySpotMarker*> Spots;
		for (AActor* A : Level->Actors)
		{
			AHistorySpotMarker* M = Cast<AHistorySpotMarker>(A);
			if (IsValid(M) && !M->HasAnyFlags(RF_Transient)) Spots.Add(M);
		}
		Spots.Sort([](const AHistorySpotMarker& A, const AHistorySpotMarker& B) { return A.SpotID.LexicalLess(B.SpotID); });
		return Spots;
	}

	FString SpotLookKey(const FString& Path)
	{
		FString K = Path.TrimStartAndEnd();
		K.ReplaceInline(TEXT("\\"), TEXT("/"));
		while (K.StartsWith(TEXT("./"))) K.RightChopInline(2);
		return K.ToLower();
	}

	/** ModFiles/.kit_spotlooks.json: {"Spots": {"<SpotID>": "<Mesh the kit wrote>"}} (the kit's rows in SpotLooks.json). */
	TMap<FString, FString> ReadKitSpotLooksRecord(const FString& Files)
	{
		TMap<FString, FString> Rec;
		TSharedPtr<FJsonObject> Obj;
		FString Err;
		const FString Path = Files / TEXT(".kit_spotlooks.json");
		const TSharedPtr<FJsonObject>* Spots = nullptr;
		if (FPaths::FileExists(Path) && LoadJsonObject(Path, Obj, Err) && Obj->TryGetObjectField(TEXT("Spots"), Spots))
		{
			for (const auto& KV : (*Spots)->Values)
			{
				FString M;
				if (KV.Value.IsValid() && KV.Value->TryGetString(M)) Rec.Add(KV.Key, M);
			}
		}
		return Rec;
	}

	/** A row exactly as the kit writes it: {"SpotID": Id, "Meshes": [{"Mesh": Mesh}]}. */
	TSharedPtr<FJsonObject> MakeKitSpotRow(const FString& Id, const FString& Mesh)
	{
		TSharedPtr<FJsonObject> M = MakeShared<FJsonObject>();
		M->SetStringField(TEXT("Mesh"), Mesh);
		TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetStringField(TEXT("SpotID"), Id);
		R->SetArrayField(TEXT("Meshes"), { MakeShared<FJsonValueObject>(M) });
		return R;
	}

	/** True when the row is one the kit wrote (recorded, and unchanged since: same keys and the recorded Mesh). */
	bool IsKitSpotRow(const TSharedPtr<FJsonObject>& Row, const TMap<FString, FString>& Rec, FString& OutId)
	{
		OutId.Reset();
		if (!Row.IsValid() || !Row->TryGetStringField(TEXT("SpotID"), OutId)) return false;
		const FString* Mesh = Rec.Find(OutId);
		if (!Mesh || Row->Values.Num() != 2) return false;
		const TArray<TSharedPtr<FJsonValue>>* Meshes = nullptr;
		if (!Row->TryGetArrayField(TEXT("Meshes"), Meshes) || Meshes->Num() != 1) return false;
		const TSharedPtr<FJsonObject> M = AsObj((*Meshes)[0]);
		FString Path;
		return M.IsValid() && M->Values.Num() == 1 && M->TryGetStringField(TEXT("Mesh"), Path) && SpotLookKey(Path) == SpotLookKey(*Mesh);
	}

	/** Every spot marker with a LookGlb: SpotID -> path relative to ModFiles (markers whose path does not resolve are left out). */
	TArray<TPair<FString, FString>> WantedSpotLooks(ULevel* Level, const FString& Mod)
	{
		TArray<TPair<FString, FString>> Want;
		for (AHistorySpotMarker* M : SpotMarkersOf(Level))
		{
			FString Rel, Abs, Err;
			if (M->SpotID.IsNone() || M->LookGlb.FilePath.TrimStartAndEnd().IsEmpty()) continue;
			if (FHistoryModKitTools::ResolveLookGlb(Mod, M->LookGlb.FilePath, Rel, Abs, Err)) Want.Emplace(M->SpotID.ToString(), Rel);
		}
		return Want;
	}

	/** Check This Level / Package MOD: the markers' LookGlb (WD-SPOT-GLB-*, WD-SPOT-LOOK-OUTSIDE-BOX, at package WD-SPOT-LOOK-STALE). */
	void CheckSpotLookGlbs(ULevel* Level, const FString& Mod, TArray<FHistoryMarkerIssue>& Out, bool bAtPackage)
	{
		if (Mod.IsEmpty()) return;
		for (AHistorySpotMarker* M : SpotMarkersOf(Level))
		{
			const FString Raw = M->LookGlb.FilePath.TrimStartAndEnd();
			if (Raw.IsEmpty()) continue;
			const FString Id = M->SpotID.ToString();
			FString Rel, Abs, Err;
			if (!FHistoryModKitTools::ResolveLookGlb(Mod, Raw, Rel, Abs, Err))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-GLB-OUTSIDE"), FString::Printf(TEXT("Spot \"%s\": LookGlb must be a .glb file inside your MOD's ModFiles folder. Files outside the MOD cannot be used."), *Id), M);
				continue;
			}
			if (!FPaths::FileExists(Abs))
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-GLB-MISSING"), FString::Printf(TEXT("Spot \"%s\": LookGlb \"%s\" was not found under ModFiles. Put the .glb file in your MOD's ModFiles folder and pick it again."), *Id, *Rel), M);
				continue;
			}
			FGlbLimitStats S;
			TArray<FString> Bad;
			if (!InspectGlbLimits(Abs, S, Bad))
			{
				for (const FString& B : Bad)
				{
					Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-GLB-LIMIT"), FString::Printf(TEXT("Spot \"%s\": %s. The game will refuse this MOD."), *Id, *B), M);
				}
				continue;
			}
			// The look against the building box (addendum 32): more than 1 m out is worth a look (info only).
			FBox B;
			FString LoadErr;
			if (HistorySpotLookPreview::GetLookBounds(Abs, B, LoadErr))
			{
				const FHistorySpotBox& In = M->GetLayout().Inner;
				const FTransform BoxFrame(FRotator(0.f, In.Yaw, 0.f), In.Center);
				float Over = 0.f;
				for (int32 c = 0; c < 4; ++c)
				{
					const FVector Corner((c & 1) ? B.Max.X : B.Min.X, (c & 2) ? B.Max.Y : B.Min.Y, 0.f);
					const FVector L = BoxFrame.InverseTransformPositionNoScale(FVector(Corner.X, Corner.Y, In.Center.Z));
					Over = FMath::Max3(Over, (float)(FMath::Abs(L.X) - In.HalfExtent.X), (float)(FMath::Abs(L.Y) - In.HalfExtent.Y));
				}
				if (Over > 100.f)
				{
					Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-SPOT-LOOK-OUTSIDE-BOX"), FString::Printf(TEXT("Spot \"%s\": the look sticks out of the building box by about %d m. It may overlap the road area or units may seem to walk through it."), *Id, FMath::Max(1, FMath::RoundToInt(Over / 100.f))), M);
				}
			}
			else
			{
				Add(Out, EHistoryIssueSeverity::Error, TEXT("WD-SPOT-GLB-READ"), FString::Printf(TEXT("Spot \"%s\": LookGlb \"%s\" cannot be read (%s). Export it again from Blender as glTF Binary (.glb)."), *Id, *Rel, *LoadErr), M);
			}
		}
		if (!bAtPackage) return;
		// Package MOD: SpotLooks.json against the markers (Export Marker Data to JSON forgotten after changing a LookGlb).
		const FString Files = FHistoryModKitTools::GetModFilesDir(Mod);
		const TMap<FString, FString> Rec = ReadKitSpotLooksRecord(Files);
		TMap<FString, FString> Rows; // SpotID -> first Mesh, rows the kit wrote
		TSet<FString> AuthorIds;
		TSharedPtr<FJsonObject> Obj;
		FString Err;
		const TArray<TSharedPtr<FJsonValue>>* Spots = nullptr;
		if (FPaths::FileExists(Files / TEXT("SpotLooks.json")) && LoadJsonObject(Files / TEXT("SpotLooks.json"), Obj, Err) && Obj->TryGetArrayField(TEXT("Spots"), Spots))
		{
			for (const TSharedPtr<FJsonValue>& V : *Spots)
			{
				FString Id;
				const TSharedPtr<FJsonObject> R = AsObj(V);
				if (IsKitSpotRow(R, Rec, Id)) Rows.Add(Id, Rec.FindChecked(Id));
				else if (R.IsValid() && R->TryGetStringField(TEXT("SpotID"), Id)) AuthorIds.Add(Id);
			}
		}
		TArray<FString> Diffs;
		TSet<FString> Wanted;
		for (const TPair<FString, FString>& W : WantedSpotLooks(Level, Mod))
		{
			Wanted.Add(W.Key);
			if (AuthorIds.Contains(W.Key)) continue; // the author kept their own row on purpose (asked at Export)
			const FString* Have = Rows.Find(W.Key);
			if (!Have || SpotLookKey(*Have) != SpotLookKey(W.Value)) Diffs.Add(W.Key);
		}
		for (const TPair<FString, FString>& R : Rows)
		{
			if (!Wanted.Contains(R.Key)) Diffs.Add(R.Key);
		}
		if (Diffs.Num() > 0)
		{
			Diffs.Sort();
			if (Diffs.Num() > 8) { Diffs.SetNum(8); Diffs.Add(TEXT("...")); }
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-LOOK-STALE"), FString::Printf(TEXT("SpotLooks.json does not match the spot markers (%s). Run Export Marker Data to JSON again before packaging."), *FString::Join(Diffs, TEXT(", "))));
		}
	}

	/** The base game's trading areas (DT_TradingArea row names, read from the game's table 12/9). */
	const TArray<FString>& BaseTradingAreas()
	{
		static const TArray<FString> Areas = {
			TEXT("ウリア王領地域"),
			TEXT("セヒ辺境大公領地域"),
			TEXT("ペリセテル平原地域"),
			TEXT("メギナ廃城地域"),
			TEXT("ルシュ中核州地域"),
			TEXT("ワルサザード山脈地域"),
			TEXT("南ルシュ地域"),
		};
		return Areas;
	}

	void ReadRowNames(const FString& Path, TArray<FString>& Out)
	{
		FString Text;
		TArray<TSharedPtr<FJsonValue>> Rows;
		if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Rows)) return;
		for (const TSharedPtr<FJsonValue>& V : Rows)
		{
			const TSharedPtr<FJsonObject> R = AsObj(V);
			FString Name;
			if (R.IsValid() && R->TryGetStringField(TEXT("RowName"), Name) && !Name.IsEmpty()) Out.AddUnique(Name);
		}
	}

	/**
	 * Decision 57A (warnings only): what the base game's sandbox start needs from a continent (Integration/world_hide_20261209/
	 * sandbox_loop_section.md). A country's capital is a town of its trading area; owners then spread along the connections
	 * (FnGetNextCityFromOrigin: towns and castles directly, a village through the town whose BelongingVillages has it), and the
	 * world is made only when at most IndependentRate (10%) of the spots stay without an owner.
	 */
	void CheckSandbox(ULevel* Level, const FString& Mod, const FString& SpotJsonPath, TArray<FHistoryMarkerIssue>& Out)
	{
		if (Mod.IsEmpty() || SpotJsonPath.IsEmpty() || !FPaths::FileExists(SpotJsonPath)) return;
		struct FRow { FString Type, Area; TArray<FString> Villages; };
		TMap<FString, FRow> Rows;
		{
			FString Text;
			TArray<TSharedPtr<FJsonValue>> Arr;
			if (!FFileHelper::LoadFileToString(Text, *SpotJsonPath) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Arr)) return;
			for (const TSharedPtr<FJsonValue>& V : Arr)
			{
				const TSharedPtr<FJsonObject> R = AsObj(V);
				FString Name;
				if (!R.IsValid() || !R->TryGetStringField(TEXT("RowName"), Name)) continue;
				FRow& Row = Rows.Add(Name);
				R->TryGetStringField(TEXT("SpotType"), Row.Type);
				R->TryGetStringField(TEXT("TradingAreaName"), Row.Area);
				const TArray<TSharedPtr<FJsonValue>>* B = nullptr;
				if (R->TryGetArrayField(TEXT("BelongingVillages"), B))
				{
					for (const TSharedPtr<FJsonValue>& BV : *B) { FString S; if (BV.IsValid() && BV->TryGetString(S)) Row.Villages.Add(S); }
				}
			}
		}
		const TArray<AHistorySpotMarker*> Spots = SpotMarkersOf(Level);
		auto TypeOf = [&](const AHistorySpotMarker* M) -> EHistorySpotType
		{
			if (M->SpotType != EHistorySpotType::NotSet) return M->SpotType;
			const FRow* R = Rows.Find(M->SpotID.ToString());
			const FString T = R ? R->Type : FString();
			if (T.EndsWith(TEXT("City"))) return EHistorySpotType::City;
			if (T.EndsWith(TEXT("Fort"))) return EHistorySpotType::Fort;
			if (T.EndsWith(TEXT("Village"))) return EHistorySpotType::Village;
			return EHistorySpotType::NotSet;
		};

		// A. Every trading area the sandbox can pick needs a town.
		const FString JsonDir = FPaths::GetPath(SpotJsonPath);
		TArray<FString> Areas;
		if (FPaths::FileExists(JsonDir / TEXT("DT_TradingArea_fullReplace.json"))) ReadRowNames(JsonDir / TEXT("DT_TradingArea_fullReplace.json"), Areas);
		else Areas = BaseTradingAreas();
		if (FPaths::FileExists(JsonDir / TEXT("DT_TradingArea.json"))) ReadRowNames(JsonDir / TEXT("DT_TradingArea.json"), Areas);
		TSet<FString> TownAreas;
		for (const AHistorySpotMarker* M : Spots)
		{
			const FRow* R = Rows.Find(M->SpotID.ToString());
			if (R && TypeOf(M) == EHistorySpotType::City) TownAreas.Add(R->Area.TrimStartAndEnd());
		}
		// 12/16: an area the table does not have comes first: it is the real cause when the MOD forgot its DT_TradingArea, and
		// when the table is in another MOD (an extension of it) the areas without a town below are not the ones the game uses.
		TArray<FString> Unknown;
		for (const AHistorySpotMarker* M : Spots)
		{
			const FRow* R = Rows.Find(M->SpotID.ToString());
			const FString A = R ? R->Area.TrimStartAndEnd() : FString();
			if (!A.IsEmpty() && !Areas.Contains(A)) Unknown.AddUnique(A);
		}
		Unknown.Sort();
		if (Unknown.Num() > 0)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SANDBOX-AREA"), FString::Printf(TEXT("DT_TradingArea of this MOD does not have these trading areas of its spots: %s. Add them in DT_TradingArea_fullReplace.json. If another MOD that is used together with this one has the table, this is fine."), *FString::Join(Unknown, TEXT(", "))));
		}
		TArray<FString> NoTown;
		bool bAnyTown = false;
		for (const FString& A : Areas)
		{
			if (TownAreas.Contains(A)) bAnyTown = true; else NoTown.Add(A);
		}
		if (NoTown.Num() > 0 && (bAnyTown || Unknown.Num() == 0))
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SANDBOX-AREA"), FString::Printf(TEXT("These trading areas have no town: %s. In a sandbox game, a country that gets one of them will have no capital."), *FString::Join(NoTown, TEXT(", "))));
		}

		// B. Spots the owners can reach from the towns (capitals), the way the sandbox spreads them.
		TMap<FString, const AHistorySpotMarker*> ById;
		for (const AHistorySpotMarker* M : Spots) if (!M->SpotID.IsNone()) ById.Add(M->SpotID.ToString(), M);
		if (ById.Num() == 0) return;
		TSet<FString> Owned;
		TArray<FString> Queue;
		auto Own = [&](const FString& Id) { if (ById.Contains(Id) && !Owned.Contains(Id)) { Owned.Add(Id); Queue.Add(Id); } };
		// 12/9 (owner): BelongingVillages is optional and not used here. Every spot, villages too, must be reachable from a town
		// or castle through the connections (the game's loop stops when a round adds no owner, 57A).
		for (const TPair<FString, const AHistorySpotMarker*>& P : ById)
		{
			const EHistorySpotType Ty = TypeOf(P.Value);
			if (Ty == EHistorySpotType::City || Ty == EHistorySpotType::Fort) Own(P.Key);
		}
		while (Queue.Num() > 0)
		{
			const FString Id = Queue.Pop(EAllowShrinking::No);
			for (const AHistorySpotMarker* N : ById[Id]->ConnectedSpots)
			{
				if (IsValid(N) && !N->SpotID.IsNone()) Own(N->SpotID.ToString());
			}
		}
		const int32 Total = ById.Num(), Lost = Total - Owned.Num();
		if (Lost * 100 > Total * 10)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SANDBOX-REACH"), FString::Printf(TEXT("%d of %d spots (%d%%) cannot be reached from any town or castle through the connections. In a sandbox game, more than 10%% unowned spots can stop the world from being made. Connect them to a town or castle (directly or through other spots)."), Lost, Total, FMath::RoundToInt(Lost * 100.f / Total)));
		}

		// C. 12/9 (owner): villages and BelongingVillages (a recommendation only; BelongingVillages is optional).
		TMap<FString, TArray<FString>> OwnersOfVillage;
		for (const TPair<FString, FRow>& R : Rows)
		{
			const bool bTownOrCastle = R.Value.Type.EndsWith(TEXT("City")) || R.Value.Type.EndsWith(TEXT("Fort"));
			if (!bTownOrCastle) continue;
			for (const FString& V : R.Value.Villages) OwnersOfVillage.FindOrAdd(V.TrimStartAndEnd()).AddUnique(R.Key);
		}
		auto Linked = [&ById](const FString& A, const FString& B)
		{
			const AHistorySpotMarker* const* MA = ById.Find(A);
			const AHistorySpotMarker* const* MB = ById.Find(B);
			if (!MA || !MB) return false;
			return (*MA)->ConnectedSpots.ContainsByPredicate([&B](const AHistorySpotMarker* N) { return IsValid(N) && N->SpotID.ToString() == B; })
				|| (*MB)->ConnectedSpots.ContainsByPredicate([&A](const AHistorySpotMarker* N) { return IsValid(N) && N->SpotID.ToString() == A; });
		};
		TArray<FString> NoOwner, FarOwner;
		for (const TPair<FString, const AHistorySpotMarker*>& P : ById)
		{
			if (TypeOf(P.Value) != EHistorySpotType::Village) continue;
			const TArray<FString>* Owners = OwnersOfVillage.Find(P.Key);
			if (!Owners || Owners->Num() == 0) { NoOwner.Add(P.Key); continue; }
			if (!Owners->ContainsByPredicate([&](const FString& O) { return Linked(P.Key, O); }))
			{
				FarOwner.Add(FString::Printf(TEXT("%s (%s)"), *P.Key, *FString::Join(*Owners, TEXT(", "))));
			}
		}
		auto ListOf = [](TArray<FString> Names)
		{
			Names.Sort();
			const int32 Shown = FMath::Min(Names.Num(), 10);
			FString S = FString::Join(TArrayView<const FString>(Names.GetData(), Shown), TEXT(", "));
			if (Names.Num() > Shown) S += FString::Printf(TEXT(", ... +%d"), Names.Num() - Shown);
			return S;
		};
		if (NoOwner.Num() > 0)
		{
			Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-VILLAGE-NO-CITY"), FString::Printf(TEXT("%d villages are not in the BelongingVillages of any town or castle (%s). BelongingVillages shows how spots relate: a village supplies food to towns and castles, and the supply stops when either of them is occupied by a country at war. Putting every village in the BelongingVillages of a neighbouring town or castle is recommended. A village left out starts independent when a sandbox game is started with \"New World\"."),
				NoOwner.Num(), *ListOf(NoOwner)));
		}
		if (FarOwner.Num() > 0)
		{
			Add(Out, EHistoryIssueSeverity::Info, TEXT("WD-VILLAGE-FAR-CITY"), FString::Printf(TEXT("%d villages are in the BelongingVillages of a town or castle they are not connected to (%s)."), FarOwner.Num(), *ListOf(FarOwner)));
		}
	}

	/** User decision 12/9: meshes with collision that affects the navmesh standing in a spot's box (the base game keeps spot buildings out of the navmesh). */
	void CheckSpotMeshNav(ULevel* Level, TArray<FHistoryMarkerIssue>& Out)
	{
		const TArray<AHistorySpotMarker*> Spots = SpotMarkersOf(Level);
		if (Spots.Num() == 0) return;
		struct FMeshBox { const AActor* Actor; FBox Box; };
		TArray<FMeshBox> Meshes;
		for (AActor* A : Level->Actors)
		{
			if (!IsValid(A) || A->HasAnyFlags(RF_Transient) || A->IsA<AHistoryModMarker>() || A->IsA<ALandscapeProxy>()) continue;
			TInlineComponentArray<UStaticMeshComponent*> Comps(A);
			for (const UStaticMeshComponent* C : Comps)
			{
				if (C->IsEditorOnly() || C->HasAnyFlags(RF_Transient) || C->GetCollisionEnabled() == ECollisionEnabled::NoCollision || !C->CanEverAffectNavigation()) continue;
				Meshes.Add({ A, C->Bounds.GetBox() });
			}
		}
		for (const AHistorySpotMarker* M : Spots)
		{
			const FHistorySpotBox& O = M->GetLayout().Outer;
			const FTransform T = M->GetLayoutTransform();
			const double OuterDiag = FVector2D(O.HalfExtent.X, O.HalfExtent.Y).Size() * 2.0;
			TArray<FString> Names;
			for (const FMeshBox& MB : Meshes)
			{
				// Ground under the spot is wider than the spot: only meshes up to 4 times the box, rising 1 m above the marker.
				if (FVector2D(MB.Box.GetSize().X, MB.Box.GetSize().Y).Size() > OuterDiag * 4.0) continue;
				if (MB.Box.Max.Z < M->GetActorLocation().Z + 100.0) continue;
				FBox Local(ForceInit);
				for (int32 c = 0; c < 4; ++c)
				{
					Local += T.InverseTransformPositionNoScale(FVector((c & 1) ? MB.Box.Max.X : MB.Box.Min.X, (c & 2) ? MB.Box.Max.Y : MB.Box.Min.Y, M->GetActorLocation().Z));
				}
				const bool bOverlap = Local.Max.X >= O.Center.X - O.HalfExtent.X && Local.Min.X <= O.Center.X + O.HalfExtent.X
					&& Local.Max.Y >= O.Center.Y - O.HalfExtent.Y && Local.Min.Y <= O.Center.Y + O.HalfExtent.Y;
				if (bOverlap) Names.AddUnique(MB.Actor->GetActorLabel());
			}
			if (Names.Num() > 0)
			{
				if (Names.Num() > 5) { Names.SetNum(5); Names.Add(TEXT("...")); }
				Add(Out, EHistoryIssueSeverity::Warning, TEXT("WD-SPOT-MESH-NAV"), FString::Printf(TEXT("Spot \"%s\": %s stand in the spot's box with collision that affects the navmesh. Do not place spot buildings in the level: pick them as the marker's Look (.glb). Placed meshes cut holes into the navmesh and armies move differently from the base game (the marker cuts the spot's holes itself)."), *M->SpotID.ToString(), *FString::Join(Names, TEXT(", "))), M);
			}
		}
	}
}

bool FHistoryModKitTools::ExportSpotLooks(ULevel* Level, const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	using namespace HistoryKit;
	if (!Level || ModName.IsEmpty()) return false;
	const FString Files = GetModFilesDir(ModName);
	const FString Path = Files / TEXT("SpotLooks.json"), RecPath = Files / TEXT(".kit_spotlooks.json");
	const TArray<TPair<FString, FString>> Want = WantedSpotLooks(Level, ModName);
	TMap<FString, FString> Rec = ReadKitSpotLooksRecord(Files);
	const bool bHadFile = FPaths::FileExists(Path);
	if (!bHadFile && Want.Num() == 0)
	{
		if (Rec.Num() > 0) IFileManager::Get().Delete(*RecPath);
		return true; // nothing picked, nothing written
	}
	TSharedPtr<FJsonObject> Root;
	FString Err;
	if (bHadFile && !LoadJsonObject(Path, Root, Err))
	{
		Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-SPOTLOOKS-JSON"), FString::Printf(TEXT("SpotLooks.json cannot be read as JSON, so the markers' Look was not written into it. Fix the file (or delete it) and export again. (%s)"), *Err));
		return false;
	}
	if (!Root.IsValid()) Root = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> OldRows;
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	if (Root->TryGetArrayField(TEXT("Spots"), Arr)) OldRows = *Arr;

	TMap<FString, FString> WantMap;
	for (const TPair<FString, FString>& W : Want) WantMap.Add(W.Key, W.Value);
	// Rows the author wrote for spots whose marker has a LookGlb too: ask once.
	TArray<FString> Conflicts;
	for (const TSharedPtr<FJsonValue>& V : OldRows)
	{
		FString Id;
		const TSharedPtr<FJsonObject> R = AsObj(V);
		if (!IsKitSpotRow(R, Rec, Id) && R.IsValid() && R->TryGetStringField(TEXT("SpotID"), Id) && WantMap.Contains(Id)) Conflicts.AddUnique(Id);
	}
	const bool bOverwrite = Conflicts.Num() > 0 && AskSpotLooksOverwrite && AskSpotLooksOverwrite(Conflicts);

	TArray<TSharedPtr<FJsonValue>> NewRows;
	TMap<FString, FString> NewRec;
	int32 Added = 0, Updated = 0, Removed = 0, Same = 0;
	for (const TSharedPtr<FJsonValue>& V : OldRows)
	{
		FString Id;
		const TSharedPtr<FJsonObject> R = AsObj(V);
		const bool bKit = IsKitSpotRow(R, Rec, Id);
		if (!bKit && !(R.IsValid() && R->TryGetStringField(TEXT("SpotID"), Id))) { NewRows.Add(V); continue; } // SpotType rows and anything else: the author's
		const FString* W = WantMap.Find(Id);
		if (bKit && !W) { ++Removed; continue; } // LookGlb cleared: the kit's row goes
		if (W && !NewRec.Contains(Id) && (bKit || bOverwrite))
		{
			const bool bSame = bKit && SpotLookKey(Rec.FindChecked(Id)) == SpotLookKey(*W);
			NewRows.Add(MakeShared<FJsonValueObject>(bSame ? R : MakeKitSpotRow(Id, *W)));
			NewRec.Add(Id, *W);
			bSame ? ++Same : ++Updated;
			continue;
		}
		NewRows.Add(V); // the author's row (kept)
	}
	TArray<FString> Kept;
	for (const TPair<FString, FString>& W : Want)
	{
		if (NewRec.Contains(W.Key)) continue;
		if (Conflicts.Contains(W.Key)) { Kept.Add(W.Key); continue; }
		NewRows.Add(MakeShared<FJsonValueObject>(MakeKitSpotRow(W.Key, W.Value)));
		NewRec.Add(W.Key, W.Value);
		++Added;
	}
	if (Added + Updated + Removed > 0 || !bHadFile)
	{
		Root->SetArrayField(TEXT("Spots"), NewRows);
		FString Text;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
		if (bHadFile) IFileManager::Get().Copy(*(Path + TEXT(".bak")), *Path);
		if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			Add(Out, EHistoryIssueSeverity::Error, TEXT("EX-SPOTLOOKS-WRITE"), FString::Printf(TEXT("Cannot write %s (is it open in another program?)."), *Path));
			return false;
		}
	}
	// The record: which rows of SpotLooks.json the kit wrote (no mark is put into SpotLooks.json itself).
	if (NewRec.Num() == 0)
	{
		IFileManager::Get().Delete(*RecPath);
	}
	else
	{
		TSharedPtr<FJsonObject> S = MakeShared<FJsonObject>();
		NewRec.KeySort(TLess<FString>());
		for (const TPair<FString, FString>& KV : NewRec) S->SetStringField(KV.Key, KV.Value);
		TSharedPtr<FJsonObject> RecObj = MakeShared<FJsonObject>();
		RecObj->SetStringField(TEXT("_"), TEXT("Written by the History MOD Kit: the rows of SpotLooks.json made from the spot markers' Look (.glb). Do not edit."));
		RecObj->SetObjectField(TEXT("Spots"), S);
		FString Text;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(RecObj.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Text, *RecPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	Add(Out, EHistoryIssueSeverity::Info, TEXT("EX-SPOTLOOKS"), FString::Printf(TEXT("SpotLooks.json: %d spot rows from the markers' Look (.glb) (%d new, %d updated, %d removed). Rows you wrote are kept."), NewRec.Num(), Added, Updated, Removed));
	if (Kept.Num() > 0)
	{
		Add(Out, EHistoryIssueSeverity::Warning, TEXT("EX-SPOTLOOKS-KEPT"), FString::Printf(TEXT("These spots kept the rows you wrote in SpotLooks.json instead of the marker's Look: %s."), *FString::Join(Kept, TEXT(", "))));
	}
	return true;
}
