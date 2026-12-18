// Editor menu "History MOD Kit" in the level editor's main menu bar. Results go to the Message Log ("History MOD Kit").
// Also: a MOD level opened directly gets a transient sky, sun and navmesh for working (HistoryModKitWorkspace, never saved),
// and the spot markers' SpotID is drawn above them with the editor UI font (CJK capable).
#include "HistoryModKitTools.h"
#include "HistoryMarkerNaming.h"
#include "HistoryModKitLibrary.h"
#include "HistoryModKitWorkspace.h"
#include "NavMesh/RecastNavMesh.h"
#include "HistoryModKitDialogs.h"
#include "HistoryModLookEditor.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "UObject/ObjectSaveContext.h"
#include "HistoryModMarker.h"
#include "HistorySpotNav.h"
#include "HistoryMarkerRules.h"
#include "HistoryRoadFromLandscape.h"
#include "HistorySpotLookPreview.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "CanvasItem.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Debug/DebugDrawService.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/Canvas.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Widgets/Layout/SScrollBox.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "MessageLogModule.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "Styling/CoreStyle.h"
#include "ToolMenus.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/AppStyle.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "HistoryModKit"

namespace
{
	const FName LogName(TEXT("HistoryModKit"));

	UWorld* EditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	/** The level the author is working on: the "current level" of the Levels panel. */
	ULevel* WorkLevel()
	{
		UWorld* World = EditorWorld();
		return World ? World->GetCurrentLevel() : nullptr;
	}

	/** The MOD of the open level; empty when the level is not a MOD level. */
	FString LevelModName()
	{
		ULevel* Level = WorkLevel();
		return Level ? FHistoryModKitTools::GetModNameOfPackage(Level->GetOutermost()->GetName()) : FString();
	}

	/** Add to This MOD...: the MOD of the open level, or the only MOD of the kit. */
	FString CurrentModName()
	{
		FString Mod = LevelModName();
		if (Mod.IsEmpty())
		{
			const TArray<FString> Mods = FHistoryModKitTools::ListMods();
			if (Mods.Num() == 1)
			{
				Mod = Mods[0];
			}
		}
		return Mod;
	}

	/**
	 * First choice of the "MOD" box of Package MOD... / Check MOD Assets (addendum 29: MODs without a level, e.g. looks only):
	 * the MOD of the open level, else the MOD chosen in the Look Template Editor, else the first MOD of the kit.
	 */
	FString DefaultModChoice(const TArray<FString>& Mods)
	{
		const FString FromLevel = LevelModName();
		if (Mods.Contains(FromLevel)) return FromLevel;
		const FString FromLooks = HistoryModLookEditor::SelectedMod();
		if (Mods.Contains(FromLooks)) return FromLooks;
		return Mods.Num() > 0 ? Mods[0] : FString();
	}

