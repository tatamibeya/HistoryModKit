// Look Template Editor (12/7): a tab with a doll and part slots. Drop meshes and materials from the Content Browser (or choose a .glb)
// and Save writes SoldierLookTemplate.json / UnitLookTemplate.json (and SoldierLookOverride in DT_SoldierTypeList) of the MOD, then
// runs the kit's look checks. No 3D preview (🟡46A). Labels are English (the kit menu is English since addendum 22).
#include "HistoryModLookEditor.h"
#include "HistoryModLookModel.h"
#include "HistoryModKitDialogs.h"

#include "HistoryModKitTools.h"
#include "HistoryMarkerTypes.h"

#include "Animation/AnimSequenceBase.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetThumbnail.h"
#include "Brushes/SlateImageBrush.h"
#include "ImageUtils.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "DesktopPlatformModule.h"
#include "Engine/DataAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformProcess.h"
#include "IDesktopPlatform.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Paths.h"
#include "SAssetDropTarget.h"
#include "Styling/AppStyle.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "HistoryModLookEditor"

using namespace HistoryLook;

namespace
{
	const FName TabName(TEXT("HistoryModLookEditor"));

	/** What a slot accepts. */
	enum class ESlotKind : uint8
	{
		HumanPart,   // USkeletalMesh on the History body bones, or .glb
		Weapon,      // UStaticMesh, or .glb without bones (12/7: weapons and shields are boneless)
		Shield,      // UStaticMesh, or .glb
		Hair,        // 12/11: USkeletalMesh on the History body bones, .glb (Empty.glb = none), or a base hair name typed in
		Vehicle,     // UStaticMesh, or .glb without bones
		OwnSkeleton, // USkeletalMesh (horse / creature, any skeleton), no .glb
		Material,
		Anim,
		DataAsset,   // AttackSkill (DA_AISkills)
	};

	bool AllowsGlb(ESlotKind K)
	{
		return K == ESlotKind::HumanPart || K == ESlotKind::Weapon || K == ESlotKind::Shield || K == ESlotKind::Hair || K == ESlotKind::Vehicle;
	}

	/** "/Mod/Folder/Name.Name" of an asset (the form the JSON uses). */
	FString JsonPathOf(const FAssetData& A)
	{
		return A.GetObjectPathString();
	}

	/** The asset of a JSON path, from the asset registry only (no loading). */
	FAssetData FindAsset(const FString& Path)
	{
		if (Path.IsEmpty() || !Path.StartsWith(TEXT("/"))) return FAssetData();
		IAssetRegistry& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		return AR.GetAssetByObjectPath(FSoftObjectPath(Path));
	}

	bool IsClass(const FAssetData& A, const UClass* C)
	{
		const UClass* AC = A.GetClass();
		return AC && C && AC->IsChildOf(C);
	}

	/** Cheap check while dragging (class + inside the MOD; nothing is loaded). */
	bool Acceptable(const FAssetData& A, ESlotKind K, const FString& Mod, FText& OutWhy)
	{
		if (!A.PackageName.ToString().StartsWith(TEXT("/") + Mod + TEXT("/")))
		{
			OutWhy = FText::Format(LOCTEXT("NotInMod", "Only assets of this MOD (/{0}/...) can be used. Borrow the base game's looks with From."), FText::FromString(Mod));
			return false;
		}
		bool bOk = false;
		switch (K)
		{
		case ESlotKind::HumanPart:   bOk = IsClass(A, USkeletalMesh::StaticClass()); break;
		case ESlotKind::Weapon:      bOk = IsClass(A, UStaticMesh::StaticClass()); break;
		case ESlotKind::Hair:        bOk = IsClass(A, USkeletalMesh::StaticClass()); break; // 12/11: worn like a helmet
		case ESlotKind::Shield:
		case ESlotKind::Vehicle:     bOk = IsClass(A, UStaticMesh::StaticClass()); break;
		case ESlotKind::OwnSkeleton: bOk = IsClass(A, USkeletalMesh::StaticClass()); break;
		case ESlotKind::Material:    bOk = IsClass(A, UMaterialInterface::StaticClass()); break;
		case ESlotKind::Anim:        bOk = IsClass(A, UAnimSequenceBase::StaticClass()); break;
		case ESlotKind::DataAsset:   bOk = IsClass(A, UDataAsset::StaticClass()); break;
		}
		if (!bOk)
		{
			static const TCHAR* Want[] = { TEXT("a Skeletal Mesh"), TEXT("a Static Mesh (weapons have no bones: with bones the game leaves them at the left hand)"), TEXT("a Static Mesh (shields have no bones)"), TEXT("a Static Mesh"),
				TEXT("a Static Mesh"), TEXT("a Skeletal Mesh"), TEXT("a Material or Material Instance"), TEXT("an Animation Sequence"), TEXT("an AI skill data asset (DA_AISkills)") };
			OutWhy = FText::Format(LOCTEXT("WrongClass", "This slot takes {0}."), FText::FromString(Want[(int32)K]));
		}
		return bOk;
	}

	/** Slot count of a mesh asset (loads it). 0 for .glb / unknown. */
	int32 MaterialSlotCount(const FString& MeshPath)
	{
		if (MeshPath.IsEmpty() || !MeshPath.StartsWith(TEXT("/"))) return 0;
		UObject* O = FSoftObjectPath(MeshPath).TryLoad();
		if (const USkeletalMesh* S = Cast<USkeletalMesh>(O)) return S->GetMaterials().Num();
		if (const UStaticMesh* M = Cast<UStaticMesh>(O)) return M->GetStaticMaterials().Num();
		return 0;
	}

	FString MaterialSlotName(const FString& MeshPath, int32 i)
	{
		UObject* O = FSoftObjectPath(MeshPath).ResolveObject();
		if (const USkeletalMesh* S = Cast<USkeletalMesh>(O)) return S->GetMaterials().IsValidIndex(i) ? S->GetMaterials()[i].MaterialSlotName.ToString() : FString();
		if (const UStaticMesh* M = Cast<UStaticMesh>(O)) return M->GetStaticMaterials().IsValidIndex(i) ? M->GetStaticMaterials()[i].MaterialSlotName.ToString() : FString();
		return FString();
	}

	/**
	 * Brush of a PNG file, loaded into a texture (a brush made from the file path alone drew white in the kit editor).
	 * The textures stay alive for the editor session.
	 */
	TSharedPtr<FSlateImageBrush> FileBrush(const FString& File, const FVector2D& Size)
	{
		static TArray<TStrongObjectPtr<UTexture2D>> Keep;
		UTexture2D* T = FPaths::FileExists(File) ? FImageUtils::ImportFileAsTexture2D(File) : nullptr;
		if (!T) return nullptr;
		Keep.Add(TStrongObjectPtr<UTexture2D>(T));
		return MakeShared<FSlateImageBrush>(T, Size);
	}

	FString PluginResources()
	{
		const TSharedPtr<IPlugin> P = IPluginManager::Get().FindPlugin(TEXT("HistoryModKit"));
		return P.IsValid() ? P->GetBaseDir() / TEXT("Resources") / TEXT("LookEditor") : FString();
	}

	/** Base faces: Config/HistoryModKit/FaceIDs.json keys (designated names), file order. */
	TArray<FString> LoadBaseFaces()
	{
		TArray<FString> Out;
		FString Text;
		TSharedPtr<FJsonObject> O;
		if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("FaceIDs.json")))
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) && O.IsValid())
		{
			for (const auto& KV : O->Values) if (!KV.Key.StartsWith(TEXT("_"))) Out.Add(KV.Key);
		}
		// Unit_* first, then the fixed characters (as in the MOD guide)
		Out.StableSort([](const FString& A, const FString& B) { return A.StartsWith(TEXT("Unit_")) && !B.StartsWith(TEXT("Unit_")); });
		return Out;
	}
}

// =====================================================================================================================
// The editor widget
// =====================================================================================================================

class SHistoryModLookEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SHistoryModLookEditor) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ThumbnailPool = MakeShared<FAssetThumbnailPool>(256);
		DollBrush = FileBrush(PluginResources() / TEXT("Doll.png"), FVector2D(260, 520));
		BaseFaces = LoadBaseFaces();
		RefreshModList();

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(6)
			[
				MakeToolbar()
			]
			+ SVerticalBox::Slot().FillHeight(1.f)
			[
				SNew(SSplitter).Orientation(Orient_Vertical)
				+ SSplitter::Slot().Value(0.8f)
				[
					SNew(SSplitter)
					+ SSplitter::Slot().Value(0.22f)
					[
						SNew(SBorder).Padding(4).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight().Padding(2)
							[
								SAssignNew(ListHeader, STextBlock).Font(FAppStyle::GetFontStyle("BoldFont"))
							]
							+ SVerticalBox::Slot().FillHeight(1.f)
							[
								SAssignNew(RowList, SListView<TSharedPtr<FString>>)
								.ListItemsSource(&RowItems)
								.SelectionMode(ESelectionMode::Single)
								.OnGenerateRow(this, &SHistoryModLookEditor::MakeRowItem)
								.OnSelectionChanged(this, &SHistoryModLookEditor::OnRowSelected)
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
							[
								SNew(SWrapBox).UseAllottedSize(true)
								+ SWrapBox::Slot().Padding(2)[ SNew(SButton).Text(LOCTEXT("Add", "Add")).OnClicked(this, &SHistoryModLookEditor::OnAdd) ]
								+ SWrapBox::Slot().Padding(2)[ SNew(SButton).Text(LOCTEXT("Duplicate", "Duplicate")).IsEnabled_Lambda([this] { return !Selected.IsEmpty(); }).OnClicked(this, &SHistoryModLookEditor::OnDuplicate) ]
								+ SWrapBox::Slot().Padding(2)[ SNew(SButton).Text(LOCTEXT("Delete", "Delete")).IsEnabled_Lambda([this] { return !Selected.IsEmpty(); }).OnClicked(this, &SHistoryModLookEditor::OnDelete) ]
							]
						]
					]
					+ SSplitter::Slot().Value(0.78f)
					[
						SAssignNew(Body, SBox)
					]
				]
				+ SSplitter::Slot().Value(0.2f)
				[
					SNew(SBorder).Padding(4).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).Text(LOCTEXT("Issues", "Check results (shown after Save or Check)"))
						]
						+ SVerticalBox::Slot().FillHeight(1.f)
						[
							SAssignNew(IssueList, SListView<TSharedPtr<FHistoryMarkerIssue>>)
							.ListItemsSource(&IssueItems)
							.OnGenerateRow(this, &SHistoryModLookEditor::MakeIssueItem)
						]
					]
				]
			]
		];

		if (Mods.Num() > 0) SelectMod(*Mods[0]);
		else RebuildAll();
	}

	/** Called when the tab is about to close: ask about unsaved changes. */
	bool CanClose()
	{
		return ConfirmDiscard();
	}

	/**
	 * Kit maintenance (screenshots and the HANDOFF self-test): does what the buttons, drops and the .glb... file choice do,
	 * with the same checks. One command per call, the editor redraws between calls. Returns a line for the log.
	 */
	/** The MOD chosen in the "MOD" box at the top (empty when none): the initial choice of Package MOD... / Check MOD Assets. */
	FString GetSelectedMod() const { return CurrentMod.IsValid() ? *CurrentMod : FString(); }

	FString ShotCommand(const TArray<FString>& A)
	{
		const FString C = A.Num() ? A[0] : FString();
		auto Arg = [&A](int32 i) { return A.IsValidIndex(i) ? A[i] : FString(); };
		const FString Mod = CurrentMod.IsValid() ? *CurrentMod : FString();
		if (C == TEXT("mod")) { RefreshModList(); SelectMod(Arg(1), true); return CurrentMod.IsValid() ? *CurrentMod : FString(TEXT("no MOD")); }
		if (C == TEXT("tab")) { SwitchTab(Arg(1) == TEXT("unit")); return bUnitTab ? TEXT("unit tab") : TEXT("soldier tab"); }
		if (C == TEXT("gender")) { Gender = Arg(1) == TEXT("male") ? EGender::Male : Arg(1) == TEXT("female") ? EGender::Female : EGender::All; RebuildBody(); return Arg(1); }
		if (C == TEXT("add"))
		{
			if (!bUnitTab) { OnAdd(); return TEXT("added ") + Selected; }
			const FString Face = Arg(1);
			if (!Data.FindUnit(Face)) { FUnitLook U; U.Face = Face; Data.Units.Add(U); Data.bUnitsDirty = true; }
			Selected = Face;
			RebuildAll();
			return TEXT("added ") + Face;
		}
		if (C == TEXT("select")) { Selected = Arg(1); RebuildAll(); return Selected; }
		if (C == TEXT("drop") || C == TEXT("dragtest"))
		{
			const FName Part(*Arg(1));
			const ESlotKind K = Part == "Weapon" ? ESlotKind::Weapon : Part == "Shield" ? ESlotKind::Shield : Part == "Hair" ? ESlotKind::Hair : ESlotKind::HumanPart;
			const FAssetData Asset = FindAsset(Arg(2));
			if (!Asset.IsValid()) return TEXT("asset not found: ") + Arg(2);
			FText WhyT;
			if (!Acceptable(Asset, K, Mod, WhyT)) return TEXT("REFUSED while dragging: ") + WhyT.ToString();
			if (C == TEXT("dragtest")) return TEXT("accepted while dragging");
			FString Why;
			if ((K == ESlotKind::HumanPart || K == ESlotKind::Hair) && !CheckHumanPart(Asset, Why)) return TEXT("REFUSED on drop: ") + Why;
			FMeshRef* X = ShotPart(Part);
			if (!X) return TEXT("no row selected");
			X->Mesh = JsonPathOf(Asset);
			X->Materials.Reset();
			MarkDirty();
			RebuildBody();
			return TEXT("set ") + X->Mesh;
		}
		if (C == TEXT("mat"))
		{
			FMeshRef* X = ShotPart(FName(*Arg(1)));
			const int32 I = FCString::Atoi(*Arg(2));
			const FAssetData M = FindAsset(Arg(3));
			FText W;
			if (!X || !M.IsValid()) return TEXT("no part / material not found");
			if (!Acceptable(M, ESlotKind::Material, Mod, W)) return TEXT("REFUSED while dragging: ") + W.ToString();
			if (X->Materials.Num() <= I) X->Materials.SetNum(I + 1);
			X->Materials[I] = JsonPathOf(M);
			MarkDirty();
			RebuildBody();
			return FString::Printf(TEXT("material %d = %s"), I, *X->Materials[I]);
		}
		if (C == TEXT("glb"))
		{
			FString Rel;
			if (!GlbRelative(Arg(2), Rel)) return TEXT("REFUSED: put the .glb inside the MOD folder first: ") + Data.FilesDir;
			FMeshRef* X = ShotPart(FName(*Arg(1)));
			if (!X) return TEXT("no row selected");
			X->Mesh = Rel;
			X->Materials.Reset();
			MarkDirty();
			RebuildBody();
			return TEXT("set ") + Rel;
		}
		if (C == TEXT("type")) { Data.AssignType(Arg(1), Selected, true); RebuildBody(); return TEXT("type ") + Arg(1) + TEXT(" -> ") + Selected; }
		if (C == TEXT("skill")) { if (FSoldierTemplate* T = Data.FindSoldier(Selected)) { T->AttackSkill = Arg(1); MarkDirty(); RebuildBody(); return Arg(1); } return TEXT("no template"); }
		if (C == TEXT("haircolor")) { if (FUnitLook* U = Data.FindUnit(Selected)) { U->HairColor = Arg(1); Data.bUnitsDirty = true; RebuildBody(); return Arg(1); } return TEXT("no character"); }
		if (C == TEXT("hairname")) { if (FUnitLook* U = Data.FindUnit(Selected)) { U->Hair.Mesh = Arg(1); U->Hair.Materials.Reset(); Data.bUnitsDirty = true; RebuildBody(); return Arg(1); } return TEXT("no character"); }
		if (C == TEXT("save")) return SaveNow() ? TEXT("saved") : TEXT("save refused");
		if (C == TEXT("reload")) { SelectMod(Mod, true); return TEXT("reloaded"); }
		if (C == TEXT("dirty")) return Data.IsDirty() ? TEXT("dirty") : TEXT("clean");
		if (C == TEXT("confirm"))
		{
			// What switching the MOD or closing the tab does first (the question is a modal message box; unattended runs answer it with its default).
			if (!Data.IsDirty()) return TEXT("no unsaved changes: no question");
			return FString::Printf(TEXT("unsaved changes: asks \"There are unsaved changes. Save them?\" (Yes / No / Cancel); answered %s"), ConfirmDiscard() ? TEXT("go on") : TEXT("stay"));
		}
		if (C == TEXT("issues"))
		{
			TArray<FString> L;
			for (const TSharedPtr<FHistoryMarkerIssue>& I : IssueItems) L.Add(I->Code);
			return FString::Join(L, TEXT(" "));
		}
		if (C == TEXT("facepicker")) { ShotFacePicker(); return TEXT("face picker shown"); }
		return TEXT("unknown command ") + C;
	}

	/** The face picker window opened by ShotCommand facepicker (not modal), or null. */
	TSharedPtr<SWindow> ShotPickerWindow;

