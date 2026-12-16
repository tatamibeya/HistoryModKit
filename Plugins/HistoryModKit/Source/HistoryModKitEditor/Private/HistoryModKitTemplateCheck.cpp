// Addendum 38 (12/16): is a battlefield level still the kit's unedited template? And: Battlefield.json rows of deleted levels.
// A MOD's battlefield takes the place of the game's battlefields of its kind, so one left in the MOD by accident is worth a
// warning (it is still registered and playable: the MOD guide has authors try the template as it is first).
//
// How: a level is written out as text lines (its actors, and every editable value that differs from the class defaults) and
// compared with the lines of every template version the kit has published, kept in
// Plugins/HistoryModKit/Config/Templates/<version>/<template>.txt. When a template is changed, run
// Scripts/write_template_descriptions.py with a NEW version name and keep the old folders: copies of the old template are then
// still known. Not a file hash: saving alone changes the file. Not compared: navmesh data, GUIDs, World Settings, the level
// blueprint, the kit's working sky / sun (not saved), and the contents of the MOD's own copy of the ground material.
#include "HistoryModKitTools.h"
#include "HistoryModMarker.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/BrushComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Brush.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Model.h"
#include "NavigationData.h"
#include "UObject/UnrealType.h"

namespace HistoryKit
{
	// HistoryModKitTools.cpp
	bool LoadJsonObject(const FString& Path, TSharedPtr<FJsonObject>& OutObj, FString& OutError);
	FString ToJsonString(const TSharedRef<FJsonObject>& Obj);
	bool SaveText(const FString& Path, const FString& Text, bool bUtf16);
}

namespace HistoryKitTemplate
{
	const TCHAR* TemplateNames[] = { TEXT("BF_Template_Field"), TEXT("BF_Template_Spot"), TEXT("BF_Template_Village") }; // by EHistoryBattlefieldType
	constexpr double Tolerance = 0.01; // cm, degrees, scale: a navmesh bake or a save can move a value by a rounding error

	FString Root()
	{
		const TSharedPtr<IPlugin> Kit = IPluginManager::Get().FindPlugin(TEXT("HistoryModKit"));
		return Kit.IsValid() ? Kit->GetBaseDir() / TEXT("Config/Templates") : FString();
	}

	bool IsSkipped(const FProperty* P, bool bMarker)
	{
		if (P->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient | CPF_NonPIEDuplicateTransient | CPF_Deprecated | CPF_SkipSerialization)) return true;
		if (P->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference)) return true; // components are written on their own
		if (const FStructProperty* S = CastField<FStructProperty>(P)) { if (S->Struct == TBaseStructure<FGuid>::Get()) return true; }
		// The markers' own values are all compared (some are not editable: the side, the pivot rule).
		return !P->HasAnyPropertyFlags(CPF_Edit) && !(bMarker && P->GetOwnerClass()->IsChildOf(AHistoryModMarker::StaticClass()));
	}

	/** Every compared value of Obj that differs from its defaults. */
	void AddValues(const UObject* Obj, const FString& Key, bool bMarker, TFunctionRef<FString(FString)> Normalize, TArray<FString>& Out)
	{
		const UObject* Def = Obj->GetArchetype();
		for (TFieldIterator<FProperty> It(Obj->GetClass()); It; ++It)
		{
			const FProperty* P = *It;
			if (IsSkipped(P, bMarker)) continue;
			for (int32 i = 0; i < P->ArrayDim; ++i)
			{
				if (Def && Def->IsA(P->GetOwnerClass()) && P->Identical_InContainer(Obj, Def, i)) continue;
				FString V;
				P->ExportTextItem_Direct(V, P->ContainerPtrToValuePtr<void>(Obj, i), nullptr, const_cast<UObject*>(Obj), PPF_None);
				V.ReplaceInline(TEXT("\r"), TEXT(" "));
				V.ReplaceInline(TEXT("\n"), TEXT(" "));
				Out.Add(FString::Printf(TEXT("%s.%s[%d]=%s"), *Key, *P->GetName(), i, *Normalize(V)));
			}
		}
	}

	/** Equal text, with numbers equal within Tolerance. */
	bool SameLine(const FString& A, const FString& B)
	{
		const TCHAR* X = *A;
		const TCHAR* Y = *B;
		auto IsNum = [](const TCHAR* C) { return FChar::IsDigit(*C) || (*C == TEXT('-') && FChar::IsDigit(C[1])); };
		while (*X && *Y)
		{
			if (IsNum(X) && IsNum(Y))
			{
				TCHAR* EX = nullptr;
				TCHAR* EY = nullptr;
				const double NX = wcstod(X, &EX);
				const double NY = wcstod(Y, &EY);
				if (EX == X || EY == Y || !(FMath::Abs(NX - NY) <= Tolerance)) return false;
				X = EX;
				Y = EY;
				continue;
			}
			if (*X != *Y) return false;
			++X;
			++Y;
		}
		return *X == *Y;
	}

	/** Empty when the lines are the same, else the first difference. */
	FString Compare(const TArray<FString>& Level, const TArray<FString>& Template)
	{
		const int32 N = FMath::Min(Level.Num(), Template.Num());
		for (int32 i = 0; i < N; ++i)
		{
			if (!SameLine(Level[i], Template[i])) return FString::Printf(TEXT("level: %s / template: %s"), *Level[i].Left(300), *Template[i].Left(300));
		}
		if (Level.Num() == Template.Num()) return FString();
		return Level.Num() > N ? FString::Printf(TEXT("only in the level: %s"), *Level[N].Left(300)) : FString::Printf(TEXT("only in the template: %s"), *Template[N].Left(300));
	}
}