	/** Shown when the kit has no MOD at all. */
	void SayNoMod()
	{
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("NoModYet", "There is no MOD in this kit yet. Make one with New MOD... first."));
	}

	/** The "MOD" row: a label and a box listing the kit's MODs. Options and Chosen live in the dialog state. */
	TSharedRef<SWidget> MakeModChoiceRow(TArray<TSharedPtr<FString>>* Options, TSharedPtr<FString>* Chosen)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("ModChoice", "MOD"))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SComboBox<TSharedPtr<FString>>)
				.OptionsSource(Options)
				.InitiallySelectedItem(*Chosen)
				.ToolTipText(LOCTEXT("ModChoiceTip", "The MOD to use. A MOD without a level (looks only) can be chosen here too"))
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(Item.IsValid() ? *Item : FString())); })
				.OnSelectionChanged_Lambda([Chosen](TSharedPtr<FString> Item, ESelectInfo::Type) { if (Item.IsValid()) *Chosen = Item; })
				[
					SNew(STextBlock).Text_Lambda([Chosen]() { return FText::FromString(Chosen->IsValid() ? **Chosen : FString()); })
				]
			];
	}

	/** Fills Options with the kit's MODs and picks Initial when given (kit screenshots), else DefaultModChoice. False: no MOD. */
	bool FillModChoices(const FString& Initial, TArray<TSharedPtr<FString>>& Options, TSharedPtr<FString>& Chosen)
	{
		const TArray<FString> Mods = FHistoryModKitTools::ListMods();
		const FString First = Initial.IsEmpty() ? DefaultModChoice(Mods) : Initial;
		Options.Reset();
		Chosen.Reset();
		for (const FString& M : Mods)
		{
			Options.Add(MakeShared<FString>(M));
			if (M == First) Chosen = Options.Last();
		}
		if (!Chosen.IsValid() && !Initial.IsEmpty())
		{
			// Kit screenshots may name a MOD that is not in this kit: show it anyway.
			Options.Add(MakeShared<FString>(Initial));
			Chosen = Options.Last();
		}
		return Chosen.IsValid();
	}

	void Notify(const FString& Text)
	{
		FNotificationInfo Info(FText::FromString(Text));
		Info.ExpireDuration = 6.f;
		Info.bUseLargeFont = false;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	/** Where: text before each finding (same order as Issues), e.g. the level of a finding whose level is not open. */
	void Report(const FString& Title, const TArray<FHistoryMarkerIssue>& Issues, const TArray<FString>& Where = {})
	{
		FMessageLog Log(LogName);
		Log.NewPage(FText::FromString(Title));
		for (int32 Index = 0; Index < Issues.Num(); ++Index)
		{
			const FHistoryMarkerIssue& I = Issues[Index];
			TSharedRef<FTokenizedMessage> Msg = I.Severity == EHistoryIssueSeverity::Error ? Log.Error()
				: I.Severity == EHistoryIssueSeverity::Warning ? Log.Warning() : Log.Info();
			Msg->AddToken(FTextToken::Create(FText::FromString(I.Code + TEXT("  ") + (Where.IsValidIndex(Index) ? Where[Index] : FString()))));
			if (const AActor* A = I.Actor.Get())
			{
				Msg->AddToken(FActorToken::Create(A->GetPathName(), A->GetActorGuid(), FText::FromString(A->GetActorLabel())));
			}
			if (I.Asset.IsValid())
			{
				// Click: select the asset in the Content Browser.
				const FSoftObjectPath Path = I.Asset;
				Msg->AddToken(FActionToken::Create(FText::FromString(Path.GetAssetName()), LOCTEXT("SelectAssetTip", "Select this asset in the Content Browser"),
					FOnActionTokenExecuted::CreateLambda([Path]()
					{
						const FAssetData Data = FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(Path);
						if (GEditor && Data.IsValid())
						{
							GEditor->SyncBrowserToObjects(TArray<FAssetData>{ Data });
						}
					})));
			}
			Msg->AddToken(FTextToken::Create(FText::FromString(FHistoryModKitTools::LocalizeIssueMessage(I.Code, I.Message))));
		}
		const int32 Errors = FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Error);
		const int32 Warnings = FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Warning);
		Log.Info(FText::Format(LOCTEXT("ReportSummary", "{0}: {1} errors, {2} warnings"), FText::FromString(Title), FText::AsNumber(Errors), FText::AsNumber(Warnings)));
		Log.Open(EMessageSeverity::Info, true);
	}

	// --- New MOD / Add to This MOD ---------------------------------------------------------------------------------

	struct FContentChoice
	{
		uint32 Flag;
		FText Label;
		FText Tip;
	};

	TArray<FContentChoice> ContentChoices()
	{
		return {
			{ EHistoryModContent::World, LOCTEXT("CWorld", "Continent"), LOCTEXT("CWorldTip", "Copies the continent template to /<MOD>/Maps/<MOD>_World") },
			{ EHistoryModContent::Field, LOCTEXT("CField", "Battlefield: field"), LOCTEXT("CFieldTip", "Copies the field battlefield template to /<MOD>/Maps/<MOD>_Field") },
			{ EHistoryModContent::CityCastle, LOCTEXT("CTown", "Battlefield: town / castle"), LOCTEXT("CTownTip", "Copies the walled town template to /<MOD>/Maps/<MOD>_CityCastle") },
			{ EHistoryModContent::Village, LOCTEXT("CVillage", "Battlefield: village"), LOCTEXT("CVillageTip", "Copies the village template to /<MOD>/Maps/<MOD>_Village") },
			{ EHistoryModContent::Looks, LOCTEXT("CLooks", "Character / soldier looks"), LOCTEXT("CLooksTip", "Adds the MOD's own copy of the History body skeleton (71 bones, same as HistoryBody_Reference.glb; asset /<MOD>/Mannequin/UE4_Mannequin_Skeleton) to import parts onto") },
		};
	}

	struct FContentsDialogState
	{
		bool bOk = false;
		uint32 Contents = 0;
		TSharedPtr<SEditableTextBox> Box;
		TWeakPtr<SWindow> Window;
	};

	/** The New MOD / Add to MOD window (not shown yet). bAskName: new MOD (name box); else "add to" ModName. */
	TSharedRef<SWindow> MakeContentsWindow(bool bAskName, const FString& ModName, const TSharedRef<FContentsDialogState>& State)
	{
		TSharedRef<SVerticalBox> Checks = SNew(SVerticalBox);
		for (const FContentChoice& C : ContentChoices())
		{
			const uint32 Flag = C.Flag;
			Checks->AddSlot().AutoHeight().Padding(0, 2)
			[
				SNew(SCheckBox)
				.ToolTipText(C.Tip)
				.IsChecked_Lambda([State, Flag]() { return (State->Contents & Flag) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([State, Flag](ECheckBoxState S) { State->Contents = S == ECheckBoxState::Checked ? (State->Contents | Flag) : (State->Contents & ~Flag); })
				[
					SNew(STextBlock).Text(C.Label)
				]
			];
		}
		TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(bAskName ? LOCTEXT("NewModTitle", "New MOD") : FText::Format(LOCTEXT("AddTitle", "Add to MOD {0}"), FText::FromString(ModName)))
			.SizingRule(ESizingRule::Autosized)
			.SupportsMinimize(false).SupportsMaximize(false);
		State->Window = Window;
		TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		if (bAskName)
		{
			Body->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
			[
				SNew(STextBlock).Text(LOCTEXT("NewModHelp", "MOD name (letters, digits and _, e.g. Author_HillField). It cannot be changed later."))
			];
			Body->AddSlot().AutoHeight().Padding(0, 0, 0, 10)
			[
				SAssignNew(State->Box, SEditableTextBox).HintText(LOCTEXT("NewModHint", "Author_ModName"))
			];
		}
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 4)
		[
			SNew(STextBlock).Text(LOCTEXT("ContentsHelp", "What do you want to make? The kit copies only the templates you pick into the MOD (you can add more later with \"Add to This MOD\")."))
			.AutoWrapText(true)
		];
		Body->AddSlot().AutoHeight().Padding(8, 0, 0, 10)[ Checks ];
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 10) // addendum 38
		[
			SNew(STextBlock).Text(LOCTEXT("ContentsBattle", "A battlefield in the MOD takes the place of the game's battlefields of that kind (field, town / castle or village). If you do not need one, open another level, then delete its level in the Content Browser."))
			.AutoWrapText(true)
		];
		auto Close = [State](bool bOk)
		{
			State->bOk = bOk;
			if (TSharedPtr<SWindow> W = State->Window.Pin()) W->RequestDestroyWindow();
			return FReply::Handled();
		};
		Body->AddSlot().AutoHeight().HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton).Text(bAskName ? LOCTEXT("Create", "Create") : LOCTEXT("Add", "Add"))
				.OnClicked_Lambda([Close]() { return Close(true); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("Cancel", "Cancel"))
				.OnClicked_Lambda([Close]() { return Close(false); })
			]
		];
		Window->SetContent(SNew(SBox).Padding(12.f).MinDesiredWidth(460.f).MaxDesiredWidth(560.f)[ Body ]);
		return Window;
	}

	/** Modal dialog. Returns false when cancelled or nothing chosen. */
	bool AskContents(bool bAskName, const FString& ModName, FString& OutName, uint32& OutContents)
	{
		TSharedRef<FContentsDialogState> State = MakeShared<FContentsDialogState>();
		FSlateApplication::Get().AddModalWindow(MakeContentsWindow(bAskName, ModName, State), nullptr);
		OutName = State->Box.IsValid() ? State->Box->GetText().ToString().TrimStartAndEnd() : ModName;
		OutContents = State->Contents;
		return State->bOk && !OutName.IsEmpty() && (bAskName || State->Contents != 0);
	}

	void ShowCreated(const FString& Mod, const TArray<FString>& Created, bool bNewMod)
	{
		FText Text = bNewMod ? FText::Format(LOCTEXT("CreatedMod", "Created MOD \"{0}\".\nAssets go under /{0}/ in the Content Browser; JSON files go in its ModFiles folder ({1})."),
			FText::FromString(Mod), FText::FromString(FHistoryModKitTools::GetModFilesDir(Mod))) : FText::Format(LOCTEXT("AddedToMod", "Added to MOD \"{0}\"."), FText::FromString(Mod));
		if (Created.Num() > 0)
		{
			Text = FText::Format(LOCTEXT("CreatedList", "{0}\n\nAdded:\n  {1}"), Text, FText::FromString(FString::Join(Created, TEXT("\n  "))));
		}
		if (Created.ContainsByPredicate([](const FString& P) { return P.Contains(TEXT("/Maps/")); }))
		{
			Text = FText::Format(LOCTEXT("CreatedLevelHint", "{0}\n\nDouble-click a level in /{1}/Maps/ to work on it. The kit adds a sky, sun and navmesh while you work; they are never saved with your level."), Text, FText::FromString(Mod));
		}
		FMessageDialog::Open(EAppMsgType::Ok, Text);
		// Show the new assets in the Content Browser.
		TArray<FAssetData> Assets;
		for (const FString& P : Created)
		{
			TArray<FAssetData> Found;
			FAssetRegistryModule::GetRegistry().GetAssetsByPackageName(FName(*P), Found);
			Assets.Append(Found);
		}
		if (GEditor && Assets.Num() > 0)
		{
			GEditor->SyncBrowserToObjects(Assets);
		}
	}

	void NewMod()
	{
		FString Name;
		uint32 Contents = 0;
		if (!AskContents(true, FString(), Name, Contents))
		{
			return;
		}
		FString Error;
		TArray<FString> Created;
		if (FHistoryModKitTools::CreateNewMod(Name, Contents, Error, &Created))
		{
			if (!Error.IsEmpty())
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			}
			ShowCreated(Name, Created, true);
		}
		else
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		}
	}

	FHistoryModKitTools::EExistingLevel AskExistingLevel(const FString& Existing, const FString& NumberedName);

	void AddToMod()
	{
		const FString Mod = CurrentModName();
		if (Mod.IsEmpty())
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("OpenLevelFirstAdd", "Open a level of your MOD first (the kit cannot tell which MOD to add to)."));
			return;
		}
		FString Name;
		uint32 Contents = 0;
		if (!AskContents(false, Mod, Name, Contents))
		{
			return;
		}
		FString Error;
		TArray<FString> Created;
		if (!FHistoryModKitTools::AddContentToMod(Mod, Contents, Created, Error, &AskExistingLevel))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		}
		ShowCreated(Mod, Created, false);
	}

	/** 12/10 (owner): the level a template would be copied to already exists: another name / overwrite / cancel (this one). */
	FHistoryModKitTools::EExistingLevel AskExistingLevel(const FString& Existing, const FString& NumberedName)
	{
		using E = FHistoryModKitTools::EExistingLevel;
		const FString Short = FPackageName::GetShortName(Existing);
		const FString Mod = FHistoryModKitTools::GetModNameOfPackage(Existing);
		TSharedRef<E> Choice = MakeShared<E>(E::Skip);
		TSharedRef<SWindow> Window = SNew(SWindow).Title(LOCTEXT("ExistTitle", "A level with the same name exists"))
			.SizingRule(ESizingRule::Autosized).SupportsMinimize(false).SupportsMaximize(false);
		TWeakPtr<SWindow> Weak = Window;
		auto Pick = [Weak, Choice](E C) { *Choice = C; if (TSharedPtr<SWindow> W = Weak.Pin()) W->RequestDestroyWindow(); return FReply::Handled(); };
		Window->SetContent(SNew(SBox).Padding(12.f).MinDesiredWidth(520.f).MaxDesiredWidth(760.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
			[
				SNew(STextBlock).AutoWrapText(true).Text(FText::Format(LOCTEXT("ExistText", "{0} already exists. What do you want to do?"), FText::FromString(Short)))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(FText::Format(LOCTEXT("ExistNote", "Make it with another name: the template is copied as {0}; {1} stays as it is (for more than one battlefield of the same kind).\nOverwrite: {1} is moved to Saved/ReplacedLevels/{2}/ (not deleted) and the template is copied in its place. What you made in that level is no longer in the MOD."), FText::FromString(NumberedName), FText::FromString(Short), FText::FromString(Mod)))
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(FText::Format(LOCTEXT("ExistNumbered", "Make it with another name ({0})"), FText::FromString(NumberedName)))
					.OnClicked_Lambda([Pick]() { return Pick(E::Numbered); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton).Text(LOCTEXT("ExistOverwrite", "Overwrite")).OnClicked_Lambda([Pick]() { return Pick(E::Overwrite); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("ExistCancel", "Cancel")).OnClicked_Lambda([Pick]() { return Pick(E::Skip); })
				]
			]
		]);
		FSlateApplication::Get().AddModalWindow(Window, nullptr);
		if (*Choice == E::Overwrite)
		{
			// Unsaved changes in that level: save them first (they go along to Saved/ReplacedLevels), drop them, or cancel.
			if (UPackage* P = FindPackage(nullptr, *Existing); P && P->IsDirty())
			{
				const EAppReturnType::Type R = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::Format(LOCTEXT("ExistDirty", "{0} has unsaved changes. Save them before the level is moved to Saved/ReplacedLevels/?"), FText::FromString(Short)));
				if (R == EAppReturnType::Cancel) return E::Skip;
				if (R == EAppReturnType::Yes) UEditorLoadingAndSavingUtils::SavePackages({ P }, false);
				else P->SetDirtyFlag(false);
			}
		}
		return *Choice;
	}

	// --- Level tools -------------------------------------------------------------------------------------------------

	// 12/10 (addendum 37 C): while a MOD level is open directly, "Update Navigation Automatically" is off (editing a large
	// level no longer rebuilds the navmesh after every move). The kit rebuilds the working navmesh when the level opens
	// (PrepareWorld) and right before Check This Level / the Package MOD check (below); Bake Navmesh builds on its own.
	// 12/10 fix: with auto update off the navigation system holds a build lock, so the working navmesh that PrepareWorld asks
	// for when the level opens was never built (Check This Level rebuilt it, but the viewport and scripted checks saw none).
	// So the kit keeps auto update on while that first build runs (bKitTempOn) and turns it off when it is done.
	bool bKitNavAutoOff = false;
	bool bKitTempOn = false;
	bool bNavAutoBefore = true; // the author's own setting

	void UpdateNavAutoForMap()
	{
		if (FHistoryModKitWorkspace::bKitSwitchingMaps) return; // the kit's own host maps: the kit sets it as it needs
		const bool bMod = FHistoryModKitWorkspace::IsModLevelWorld(EditorWorld());
		if (bMod && !bKitNavAutoOff)
		{
			const bool bWas = FHistoryModKitWorkspace::SetNavigationAutoUpdate(false);
			if (!bKitTempOn) bNavAutoBefore = bWas;
			bKitTempOn = false;
			bKitNavAutoOff = true;
		}
		else if (!bMod && (bKitNavAutoOff || bKitTempOn))
		{
			FHistoryModKitWorkspace::SetNavigationAutoUpdate(bNavAutoBefore);
			bKitNavAutoOff = false;
			bKitTempOn = false;
		}
	}

	/** A MOD level just opened: auto update on until its working navmesh is built, then off (UpdateNavAutoForMap). */
	void NavAutoOnForFirstBuild()
	{
		if (!bKitTempOn)
		{
			const bool bWas = FHistoryModKitWorkspace::SetNavigationAutoUpdate(true);
			if (!bKitNavAutoOff) bNavAutoBefore = bWas;
			bKitNavAutoOff = false;
			bKitTempOn = true;
		}
		// 12/18: counted from the moment the build has been asked for (PrepareWorld, a few ticks after the level opened), not from
		// the opening: a message box right after the opening (Bake Navmesh) stops the ticks, and auto update was turned off before
		// the build had started, so the navmesh stayed empty. Now: wait until it is asked for, then until it is no longer running.
		TWeakObjectPtr<UWorld> Weak(EditorWorld());
		TSharedRef<double> Asked = MakeShared<double>(0.0);
		TSharedRef<int32> Ticks = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Asked, Ticks](float)
		{
			UWorld* W = Weak.Get();
			if (!W || W != EditorWorld() || !bKitTempOn) return false; // another map opened: its own OnMapOpened decides
			++*Ticks;
			const double Now = FPlatformTime::Seconds();
			if (FHistoryModKitWorkspace::bWorkingNavPending && *Ticks < 1200) return true;
			if (*Asked == 0.0)
			{
				*Asked = Now;
				*Ticks = 0;
			}
			UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(W);
			if (Now < *Asked + 2.0 || *Ticks < 10 || (Nav && Nav->IsNavigationBuildInProgress() && Now < *Asked + 900.0)) return true;
			UpdateNavAutoForMap();
			return false;
		}));
	}

	/** The working navmesh of the open level, rebuilt now (auto update is off while a MOD level is open) and finished. */
	void RebuildWorkingNav(UWorld* World)
	{
		if (!World) return;
		if (bKitNavAutoOff)
		{
			for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
			{
				It->RebuildAll();
			}
		}
		for (TActorIterator<ANavigationData> It(World); It; ++It)
		{
			It->EnsureBuildCompletion();
		}
	}

	void CheckOrExportLevel(bool bExport, bool bDoneDialog = false)
	{
		UWorld* World = EditorWorld();
		ULevel* Level = WorkLevel();
		if (!Level)
		{
			return;
		}
		// The working navmesh: rebuilt from the level as it is now and finished, so the navmesh findings are about it.
		RebuildWorkingNav(World);
		TMap<FString, FDateTime> Before;
		if (bExport)
		{
			const FString Mod0 = FHistoryModKitTools::GetModNameOfPackage(Level->GetOutermost()->GetName());
			if (!Mod0.IsEmpty())
			{
				const FString Dir = FHistoryModKitTools::GetModFilesDir(Mod0);
				for (const TCHAR* Name : { TEXT("Json/DT_SpotList.json"), TEXT("World.json"), TEXT("SpotLooks.json"), TEXT("Battlefield.json") })
				{
					Before.Add(Dir / Name, IFileManager::Get().GetTimeStamp(*(Dir / Name)));
				}
			}
		}
		TArray<FHistoryMarkerIssue> Issues;
		TArray<AHistoryModMarker*> Markers;
		UHistoryMarkerRules::GatherMarkers(Level, Markers);
		const bool bWorld = !FHistoryModKitTools::FindBattleBounds(Level)
			&& Markers.ContainsByPredicate([](const AHistoryModMarker* M) { return M->GetMarkerKind() >= EHistoryMarkerKind::WorldStart; });
		const FString LevelName = Level->GetOutermost()->GetName();
		if (bWorld)
		{
			const FString Mod = FHistoryModKitTools::GetModNameOfPackage(LevelName);
			const FString SpotJson = Mod.IsEmpty() ? FString() : FHistoryModKitTools::GetModFilesDir(Mod) / TEXT("Json") / TEXT("DT_SpotList.json");
			if (bExport) FHistoryModKitTools::ExportWorld(World, Level, SpotJson, Issues);
			else FHistoryModKitTools::CheckWorldLevel(World, Level, FPaths::FileExists(SpotJson) ? SpotJson : FString(), Issues);
		}
		else
		{
			if (bExport) FHistoryModKitTools::ExportBattlefield(World, Level, Issues);
			else FHistoryModKitTools::CheckBattlefieldLevel(World, Level, Issues);
		}
		Report(FString::Printf(TEXT("%s %s"), bExport ? TEXT("Export") : TEXT("Check"), *LevelName), Issues);
		if (bExport && bDoneDialog)
		{
			// 34c: say which JSON files were written (files whose time changed), so the export is not taken for terrain/navmesh.
			FString Written;
			const FString Mod = FHistoryModKitTools::GetModNameOfPackage(LevelName);
			if (!Mod.IsEmpty())
			{
				for (const TPair<FString, FDateTime>& F : Before)
				{
					const FDateTime Now = IFileManager::Get().GetTimeStamp(*F.Key);
					if (Now != FDateTime::MinValue() && Now != F.Value)
					{
						Written += TEXT("\n  ") + F.Key.RightChop(FHistoryModKitTools::GetModFilesDir(Mod).Len() + 1);
					}
				}
			}
			const int32 Errors = FHistoryModKitTools::CountIssues(Issues, EHistoryIssueSeverity::Error);
			FMessageDialog::Open(EAppMsgType::Ok, Written.IsEmpty()
				? FText::Format(LOCTEXT("ExportNothing", "No JSON file was written ({0} errors). See Message Log > History MOD Kit."), FText::AsNumber(Errors))
				: FText::Format(LOCTEXT("ExportDone", "Marker data written to these files in ModFiles:{0}\nTerrain and navmesh are not exported here; Package MOD puts them into the MOD."), FText::FromString(Written)));
		}
	}

	void BakeNavmesh()
	{
		ULevel* Level = WorkLevel();
		const FString Package = Level ? Level->GetOutermost()->GetName() : FString();
		if (!Level || FHistoryModKitTools::GetModNameOfPackage(Package).IsEmpty())
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("OpenLevelFirst", "Open a level of your MOD first."));
			return;
		}
		if (Level->IsPersistentLevel())
		{
			// The author's level opened directly (B12): the kit saves it, bakes it as a sublevel of its hidden host map and
			// opens it again.
			if (Level->GetOutermost()->IsDirty() && FMessageDialog::Open(EAppMsgType::OkCancel, LOCTEXT("BakeSavesFirst", "Baking saves your level first (the navmesh is written into the saved level). Continue?")) != EAppReturnType::Ok)
			{
				return;
			}
			FString Msg;
			FHistoryModKitWorkspace::BakeNavmesh(Package, true, Msg);
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("BakeDoneNext", "{0}\nRun \"Check This Level\" next."), FText::FromString(Msg)));
			return;
		}
		// The level is a sublevel (an old setup or the kit's self-test): fit and bake in place.
		FString Msg;
		if (FHistoryModKitTools::FindBattleBounds(Level) && !FHistoryModKitTools::FitNavBoundsToMarker(Level, Msg))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Msg));
			return;
		}
		GEditor->Exec(EditorWorld(), TEXT("RebuildNavigation"));
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("BakeStarted", "Navmesh baking started. When the progress at the bottom right is gone, save the level (Ctrl+S) and run \"Check This Level\"."));
	}

	void TwoWay()
	{
		if (ULevel* Level = WorkLevel())
		{
			// One Undo step (Ctrl+Z); AHistorySpotMarker::PostEditUndo redraws all spots after Undo.
			FScopedTransaction Transaction(LOCTEXT("TwoWayTransaction", "Make Spot Connections Two-Way"));
			const int32 N = FHistoryModKitTools::MakeConnectionsTwoWay(Level);
			if (N == 0)
			{
				Transaction.Cancel();
			}
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("TwoWayDone", "Added {0} connections; every spot connection is two-way now."), FText::AsNumber(N)));
		}
	}

	/** Menu "Make Road Nav from Landscape Splines" (addendum 35A): see HistoryRoadFromLandscape.h. */
	void RoadFromLandscape()
	{
		ULevel* Level = WorkLevel();
		if (!Level || FHistoryModKitTools::GetModNameOfPackage(Level->GetOutermost()->GetName()).IsEmpty())
		{
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("OpenLevelFirst", "Open a level of your MOD first."));
			return;
		}
		auto List = [](const TArray<FString>& Names)
		{
			const int32 Shown = FMath::Min(Names.Num(), 15);
			FString S = FString::Join(TArrayView<const FString>(Names.GetData(), Shown), TEXT("\n"));
			if (Names.Num() > Shown) S += FString::Printf(TEXT("\n... (+%d)"), Names.Num() - Shown);
			return FText::FromString(S);
		};
		// One Undo step (Ctrl+Z) for everything the button does.
		FScopedTransaction Transaction(LOCTEXT("RoadFromLandscapeTransaction", "Make Road Nav from Landscape Splines"));
		const HistoryRoadFromLandscape::FResult R = HistoryRoadFromLandscape::Run(Level,
			[&List](const TArray<FString>& Names)
			{
				return FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(LOCTEXT("RoadFromLandscapeOverwrite", "These road navmesh splines were edited by hand, and their landscape spline has changed since:\n\n{0}\n\nMake them again from the landscape spline (your edits are lost)? No keeps them as they are."), List(Names))) == EAppReturnType::Yes;
			},
			[&List](const TArray<FString>& Names)
			{
				return FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(LOCTEXT("RoadFromLandscapeDelete", "The landscape splines of these road navmesh splines have been deleted:\n\n{0}\n\nDelete these road navmesh splines too?"), List(Names))) == EAppReturnType::Yes;
			});
		if (R.Made + R.Remade + R.Deleted == 0)
		{
			Transaction.Cancel();
		}
		FText Next = R.Segments == 0
			? LOCTEXT("RoadFromLandscapeNone", "No landscape spline was found in this level. Draw roads with Landscape mode > Splines first.")
			: LOCTEXT("RoadFromLandscapeNext", "Bake the navmesh next (History MOD Kit > Bake Navmesh): the roads become NavArea_Default (green with P).");
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("RoadFromLandscapeDone", "{0}\n\n{1}"), FText::FromString(R.Summary()), Next));
	}

	/** Menu "Make Selected Meshes Battlements": see FHistoryModKitTools::MakeBattlements (one way to make battlements: mesh without collision + boxes). */
	void MakeBattlements()
	{
		if (!GEditor)
		{
			return;
		}
		TArray<AActor*> Selected;
		for (FSelectionIterator It(GEditor->GetSelectedActorIterator()); It; ++It)
		{
			if (AActor* Actor = Cast<AActor>(*It)) Selected.Add(Actor);
		}
		FString Message;
		FHistoryModKitTools::MakeBattlements(Selected, Message);
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Message));
	}

	struct FModChoiceState
	{
		TWeakPtr<SWindow> Window;
		bool bOk = false;
		TArray<TSharedPtr<FString>> Options;
		TSharedPtr<FString> Chosen;
	};

	/** The Check MOD Assets window ("MOD" box, Check / Cancel) for a filled State. */
	TSharedRef<SWindow> MakeCheckWindow(const TSharedRef<FModChoiceState>& State)
	{
		TSharedRef<SWindow> Window = SNew(SWindow).Title(LOCTEXT("CheckAssetsTitle", "Check MOD Assets"))
			.SizingRule(ESizingRule::Autosized).SupportsMaximize(false).SupportsMinimize(false);
		State->Window = Window;
		auto Close = [State](bool bOk)
		{
			State->bOk = bOk;
			if (TSharedPtr<SWindow> W = State->Window.Pin()) W->RequestDestroyWindow();
			return FReply::Handled();
		};
		Window->SetContent(SNew(SBox).Padding(12.f).MinDesiredWidth(420.f).MaxDesiredWidth(560.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("CheckAssetsHelp", "Choose the MOD whose assets and JSON files you want to check."))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)[ MakeModChoiceRow(&State->Options, &State->Chosen) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(LOCTEXT("CheckGo", "Check"))
					.OnClicked_Lambda([Close]() { return Close(true); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("Cancel", "Cancel"))
					.OnClicked_Lambda([Close]() { return Close(false); })
				]
			]
		]);
		return Window;
	}

	/** Check MOD Assets when the open level does not tell the MOD: "MOD" box, Check / Cancel. Empty when cancelled. */
	FString AskModToCheck()
	{
		TSharedRef<FModChoiceState> State = MakeShared<FModChoiceState>();
		if (!FillModChoices(FString(), State->Options, State->Chosen))
		{
			SayNoMod();
			return FString();
		}
		FSlateApplication::Get().AddModalWindow(MakeCheckWindow(State), nullptr);
		return State->bOk && State->Chosen.IsValid() ? *State->Chosen : FString();
	}

	void CheckAssets()
	{
		// The open level's MOD is checked right away; otherwise (looks-only MODs, no level open) the author picks it.
		FString Mod = LevelModName();
		if (Mod.IsEmpty())
		{
			Mod = AskModToCheck();
			if (Mod.IsEmpty())
			{
				return;
			}
		}
		TArray<FHistoryMarkerIssue> Issues;
		FHistoryModKitTools::CheckModAssets(Mod, Issues);
		Report(FString::Printf(TEXT("Asset check %s"), *Mod), Issues);
	}

	using FPackageDialogState = FModChoiceState;

	/** Package MOD...: the "MOD" box, then what happens next, in order, with a button that says what it does (addendum 24, one way to package). */
	// 12/10 (owner): copy the finished MOD to the game's MOD folder (PackageMod.ps1 does it after all 6 steps). Per user, default on.
	bool GetInstallToGame()
	{
		bool b = true;
		GConfig->GetBool(TEXT("HistoryModKit"), TEXT("InstallToGameModFolder"), b, GEditorPerProjectIni);
		return b;
	}
	void SetInstallToGame(bool b)
	{
		GConfig->SetBool(TEXT("HistoryModKit"), TEXT("InstallToGameModFolder"), b, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}
	FString GameModFolder()
	{
		// FPlatformProcess::UserDir() is Windows' Documents known folder (it follows OneDrive), as PackageMod.ps1 uses.
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPlatformProcess::UserDir(), TEXT("TheEndOfHistory"), TEXT("MOD")));
	}

	TSharedRef<SWindow> MakePackageWindow(const TSharedRef<FPackageDialogState>& State)
	{
		TSharedRef<SWindow> Window = SNew(SWindow).Title(LOCTEXT("PackageTitle", "Package MOD"))
			.SizingRule(ESizingRule::Autosized).SupportsMaximize(false).SupportsMinimize(false);
		State->Window = Window;
		auto MakeText = [State]()
		{
			const FString Mod = State->Chosen.IsValid() ? *State->Chosen : FString();
			return FText::Format(LOCTEXT("PackageText",
			"Make the finished MOD \"{0}\" for the game.\n\n"
			"When you press the button, the kit:\n"
			"  1. checks the MOD (errors: it lists them and stops here, the editor stays open; warnings only: it asks whether to continue),\n"
			"  2. saves your changes (it asks first if something is not saved),\n"
			"  3. closes this editor (packaging moves your levels for a while, so they must not be open),\n"
			"  4. opens a black window that packages the MOD in 6 steps. This takes a few minutes to tens of minutes.\n\n"
			"Done: the window says in green that all 6 steps are finished, and the MOD is in\n"
			"      {1}\n"
			"Stopped: the window shows the step, the reason and what to do next. Your levels are put back as they were.\n\n"
			"To keep working afterwards, open the kit again (History_Game.uproject)."),
			FText::FromString(Mod), FText::FromString(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("ModOutput") / Mod)));
		};
		auto Close = [State](bool bOk)
		{
			State->bOk = bOk;
			if (TSharedPtr<SWindow> W = State->Window.Pin()) W->RequestDestroyWindow();
			return FReply::Handled();
		};
		Window->SetContent(SNew(SBox).Padding(12.f).MinDesiredWidth(460.f).MaxDesiredWidth(720.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[ MakeModChoiceRow(&State->Options, &State->Chosen) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
			[
				SNew(STextBlock).Text_Lambda(MakeText).AutoWrapText(true)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([]() { return GetInstallToGame() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([](ECheckBoxState S) { SetInstallToGame(S == ECheckBoxState::Checked); })
				[
					SNew(STextBlock).AutoWrapText(true).Text_Lambda([State]()
					{
						const FString Mod = State->Chosen.IsValid() ? *State->Chosen : FString();
						return FText::Format(LOCTEXT("PackageInstall", "Install to game MOD folder\n(when all 6 steps are finished, the MOD is also copied to {0}. Only the files the kit put there are replaced; it is not copied while the game is running)"),
							FText::FromString(FPaths::Combine(GameModFolder(), Mod)));
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton")
					.Text(LOCTEXT("PackageGo", "Save, Close the Editor and Package"))
					.IsEnabled_Lambda([State]() { return State->Chosen.IsValid(); })
					.OnClicked_Lambda([Close]() { return Close(true); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(LOCTEXT("Cancel", "Cancel"))
					.OnClicked_Lambda([Close]() { return Close(false); })
				]
			]
		]);
		return Window;
	}

	struct FPackagePrecheck
	{
		TArray<FHistoryMarkerIssue> Issues;
		TArray<FString> Levels;  // same order as Issues: the level's short name, or empty (the MOD's assets and files)
		TArray<FString> Who;     // same order: the actor's label ("+N": the same finding on N more actors), or empty
		TArray<FString> Where;   // same order: for the Message Log, for findings whose actor cannot be clicked
		int32 Errors = 0;
		int32 Warnings = 0;
		int32 LevelsChecked = 0;
		int32 LevelsTotal = 0;
		bool bCancelled = false; // the author cancelled the save before the other levels were checked
	};

	/**
	 * The checks Package MOD runs before the editor closes: the MOD's assets and, since 12/16, every level of the MOD, open or
	 * not. The levels are checked as they are saved, one after the other in the kit's host map (as step 2 of PackageMod), so the
	 * open level is saved first and opened again afterwards; a level that has not changed since its last check is not loaded.
	 */
	FPackagePrecheck RunPackagePrecheck(const FString& Mod)
	{
		FPackagePrecheck R;
		auto HasUnsaved = []()
		{
			const UWorld* W = EditorWorld();
			if (!W) return false;
			for (const ULevel* L : W->GetLevels()) if (L && L->GetOutermost()->IsDirty()) return true;
			return false;
		};
		if (HasUnsaved() && !FApp::IsUnattended() && !FEditorFileUtils::SaveDirtyPackages(true, true, true, false, false, false))
		{
			R.bCancelled = true;
			return R;
		}

		TArray<FHistoryMarkerIssue> Assets;
		FHistoryModKitTools::CheckModAssets(Mod, Assets);
		TArray<FHistoryLevelCheck> Checks;
		for (const FString& L : UHistoryModKitLibrary::ListModLevels(Mod)) Checks.AddDefaulted_GetRef().LevelPackage = L;

		ULevel* Level = WorkLevel();
		UWorld* World = EditorWorld();
		const FString OpenLevel = Level ? Level->GetOutermost()->GetName() : FString();
		// "Don't Save" was chosen (or the level was never saved): the open map must stay as it is, or the edits would be lost. The
		// open level is checked as it is now, with the working navmesh; the others only when their last result still holds
		// (step 2 of packaging checks them all anyway).
		const bool bKeepOpen = HasUnsaved() || !GEditor || GEditor->PlayWorld;
		if (bKeepOpen && Level && FHistoryModKitTools::GetModNameOfPackage(OpenLevel) == Mod)
		{
			FHistoryLevelCheck* Open = Checks.FindByPredicate([&OpenLevel](const FHistoryLevelCheck& C) { return C.LevelPackage == OpenLevel; });
			if (!Open)
			{
				Open = &Checks.AddDefaulted_GetRef();
				Open->LevelPackage = OpenLevel;
			}
			RebuildWorkingNav(World);
			if (FHistoryModKitWorkspace::IsWorldLevel(Level))
			{
				const FString SpotJson = FHistoryModKitTools::GetModFilesDir(Mod) / TEXT("Json") / TEXT("DT_SpotList.json");
				FHistoryModKitTools::CheckWorldLevel(World, Level, FPaths::FileExists(SpotJson) ? SpotJson : FString(), Open->Issues);
			}
			else
			{
				FHistoryModKitTools::CheckBattlefieldLevel(World, Level, Open->Issues);
			}
			for (const FHistoryMarkerIssue& I : Open->Issues)
			{
				const AActor* A = I.Actor.Get();
				Open->Labels.Add(A ? A->GetActorLabel() : FString());
				Open->ActorPaths.Add(FSoftObjectPath(A));
			}
			Open->bChecked = true;
		}
		TArray<FHistoryLevelCheck*> ToCheck;
		for (FHistoryLevelCheck& C : Checks)
		{
			if (!C.bChecked && !FHistoryModKitWorkspace::LoadLevelCheck(C)) ToCheck.Add(&C);
		}
		if (ToCheck.Num() > 0 && !bKeepOpen)
		{
			FHistoryModKitWorkspace::CheckLevels(ToCheck, World ? World->GetOutermost()->GetName() : FString());
		}
		R.LevelsTotal = Checks.Num();
		// The findings of the open level can be clicked in the Message Log.
		for (FHistoryLevelCheck& C : Checks)
		{
			if (C.LevelPackage != OpenLevel) continue;
			for (int32 i = 0; i < C.Issues.Num(); ++i) C.Issues[i].Actor = Cast<AActor>(C.ActorPaths[i].ResolveObject());
		}
		FHistoryModKitTools::WarnUneditedTemplates(Mod, Assets); // addendum 38: every level of the MOD, open or not

		// One list: the MOD's assets and files, then each level. The level checks repeat the cook checks of the asset check.
		TMap<FString, int32> Seen;
		auto Add = [&R, &Seen](const FHistoryMarkerIssue& I, const FString& LevelName, const FString& Label, bool bOpen)
		{
			const FString Key = FString::Printf(TEXT("%d %s %s"), (int32)I.Severity, *I.Code, *I.Message);
			if (Seen.Contains(TEXT("|") + Key)) return;
			if (int32* More = Seen.Find(LevelName + TEXT("|") + Key)) { ++*More; return; }
			Seen.Add(LevelName + TEXT("|") + Key, 0);
			R.Issues.Add(I);
			R.Levels.Add(LevelName);
			R.Who.Add(Label);
			R.Where.Add(LevelName.IsEmpty() || (bOpen && I.Actor.IsValid()) ? FString()
				: FString::Printf(TEXT("[%s] %s"), *LevelName, Label.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("[%s] "), *Label)));
		};
		for (const FHistoryMarkerIssue& I : Assets) Add(I, FString(), I.Actor.IsValid() ? I.Actor->GetActorLabel() : FString(), true);
		for (const FHistoryLevelCheck& C : Checks)
		{
			if (!C.bChecked) continue;
			++R.LevelsChecked;
			for (int32 i = 0; i < C.Issues.Num(); ++i) Add(C.Issues[i], FPackageName::GetShortName(C.LevelPackage), C.Labels[i], C.LevelPackage == OpenLevel);
		}
		for (int32 i = 0; i < R.Issues.Num(); ++i)
		{
			const int32 More = Seen.FindRef(FString::Printf(TEXT("%s|%d %s %s"), *R.Levels[i], (int32)R.Issues[i].Severity, *R.Issues[i].Code, *R.Issues[i].Message));
			if (More > 0 && !R.Who[i].IsEmpty()) R.Who[i] += FString::Printf(TEXT(" +%d"), More);
		}
		R.Errors = FHistoryModKitTools::CountIssues(R.Issues, EHistoryIssueSeverity::Error);
		R.Warnings = FHistoryModKitTools::CountIssues(R.Issues, EHistoryIssueSeverity::Warning);
		return R;
	}

	/** 12/9: the list of errors (only Close) or of warnings (Continue / Cancel). Info lines are not listed. */
	TSharedRef<SWindow> MakePrecheckWindow(const FString& Mod, const FPackagePrecheck& Pre, const TSharedRef<bool>& bContinue)
	{
		const bool bErrors = Pre.Errors > 0;
		TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(bErrors ? LOCTEXT("PrecheckErrTitle", "Package MOD: cannot package") : LOCTEXT("PrecheckWarnTitle", "Package MOD: warnings"))
			.SizingRule(ESizingRule::Autosized).SupportsMaximize(false).SupportsMinimize(false);
		TWeakPtr<SWindow> Weak = Window;
		TSharedRef<SScrollBox> List = SNew(SScrollBox);
		const FString* Section = nullptr;
		for (int32 Index = 0; Index < Pre.Issues.Num(); ++Index)
		{
			const FHistoryMarkerIssue& I = Pre.Issues[Index];
			const bool bShow = bErrors ? I.Severity == EHistoryIssueSeverity::Error : I.Severity == EHistoryIssueSeverity::Warning;
			if (!bShow) continue;
			if (!Section || *Section != Pre.Levels[Index])
			{
				List->AddSlot().Padding(0, Section ? 8 : 0, 0, 4)
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont"))
					.Text(Pre.Levels[Index].IsEmpty() ? LOCTEXT("PrecheckSecMod", "The whole MOD") : FText::Format(LOCTEXT("PrecheckSecLevel", "Level: {0}"), FText::FromString(Pre.Levels[Index])))
				];
				Section = &Pre.Levels[Index];
			}
			const FString Who = Pre.Who[Index].IsEmpty() ? FString() : FString::Printf(TEXT("[%s] "), *Pre.Who[Index]);
			List->AddSlot().Padding(0, 0, 0, 6)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
				[
					SNew(STextBlock).Text(FText::FromString(I.Code))
					.ColorAndOpacity(bErrors ? FLinearColor(1.f, 0.35f, 0.3f) : FLinearColor(1.f, 0.8f, 0.25f))
				]
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Who + FHistoryModKitTools::LocalizeIssueMessage(I.Code, I.Message)))
				]
			];
		}
		const FText Head = bErrors
			? FText::Format(LOCTEXT("PrecheckErrText", "The MOD \"{0}\" cannot be packaged because of the following errors ({1}). Fix them, then choose Package MOD... again. The editor stays open."), FText::FromString(Mod), FText::AsNumber(Pre.Errors))
			: FText::Format(LOCTEXT("PrecheckWarnText", "The MOD \"{0}\" has the following warnings ({1}). Ignore them and continue packaging?"), FText::FromString(Mod), FText::AsNumber(Pre.Warnings));
		const FText Note = Pre.LevelsTotal == 0
			? LOCTEXT("PrecheckNoLevel", "Checked: the MOD's assets (this MOD has no level). The list is also in Message Log > History MOD Kit.")
			: Pre.LevelsChecked == Pre.LevelsTotal
			? FText::Format(LOCTEXT("PrecheckAllLevels", "Checked: the MOD's assets and all its levels ({0}). The list is also in Message Log > History MOD Kit."), FText::AsNumber(Pre.LevelsTotal))
			: FText::Format(LOCTEXT("PrecheckSomeLevels", "Checked: the MOD's assets and {0} of its {1} levels (step 2 of packaging checks them all). The list is also in Message Log > History MOD Kit."), FText::AsNumber(Pre.LevelsChecked), FText::AsNumber(Pre.LevelsTotal));
		TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
		if (bErrors)
		{
			Buttons->AddSlot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("PrecheckClose", "Close"))
				.OnClicked_Lambda([Weak]() { if (TSharedPtr<SWindow> W = Weak.Pin()) W->RequestDestroyWindow(); return FReply::Handled(); })
			];
		}
		else
		{
			Buttons->AddSlot().AutoWidth().Padding(0, 0, 6, 0)
			[
				SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(LOCTEXT("PrecheckContinue", "Continue"))
				.OnClicked_Lambda([Weak, bContinue]() { *bContinue = true; if (TSharedPtr<SWindow> W = Weak.Pin()) W->RequestDestroyWindow(); return FReply::Handled(); })
			];
			Buttons->AddSlot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("PrecheckCancel", "Cancel"))
				.OnClicked_Lambda([Weak]() { if (TSharedPtr<SWindow> W = Weak.Pin()) W->RequestDestroyWindow(); return FReply::Handled(); })
			];
		}
		Window->SetContent(SNew(SBox).Padding(12.f).MinDesiredWidth(560.f).MaxDesiredWidth(820.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[ SNew(STextBlock).Text(Head).AutoWrapText(true) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[ SNew(SBox).MaxDesiredHeight(420.f)[ List ] ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)[ SNew(STextBlock).Text(Note).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground()) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[ Buttons ]
		]);
		return Window;
	}

	void PackageMod()
	{
		// The MOD is chosen in the dialog (addendum 29): a MOD without a level (looks only) can be packaged too.
		TSharedRef<FPackageDialogState> State = MakeShared<FPackageDialogState>();
		if (!FillModChoices(FString(), State->Options, State->Chosen))
		{
			SayNoMod();
			return;
		}
		FSlateApplication::Get().AddModalWindow(MakePackageWindow(State), nullptr);
		if (!State->bOk || !State->Chosen.IsValid())
		{
			return;
		}
		const FString Mod = *State->Chosen;
		// The MOD folder may have been deleted while the window was open: stop before the editor closes.
		if (!FPaths::DirectoryExists(FHistoryModKitTools::GetModFilesDir(Mod)))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("ModGone", "The MOD \"{0}\" is no longer in the kit (its ModFiles folder is missing). Nothing was packaged."), FText::FromString(Mod)));
			return;
		}
		// 12/9 (owner): before the editor closes, every check that can run here (the MOD's assets with what the cook would pull
		// in, and the open level when it is this MOD's): errors stop here with the list; warnings only ask to continue.
		{
			const FPackagePrecheck Pre = RunPackagePrecheck(Mod);
			if (Pre.bCancelled)
			{
				Notify(LOCTEXT("PackageCancelled", "Package MOD: cancelled (not everything was saved).").ToString());
				return;
			}
			if (Pre.Errors > 0 || Pre.Warnings > 0)
			{
				Report(FString::Printf(TEXT("Package MOD %s: check before packaging"), *Mod), Pre.Issues, Pre.Where);
				TSharedRef<bool> bContinue = MakeShared<bool>(false);
				FSlateApplication::Get().AddModalWindow(MakePrecheckWindow(Mod, Pre, bContinue), nullptr);
				if (Pre.Errors > 0 || !*bContinue)
				{
					return;
				}
			}
		}
		// Save first (the author sees the usual save dialog when something is unsaved; Cancel there stops here).
		if (!FEditorFileUtils::SaveDirtyPackages(true, true, true, false, false, false))
		{
			Notify(LOCTEXT("PackageCancelled", "Package MOD: cancelled (not everything was saved).").ToString());
			return;
		}
		const FString Bat = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools") / TEXT("PackageMod.bat"));
		// The window waits until this editor has closed, then runs the 6 steps (PackageMod.ps1 -WaitForEditor).
		const FString Args = FString::Printf(TEXT("/c start \"History MOD Kit - Package %s\" \"%s\" %s -WaitForEditor %u%s"), *Mod, *Bat, *Mod, FPlatformProcess::GetCurrentProcessId(), GetInstallToGame() ? TEXT("") : TEXT(" -NoInstall"));
		FProcHandle Proc = FPlatformProcess::CreateProc(TEXT("cmd.exe"), *Args, true, false, false, nullptr, 0, nullptr, nullptr);
		if (!Proc.IsValid())
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("PackageBatFail", "Could not open the package window ({0}). Close the editor and double-click Tools/PackageMod.bat in the kit folder instead."), FText::FromString(Bat)));
			return;
		}
		FPlatformProcess::CloseProc(Proc);
		if (GEngine)
		{
			GEngine->DeferredCommands.Add(TEXT("QUIT_EDITOR"));
		}
	}

	void RegisterMenus()
	{
		UToolMenu* MainMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu");
		UToolMenu* Menu = MainMenu->AddSubMenu("MainMenu", NAME_None, "HistoryModKit", LOCTEXT("Menu", "History MOD Kit"), LOCTEXT("MenuTip", "The End of History 3D MOD Kit"));
		FToolMenuSection& Mod = Menu->AddSection("Mod", LOCTEXT("SecMod", "MOD"));
		Mod.AddMenuEntry("NewMod", LOCTEXT("NewMod", "New MOD..."), LOCTEXT("NewModTip", "Start a new MOD: name it and pick what to make (continent, battlefields, looks). The kit makes the MOD folder and copies the templates you picked"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&NewMod)));
		Mod.AddMenuEntry("AddToMod", LOCTEXT("AddToMod", "Add to This MOD..."), LOCTEXT("AddToModTip", "Add more to the MOD of the open level: another battlefield, a continent, or the looks skeleton (Character / soldier looks) to import body parts onto"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&AddToMod)));
		Mod.AddMenuEntry("CheckAssets", LOCTEXT("CheckAssets", "Check MOD Assets"), LOCTEXT("CheckAssetsTip", "Check every asset and JSON file of the MOD of the open level, or of the MOD you choose when no MOD level is open (the same check runs first when you package). Results: Message Log > History MOD Kit; click a name to select it"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&CheckAssets)));
		Mod.AddMenuEntry("LookEditor", LOCTEXT("LookEditor", "Look Template Editor..."), LOCTEXT("LookEditorTip", "Make SoldierLookTemplate.json / UnitLookTemplate.json by dropping meshes and materials on a doll"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&HistoryModLookEditor::Open)));
		Mod.AddMenuEntry("Package", LOCTEXT("Package", "Package MOD..."), LOCTEXT("PackageTip", "Make the finished MOD for the game (ModOutput/<MOD>). Choose the MOD in the window that opens. Saves, closes the editor and packages in a window of its own (6 steps)"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&PackageMod)));
		FToolMenuSection& Lv = Menu->AddSection("Level", LOCTEXT("SecLevel", "This level (the current level in Window > Levels)"));
		Lv.AddMenuEntry("Bake", LOCTEXT("Bake", "Bake Navmesh"), LOCTEXT("BakeTip", "Build the navmesh (where soldiers can walk) and save it in the level. Run it again after you change the ground, walls or roads"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&BakeNavmesh)));
		Lv.AddMenuEntry("Check", LOCTEXT("Check", "Check This Level"), LOCTEXT("CheckTip", "Check the open level: markers, ground, navmesh and actors the game cannot use. Results: Message Log > History MOD Kit; click a name to select the actor"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([] { CheckOrExportLevel(false); })));
		Lv.AddMenuEntry("Export", LOCTEXT("Export", "Export Marker Data to JSON"), LOCTEXT("ExportTip", "Writes the markers into the MOD's JSON files (battlefield: Battlefield.json / continent: DT_SpotList.json, World.json and SpotLooks.json). Terrain and navmesh are not exported; they go into the MOD at Package MOD"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([] { CheckOrExportLevel(true, true); })));
		Lv.AddMenuEntry("TwoWay", LOCTEXT("TwoWay", "Make Spot Connections Two-Way"), LOCTEXT("TwoWayTip", "Continent: when spot A connects to B but B not to A, add B to A as well (connections must go both ways)"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&TwoWay)));
		Lv.AddMenuEntry("RoadFromLandscape", LOCTEXT("RoadFromLandscape", "Make Road Nav from Landscape Splines"), LOCTEXT("RoadFromLandscapeTip", "Continent: makes one History Road Nav Spline for each run of joined landscape spline segments (Landscape mode > Splines; a junction splits the run), with the spline's Half-Width. Press again after you change the landscape splines: only the roads of changed splines are made again, nothing is doubled, roads you placed yourself are not touched"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&RoadFromLandscape)));
		Lv.AddMenuEntry("Battlement", LOCTEXT("Battlement", "Make Selected Meshes Battlements"), LOCTEXT("BattlementTip", "Turns off the collision of the selected battlement meshes and puts History Battlement Collision boxes on their merlons (arrows pass, soldiers and cannon balls are blocked)"), FSlateIcon(), FUIAction(FExecuteAction::CreateStatic(&MakeBattlements)));
	}

	// --- Working in the author's own level (addendum 22, B12) ----------------------------------------------------------

	/** The author opened one of the kit's internal host maps by hand. */
	FText HostMapNotice()
	{
		return LOCTEXT("HostMapOpened", "The kit uses this level in the background (Bake Navmesh, Package MOD). It is not for working in: please open a level of your own MOD (/<your MOD>/Maps/). If you are asked to save this level, choose Don't Save.");
	}

	void OnMapOpened(const FString& Filename, bool bAsTemplate)
	{
		if (bAsTemplate || IsRunningCommandlet() || !GEditor || GEditor->PlayWorld)
		{
			return;
		}
		const FString Map = EditorWorld() ? EditorWorld()->GetOutermost()->GetName() : FString();
		if (!FHistoryModKitWorkspace::bKitSwitchingMaps && (Map == FHistoryModKitWorkspace::HostBattlefield || Map == FHistoryModKitWorkspace::HostWorld))
		{
			UE_LOG(LogTemp, Log, TEXT("HistoryModKit: the kit's own level %s is open"), *Map);
			if (!FApp::IsUnattended())
			{
				// After the map has finished opening.
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
				{
					FMessageDialog::Open(EAppMsgType::Ok, HostMapNotice());
					return false;
				}));
			}
		}
		const bool bModLevel = FHistoryModKitWorkspace::IsModLevelWorld(EditorWorld());
		if (bModLevel) NavAutoOnForFirstBuild(); else UpdateNavAutoForMap();
		// A MOD level opened directly gets a transient sky, sun and navmesh for working (never saved with it).
		const int32 Placed = FHistoryModKitWorkspace::PrepareWorld(EditorWorld());
		if (Placed > 0 && !FApp::IsUnattended())
		{
			Notify(FText::Format(LOCTEXT("WorkActorsAdded", "{0}: the kit added a sky, sun and navmesh for working. They are not saved with your level."),
				FText::FromString(FPackageName::GetShortName(EditorWorld()->GetOutermost()->GetName()))).ToString());
		}
	}

	void OnPreSaveWorld(UWorld* World, FObjectPreSaveContext)
	{
		FHistoryModKitWorkspace::StripBeforeSave(World);
	}
	// --- SpotID text above the spot markers --------------------------------------------------------------------------

	void DrawSpotIds(UCanvas* Canvas, APlayerController*)
	{
		if (!Canvas || !Canvas->SceneView || !Canvas->SceneView->Family || !Canvas->SceneView->Family->Scene)
		{
			return;
		}
		UWorld* World = Canvas->SceneView->Family->Scene->GetWorld();
		if (!World || World->IsGameWorld())
		{
			return;
		}
		const FVector ViewOrigin = Canvas->SceneView->ViewMatrices.GetViewOrigin();
		const FVector ViewDir = Canvas->SceneView->GetViewDirection();
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Bold", 16);
		const FSlateFontInfo TypeFont = FCoreStyle::GetDefaultFontStyle("Bold", 11);
		for (TActorIterator<AHistorySpotMarker> It(World); It; ++It)
		{
			const AHistorySpotMarker* Spot = *It;
			if (!IsValid(Spot) || Spot->IsHiddenEd())
			{
				continue;
			}
			const FHistorySpotBox& In = Spot->GetLayout().Inner; // above the building box (addendum 32)
			const FVector P = Spot->GetLayoutTransform().TransformPositionNoScale(In.Center + FVector(0.f, 0.f, In.HalfExtent.Z + 500.f));
			if (FVector::DotProduct(P - ViewOrigin, ViewDir) <= 0.f)
			{
				continue;
			}
			const FVector S = Canvas->Project(P);
			UE_LOG(LogTemp, VeryVerbose, TEXT("HistoryModKit: SpotID text %s at %s (canvas %d x %d)"), *Spot->SpotID.ToString(), *S.ToString(), Canvas->SizeX, Canvas->SizeY);
			const FText Id = Spot->SpotID.IsNone() ? LOCTEXT("NoSpotId", "(no SpotID)") : FText::FromName(Spot->SpotID);
			FCanvasTextItem Item(FVector2D(S.X, S.Y), Id, Font, FLinearColor::White);
			Item.bCentreX = true;
			Item.bCentreY = true;
			Item.EnableShadow(FLinearColor::Black);
			Canvas->DrawItem(Item);
			// The type below the ID in the spot's colour (town blue / castle red / village green).
			FCanvasTextItem Type(FVector2D(S.X, S.Y + 22.f), FText::FromString(Spot->GetMarkerLabel()), TypeFont, Spot->GetMarkerColorForEditor());
			Type.bCentreX = true;
			Type.bCentreY = true;
			Type.EnableShadow(FLinearColor::Black);
			Canvas->DrawItem(Type);
			// Addendum 34: why the Look (.glb) cannot be shown, in red.
			const FString LookError = HistorySpotLookPreview::GetLookError(Spot);
			if (!LookError.IsEmpty())
			{
				FCanvasTextItem Err(FVector2D(S.X, S.Y + 40.f), FText::FromString(TEXT("LOOK: ") + LookError), TypeFont, FLinearColor(1.f, 0.15f, 0.1f));
				Err.bCentreX = true;
				Err.bCentreY = true;
				Err.EnableShadow(FLinearColor::Black);
				Canvas->DrawItem(Err);
			}
		}
	}
}

