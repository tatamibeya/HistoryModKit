// See HistoryModKitCommandlet.h for the command line.
#include "HistoryModKitCommandlet.h"
#include "HistoryModKitTools.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryState.h"

UHistoryModKitCommandlet::UHistoryModKitCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UHistoryModKitCommandlet::Main(const FString& Params)
{
	FString Mod;
	if (!FParse::Value(*Params, TEXT("Mod="), Mod) || Mod.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("KITCHECK ERROR CMD -Mod=<Name> is required"));
		return 2;
	}
	// Maintainer diagnostics (addendum 28): -Referencers=/Engine/A+/Engine/B [-CookAR=<DevelopmentAssetRegistry.bin>]
	// prints who refers to each package in the editor's asset registry (the MOD's saved packages, all categories) and, with
	// -CookAR, in the cook's development registry (what the cook recorded as the reason to cook it). Lines start with KITREF.
	FString RefList;
	if (FParse::Value(*Params, TEXT("Referencers="), RefList, false))
	{
		IAssetRegistry& AR = FAssetRegistryModule::GetRegistry();
		AR.SearchAllAssets(true);
		FString CookPath;
		FAssetRegistryState Cook;
		const bool bCook = FParse::Value(*Params, TEXT("CookAR="), CookPath) && FAssetRegistryState::LoadFromDisk(*CookPath, FAssetRegistryLoadOptions(), Cook);
		TArray<FString> Pkgs;
		RefList.ParseIntoArray(Pkgs, TEXT("+"));
		for (const FString& P : Pkgs)
		{
			TArray<FAssetDependency> Refs;
			AR.GetReferencers(FAssetIdentifier(FName(*P)), Refs, UE::AssetRegistry::EDependencyCategory::All);
			UE_LOG(LogTemp, Display, TEXT("KITREF editor %s referencers=%d"), *P, Refs.Num());
			for (const FAssetDependency& R : Refs)
			{
				const FString Name = R.AssetId.PackageName.ToString();
				if (Name.StartsWith(TEXT("/") + Mod + TEXT("/")) || Name.StartsWith(TEXT("/Engine/")))
				{
					UE_LOG(LogTemp, Display, TEXT("KITREF editor   %s <- %s (category %d, properties %d)"), *P, *Name, (int32)R.Category, (int32)R.Properties);
				}
			}
			if (bCook)
			{
				TArray<FAssetDependency> CookRefs;
				Cook.GetReferencers(FAssetIdentifier(FName(*P)), CookRefs, UE::AssetRegistry::EDependencyCategory::All);
				UE_LOG(LogTemp, Display, TEXT("KITREF cook %s referencers=%d (%s)"), *P, CookRefs.Num(), *CookPath);
				for (const FAssetDependency& R : CookRefs)
				{
					UE_LOG(LogTemp, Display, TEXT("KITREF cook   %s <- %s (category %d, properties %d)"), *P, *R.AssetId.PackageName.ToString(), (int32)R.Category, (int32)R.Properties);
				}
			}
		}
		return 0;
	}
	const FString OutDir = FHistoryModKitTools::GetModOutputDir(Mod);
	TArray<FHistoryMarkerIssue> Issues;
	if (FParse::Param(*Params, TEXT("CheckAssets")))
	{
		FHistoryModKitTools::CheckModAssets(Mod, Issues);
	}
	if (FParse::Param(*Params, TEXT("Manifest")))
	{
		FString Error;
		if (!FHistoryModKitTools::WriteManifest(OutDir, Mod, Error))
		{
			Issues.Emplace(EHistoryIssueSeverity::Error, TEXT("PK-MANIFEST-WRITE"), Error);
		}
	}
	if (FParse::Param(*Params, TEXT("CheckPackage")))
	{
		FHistoryModKitTools::CheckPackage(OutDir, Issues);
	}
	for (const FHistoryMarkerIssue& I : Issues)
	{
		// UE_LOG expands to a block in 5.7: braces are required before else.
		if (I.Severity == EHistoryIssueSeverity::Error) { UE_LOG(LogTemp, Error, TEXT("KITCHECK %s"), *I.ToString()); }
		else if (I.Severity == EHistoryIssueSeverity::Warning) { UE_LOG(LogTemp, Warning, TEXT("KITCHECK %s"), *I.ToString()); }
		else { UE_LOG(LogTemp, Display, TEXT("KITCHECK %s"), *I.ToString()); }
	}
	const int32 Errors = FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Error);
	UE_LOG(LogTemp, Display, TEXT("KITCHECK SUMMARY %s errors=%d warnings=%d"), *Mod, Errors, FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Warning));
	return Errors > 0 ? 1 : 0;
}