TArray<FString> FHistoryModKitTools::DescribeLevelForTemplateCheck(const ULevel* Level)
{
	TArray<FString> Out;
	if (!Level || !Level->GetOuter()) return Out;
	const FString LevelPath = Level->GetOuter()->GetPathName(); // /<MOD>/Maps/X.X
	const FString Mod = GetModNameOfPackage(Level->GetOutermost()->GetName());
	const FString ModMaterials = FString::Printf(TEXT("/%s/Materials/"), *Mod);
	auto Normalize = [&](FString V)
	{
		V.ReplaceInline(*LevelPath, TEXT("<LEVEL>"));
		if (!Mod.IsEmpty()) V.ReplaceInline(*ModMaterials, TEXT("/HistoryModKit/Materials/")); // the copy the kit makes with the level
		return V;
	};
	for (const AActor* A : Level->Actors)
	{
		if (!IsValid(A) || A->HasAnyFlags(RF_Transient) || A->IsA<ANavigationData>() || A->IsA<AWorldSettings>() || A->IsA<ALevelScriptActor>()) continue;
		if (A->GetClass() == ABrush::StaticClass()) continue; // the editor's builder brush
		const FString Key = A->GetName();
		const bool bMarker = A->IsA<AHistoryModMarker>();
		const AActor* Parent = A->GetAttachParentActor();
		Out.Add(FString::Printf(TEXT("%s class=%s label=%s parent=%s"), *Key, *A->GetClass()->GetPathName(), *A->GetActorLabel(false), Parent ? *Parent->GetName() : TEXT("")));
		HistoryKitTemplate::AddValues(A, Key, bMarker, Normalize, Out);
		if (const ABrush* Brush = Cast<ABrush>(A))
		{
			const UBrushComponent* BC = Brush->GetBrushComponent();
			if (BC && BC->Brush) Out.Add(FString::Printf(TEXT("%s brush=%s"), *Key, *BC->Brush->Bounds.BoxExtent.ToString()));
		}
		TArray<UActorComponent*> Components;
		A->GetComponents(Components);
		for (const UActorComponent* C : Components)
		{
			if (!IsValid(C) || C->HasAnyFlags(RF_Transient)) continue;
			// Markers: only where they stand (their boxes, arrows and labels are drawn from the values above).
			if (bMarker ? C != A->GetRootComponent() : (C->IsEditorOnly() || C->IsVisualizationComponent())) continue;
			const FString CKey = Key + TEXT(":") + C->GetName();
			Out.Add(FString::Printf(TEXT("%s class=%s"), *CKey, *C->GetClass()->GetPathName()));
			HistoryKitTemplate::AddValues(C, CKey, false, Normalize, Out);
		}
	}
	Out.Sort();
	return Out;
}