namespace
{
	TSharedPtr<SWindow> ShotWindow;
}

bool HistoryModKitDialogs::OpenContentsDialogForShot(bool bAskName, const FString& ModName, int32 Checked, const FString& TypedName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	if (ShotWindow.IsValid())
	{
		ShotWindow->RequestDestroyWindow();
	}
	TSharedRef<FContentsDialogState> State = MakeShared<FContentsDialogState>();
	State->Contents = (uint32)Checked;
	ShotWindow = MakeContentsWindow(bAskName, ModName, State);
	FSlateApplication::Get().AddWindow(ShotWindow.ToSharedRef(), true);
	if (State->Box.IsValid() && !TypedName.IsEmpty())
	{
		State->Box->SetText(FText::FromString(TypedName));
	}
	return true;
}

bool HistoryModKitDialogs::OpenPackageDialogForShot(const FString& ModName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	if (ShotWindow.IsValid())
	{
		ShotWindow->RequestDestroyWindow();
	}
	TSharedRef<FPackageDialogState> State = MakeShared<FPackageDialogState>();
	FillModChoices(ModName, State->Options, State->Chosen);
	ShotWindow = MakePackageWindow(State);
	FSlateApplication::Get().AddWindow(ShotWindow.ToSharedRef(), true);
	return true;
}

