// UnrealEditor-Cmd History_Game.uproject -run=HistoryModKit -Mod=<Name> [-CheckAssets] [-Manifest] [-CheckPackage]
// Exit code 0 = no errors. Used by Tools/PackageMod.ps1. Level checks need a loaded world and run via Scripts/kit_check_levels.py.
#pragma once

#include "Commandlets/Commandlet.h"
#include "HistoryModKitCommandlet.generated.h"

UCLASS()
class UHistoryModKitCommandlet : public UCommandlet
{
	GENERATED_BODY()
public:
	UHistoryModKitCommandlet();
	virtual int32 Main(const FString& Params) override;
};