bool FHistoryModKitTools::IsUneditedTemplate(const ULevel* Level, FString* OutDifference)
{
	const AHistoryBattleBoundsMarker* B = FindBattleBounds(Level);
	if (!B || (int32)B->BattlefieldType >= UE_ARRAY_COUNT(HistoryKitTemplate::TemplateNames))
	{
		if (OutDifference) *OutDifference = TEXT("not a battlefield level");
		return false;
	}
	const FString Root = HistoryKitTemplate::Root();
	TArray<FString> Versions;
	IFileManager::Get().FindFiles(Versions, *(Root / TEXT("*")), false, true);
	Versions.Sort([](const FString& X, const FString& Y) { return X > Y; }); // the newest first
	const TArray<FString> Lines = DescribeLevelForTemplateCheck(Level);
	FString First;
	for (const FString& V : Versions)
	{
		TArray<FString> Template;
		if (!FFileHelper::LoadFileToStringArray(Template, *(Root / V / HistoryKitTemplate::TemplateNames[(int32)B->BattlefieldType] + TEXT(".txt")))) continue;
		Template.RemoveAll([](const FString& L) { return L.IsEmpty(); });
		const FString Diff = HistoryKitTemplate::Compare(Lines, Template);
		if (Diff.IsEmpty())
		{
			if (OutDifference) OutDifference->Reset();
			return true;
		}
		if (First.IsEmpty()) First = FString::Printf(TEXT("%s: %s"), *V, *Diff);
	}
	if (OutDifference) *OutDifference = First.IsEmpty() ? TEXT("no template description in Config/Templates") : First;
	return false;
}