int32 HistoryModKitDialogs::OpenPackagePrecheckForShot(const FString& ModName, TArray<FString>& OutLines)
{
	const FPackagePrecheck Pre = RunPackagePrecheck(ModName);
	OutLines.Add(FString::Printf(TEXT("LEVELS %d/%d"), Pre.LevelsChecked, Pre.LevelsTotal));
	for (int32 Index = 0; Index < Pre.Issues.Num(); ++Index)
	{
		const FHistoryMarkerIssue& I = Pre.Issues[Index];
		if (I.Severity == EHistoryIssueSeverity::Info) continue;
		OutLines.Add(FString::Printf(TEXT("%s %s <%s> [%s] %s"), I.Severity == EHistoryIssueSeverity::Error ? TEXT("ERROR") : TEXT("WARN"), *I.Code, *Pre.Levels[Index], *Pre.Who[Index], *FHistoryModKitTools::LocalizeIssueMessage(I.Code, I.Message)));
	}
	if (ShotWindow.IsValid())
	{
		ShotWindow->RequestDestroyWindow();
		ShotWindow.Reset();
	}
	if ((Pre.Errors > 0 || Pre.Warnings > 0) && FSlateApplication::IsInitialized())
	{
		ShotWindow = MakePrecheckWindow(ModName, Pre, MakeShared<bool>(false));
		FSlateApplication::Get().AddWindow(ShotWindow.ToSharedRef(), true);
	}
	return Pre.Errors > 0 ? 2 : Pre.Warnings > 0 ? 1 : 0;
}

