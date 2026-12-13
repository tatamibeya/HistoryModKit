// Kit dialogs exposed to the kit's own tooling (screenshots for the build report).
#pragma once

#include "CoreMinimal.h"

class SWidget;

namespace HistoryModKitDialogs
{
	/** Show (not modal) the New MOD (bAskName) / Add to MOD window with Checked content flags and TypedName in the name box. */
	bool OpenContentsDialogForShot(bool bAskName, const FString& ModName, int32 Checked, const FString& TypedName);
	/** Show (not modal) the Package MOD window; ShootContentsDialog saves it. */
	bool OpenPackageDialogForShot(const FString& ModName);
	/** 12/9: run the checks Package MOD runs before closing the editor; show their window (not modal) when there are errors or
	 *  warnings. Returns 2 errors / 1 warnings only / 0 nothing (no window); OutLines: "ERROR|WARN code message" (current language). */
	int32 OpenPackagePrecheckForShot(const FString& ModName, TArray<FString>& OutLines);
	/** Show (not modal) the Check MOD Assets window (empty ModName = the default choice); ShootContentsDialog saves it. */
	bool OpenCheckAssetsDialogForShot(const FString& ModName);
	/** Save a PNG of the window opened by OpenContentsDialogForShot (a few frames later) and close it. */
	bool ShootContentsDialog(const FString& PngPath, FString& OutError);
	/** PNG of a visible widget as Slate draws it (for a level viewport: the scene plus the editor's canvas text). */
	bool ShootWidget(const TSharedRef<SWidget>& Widget, const FString& PngPath, FString& OutError);
	/** Menus Check This Level / Export Marker Data to JSON (results in the Message Log). */
	void RunLevelCheck(bool bExport);
	/** The History MOD Kit menu in a window of its own (screenshots); ShootKitMenu saves it and closes it. */
	bool OpenKitMenuWindow();
	bool ShootKitMenuWindow(const FString& PngPath, FString& OutError);
}