private:
	// ---- state ------------------------------------------------------------------------------------------------------
	FModLooks Data;
	bool bUnitTab = false;
	EGender Gender = EGender::All;
	FString Selected;                                    // template name / face of the selected row
	TArray<TSharedPtr<FString>> Mods;
	TSharedPtr<FString> CurrentMod;
	TArray<TSharedPtr<FString>> RowItems;
	TArray<TSharedPtr<FHistoryMarkerIssue>> IssueItems;
	TArray<FString> BaseFaces;
	/** Options of the AttackSkill combo ("" = none, then AttackSkills.json). */
	TArray<TSharedPtr<FString>> SkillOptions;
	TArray<TSharedPtr<FString>> FromOptions;             // soldier types for From
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;
	TSharedPtr<FSlateImageBrush> DollBrush;
	TMap<FString, TSharedPtr<FSlateImageBrush>> FaceBrushes;

	TSharedPtr<SComboBox<TSharedPtr<FString>>> ModCombo;
	TSharedPtr<STextBlock> ListHeader;
	TSharedPtr<SListView<TSharedPtr<FString>>> RowList;
	TSharedPtr<SBox> Body;
	TSharedPtr<SListView<TSharedPtr<FHistoryMarkerIssue>>> IssueList;

	// ---- toolbar ----------------------------------------------------------------------------------------------------

	TSharedRef<SWidget> MakeToolbar()
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
			[
				SNew(STextBlock).Text(LOCTEXT("Mod", "MOD"))
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)
			[
				SAssignNew(ModCombo, SComboBox<TSharedPtr<FString>>)
				.OptionsSource(&Mods)
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> S) { return SNew(STextBlock).Text(FText::FromString(*S)); })
				.OnSelectionChanged_Lambda([this](TSharedPtr<FString> S, ESelectInfo::Type Info)
				{
					if (S.IsValid() && Info != ESelectInfo::Direct && (!CurrentMod.IsValid() || *S != *CurrentMod)) SelectMod(*S);
				})
				[
					SNew(STextBlock).Text_Lambda([this] { return CurrentMod.IsValid() ? FText::FromString(*CurrentMod) : LOCTEXT("NoMod", "(no MOD: make one with New MOD...)"); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SCheckBox).Style(FAppStyle::Get(), "RadioButton")
				.IsChecked_Lambda([this] { return bUnitTab ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SwitchTab(false); })
				[ SNew(STextBlock).Text(LOCTEXT("TabSoldier", "Soldier templates (SoldierLookTemplate.json)")) ]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(12, 2, 2, 2)
			[
				SNew(SCheckBox).Style(FAppStyle::Get(), "RadioButton")
				.IsChecked_Lambda([this] { return bUnitTab ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SwitchTab(true); })
				[ SNew(STextBlock).Text(LOCTEXT("TabUnit", "Named characters (UnitLookTemplate.json)")) ]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNullWidget::NullWidget
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton).Text_Lambda([this] { return Data.IsDirty() ? LOCTEXT("SaveDirty", "Save *") : LOCTEXT("Save", "Save"); })
				.ToolTipText(LOCTEXT("SaveTip", "Writes the JSON files into the MOD folder (ModFiles), then checks them"))
				.IsEnabled_Lambda([this] { return CurrentMod.IsValid(); })
				.OnClicked(this, &SHistoryModLookEditor::OnSave)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton).Text(LOCTEXT("Check", "Check"))
				.ToolTipText(LOCTEXT("CheckTip", "Runs the kit's check on the saved files (same as Check MOD Assets, look items only)"))
				.IsEnabled_Lambda([this] { return CurrentMod.IsValid(); })
				.OnClicked_Lambda([this] { RunCheck(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton).Text(LOCTEXT("Revert", "Reload"))
				.ToolTipText(LOCTEXT("RevertTip", "Reads the files again (unsaved changes are lost)"))
				.IsEnabled_Lambda([this] { return CurrentMod.IsValid(); })
				.OnClicked_Lambda([this] { if (ConfirmDiscard()) SelectMod(*CurrentMod, true); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2)
			[
				SNew(SButton).Text(LOCTEXT("OpenFolder", "Open MOD Folder"))
				.IsEnabled_Lambda([this] { return CurrentMod.IsValid(); })
				.OnClicked_Lambda([this] { FPlatformProcess::ExploreFolder(*Data.FilesDir); return FReply::Handled(); })
			];
	}

	void RefreshModList()
	{
		Mods.Reset();
		for (const FString& M : FHistoryModKitTools::ListMods()) Mods.Add(MakeShared<FString>(M));
	}

	bool ConfirmDiscard()
	{
		if (!Data.IsDirty()) return true;
		const EAppReturnType::Type R = FMessageDialog::Open(EAppMsgType::YesNoCancel,
			LOCTEXT("Unsaved", "There are unsaved changes. Save them?"));
		if (R == EAppReturnType::Cancel) return false;
		if (R == EAppReturnType::Yes) return SaveNow();
		return true;
	}

	void SelectMod(const FString& Mod, bool bForce = false)
	{
		if (!bForce && !ConfirmDiscard())
		{
			if (ModCombo.IsValid() && CurrentMod.IsValid()) ModCombo->SetSelectedItem(CurrentMod);
			return;
		}
		for (const TSharedPtr<FString>& M : Mods) if (*M == Mod) CurrentMod = M;
		if (ModCombo.IsValid() && CurrentMod.IsValid()) ModCombo->SetSelectedItem(CurrentMod);
		Data.Load(Mod);
		FromOptions.Reset();
		for (const FString& T : Data.TypeOrder) FromOptions.Add(MakeShared<FString>(T));
		IssueItems.Reset();
		for (const FString& W : Data.LoadWarnings)
		{
			TSharedPtr<FHistoryMarkerIssue> I = MakeShared<FHistoryMarkerIssue>();
			I->Severity = EHistoryIssueSeverity::Warning;
			I->Code = TEXT("LOOK-EDITOR");
			I->Message = W;
			IssueItems.Add(I);
		}
		if (IssueList.IsValid()) IssueList->RequestListRefresh();
		Selected.Reset();
		RebuildAll();
	}

	void SwitchTab(bool bUnit)
	{
		if (bUnitTab == bUnit) return;
		bUnitTab = bUnit;
		Selected.Reset();
		RebuildAll();
	}

	// ---- row list ---------------------------------------------------------------------------------------------------

	void RebuildList()
	{
		RowItems.Reset();
		if (bUnitTab) for (const FUnitLook& U : Data.Units) RowItems.Add(MakeShared<FString>(U.Face));
		else for (const FSoldierTemplate& T : Data.Soldiers) RowItems.Add(MakeShared<FString>(T.Name));
		if (ListHeader.IsValid())
		{
			ListHeader->SetText(bUnitTab ? LOCTEXT("ListUnits", "Characters (by face)") : LOCTEXT("ListSoldiers", "Templates"));
		}
		if (RowList.IsValid())
		{
			RowList->RequestListRefresh();
			for (const TSharedPtr<FString>& I : RowItems)
			{
				if (I->Equals(Selected, ESearchCase::IgnoreCase)) RowList->SetSelection(I, ESelectInfo::Direct);
			}
		}
	}

	TSharedRef<ITableRow> MakeRowItem(TSharedPtr<FString> Item, const TSharedRef<STableViewBase>& Owner)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		if (bUnitTab)
		{
			Row->AddSlot().AutoWidth().Padding(0, 1, 6, 1)[ SNew(SBox).WidthOverride(32).HeightOverride(32)[ MakeFaceImage(*Item, 32) ] ];
		}
		Row->AddSlot().VAlign(VAlign_Center)[ SNew(STextBlock).Text(FText::FromString(*Item)) ];
		return SNew(STableRow<TSharedPtr<FString>>, Owner)[ Row ];
	}

	void OnRowSelected(TSharedPtr<FString> Item, ESelectInfo::Type Info)
	{
		if (Info == ESelectInfo::Direct) return;
		Selected = Item.IsValid() ? *Item : FString();
		RebuildBody();
	}

	FReply OnAdd()
	{
		if (!CurrentMod.IsValid()) return FReply::Handled();
		if (bUnitTab)
		{
			FString Face;
			if (!PickFace(Face)) return FReply::Handled();
			if (!Data.FindUnit(Face))
			{
				FUnitLook U;
				U.Face = Face;
				Data.Units.Add(U);
				Data.bUnitsDirty = true;
			}
			Selected = Face;
		}
		else
		{
			FSoldierTemplate T;
			T.Name = Data.UniqueSoldierName(*CurrentMod + TEXT("_Template"));
			Data.Soldiers.Add(T);
			Data.bSoldiersDirty = true;
			Selected = T.Name;
		}
		RebuildAll();
		return FReply::Handled();
	}

	FReply OnDuplicate()
	{
		if (bUnitTab)
		{
			const FUnitLook* Src = Data.FindUnit(Selected);
			FString Face;
			if (!Src || !PickFace(Face)) return FReply::Handled();
			FUnitLook Copy = *Src;
			Copy.Face = Face;
			Copy.Original.Reset();
			if (FUnitLook* Same = Data.FindUnit(Face)) *Same = Copy;
			else Data.Units.Add(Copy);
			Data.bUnitsDirty = true;
			Selected = Face;
		}
		else if (const FSoldierTemplate* Src = Data.FindSoldier(Selected))
		{
			FSoldierTemplate Copy = *Src;
			Copy.Name = Data.UniqueSoldierName(Src->Name);
			Copy.Original.Reset();
			Data.Soldiers.Add(Copy);
			Data.bSoldiersDirty = true;
			Selected = Copy.Name;
		}
		RebuildAll();
		return FReply::Handled();
	}

	FReply OnDelete()
	{
		if (Selected.IsEmpty()) return FReply::Handled();
		if (FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(LOCTEXT("DeleteQ", "Delete \"{0}\"? (The file changes when you Save.)"), FText::FromString(Selected))) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}
		if (bUnitTab)
		{
			Data.Units.RemoveAll([this](const FUnitLook& U) { return U.Face.Equals(Selected, ESearchCase::IgnoreCase); });
			Data.bUnitsDirty = true;
		}
		else
		{
			Data.RemoveSoldier(Selected);
		}
		Selected.Reset();
		RebuildAll();
		return FReply::Handled();
	}

	void RebuildAll()
	{
		RebuildList();
		RebuildBody();
	}

	// ---- body -------------------------------------------------------------------------------------------------------

	void RebuildBody()
	{
		if (!Body.IsValid()) return;
		if (!CurrentMod.IsValid())
		{
			Body->SetContent(Message(LOCTEXT("NoModBody", "There is no MOD yet. Make one with History MOD Kit > New MOD... (choose \"Character / soldier looks\").")));
			return;
		}
		if (Selected.IsEmpty())
		{
			Body->SetContent(Message(bUnitTab
				? LOCTEXT("PickUnit", "Choose a character on the left, or press Add and choose a face. One row = one face; the look is used on the field and on the battlefield.")
				: LOCTEXT("PickSoldier", "Choose a template on the left, or press Add. A template is a set of parts; then tick the soldier types that use it.")));
			return;
		}
		Body->SetContent(SNew(SScrollBox) + SScrollBox::Slot().Padding(8)[ bUnitTab ? MakeUnitBody() : MakeSoldierBody() ]);
	}

	static TSharedRef<SWidget> Message(const FText& T)
	{
		return SNew(SBox).Padding(16)[ SNew(STextBlock).AutoWrapText(true).Text(T) ];
	}

	static TSharedRef<SWidget> Heading(const FText& T)
	{
		return SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)).Text(T);
	}

	static TSharedRef<SWidget> Hint(const FText& T)
	{
		return SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(T);
	}

	void MarkDirty()
	{
		if (bUnitTab) Data.bUnitsDirty = true;
		else Data.bSoldiersDirty = true;
	}

	// ---- soldier template -------------------------------------------------------------------------------------------

	TSharedRef<SWidget> MakeSoldierBody()
	{
		FSoldierTemplate* T = Data.FindSoldier(Selected);
		if (!T) return Message(LOCTEXT("Gone", "This row no longer exists."));
		const FString Name = T->Name;
		auto Get = [this, Name]() { return Data.FindSoldier(Name); };

		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);

		// name + From
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[ SNew(STextBlock).Text(LOCTEXT("TName", "Template name")) ]
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 16, 0)
			[
				SNew(SEditableTextBox).Text(FText::FromString(Name))
				.ToolTipText(LOCTEXT("TNameTip", "Shared by every MOD, so start it with your MOD name"))
				.OnTextCommitted_Lambda([this, Name](const FText& NewText, ETextCommit::Type)
				{
					const FString N = NewText.ToString().TrimStartAndEnd();
					if (N == Name) return;
					if (Data.RenameSoldier(Name, N)) { Selected = N; RebuildAll(); }
					else FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("RenameFail", "That name is empty or already used."));
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[ SNew(STextBlock).Text(LOCTEXT("From", "Borrow the look of (From)")) ]
			+ SHorizontalBox::Slot().FillWidth(1.f)[ MakeTypeCombo([Get]() { FSoldierTemplate* X = Get(); return X ? X->From : FString(); },
				[this, Get](const FString& S) { if (FSoldierTemplate* X = Get()) { X->From = S; MarkDirty(); } }, true) ]
		];
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
		[
			Hint(LOCTEXT("FromHint", "From: the soldier keeps that base soldier's parts, and only the slots you fill below are replaced (weapons are not borrowed). Empty slots = the original look of the soldier type."))
		];

		if (T->HasCreature())
		{
			V->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(SBorder).Padding(6).BorderBackgroundColor(FLinearColor(0.6f, 0.4f, 0.1f))
				[ SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("CreatureOn", "This template has a Creature, so the parts below are not used in the game (the creature replaces the whole soldier).")) ]
			];
		}

		// gender switch
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[ SNew(STextBlock).Text(LOCTEXT("PartsFor", "Parts for")) ]
			+ GenderButton(EGender::All, LOCTEXT("GAll", "Everyone"))
			+ GenderButton(EGender::Male, LOCTEXT("GMale", "Men only"))
			+ GenderButton(EGender::Female, LOCTEXT("GFemale", "Women only"))
		];
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
		[
			Hint(LOCTEXT("GenderHint", "\"Men only\" / \"Women only\" parts win over \"Everyone\" for that gender."))
		];

		// doll
		const int32 G = (int32)Gender;
		V->AddSlot().AutoHeight()
		[
			MakeDoll(SoldierPartNames(), [Get, G](FName Part) -> FMeshRef* { FSoldierTemplate* X = Get(); return X ? &X->Parts[G].FindOrAdd(Part) : nullptr; },
				[Get, G](FName Part) { if (FSoldierTemplate* X = Get()) X->Parts[G].Remove(Part); })
		];

		// soldier types
		V->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[ MakeTypeAssignments(Name) ];

		// horse / creature / attack / vehicle
		V->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[ MakeHorseArea(Get) ];
		V->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[ MakeCreatureArea(Get) ];
		V->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[ MakeAttackVehicleArea(Get) ];
		return V;
	}

	SHorizontalBox::FSlot::FSlotArguments GenderButton(EGender G, const FText& Label)
	{
		return MoveTemp(SHorizontalBox::Slot().AutoWidth().Padding(2)
		[
			SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox")
			.IsChecked_Lambda([this, G] { return Gender == G ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, G](ECheckBoxState) { Gender = G; RebuildBody(); })
			[ SNew(SBox).Padding(FMargin(8, 2))[ SNew(STextBlock).Text(Label) ] ]
		]);
	}

	/** Combo box of soldier types (base + MOD) with free typing. */
	TSharedRef<SWidget> MakeTypeCombo(TFunction<FString()> Getter, TFunction<void(const FString&)> Setter, bool bAllowEmpty)
	{
		TSharedPtr<SEditableTextBox> Box;
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SAssignNew(Box, SEditableTextBox).Text_Lambda([Getter] { return FText::FromString(Getter()); })
				.HintText(bAllowEmpty ? LOCTEXT("FromNone", "(none)") : FText())
				.OnTextCommitted_Lambda([Setter](const FText& T, ETextCommit::Type) { Setter(T.ToString().TrimStartAndEnd()); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SComboBox<TSharedPtr<FString>>)
				.OptionsSource(&FromOptions)
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> S) { return SNew(STextBlock).Text(FText::FromString(*S)); })
				.OnSelectionChanged_Lambda([Setter](TSharedPtr<FString> S, ESelectInfo::Type Info) { if (S.IsValid() && Info != ESelectInfo::Direct) Setter(*S); })
				[ SNew(STextBlock).Text(LOCTEXT("PickType", "Choose...")) ]
			];
	}

	/** Doll in the middle, part slots in two columns. */
	TSharedRef<SWidget> MakeDoll(const TArray<FName>& Parts, TFunction<FMeshRef*(FName)> GetPart, TFunction<void(FName)> ClearPart)
	{
		static const TArray<FName> LeftOrder = { "Helmet", "Chest", "Arms", "Hands", "Pants", "Boots" };
		TSharedRef<SVerticalBox> Left = SNew(SVerticalBox);
		TSharedRef<SVerticalBox> Right = SNew(SVerticalBox);
		for (const FName& P : Parts)
		{
			const ESlotKind K = P == "Weapon" ? ESlotKind::Weapon : P == "Shield" ? ESlotKind::Shield : ESlotKind::HumanPart;
			TSharedRef<SVerticalBox>& Column = LeftOrder.Contains(P) ? Left : Right;
			Column->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[ MakeMeshSlot(PartLabel(P), K, [GetPart, P]() { return GetPart(P); }, [ClearPart, P]() { ClearPart(P); }) ];
		}
		// How to fill a slot, said once above the slots (the empty slots only show a short reminder).
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
			[
				Hint(LOCTEXT("PartsGuide", "To fill a slot: drop a Skeletal Mesh with the History body bones (the same bones as HistoryBody_Reference.glb) on a body part, or choose a .glb file in the MOD folder with \".glb...\". Weapon and Shield take a Static Mesh or a .glb without bones. Materials (optional): drop a material on a slot only where you want to replace the mesh's own material; (original) keeps the mesh's own material and Clear goes back to it."))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).MaxWidth(360)[ Left ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(12, 0).VAlign(VAlign_Top)
			[
				SNew(SBox).WidthOverride(170).HeightOverride(340)[ DollBrush.IsValid() ? StaticCastSharedRef<SWidget>(SNew(SImage).Image(DollBrush.Get())) : SNullWidget::NullWidget ]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).MaxWidth(360)[ Right ]
			];
	}

	static FText PartLabel(FName P)
	{
		if (P == "Head")   return LOCTEXT("PHead", "Head (head and neck; skin = its material)"); // 12/11 (owner): was Body (the game's CharacterMesh0 is the head and neck only)
		if (P == "Helmet") return LOCTEXT("PHelmet", "Helmet");
		if (P == "Chest")  return LOCTEXT("PChest", "Chest");
		if (P == "Pants")  return LOCTEXT("PPants", "Pants");
		if (P == "Boots")  return LOCTEXT("PBoots", "Boots");
		if (P == "Hands")  return LOCTEXT("PHands", "Hands");
		if (P == "Arms")   return LOCTEXT("PArms", "Arms");
		if (P == "Cape")   return LOCTEXT("PCape", "Cape");
		if (P == "Weapon") return LOCTEXT("PWeapon", "Weapon (boneless; on archers this is the bow; a Muzzle socket = where shots start)");
		if (P == "Shield") return LOCTEXT("PShield", "Shield");
		return FText::FromName(P);
	}

	/** One mesh slot: drop area with thumbnail, .glb button, clear button, and one small drop box per material slot. */
	TSharedRef<SWidget> MakeMeshSlot(const FText& Label, ESlotKind Kind, TFunction<FMeshRef*()> Get, TFunction<void()> Clear)
	{
		const FMeshRef* M = Get();
		const FMeshRef Now = M ? *M : FMeshRef();
		if (M && M->IsEmpty()) Clear(); // FindOrAdd made an empty entry: drop it again
		const FString Mod = CurrentMod.IsValid() ? *CurrentMod : FString();

		TSharedRef<SHorizontalBox> Header = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[ SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).AutoWrapText(true).Text(Label) ];
		if (AllowsGlb(Kind))
		{
			Header->AddSlot().AutoWidth().Padding(2, 0)
			[
				SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").Text(LOCTEXT("Glb", ".glb..."))
				.ToolTipText(LOCTEXT("GlbTip", "Use a .glb file in the MOD folder (ModFiles) instead of an asset"))
				.OnClicked_Lambda([this, Get, Clear]()
				{
					FString Rel;
					FMeshRef* X = Get();
					if (ChooseGlb(Rel) && X) { X->Mesh = Rel; X->Materials.Reset(); MarkDirty(); RebuildBody(); }
					else if (X && X->IsEmpty()) Clear(); // only the empty entry Get() made
					return FReply::Handled();
				})
			];
		}
		Header->AddSlot().AutoWidth().Padding(2, 0)
		[
			SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").Text(LOCTEXT("Clear", "Clear"))
			.IsEnabled(!Now.IsEmpty())
			.OnClicked_Lambda([this, Clear]() { Clear(); MarkDirty(); RebuildBody(); return FReply::Handled(); })
		];

		// main drop area
		TSharedRef<SWidget> Content = Now.IsEmpty()
			? StaticCastSharedRef<SWidget>(SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(DropHint(Kind)))
			: Now.IsGlb()
				? StaticCastSharedRef<SWidget>(SNew(STextBlock).Text(FText::Format(LOCTEXT("GlbFile", ".glb: {0}"), FText::FromString(Now.Mesh))))
				: StaticCastSharedRef<SWidget>(SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[ Thumb(Now.Mesh, 48) ]
					+ SHorizontalBox::Slot().VAlign(VAlign_Center)[ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(ShortName(Now.Mesh))).ToolTipText(FText::FromString(Now.Mesh)) ]);

		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ Header ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
			[
				SNew(SAssetDropTarget)
				.bSupportsMultiDrop(false)
				.OnAreAssetsAcceptableForDropWithReason_Lambda([Kind, Mod](TArrayView<FAssetData> Assets, FText& Why)
				{
					return Assets.Num() == 1 && Acceptable(Assets[0], Kind, Mod, Why);
				})
				.OnAssetsDropped_Lambda([this, Kind, Get, Clear](const FDragDropEvent&, TArrayView<FAssetData> Assets)
				{
					if (Assets.Num() != 1) return;
					FString Why;
					if ((Kind == ESlotKind::HumanPart || Kind == ESlotKind::Hair) && !CheckHumanPart(Assets[0], Why))
					{
						if (FMeshRef* X = Get(); X && X->IsEmpty()) Clear(); // keep what was there
						FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Why));
						return;
					}
					if (FMeshRef* X = Get())
					{
						X->Mesh = JsonPathOf(Assets[0]);
						X->Materials.Reset();
						MarkDirty();
					}
					RebuildBody();
				})
				[
					SNew(SBorder).Padding(6).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
					[ SNew(SBox).MinDesiredHeight(52).VAlign(VAlign_Center)[ Content ] ]
				]
			];

		// material slots (assets only; a .glb carries its own materials)
		if (!Now.IsEmpty() && !Now.IsGlb())
		{
			const int32 N = MaterialSlotCount(Now.Mesh);
			if (N > 0)
			{
				TSharedRef<SWrapBox> Mats = SNew(SWrapBox).UseAllottedSize(true);
				for (int32 i = 0; i < N; ++i)
				{
					const FString Cur = Now.Materials.IsValidIndex(i) ? Now.Materials[i] : FString();
					const FString SlotName = MaterialSlotName(Now.Mesh, i);
					Mats->AddSlot().Padding(0, 0, 4, 4)[ MakeMaterialBox(i, SlotName, Cur, Get) ];
				}
				Box->AddSlot().AutoHeight().Padding(0, 2, 0, 0)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[ Hint(LOCTEXT("MatHint", "Materials (optional):")) /* addendum 28: the explanation is said once in the guide above */ ]
					+ SVerticalBox::Slot().AutoHeight()[ Mats ]
				];
			}
		}
		return SNew(SBorder).Padding(6).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))[ Box ];
	}

	TSharedRef<SWidget> MakeMaterialBox(int32 Index, const FString& SlotName, const FString& Cur, TFunction<FMeshRef*()> Get)
	{
		const FString Mod = CurrentMod.IsValid() ? *CurrentMod : FString();
		const FText Tip = FText::Format(LOCTEXT("MatTip", "Slot {0} {1}\n{2}"), FText::AsNumber(Index), FText::FromString(SlotName),
			Cur.IsEmpty() ? LOCTEXT("MatOwn", "(the mesh's own material)") : FText::FromString(Cur));
		return SNew(SAssetDropTarget)
			.bSupportsMultiDrop(false)
			.OnAreAssetsAcceptableForDropWithReason_Lambda([Mod](TArrayView<FAssetData> Assets, FText& Why)
			{
				return Assets.Num() == 1 && Acceptable(Assets[0], ESlotKind::Material, Mod, Why);
			})
			.OnAssetsDropped_Lambda([this, Index, Get](const FDragDropEvent&, TArrayView<FAssetData> Assets)
			{
				if (FMeshRef* X = Get(); X && Assets.Num() == 1)
				{
					if (X->Materials.Num() <= Index) X->Materials.SetNum(Index + 1);
					X->Materials[Index] = JsonPathOf(Assets[0]);
					MarkDirty();
				}
				RebuildBody();
			})
			[
				SNew(SBorder).Padding(2).ToolTipText(Tip).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
				[
					// Fixed width and full-width rows: the "Slot N" text is centred over the box, not over its own width.
					SNew(SBox).WidthOverride(68)
					[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Fill)
					[
						SNew(STextBlock).Justification(ETextJustify::Center).Font(FAppStyle::GetFontStyle("SmallFont")).Text(FText::Format(LOCTEXT("MatSlotN", "Slot {0}"), FText::AsNumber(Index)))
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Fill)
					[
						SNew(SBox).HeightOverride(40).HAlign(HAlign_Center).VAlign(VAlign_Center)
						[
							Cur.IsEmpty() ? StaticCastSharedRef<SWidget>(SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont")).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Text(LOCTEXT("MatOwnShort", "(original)"))) : Thumb(Cur, 40)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").Visibility(Cur.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
						.Text(LOCTEXT("MatX", "Clear")).ToolTipText(LOCTEXT("MatXTip", "Back to the mesh's own material"))
						.OnClicked_Lambda([this, Index, Get]()
						{
							if (FMeshRef* X = Get(); X && X->Materials.IsValidIndex(Index)) { X->Materials[Index].Reset(); X->TrimMaterials(); MarkDirty(); }
							RebuildBody();
							return FReply::Handled();
						})
					]
					]
				]
			];
	}

	static FText DropHint(ESlotKind K)
	{
		switch (K)
		{
		// Doll slots: short (the full rule is said once above the slots, PartsGuide).
		case ESlotKind::HumanPart:   return LOCTEXT("DHuman", "Drop a mesh or choose a .glb");
		case ESlotKind::Weapon:      return LOCTEXT("DWeapon", "Drop a mesh or choose a .glb");
		case ESlotKind::Shield:      return LOCTEXT("DShield", "Drop a mesh or choose a .glb");
		case ESlotKind::Hair:        return LOCTEXT("DHair", "Drop a Skeletal Mesh or choose a .glb (History body bones), or type a base hair name below");
		case ESlotKind::Vehicle:     return LOCTEXT("DVehicle", "Drop a Static Mesh or choose a .glb without bones (front = +Y)");
		case ESlotKind::OwnSkeleton: return LOCTEXT("DOwn", "Drop a Skeletal Mesh (its own skeleton)");
		case ESlotKind::Anim:        return LOCTEXT("DAnim", "Drop an Animation Sequence");
		case ESlotKind::DataAsset:   return LOCTEXT("DData", "Drop the AI skill data asset (DA_AISkills)");
		default:                     return LOCTEXT("DDefault", "Drop an asset");
		}
	}

	/** Mannequin bone rule on drop (loads the mesh). */
	bool CheckHumanPart(const FAssetData& A, FString& OutWhy)
	{
		const USkeletalMesh* Mesh = Cast<USkeletalMesh>(A.GetAsset());
		if (!Mesh) { OutWhy = TEXT("Could not load the mesh."); return false; }
		FString Why;
		if (!FHistoryModKitTools::CheckSkeletonAgainstMannequin(Mesh->GetSkeleton(), Why))
		{
			OutWhy = FString::Printf(TEXT("%s cannot be used as a body part: %s\nImport body parts onto the MOD's mannequin skeleton (History MOD Kit > Add to This MOD... > Character / soldier looks)."), *A.AssetName.ToString(), *Why);
			return false;
		}
		return true;
	}

	TSharedRef<SWidget> Thumb(const FString& Path, int32 Size)
	{
		const FAssetData A = FindAsset(Path);
		if (!A.IsValid())
		{
			return SNew(SBox).WidthOverride(Size).HeightOverride(Size).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[ SNew(STextBlock).ColorAndOpacity(FLinearColor(1.f, 0.4f, 0.3f)).Text(LOCTEXT("Missing", "?")).ToolTipText(FText::Format(LOCTEXT("MissingTip", "Not found: {0}"), FText::FromString(Path))) ];
		}
		TSharedRef<FAssetThumbnail> T = MakeShared<FAssetThumbnail>(A, Size, Size, ThumbnailPool);
		return SNew(SBox).WidthOverride(Size).HeightOverride(Size)[ T->MakeThumbnailWidget() ];
	}

	static FString ShortName(const FString& Path)
	{
		FString L, R;
		return Path.Split(TEXT("."), &L, &R, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? R : Path;
	}

	/** File dialog for a .glb inside ModFiles; OutRel = path relative to ModFiles with / separators. */
	bool ChooseGlb(FString& OutRel)
	{
		IDesktopPlatform* DP = FDesktopPlatformModule::Get();
		if (!DP) return false;
		TArray<FString> Files;
		const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
		if (!DP->OpenFileDialog(Parent, TEXT("Choose a .glb in the MOD folder"), Data.FilesDir, TEXT(""), TEXT("glTF Binary (*.glb)|*.glb"), EFileDialogFlags::None, Files) || Files.Num() == 0)
		{
			return false;
		}
		if (!GlbRelative(Files[0], OutRel))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("GlbOutside", "Put the .glb inside the MOD folder first:\n{0}\n(sub-folders such as Meshes/ are fine)."), FText::FromString(Data.FilesDir)));
			return false;
		}
		return true;
	}

	/** A chosen .glb file -> its path relative to ModFiles (false when it is outside). */
	bool GlbRelative(const FString& File, FString& OutRel) const
	{
		FString Abs = FPaths::ConvertRelativePathToFull(File);
		FString Root = FPaths::ConvertRelativePathToFull(Data.FilesDir) + TEXT("/");
		FPaths::NormalizeFilename(Abs);
		FPaths::NormalizeFilename(Root);
		if (!Abs.StartsWith(Root, ESearchCase::IgnoreCase)) return false;
		OutRel = Abs.RightChop(Root.Len());
		return true;
	}

	/** The mesh entry a slot of the selected row edits (soldier: the parts of the current gender). */
	FMeshRef* ShotPart(FName Part)
	{
		if (bUnitTab)
		{
			FUnitLook* U = Data.FindUnit(Selected);
			if (!U) return nullptr;
			return Part == "Hair" ? &U->Hair : &U->Parts.FindOrAdd(Part);
		}
		FSoldierTemplate* T = Data.FindSoldier(Selected);
		return T ? &T->Parts[(int32)Gender].FindOrAdd(Part) : nullptr;
	}

	// ---- soldier types ----------------------------------------------------------------------------------------------

	TSharedRef<SWidget> MakeTypeAssignments(const FString& Template)
	{
		TSharedRef<SWrapBox> Wrap = SNew(SWrapBox).UseAllottedSize(true);
		for (const FString& Type : Data.TypeOrder)
		{
			const FTypeAssignment& A = Data.Types[Type];
			const bool bOther = !A.Template.IsEmpty() && !A.Template.Equals(Template, ESearchCase::IgnoreCase);
			Wrap->AddSlot().Padding(0, 0, 12, 4)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, Type, Template] { return Data.Types[Type].Template.Equals(Template, ESearchCase::IgnoreCase) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, Type, Template](ECheckBoxState S) { Data.AssignType(Type, Template, S == ECheckBoxState::Checked); RebuildBody(); })
				.ToolTipText(bOther ? FText::Format(LOCTEXT("TypeOther", "Now uses \"{0}\". Ticking moves it to this template."), FText::FromString(A.Template)) : FText())
				[
					SNew(STextBlock).Text(FText::FromString(bOther ? FString::Printf(TEXT("%s (%s)"), *Type, *A.Template) : Type))
					.ColorAndOpacity(bOther ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground())
				]
			];
		}
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ Heading(LOCTEXT("UsedBy", "Soldier types that use this template")) ]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 4)[ Hint(LOCTEXT("UsedByHint", "Saved as SoldierLookOverride in the MOD's DT_SoldierTypeList JSON (Json/DT_SoldierTypeList.json when the type is not in any file yet). A type uses one template.")) ]
			+ SVerticalBox::Slot().AutoHeight()[ Wrap ];
	}

	// ---- horse / creature / attack / vehicle -----------------------------------------------------------------------

	TSharedRef<SWidget> MakeHorseArea(TFunction<FSoldierTemplate*()> Get)
	{
		FSoldierTemplate* T = Get();
		const bool bOpen = T && (!T->HorseFrom.IsEmpty() || !T->HorseMesh.IsEmpty() || T->HorseAnims.Num() > 0);
		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
		V->AddSlot().AutoHeight()[ Hint(LOCTEXT("HorseHint", "For cavalry types (騎兵 / 銃騎兵). Borrow another cavalry's horse with From, or drop your own horse (its own skeleton; Idle is then required). .glb cannot be used.")) ];
		V->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[ SNew(STextBlock).Text(LOCTEXT("HorseFrom", "Borrow the horse of (From)")) ]
			+ SHorizontalBox::Slot().FillWidth(1.f)[ MakeTypeCombo([Get] { FSoldierTemplate* X = Get(); return X ? X->HorseFrom : FString(); },
				[this, Get](const FString& S) { if (FSoldierTemplate* X = Get()) { X->HorseFrom = S; MarkDirty(); } }, true) ]
		];
		V->AddSlot().AutoHeight()[ MakeMeshSlot(LOCTEXT("HorseMesh", "Own horse mesh"), ESlotKind::OwnSkeleton,
			[Get]() { FSoldierTemplate* X = Get(); return X ? &X->HorseMesh : nullptr; }, [Get]() { if (FSoldierTemplate* X = Get()) X->HorseMesh = FMeshRef(); }) ];
		V->AddSlot().AutoHeight().Padding(0, 4)[ MakeAnims(HorseAnimNames(), [Get]() -> TMap<FName, FAnimRef>* { FSoldierTemplate* X = Get(); return X ? &X->HorseAnims : nullptr; }, false) ];
		return SNew(SExpandableArea).InitiallyCollapsed(!bOpen).AreaTitle(LOCTEXT("Horse", "Horse")).BodyContent()[ V ];
	}

	TSharedRef<SWidget> MakeCreatureArea(TFunction<FSoldierTemplate*()> Get)
	{
		FSoldierTemplate* T = Get();
		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
		V->AddSlot().AutoHeight()[ Hint(LOCTEXT("CreatureHint", "A non-human soldier (wolf, giant ...) on its own skeleton. Replaces the parts above; strength and movement stay those of the soldier type. Idle is required. .glb cannot be used.")) ];
		V->AddSlot().AutoHeight().Padding(0, 4)[ MakeMeshSlot(LOCTEXT("CreatureMesh", "Creature mesh"), ESlotKind::OwnSkeleton,
			[Get]() { FSoldierTemplate* X = Get(); return X ? &X->CreatureMesh : nullptr; }, [Get]() { if (FSoldierTemplate* X = Get()) X->CreatureMesh = FMeshRef(); }) ];
		V->AddSlot().AutoHeight().Padding(0, 4)[ MakeAnims(CreatureAnimNames(), [Get]() -> TMap<FName, FAnimRef>* { FSoldierTemplate* X = Get(); return X ? &X->CreatureAnims : nullptr; }, true) ];
		return SNew(SExpandableArea).InitiallyCollapsed(!(T && T->HasCreature())).AreaTitle(LOCTEXT("Creature", "Creature (non-human soldier)")).BodyContent()[ V ];
	}

	TSharedRef<SWidget> MakeAttackVehicleArea(TFunction<FSoldierTemplate*()> Get)
	{
		FSoldierTemplate* T = Get();
		const bool bOpen = T && (!T->AttackSkill.IsEmpty() || !T->Vehicle.IsEmpty());
		const FString Mod = CurrentMod.IsValid() ? *CurrentMod : FString();
		const FString Skill = T ? T->AttackSkill : FString();
		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
		V->AddSlot().AutoHeight()[ Heading(LOCTEXT("Attack", "Attack skill")) ];
		V->AddSlot().AutoHeight()[ Hint(LOCTEXT("AttackHint", "Choose one of the base game's attack skills (Config/HistoryModKit/AttackSkills.json). None = the soldier type's own attack. A MOD's own skill asset cannot be used.")) ];
		// Decision 49A: a base game skill by name, chosen from the list (no drop).
		SkillOptions.Reset();
		SkillOptions.Add(MakeShared<FString>());
		TSharedPtr<FString> SkillSel = SkillOptions[0];
		for (const FString& N : FHistoryModKitTools::GetBaseAttackSkills())
		{
			SkillOptions.Add(MakeShared<FString>(N));
			if (N.Equals(Skill, ESearchCase::IgnoreCase)) SkillSel = SkillOptions.Last();
		}
		if (!Skill.IsEmpty() && SkillSel == SkillOptions[0])
		{
			SkillOptions.Add(MakeShared<FString>(Skill)); // written by hand and not in the list: kept so it is not lost (Check reports it)
			SkillSel = SkillOptions.Last();
		}
		V->AddSlot().AutoHeight().Padding(0, 2)
		[
			SNew(SBox).WidthOverride(260).HAlign(HAlign_Left)
			[
				SNew(SComboBox<TSharedPtr<FString>>)
				.OptionsSource(&SkillOptions)
				.InitiallySelectedItem(SkillSel)
				.OnGenerateWidget_Lambda([](TSharedPtr<FString> O) { return SNew(STextBlock).Text(O->IsEmpty() ? LOCTEXT("SkillNone", "(none: the soldier type's own)") : FText::FromString(*O)); })
				.OnSelectionChanged_Lambda([this, Get](TSharedPtr<FString> O, ESelectInfo::Type How)
				{
					if (How == ESelectInfo::Direct || !O.IsValid()) return;
					if (FSoldierTemplate* X = Get(); X && X->AttackSkill != *O) { X->AttackSkill = *O; MarkDirty(); RebuildBody(); }
				})
				[
					SNew(STextBlock).Text(Skill.IsEmpty() ? LOCTEXT("SkillNone2", "(none: the soldier type's own)") : FText::FromString(Skill))
				]
			]
		];
		V->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[ Hint(LOCTEXT("VehicleHint", "Vehicle: the body of a cannon, cannon tank or airship (types with a cannon only). Shown at the size you made it, front = +Y; wheels and propellers of the base model are hidden.")) ];
		V->AddSlot().AutoHeight().Padding(0, 2)[ MakeMeshSlot(LOCTEXT("Vehicle", "Vehicle body"), ESlotKind::Vehicle,
			[Get]() { FSoldierTemplate* X = Get(); return X ? &X->Vehicle : nullptr; }, [Get]() { if (FSoldierTemplate* X = Get()) X->Vehicle = FMeshRef(); }) ];
		return SNew(SExpandableArea).InitiallyCollapsed(!bOpen).AreaTitle(LOCTEXT("AttackVehicle", "Attack skill / vehicle")).BodyContent()[ V ];
	}

	/** Animation drop boxes; bTiming adds Rate / Start / Duration. */
	TSharedRef<SWidget> MakeAnims(const TArray<FName>& Names, TFunction<TMap<FName, FAnimRef>*()> Get, bool bTiming)
	{
		const FString Mod = CurrentMod.IsValid() ? *CurrentMod : FString();
		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
		for (const FName& N : Names)
		{
			const TMap<FName, FAnimRef>* Map = Get();
			const FAnimRef* A = Map ? Map->Find(N) : nullptr;
			const FString Cur = A ? A->Anim : FString();
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
				[ SNew(SBox).WidthOverride(70)[ SNew(STextBlock).Text(FText::FromName(N)).Font(N == "Idle" ? FAppStyle::GetFontStyle("BoldFont") : FAppStyle::GetFontStyle("NormalFont")) ] ]
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(SAssetDropTarget)
					.OnAreAssetsAcceptableForDropWithReason_Lambda([Mod](TArrayView<FAssetData> X, FText& Why) { return X.Num() == 1 && Acceptable(X[0], ESlotKind::Anim, Mod, Why); })
					.OnAssetsDropped_Lambda([this, Get, N](const FDragDropEvent&, TArrayView<FAssetData> X)
					{
						if (TMap<FName, FAnimRef>* M = Get(); M && X.Num() == 1) { M->FindOrAdd(N).Anim = JsonPathOf(X[0]); MarkDirty(); }
						RebuildBody();
					})
					[
						SNew(SBorder).Padding(4).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
						[ SNew(STextBlock).Text(Cur.IsEmpty() ? DropHint(ESlotKind::Anim) : FText::FromString(ShortName(Cur))).ToolTipText(FText::FromString(Cur)) ]
					]
				];
			if (bTiming && A)
			{
				auto Num = [this, Get, N](const FText& Label, double FAnimRef::* Field, double Min) -> SHorizontalBox::FSlot::FSlotArguments
				{
					return MoveTemp(SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0).VAlign(VAlign_Center)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 2, 0)[ SNew(STextBlock).Text(Label) ]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SBox).WidthOverride(60)
							[
								SNew(SSpinBox<double>).MinValue(Min).Delta(0.05)
								.Value_Lambda([Get, N, Field] { const TMap<FName, FAnimRef>* M = Get(); const FAnimRef* X = M ? M->Find(N) : nullptr; return X ? X->*Field : 0.0; })
								.OnValueCommitted_Lambda([this, Get, N, Field](double V, ETextCommit::Type) { if (TMap<FName, FAnimRef>* M = Get()) { if (FAnimRef* X = M->Find(N)) { X->*Field = V; MarkDirty(); } } })
							]
						]
					]);
				};
				Row->AddSlot()[ SNullWidget::NullWidget ];
				Row->AddSlot().AutoWidth()[ SNew(SHorizontalBox)
					+ Num(LOCTEXT("Rate", "Rate"), &FAnimRef::Rate, 0.01)
					+ Num(LOCTEXT("Start", "Start"), &FAnimRef::Start, 0.0)
					+ Num(LOCTEXT("Duration", "Duration"), &FAnimRef::Duration, 0.0) ];
			}
			if (!Cur.IsEmpty())
			{
				Row->AddSlot().AutoWidth().Padding(4, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").Text(LOCTEXT("ClearA", "Clear"))
					.OnClicked_Lambda([this, Get, N] { if (TMap<FName, FAnimRef>* M = Get()) { M->Remove(N); MarkDirty(); } RebuildBody(); return FReply::Handled(); })
				];
			}
			V->AddSlot().AutoHeight().Padding(0, 0, 0, 3)[ Row ];
		}
		if (bTiming)
		{
			V->AddSlot().AutoHeight()[ Hint(LOCTEXT("TimingHint", "Rate = speed (1 = as made). Start / Duration = seconds to play from / for (0 = from the start / to the end).")) ];
		}
		return V;
	}

	// ---- named character ---------------------------------------------------------------------------------------------

	TSharedRef<SWidget> MakeUnitBody()
	{
		FUnitLook* U = Data.FindUnit(Selected);
		if (!U) return Message(LOCTEXT("Gone2", "This row no longer exists."));
		const FString Face = U->Face;
		auto Get = [this, Face]() { return Data.FindUnit(Face); };

		TSharedRef<SVerticalBox> V = SNew(SVerticalBox);
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)[ SNew(SBox).WidthOverride(64).HeightOverride(64)[ MakeFaceImage(Face, 64) ] ]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)).Text(FText::FromString(Face)) ]
				+ SVerticalBox::Slot().AutoHeight()[ Hint(LOCTEXT("FaceHint", "Every character with this face gets this look, on the field and on the battlefield (players and generals). Faces without a row keep their look.")) ]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton).Text(LOCTEXT("ChangeFace", "Change face..."))
				.OnClicked_Lambda([this, Face]()
				{
					FString NewFace;
					if (PickFace(NewFace) && !NewFace.Equals(Face, ESearchCase::IgnoreCase))
					{
						if (Data.FindUnit(NewFace)) { FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("FaceTaken", "That face already has a row.")); return FReply::Handled(); }
						if (FUnitLook* X = Data.FindUnit(Face)) { X->Face = NewFace; Data.bUnitsDirty = true; Selected = NewFace; RebuildAll(); }
					}
					return FReply::Handled();
				})
			]
		];

		// hair
		const FString HairColor = U->HairColor;
		FLinearColor Col;
		const bool bColor = ParseHexColor(HairColor, Col);
		const bool bBaseHairName = !U->Hair.IsEmpty() && !U->Hair.Mesh.StartsWith(TEXT("/")) && !U->Hair.IsGlb();
		V->AddSlot().AutoHeight()[ Heading(LOCTEXT("Hair", "Hair")) ];
		V->AddSlot().AutoHeight().Padding(0, 2)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).MaxWidth(420)
			[
				bBaseHairName
					? StaticCastSharedRef<SWidget>(SNew(SBorder).Padding(6).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
						[ SNew(STextBlock).Text(FText::Format(LOCTEXT("BaseHair", "Base game hair: {0}"), FText::FromString(U->Hair.Mesh))) ])
					: MakeMeshSlot(LOCTEXT("HairMesh", "Hair mesh"), ESlotKind::Hair, [Get]() { FUnitLook* X = Get(); return X ? &X->Hair : nullptr; },
						[Get]() { if (FUnitLook* X = Get()) X->Hair = FMeshRef(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(16, 0, 0, 0).VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[ SNew(STextBlock).Text(LOCTEXT("BaseHairName", "or a base game hair name")) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					SNew(SBox).WidthOverride(220)
					[
						SNew(SEditableTextBox).Text(FText::FromString(bBaseHairName ? U->Hair.Mesh : FString()))
						.HintText(LOCTEXT("BaseHairHint", "e.g. SM_Hair_F_01"))
						.OnTextCommitted_Lambda([this, Get](const FText& T, ETextCommit::Type)
						{
							FUnitLook* X = Get();
							if (!X) return;
							const FString S = T.ToString().TrimStartAndEnd();
							const bool bWasBase = !X->Hair.IsEmpty() && !X->Hair.Mesh.StartsWith(TEXT("/")) && !X->Hair.IsGlb();
							if (S.IsEmpty() && !bWasBase) return;
							X->Hair.Mesh = S;
							X->Hair.Materials.Reset();
							Data.bUnitsDirty = true;
							RebuildBody();
						})
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
				[
					// 12/11 (owner): one head piece per person: hair and hood together, worn in place of the base hair.
					SNew(SBox).WidthOverride(240)[ Hint(LOCTEXT("HairHint", "Your own mesh: hair and hood together, on the History body bones (worn in place of the base hair). Meshes/Empty.glb = no hair or hood.")) ]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[ SNew(STextBlock).Text(LOCTEXT("HairColor", "Hair colour (base game hair only)")) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).WidthOverride(36).HeightOverride(22)
						[
							SNew(SColorBlock).Color(bColor ? Col : FLinearColor(0.2f, 0.2f, 0.2f)).ShowBackgroundForAlpha(false)
							.OnMouseButtonDown_Lambda([this, Get, Col, bColor](const FGeometry&, const FPointerEvent&)
							{
								FColorPickerArgs Args;
								Args.bUseAlpha = false;
								Args.bIsModal = true;
								Args.InitialColor = bColor ? Col : FLinearColor(0.25f, 0.17f, 0.12f);
								Args.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda([this, Get](FLinearColor C)
								{
									if (FUnitLook* X = Get()) { X->HairColor = ToHexColor(C); Data.bUnitsDirty = true; }
									RebuildBody();
								});
								OpenColorPicker(Args);
								return FReply::Handled();
							})
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
					[
						SNew(SBox).WidthOverride(90)
						[
							SNew(SEditableTextBox).Text(FText::FromString(HairColor)).HintText(LOCTEXT("ColorHint", "#RRGGBB"))
							.OnTextCommitted_Lambda([this, Get](const FText& T, ETextCommit::Type)
							{
								FUnitLook* X = Get();
								if (!X) return;
								const FString S = T.ToString().TrimStartAndEnd();
								FLinearColor C;
								if (!S.IsEmpty() && !ParseHexColor(S, C)) { FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("BadColor", "Write the colour as #RRGGBB (e.g. #5A3A22).")); return; }
								X->HairColor = S;
								Data.bUnitsDirty = true;
								RebuildBody();
							})
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
				[
					SNew(SBox).WidthOverride(240)[ Hint(LOCTEXT("HairColorHint", "With your own hair mesh the colour is not used: colour the mesh's own material instead.")) ]
				]
			]
		];

		// parts
		V->AddSlot().AutoHeight().Padding(0, 12, 0, 4)[ Heading(LOCTEXT("UnitParts", "Parts")) ];
		V->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[ Hint(LOCTEXT("UnitPartsHint", "Empty slots keep the character's own parts. Head replaces the head and neck (the face); its material is the skin.")) ];
		V->AddSlot().AutoHeight()
		[
			MakeDoll(UnitPartNames(), [Get](FName P) -> FMeshRef* { FUnitLook* X = Get(); return X ? &X->Parts.FindOrAdd(P) : nullptr; },
				[Get](FName P) { if (FUnitLook* X = Get()) X->Parts.Remove(P); })
		];
		return V;
	}

	// ---- faces ------------------------------------------------------------------------------------------------------

	TSharedRef<SWidget> MakeFaceImage(const FString& Face, int32 Size)
	{
		TSharedPtr<FSlateImageBrush>& B = FaceBrushes.FindOrAdd(Face);
		if (!B.IsValid())
		{
			const FString File = PluginResources() / TEXT("Faces") / (Face + TEXT(".png"));
			B = FileBrush(File, FVector2D(64, 64));
		}
		if (B.IsValid()) return SNew(SImage).Image(B.Get());
		// a face of this MOD: its texture's thumbnail
		if (CurrentMod.IsValid())
		{
			IAssetRegistry& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
			TArray<FAssetData> Tex;
			AR.GetAssetsByClass(UTexture2D::StaticClass()->GetClassPathName(), Tex);
			for (const FAssetData& A : Tex)
			{
				if (A.PackageName.ToString().StartsWith(TEXT("/") + *CurrentMod + TEXT("/")) && HistoryLook::DesignatedFaceName(A.AssetName.ToString()).Equals(Face, ESearchCase::IgnoreCase))
				{
					TSharedRef<FAssetThumbnail> T = MakeShared<FAssetThumbnail>(A, Size, Size, ThumbnailPool);
					return T->MakeThumbnailWidget();
				}
			}
		}
		return SNullWidget::NullWidget; // no thumbnail (e.g. the kit ships without face images): the name alone is shown
	}

	/** Screenshots: the same picker, not modal (closed by the caller after the shot; its buttons are not used). */
	void ShotFacePicker()
	{
		FString Unused;
		PickFace(Unused, false);
	}

	/** Modal picker: the base faces (FaceIDs.json) and this MOD's face textures. */
	bool PickFace(FString& OutFace, bool bModal = true)
	{
		TArray<FString> Faces = BaseFaces;
		if (CurrentMod.IsValid())
		{
			IAssetRegistry& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
			TArray<FAssetData> Tex;
			AR.GetAssetsByClass(UTexture2D::StaticClass()->GetClassPathName(), Tex);
			for (const FAssetData& A : Tex)
			{
				if (A.PackageName.ToString().StartsWith(TEXT("/") + *CurrentMod + TEXT("/"))) Faces.AddUnique(HistoryLook::DesignatedFaceName(A.AssetName.ToString()));
			}
		}
		FString Picked;
		TSharedPtr<SWrapBox> Wrap;
		TSharedPtr<SWindow> Window;
		TSharedPtr<FString> Filter = MakeShared<FString>();
		auto Fill = [this, &Faces, &Wrap, &Picked, &Window, Filter]()
		{
			Wrap->ClearChildren();
			for (const FString& F : Faces)
			{
				if (!Filter->IsEmpty() && !F.Contains(*Filter)) continue;
				const bool bUsed = Data.FindUnit(F) != nullptr;
				Wrap->AddSlot().Padding(3)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").IsEnabled(!bUsed)
					.ToolTipText(bUsed ? LOCTEXT("FaceUsed", "Already has a row") : FText::FromString(F))
					.OnClicked_Lambda([&Picked, &Window, F]() { Picked = F; Window->RequestDestroyWindow(); return FReply::Handled(); })
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ SNew(SBox).WidthOverride(64).HeightOverride(64)[ MakeFaceImage(F, 64) ] ]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ SNew(SBox).WidthOverride(112)[ SNew(STextBlock).Justification(ETextJustify::Center).Font(FAppStyle::GetFontStyle("SmallFont")).Text(FText::FromString(F)) ] ]
					]
				];
			}
		};
		Window = SNew(SWindow).Title(LOCTEXT("PickFaceTitle", "Choose a face")).ClientSize(FVector2D(900, 640)).SupportsMinimize(false);
		Window->SetContent(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(8)
			[
				SNew(SSearchBox).HintText(LOCTEXT("FaceFilter", "Filter by name (e.g. Unit_W_C_F)"))
				.OnTextChanged_Lambda([Filter, &Fill](const FText& T) { *Filter = T.ToString(); Fill(); })
			]
			+ SVerticalBox::Slot().FillHeight(1.f).Padding(8, 0, 8, 8)
			[
				SNew(SScrollBox) + SScrollBox::Slot()[ SAssignNew(Wrap, SWrapBox).UseAllottedSize(true) ]
			]);
		Fill();
		if (!bModal)
		{
			if (ShotPickerWindow.IsValid()) ShotPickerWindow->RequestDestroyWindow();
			ShotPickerWindow = Window;
			FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
			return false;
		}
		FSlateApplication::Get().AddModalWindow(Window.ToSharedRef(), AsShared());
		OutFace = Picked;
		return !Picked.IsEmpty();
	}

	// ---- save / check -----------------------------------------------------------------------------------------------

	FReply OnSave()
	{
		SaveNow();
		return FReply::Handled();
	}

	bool SaveNow()
	{
		if (!CurrentMod.IsValid()) return false;
		// The JSON keeps everything; refuse only what the game could not read at all.
		for (const FSoldierTemplate& T : Data.Soldiers)
		{
			if (T.Name.TrimStartAndEnd().IsEmpty()) { FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("EmptyName", "A template has no name.")); return false; }
		}
		TArray<FString> Written;
		FString Error;
		if (!Data.Save(Written, Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			return false;
		}
		RunCheck();
		return true;
	}

	void RunCheck()
	{
		if (!CurrentMod.IsValid()) return;
		TArray<FHistoryMarkerIssue> All;
		FHistoryModKitTools::CheckModAssets(*CurrentMod, All);
		IssueItems.Reset();
		// Everything of stage 1 (the look JSON checks are JS-* / MAT-TEAM-*; other asset problems of the MOD are worth seeing too)
		All.StableSort([](const FHistoryMarkerIssue& A, const FHistoryMarkerIssue& B) { return (int32)A.Severity > (int32)B.Severity; });
		for (const FHistoryMarkerIssue& I : All) IssueItems.Add(MakeShared<FHistoryMarkerIssue>(I));
		if (IssueItems.Num() == 0)
		{
			TSharedPtr<FHistoryMarkerIssue> Ok = MakeShared<FHistoryMarkerIssue>();
			Ok->Severity = EHistoryIssueSeverity::Info;
			Ok->Code = TEXT("OK");
			Ok->Message = TEXT("No problems found.");
			IssueItems.Add(Ok);
		}
		IssueList->RequestListRefresh();
	}

	TSharedRef<ITableRow> MakeIssueItem(TSharedPtr<FHistoryMarkerIssue> I, const TSharedRef<STableViewBase>& Owner)
	{
		const FLinearColor C = I->Severity == EHistoryIssueSeverity::Error ? FLinearColor(1.f, 0.35f, 0.3f)
			: I->Severity == EHistoryIssueSeverity::Warning ? FLinearColor(1.f, 0.8f, 0.3f) : FLinearColor(0.7f, 0.9f, 0.7f);
		return SNew(STableRow<TSharedPtr<FHistoryMarkerIssue>>, Owner)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[ SNew(STextBlock).ColorAndOpacity(C).Text(FText::FromString(I->Code)) ]
			+ SHorizontalBox::Slot().FillWidth(1.f)[ SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(I->Message)) ]
		];
	}
};