bool HistoryModKitDialogs::ShootWidget(const TSharedRef<SWidget>& Widget, const FString& PngPath, FString& OutError)
{
	TArray<FColor> Pixels;
	FIntVector Size;
	const bool bShot = FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size);
	if (!bShot || Size.X <= 0 || Size.Y <= 0 || Pixels.Num() < Size.X * Size.Y)
	{
		OutError = FString::Printf(TEXT("TakeScreenshot failed (%d x %d, %d pixels)"), Size.X, Size.Y, Pixels.Num());
		return false;
	}
	Pixels.SetNum(Size.X * Size.Y);
	for (FColor& P : Pixels) P.A = 255;
	TArray64<uint8> Png;
	FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
	if (!FFileHelper::SaveArrayToFile(Png, *PngPath))
	{
		OutError = FString::Printf(TEXT("Cannot write %s"), *PngPath);
		return false;
	}
	return true;
}

void HistoryModKitDialogs::RunLevelCheck(bool bExport)
{
	CheckOrExportLevel(bExport);
}

namespace { TSharedPtr<SWindow> KitMenuWindow; }

bool HistoryModKitDialogs::OpenKitMenuWindow()
{
	if (!FSlateApplication::IsInitialized()) return false;
	if (KitMenuWindow.IsValid()) KitMenuWindow->RequestDestroyWindow();
	FToolMenuContext Context;
	TSharedRef<SWidget> Menu = UToolMenus::Get()->GenerateWidget("LevelEditor.MainMenu.HistoryModKit", Context);
	KitMenuWindow = SNew(SWindow).Title(LOCTEXT("KitMenuShot", "History MOD Kit")).SizingRule(ESizingRule::Autosized).CreateTitleBar(false)
		.SupportsMaximize(false).SupportsMinimize(false).ScreenPosition(FVector2D(40, 40))
		[ SNew(SBorder).Padding(2).BorderImage(FAppStyle::GetBrush("Menu.Background"))[ Menu ] ];
	FSlateApplication::Get().AddWindow(KitMenuWindow.ToSharedRef(), true);
	return true;
}

