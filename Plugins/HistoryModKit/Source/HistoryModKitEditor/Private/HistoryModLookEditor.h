// Look Template Editor: makes SoldierLookTemplate.json / UnitLookTemplate.json by dropping meshes and materials on a doll (12/7, 🟡45A-47A).
// Opened from History MOD Kit > Look Template Editor... ; a nomad tab, hidden from the Window menu.
#pragma once

#include "CoreMinimal.h"

namespace HistoryModLookEditor
{
	/** StartupModule: register the tab spawner. */
	void Register();
	/** ShutdownModule. */
	void Unregister();
	/** Menu entry: open (or bring to front) the editor tab. */
	void Open();
	/** The MOD chosen at the top of the open editor; empty when the editor is not open. */
	FString SelectedMod();
	/** Kit maintenance (screenshots, HANDOFF self-test): open / close, or one editor action (see SHistoryModLookEditor::ShotCommand). */
	FString ShotCommand(const TArray<FString>& Args);
	/** PNG of the window the editor is in (or of the face picker opened by "facepicker", then closed). Empty on success. */
	FString Shoot(const FString& PngPath, bool bFacePicker);
}