// =====================================================================================================================

namespace HistoryModLookEditor
{
	TWeakPtr<SHistoryModLookEditor> GEditorInstance;

	void Register()
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			TSharedRef<SHistoryModLookEditor> Editor = SNew(SHistoryModLookEditor);
			GEditorInstance = Editor;
			return SNew(SDockTab)
				.TabRole(ETabRole::NomadTab)
				.Label(LOCTEXT("TabLabel", "Look Template Editor"))
				.OnCanCloseTab_Lambda([Editor]() { return Editor->CanClose(); })
				[ Editor ];
		}))
		.SetDisplayName(LOCTEXT("TabLabel2", "Look Template Editor"))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
	}

	void Unregister()
	{
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
		}
	}

	void Open()
	{
		const bool bWasOpen = FGlobalTabmanager::Get()->FindExistingLiveTab(TabName).IsValid();
		TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(TabName);
		// A new floating window opens small (about 1000 x 600): give it room for the doll, the two slot columns and the toolbar.
		if (!bWasOpen && Tab.IsValid())
		{
			if (TSharedPtr<SWindow> W = Tab->GetParentWindow(); W.IsValid() && W != FGlobalTabmanager::Get()->GetRootWindow())
			{
				W->Resize(FVector2D(1400, 920));
			}
		}
	}

	FString ShotCommand(const TArray<FString>& Args)
	{
		if (Args.Num() && Args[0] == TEXT("open")) { Open(); return GEditorInstance.IsValid() ? TEXT("open") : TEXT("not open"); }
		if (Args.Num() && Args[0] == TEXT("close"))
		{
			if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(TabName)) Tab->RequestCloseTab();
			return TEXT("close requested");
		}
		const TSharedPtr<SHistoryModLookEditor> E = GEditorInstance.Pin();
		return E.IsValid() ? E->ShotCommand(Args) : FString(TEXT("the editor is not open"));
	}

	FString SelectedMod()
	{
		const TSharedPtr<SHistoryModLookEditor> E = GEditorInstance.Pin();
		return E.IsValid() ? E->GetSelectedMod() : FString();
	}

	FString Shoot(const FString& PngPath, bool bFacePicker)
	{
		const TSharedPtr<SHistoryModLookEditor> E = GEditorInstance.Pin();
		if (!E.IsValid()) return TEXT("the editor is not open");
		FString Error;
		if (bFacePicker)
		{
			if (!E->ShotPickerWindow.IsValid()) return TEXT("no face picker");
			const bool bOk = HistoryModKitDialogs::ShootWidget(E->ShotPickerWindow.ToSharedRef(), PngPath, Error);
			E->ShotPickerWindow->RequestDestroyWindow();
			E->ShotPickerWindow.Reset();
			return bOk ? FString() : Error;
		}
		// The window the tab is in (a floating window of its own, or the main frame when docked)
		TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(E.ToSharedRef());
		return HistoryModKitDialogs::ShootWidget(Window.IsValid() ? StaticCastSharedRef<SWidget>(Window.ToSharedRef()) : StaticCastSharedRef<SWidget>(E.ToSharedRef()), PngPath, Error) ? FString() : Error;
	}
}

#undef LOCTEXT_NAMESPACE