bool FHistoryModKitTools::WriteTemplateDescription(const ULevel* Level, const FString& Version, FString& OutFile)
{
	const AHistoryBattleBoundsMarker* B = FindBattleBounds(Level);
	if (!B || Version.IsEmpty()) return false;
	OutFile = HistoryKitTemplate::Root() / Version / HistoryKitTemplate::TemplateNames[(int32)B->BattlefieldType] + TEXT(".txt");
	if (FPaths::FileExists(OutFile)) return false; // a published version is never rewritten
	return FFileHelper::SaveStringToFile(FString::Join(DescribeLevelForTemplateCheck(Level), TEXT("\n")) + TEXT("\n"), *OutFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void FHistoryModKitTools::WarnUneditedTemplate(const ULevel* Level, TArray<FHistoryMarkerIssue>& Out)
{
	if (!Level || !IsUneditedTemplate(Level)) return;
	const FString Name = FPackageName::GetShortName(Level->GetOutermost()->GetName());
	FString Msg; // one full sentence per kind: each has its own row in check_messages.tsv
	switch (FindBattleBounds(Level)->BattlefieldType)
	{
	case EHistoryBattlefieldType::Field:
		Msg = FString::Printf(TEXT("%s is still the unedited template. In the game it takes the place of the game's field battlefields. If you do not need it, open another level, then delete this one in the Content Browser."), *Name);
		break;
	case EHistoryBattlefieldType::Spot:
		Msg = FString::Printf(TEXT("%s is still the unedited template. In the game it takes the place of the game's town / castle battlefields. If you do not need it, open another level, then delete this one in the Content Browser."), *Name);
		break;
	default:
		Msg = FString::Printf(TEXT("%s is still the unedited template. In the game it takes the place of the game's village battlefields. If you do not need it, open another level, then delete this one in the Content Browser."), *Name);
		break;
	}
	Out.Emplace(EHistoryIssueSeverity::Warning, TEXT("BF-TEMPLATE"), Msg, nullptr);
}

void FHistoryModKitTools::WarnUneditedTemplates(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	constexpr int64 MaxBytes = 8 * 1024 * 1024; // a template copy is about 0.1 MB: a bigger file has been worked on (and is slow to load)
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	const FString Root = TEXT("/") + ModName;
	AR.ScanPathsSynchronous({ Root }, true);
	TArray<FAssetData> Assets;
	AR.GetAssetsByPath(FName(*Root), Assets, true);
	Assets.Sort([](const FAssetData& X, const FAssetData& Y) { return X.PackageName.LexicalLess(Y.PackageName); });
	for (const FAssetData& A : Assets)
	{
		if (A.AssetClassPath != UWorld::StaticClass()->GetClassPathName()) continue;
		const FString Package = A.PackageName.ToString();
		UWorld* World = FindObject<UWorld>(nullptr, *A.GetObjectPathString());
		if (!World)
		{
			FString File;
			if (!FPackageName::DoesPackageExist(Package, &File) || IFileManager::Get().FileSize(*File) > MaxBytes) continue;
			World = LoadObject<UWorld>(nullptr, *A.GetObjectPathString());
		}
		if (World) WarnUneditedTemplate(World->PersistentLevel, Out);
	}
}

void FHistoryModKitTools::RemoveDeletedBattlefieldRows(const FString& ModName, TArray<FHistoryMarkerIssue>& Out)
{
	const FString Path = GetModFilesDir(ModName) / TEXT("Battlefield.json");
	TSharedPtr<FJsonObject> Obj;
	FString Err;
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!FPaths::FileExists(Path) || !HistoryKit::LoadJsonObject(Path, Obj, Err) || !Obj->TryGetArrayField(TEXT("Battlefields"), List)) return;
	IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
	AR.ScanPathsSynchronous({ TEXT("/") + ModName }, true);
	TArray<TSharedPtr<FJsonValue>> Kept;
	TArray<FString> Removed;
	for (const TSharedPtr<FJsonValue>& V : *List)
	{
		const TSharedPtr<FJsonObject>* E = nullptr;
		FString Level, Id;
		bool bRemove = false;
		if (V.IsValid() && V->TryGetObject(E) && (*E)->TryGetStringField(TEXT("Level"), Level) && (*E)->TryGetStringField(TEXT("ID"), Id))
		{
			// Only a row exactly as the kit writes it (ID = the level's name, Weight 1 or none, nothing else): a row the author
			// changed stays, and BF-JSON-STALE tells them about it.
			bRemove = FPackageName::IsValidLongPackageName(Level) && GetModNameOfPackage(Level) == ModName && Id == FPackageName::GetShortName(Level)
				&& !AR.GetAssetPackageDataCopy(FName(*Level)).IsSet() && !FPackageName::DoesPackageExist(Level);
			for (const auto& F : (*E)->Values)
			{
				const FString Field(F.Key);
				if (Field == TEXT("ID") || Field == TEXT("Type") || Field == TEXT("Level")) continue;
				double W = 0.0;
				if (Field != TEXT("Weight") || !F.Value.IsValid() || !F.Value->TryGetNumber(W) || W != 1.0) bRemove = false;
			}
		}
		if (bRemove) Removed.Add(Level);
		else Kept.Add(V);
	}
	if (!Removed.Num()) return;
	Obj->SetArrayField(TEXT("Battlefields"), Kept);
	if (!HistoryKit::SaveText(Path, HistoryKit::ToJsonString(Obj.ToSharedRef()), false))
	{
		Out.Emplace(EHistoryIssueSeverity::Error, TEXT("EX-WRITE"), FString::Printf(TEXT("Cannot write: %s"), *Path), nullptr);
		return;
	}
	for (const FString& L : Removed)
	{
		Out.Emplace(EHistoryIssueSeverity::Info, TEXT("EX-BATTLEFIELD-REMOVED"), FString::Printf(TEXT("Removed from Battlefield.json: %s (the level was deleted or renamed)"), *L), nullptr);
	}
}
