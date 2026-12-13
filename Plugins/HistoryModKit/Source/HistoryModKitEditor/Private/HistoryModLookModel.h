// Data of the Look Template Editor and its JSON files (spec: 3dmod-integration/specs/look_templates_spec_20261206.md).
// Rows keep the keys the editor does not know (written back unchanged after the known ones).
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace HistoryLook
{
	/** {"Mesh": ..., "Materials": [...]}. Materials[i] "" = the mesh's own material for slot i. */
	struct FMeshRef
	{
		FString Mesh;
		TArray<FString> Materials;

		bool IsEmpty() const { return Mesh.TrimStartAndEnd().IsEmpty(); }
		bool IsGlb() const { return Mesh.EndsWith(TEXT(".glb"), ESearchCase::IgnoreCase); }
		/** Materials without trailing "" (the JSON omits Materials when all are ""). */
		void TrimMaterials();
	};

	/** {"Anim": ..., "Rate": 1, "Start": 0, "Duration": 0}; Rate / Start / Duration are written only when not the default. */
	struct FAnimRef
	{
		FString Anim;
		double Rate = 1.0;
		double Start = 0.0;
		double Duration = 0.0;
	};

	enum class EGender : uint8 { All = 0, Male = 1, Female = 2 };

	struct FSoldierTemplate
	{
		FString Name;                       // RowName
		FString From;                       // Looks.From
		TMap<FName, FMeshRef> Parts[3];     // Looks.Parts / Looks.Male.Parts / Looks.Female.Parts (index = EGender)
		FString HorseFrom;
		FMeshRef HorseMesh;
		TMap<FName, FAnimRef> HorseAnims;
		FMeshRef CreatureMesh;
		TMap<FName, FAnimRef> CreatureAnims;
		FString AttackSkill;
		FMeshRef Vehicle;
		TSharedPtr<FJsonObject> Original;   // the row as read (unknown keys are kept)

		bool HasCreature() const { return !CreatureMesh.IsEmpty() || CreatureAnims.Num() > 0; }
	};

	struct FUnitLook
	{
		FString Face;                       // RowName = designated face name
		FMeshRef Hair;                      // a base hair name (no path), or (12/11) a .glb / Skeletal Mesh on the History body bones (hair and hood together; Empty.glb = none)
		FString HairColor;                  // "#RRGGBB" or empty
		TMap<FName, FMeshRef> Parts;
		TSharedPtr<FJsonObject> Original;
	};

	/** SoldierLookOverride of one soldier type row of the MOD's DT_SoldierTypeList*.json files. */
	struct FTypeAssignment
	{
		FString Template;                   // empty = none
		FString File;                       // the file that has the row (absolute), empty = not in any file yet
	};

	/** Part names, in the order the editor shows them. */
	const TArray<FName>& SoldierPartNames();     // Head Helmet Chest Pants Boots Hands Arms Cape Weapon Shield
	const TArray<FName>& UnitPartNames();        // Head Chest Pants Boots Hands Arms Cape Weapon Shield (12/11: no Helmet; what is worn on the head is Hair, its own block)
	const TArray<FName>& HorseAnimNames();       // Idle Walk Run Charge Hurt Death
	const TArray<FName>& CreatureAnimNames();    // Idle Move Attack Hurt Death

	/** Everything the editor edits for one MOD. */
	class FModLooks
	{
	public:
		FString Mod;
		FString FilesDir;                   // Plugins/<Mod>/ModFiles
		TArray<FSoldierTemplate> Soldiers;
		TArray<FUnitLook> Units;
		/** Soldier type (RowName / FinalNameID) -> assignment. Base types from Config/HistoryModKit/SoldierTypes.json + the MOD's own rows. */
		TMap<FString, FTypeAssignment> Types;
		TArray<FString> TypeOrder;          // base types first (file order), then the MOD's own
		TSet<FString> BaseTypes;
		TArray<FString> LoadWarnings;       // files that could not be read (shown in the issue list)

		bool bSoldiersDirty = false;
		bool bUnitsDirty = false;
		bool bTypesDirty = false;

		bool IsDirty() const { return bSoldiersDirty || bUnitsDirty || bTypesDirty; }

		/** Read SoldierLookTemplate.json, UnitLookTemplate.json and every DT_SoldierTypeList*.json of the MOD. */
		void Load(const FString& InMod);
		/** Write the dirty files. OutWritten = the files written (absolute). False with OutError on the first failure. */
		bool Save(TArray<FString>& OutWritten, FString& OutError);

		FSoldierTemplate* FindSoldier(const FString& Name);
		FUnitLook* FindUnit(const FString& Face);
		/** A template name not used yet: Base, Base_2, Base_3 ... */
		FString UniqueSoldierName(const FString& Base) const;
		/** Rename a template and every soldier type that uses it. False when NewName is empty or taken. */
		bool RenameSoldier(const FString& OldName, const FString& NewName);
		/** Remove a template and its soldier type assignments. */
		void RemoveSoldier(const FString& Name);
		/** Soldier types that use the template. */
		TArray<FString> TypesUsing(const FString& Template) const;
		/** Set / clear (bUse false) the template of a soldier type. A type has one template, so this replaces another one. */
		void AssignType(const FString& Type, const FString& Template, bool bUse);

	private:
		void LoadSoldiers(const FString& Path);
		void LoadUnits(const FString& Path);
		void LoadTypes();
		bool SaveSoldiers(const FString& Path, FString& OutError) const;
		bool SaveUnits(const FString& Path, FString& OutError) const;
		bool SaveTypes(TArray<FString>& OutWritten, FString& OutError);
	};

	/** "#RRGGBB" -> colour; false when the text is not that form. */
	bool ParseHexColor(const FString& Text, FLinearColor& Out);
	FString ToHexColor(const FLinearColor& Color);
	/** Designated face name: texture name without a trailing _T_CMP_<n> / _T_Portrait_<n> (case-sensitive, like the loader). */
	FString DesignatedFaceName(const FString& TextureName);
}