bool HistoryModKitDialogs::ShootKitMenuWindow(const FString& PngPath, FString& OutError)
{
	if (!KitMenuWindow.IsValid()) { OutError = TEXT("No menu window (call OpenKitMenuForShot first)"); return false; }
	const bool bOk = ShootWidget(KitMenuWindow.ToSharedRef(), PngPath, OutError);
	KitMenuWindow->RequestDestroyWindow();
	KitMenuWindow.Reset();
	return bOk;
}

bool HistoryModKitDialogs::OpenCheckAssetsDialogForShot(const FString& ModName)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	if (ShotWindow.IsValid())
	{
		ShotWindow->RequestDestroyWindow();
	}
	TSharedRef<FModChoiceState> State = MakeShared<FModChoiceState>();
	if (!FillModChoices(ModName, State->Options, State->Chosen))
	{
		return false;
	}
	ShotWindow = MakeCheckWindow(State);
	FSlateApplication::Get().AddWindow(ShotWindow.ToSharedRef(), true);
	return true;
}

bool HistoryModKitDialogs::ShootContentsDialog(const FString& PngPath, FString& OutError)
{
	if (!ShotWindow.IsValid())
	{
		OutError = TEXT("No dialog open (call OpenContentsDialogForShot first)");
		return false;
	}
	const bool bOk = ShootWidget(ShotWindow.ToSharedRef(), PngPath, OutError);
	ShotWindow->RequestDestroyWindow();
	ShotWindow.Reset();
	return bOk;
}

class FHistoryModKitEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FMessageLogModule& MessageLog = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
		FMessageLogInitializationOptions Options;
		Options.bShowPages = true;
		Options.bAllowClear = true;
		MessageLog.RegisterLogListing(LogName, LOCTEXT("LogLabel", "History MOD Kit"), Options);
		if (!IsRunningCommandlet())
		{
			UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterMenus));
			MapOpenedHandle = FEditorDelegates::OnMapOpened.AddStatic(&OnMapOpened);
			PreSaveHandle = FEditorDelegates::PreSaveWorldWithContext.AddStatic(&OnPreSaveWorld);
			DrawHandle = UDebugDrawService::Register(TEXT("Editor"), FDebugDrawDelegate::CreateStatic(&DrawSpotIds));
			HistoryModLookEditor::Register();
			HistorySpotLookPreview::Register(); // addendum 34
			HistoryMarkerNaming::Register(); // addendum 36: names of newly placed markers
			// Export Marker Data to JSON: rows the author wrote for spots that also have a LookGlb are replaced only after this question.
			FHistoryModKitTools::AskSpotLooksOverwrite = [](const TArray<FString>& Ids)
			{
				if (FApp::IsUnattended()) return false; // Package MOD's export (no one to ask): keep the author's rows
				const int32 Shown = FMath::Min(Ids.Num(), 15);
				FString List = FString::Join(TArrayView<const FString>(Ids.GetData(), Shown), TEXT("\n"));
				if (Ids.Num() > Shown) List += FString::Printf(TEXT("\n... (+%d)"), Ids.Num() - Shown);
				return FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(LOCTEXT("SpotLooksOverwrite", "SpotLooks.json already has rows you wrote for these spots, and their markers also have a Look (.glb):\n\n{0}\n\nReplace your rows with the markers' Look? No keeps your rows (those spots are not written)."), FText::FromString(List))) == EAppReturnType::Yes;
			};
		}
	}

	virtual void ShutdownModule() override
	{
		HistoryModLookEditor::Unregister();
		HistorySpotLookPreview::Unregister();
		HistoryMarkerNaming::Unregister();
		FHistoryModKitTools::AskSpotLooksOverwrite = nullptr;
		FEditorDelegates::OnMapOpened.Remove(MapOpenedHandle);
		FEditorDelegates::PreSaveWorldWithContext.Remove(PreSaveHandle);
		if ((bKitNavAutoOff || bKitTempOn) && UObjectInitialized())
		{
			FHistoryModKitWorkspace::SetNavigationAutoUpdate(bNavAutoBefore); // the author's own setting back
			bKitNavAutoOff = false;
			bKitTempOn = false;
		}
		ShotWindow.Reset();
		if (DrawHandle.IsValid())
		{
			UDebugDrawService::Unregister(DrawHandle);
		}
		if (UObjectInitialized() && UToolMenus::TryGet())
		{
			UToolMenus::UnRegisterStartupCallback(this);
			UToolMenus::UnregisterOwner(this);
		}
		if (FModuleManager::Get().IsModuleLoaded("MessageLog"))
		{
			FModuleManager::GetModuleChecked<FMessageLogModule>("MessageLog").UnregisterLogListing(LogName);
		}
	}

private:
	FDelegateHandle MapOpenedHandle;
	FDelegateHandle PreSaveHandle;
	FDelegateHandle DrawHandle;
};

IMPLEMENT_MODULE(FHistoryModKitEditorModule, HistoryModKitEditor)

#undef LOCTEXT_NAMESPACE
