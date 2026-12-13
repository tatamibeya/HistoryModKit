// Look Template Editor: data and JSON read / write.
#include "HistoryModLookModel.h"

#include "HistoryModKitTools.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace HistoryLook
{
	// ---- names ------------------------------------------------------------------------------------------------------------

	const TArray<FName>& SoldierPartNames()
	{
		static const TArray<FName> N = { "Head", "Helmet", "Chest", "Pants", "Boots", "Hands", "Arms", "Cape", "Weapon", "Shield" };
		return N;
	}
	const TArray<FName>& UnitPartNames()
	{
		// 12/11 (owner): one head piece per template. A person wears it in Hair (no Helmet); a soldier in Helmet (no Hair).
		static const TArray<FName> N = { "Head", "Chest", "Pants", "Boots", "Hands", "Arms", "Cape", "Weapon", "Shield" };
		return N;
	}
	const TArray<FName>& HorseAnimNames()
	{
		static const TArray<FName> N = { "Idle", "Walk", "Run", "Charge", "Hurt", "Death" };
		return N;
	}
	const TArray<FName>& CreatureAnimNames()
	{
		static const TArray<FName> N = { "Idle", "Move", "Attack", "Hurt", "Death" };
		return N;
	}

	void FMeshRef::TrimMaterials()
	{
		while (Materials.Num() > 0 && Materials.Last().TrimStartAndEnd().IsEmpty())
		{
			Materials.Pop();
		}
	}

	// ---- small JSON helpers -----------------------------------------------------------------------------------------------

	namespace
	{
		/** Field lookup without case (the loader compares item names without case). */
		TSharedPtr<FJsonValue> Field(const TSharedPtr<FJsonObject>& O, const TCHAR* Name)
		{
			if (!O.IsValid()) return nullptr;
			for (const auto& KV : O->Values)
			{
				if (KV.Key.Equals(Name, ESearchCase::IgnoreCase)) return KV.Value;
			}
			return nullptr;
		}

		FString Str(const TSharedPtr<FJsonValue>& V)
		{
			FString S;
			if (V.IsValid() && V->Type == EJson::String) S = V->AsString();
			return S;
		}

		TSharedPtr<FJsonObject> Obj(const TSharedPtr<FJsonValue>& V)
		{
			return V.IsValid() && V->Type == EJson::Object ? V->AsObject() : nullptr;
		}

		FMeshRef ReadMesh(const TSharedPtr<FJsonValue>& V)
		{
			FMeshRef M;
			if (!V.IsValid()) return M;
			if (V->Type == EJson::String)
			{
				M.Mesh = V->AsString(); // not the documented form, but keep what the author wrote
				return M;
			}
			const TSharedPtr<FJsonObject> O = Obj(V);
			M.Mesh = Str(Field(O, TEXT("Mesh")));
			const TSharedPtr<FJsonValue> Mats = Field(O, TEXT("Materials"));
			if (Mats.IsValid() && Mats->Type == EJson::Array)
			{
				for (const TSharedPtr<FJsonValue>& E : Mats->AsArray()) M.Materials.Add(Str(E));
			}
			return M;
		}

		TSharedPtr<FJsonObject> WriteMesh(FMeshRef M)
		{
			M.TrimMaterials();
			TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("Mesh"), M.Mesh.TrimStartAndEnd());
			if (M.Materials.Num() > 0 && !M.IsGlb())
			{
				TArray<TSharedPtr<FJsonValue>> A;
				for (const FString& S : M.Materials) A.Add(MakeShared<FJsonValueString>(S.TrimStartAndEnd()));
				O->SetArrayField(TEXT("Materials"), A);
			}
			return O;
		}

		void ReadParts(const TSharedPtr<FJsonObject>& Parts, TMap<FName, FMeshRef>& Out)
		{
			if (!Parts.IsValid()) return;
			for (const auto& KV : Parts->Values)
			{
				Out.Add(FName(*KV.Key), ReadMesh(KV.Value)); // FName compares without case
			}
		}

		TSharedPtr<FJsonObject> WriteParts(const TMap<FName, FMeshRef>& Parts, const TArray<FName>& Order)
		{
			TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
			for (const FName& N : Order)
			{
				if (const FMeshRef* M = Parts.Find(N); M && !M->IsEmpty()) O->SetObjectField(N.ToString(), WriteMesh(*M));
			}
			for (const auto& KV : Parts) // parts the editor does not show (kept as written)
			{
				if (!Order.Contains(KV.Key) && !KV.Value.IsEmpty()) O->SetObjectField(KV.Key.ToString(), WriteMesh(KV.Value));
			}
			return O;
		}

		void ReadAnims(const TSharedPtr<FJsonObject>& Anims, TMap<FName, FAnimRef>& Out)
		{
			if (!Anims.IsValid()) return;
			for (const auto& KV : Anims->Values)
			{
				FAnimRef A;
				if (KV.Value.IsValid() && KV.Value->Type == EJson::String)
				{
					A.Anim = KV.Value->AsString();
				}
				else if (const TSharedPtr<FJsonObject> O = Obj(KV.Value))
				{
					A.Anim = Str(Field(O, TEXT("Anim")));
					double D;
					if (const TSharedPtr<FJsonValue> V = Field(O, TEXT("Rate")); V.IsValid() && V->TryGetNumber(D)) A.Rate = D;
					if (const TSharedPtr<FJsonValue> V = Field(O, TEXT("Start")); V.IsValid() && V->TryGetNumber(D)) A.Start = D;
					if (const TSharedPtr<FJsonValue> V = Field(O, TEXT("Duration")); V.IsValid() && V->TryGetNumber(D)) A.Duration = D;
				}
				Out.Add(FName(*KV.Key), A);
			}
		}

		TSharedPtr<FJsonObject> WriteAnims(const TMap<FName, FAnimRef>& Anims, const TArray<FName>& Order)
		{
			TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
			auto One = [&O](const FName& N, const FAnimRef& A)
			{
				if (A.Anim.TrimStartAndEnd().IsEmpty()) return;
				TSharedPtr<FJsonObject> E = MakeShared<FJsonObject>();
				E->SetStringField(TEXT("Anim"), A.Anim.TrimStartAndEnd());
				if (!FMath::IsNearlyEqual(A.Rate, 1.0)) E->SetNumberField(TEXT("Rate"), A.Rate);
				if (!FMath::IsNearlyZero(A.Start)) E->SetNumberField(TEXT("Start"), A.Start);
				if (!FMath::IsNearlyZero(A.Duration)) E->SetNumberField(TEXT("Duration"), A.Duration);
				O->SetObjectField(N.ToString(), E);
			};
			for (const FName& N : Order) if (const FAnimRef* A = Anims.Find(N)) One(N, *A);
			for (const auto& KV : Anims) if (!Order.Contains(KV.Key)) One(KV.Key, KV.Value);
			return O;
		}

		/** Rows of a template file: array [ {"RowName": ...} ] or object { "<name>": {...} } (spec 2.1). */
		TArray<TPair<FString, TSharedPtr<FJsonObject>>> ReadRows(const FString& Path, TArray<FString>& Warnings)
		{
			TArray<TPair<FString, TSharedPtr<FJsonObject>>> Rows;
			FString Text;
			if (!FFileHelper::LoadFileToString(Text, *Path)) return Rows;
			TSharedPtr<FJsonValue> Root;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
			{
				Warnings.Add(FString::Printf(TEXT("%s could not be read as JSON. Fix it in a text editor first (saving here would replace it)."), *FPaths::GetCleanFilename(Path)));
				return Rows;
			}
			if (Root->Type == EJson::Array)
			{
				for (const TSharedPtr<FJsonValue>& V : Root->AsArray())
				{
					const TSharedPtr<FJsonObject> O = Obj(V);
					const FString Name = Str(Field(O, TEXT("RowName")));
					if (O.IsValid() && !Name.IsEmpty()) Rows.Emplace(Name, O);
				}
			}
			else if (Root->Type == EJson::Object)
			{
				for (const auto& KV : Root->AsObject()->Values)
				{
					if (const TSharedPtr<FJsonObject> O = Obj(KV.Value)) Rows.Emplace(KV.Key, O);
				}
			}
			return Rows;
		}

		bool WriteJsonFile(const FString& Path, const TArray<TSharedPtr<FJsonValue>>& Rows, FString& OutError)
		{
			FString Text;
			TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> W = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
			if (!FJsonSerializer::Serialize(Rows, W))
			{
				OutError = FString::Printf(TEXT("Could not write %s."), *Path);
				return false;
			}
			Text += TEXT("\n");
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				OutError = FString::Printf(TEXT("Could not save %s (is it open in another program?)."), *Path);
				return false;
			}
			return true;
		}

		/** Copy the keys of Original that are not in Known (case-insensitive) into Row, after the known ones. */
		void CopyUnknown(const TSharedPtr<FJsonObject>& Original, const TSharedPtr<FJsonObject>& Row, std::initializer_list<const TCHAR*> Known)
		{
			if (!Original.IsValid()) return;
			for (const auto& KV : Original->Values)
			{
				bool bKnown = false;
				for (const TCHAR* K : Known) bKnown |= KV.Key.Equals(K, ESearchCase::IgnoreCase);
				if (!bKnown) Row->SetField(KV.Key, KV.Value);
			}
		}
	}

	// ---- colours / faces --------------------------------------------------------------------------------------------------

	bool ParseHexColor(const FString& Text, FLinearColor& Out)
	{
		FString S = Text.TrimStartAndEnd();
		if (!S.StartsWith(TEXT("#")) || S.Len() != 7) return false;
		for (int32 i = 1; i < 7; ++i)
		{
			if (!FChar::IsHexDigit(S[i])) return false;
		}
		Out = FLinearColor(FColor::FromHex(S));
		return true;
	}

	FString ToHexColor(const FLinearColor& Color)
	{
		const FColor C = Color.ToFColor(true);
		return FString::Printf(TEXT("#%02X%02X%02X"), C.R, C.G, C.B);
	}

	FString DesignatedFaceName(const FString& TextureName)
	{
		for (const TCHAR* Tag : { TEXT("_T_CMP_"), TEXT("_T_Portrait_") })
		{
			const int32 At = TextureName.Find(Tag, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			if (At > 0)
			{
				const FString Tail = TextureName.Mid(At + FCString::Strlen(Tag));
				if (!Tail.IsEmpty() && Tail.IsNumeric()) return TextureName.Left(At);
			}
		}
		return TextureName;
	}

	// ---- FModLooks --------------------------------------------------------------------------------------------------------

	void FModLooks::Load(const FString& InMod)
	{
		*this = FModLooks();
		Mod = InMod;
		FilesDir = FHistoryModKitTools::GetModFilesDir(Mod);
		LoadSoldiers(FilesDir / TEXT("SoldierLookTemplate.json"));
		LoadUnits(FilesDir / TEXT("UnitLookTemplate.json"));
		LoadTypes();
	}

	void FModLooks::LoadSoldiers(const FString& Path)
	{
		for (const auto& Row : ReadRows(Path, LoadWarnings))
		{
			FSoldierTemplate T;
			T.Name = Row.Key;
			T.Original = Row.Value;
			if (const TSharedPtr<FJsonObject> L = Obj(Field(Row.Value, TEXT("Looks"))))
			{
				T.From = Str(Field(L, TEXT("From")));
				ReadParts(Obj(Field(L, TEXT("Parts"))), T.Parts[0]);
				ReadParts(Obj(Field(Obj(Field(L, TEXT("Male"))), TEXT("Parts"))), T.Parts[1]);
				ReadParts(Obj(Field(Obj(Field(L, TEXT("Female"))), TEXT("Parts"))), T.Parts[2]);
			}
			if (const TSharedPtr<FJsonObject> H = Obj(Field(Row.Value, TEXT("Horse"))))
			{
				T.HorseFrom = Str(Field(H, TEXT("From")));
				if (Field(H, TEXT("Mesh")).IsValid()) T.HorseMesh = ReadMesh(MakeShared<FJsonValueObject>(H));
				ReadAnims(Obj(Field(H, TEXT("Anims"))), T.HorseAnims);
			}
			if (const TSharedPtr<FJsonObject> C = Obj(Field(Row.Value, TEXT("Creature"))))
			{
				T.CreatureMesh = ReadMesh(MakeShared<FJsonValueObject>(C));
				ReadAnims(Obj(Field(C, TEXT("Anims"))), T.CreatureAnims);
			}
			T.AttackSkill = Str(Field(Row.Value, TEXT("AttackSkill")));
			if (const TSharedPtr<FJsonValue> V = Field(Row.Value, TEXT("Vehicle"))) T.Vehicle = ReadMesh(V);
			if (FSoldierTemplate* Same = FindSoldier(T.Name)) *Same = MoveTemp(T); // later row wins, like the game
			else Soldiers.Add(MoveTemp(T));
		}
	}

	void FModLooks::LoadUnits(const FString& Path)
	{
		for (const auto& Row : ReadRows(Path, LoadWarnings))
		{
			FUnitLook U;
			U.Face = Row.Key;
			U.Original = Row.Value;
			if (const TSharedPtr<FJsonObject> H = Obj(Field(Row.Value, TEXT("Hair"))))
			{
				U.Hair = ReadMesh(MakeShared<FJsonValueObject>(H));
				U.HairColor = Str(Field(H, TEXT("Color")));
			}
			ReadParts(Obj(Field(Row.Value, TEXT("Parts"))), U.Parts);
			if (const FMeshRef* PH = U.Parts.Find("Hair"))
			{
				if (U.Hair.IsEmpty()) U.Hair.Mesh = PH->Mesh, U.Hair.Materials = PH->Materials; // Parts.Hair is going away: move it to Hair
				U.Parts.Remove("Hair");
			}
			if (FUnitLook* Same = FindUnit(U.Face)) *Same = MoveTemp(U);
			else Units.Add(MoveTemp(U));
		}
	}

	void FModLooks::LoadTypes()
	{
		// Base types: Config/HistoryModKit/SoldierTypes.json {"<RowName>": "<TypeName>"} (keys starting with _ are comments).
		FString Text;
		TSharedPtr<FJsonObject> Base;
		if (FFileHelper::LoadFileToString(Text, *(FPaths::ProjectConfigDir() / TEXT("HistoryModKit") / TEXT("SoldierTypes.json")))
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Base) && Base.IsValid())
		{
			for (const auto& KV : Base->Values)
			{
				if (KV.Key.StartsWith(TEXT("_"))) continue;
				BaseTypes.Add(KV.Key);
				TypeOrder.AddUnique(KV.Key);
				Types.FindOrAdd(KV.Key);
			}
		}

		// The MOD's DT_SoldierTypeList*.json anywhere in ModFiles (not *_disabled.json), name order, later file wins (spec 1).
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *FilesDir, TEXT("DT_SoldierTypeList*.json"), true, false);
		Files.RemoveAll([](const FString& F) { return F.EndsWith(TEXT("_disabled.json"), ESearchCase::IgnoreCase); });
		Files.Sort();
		for (const FString& F : Files)
		{
			FString T;
			TSharedPtr<FJsonValue> Root;
			if (!FFileHelper::LoadFileToString(T, *F) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(T), Root) || !Root.IsValid())
			{
				LoadWarnings.Add(FString::Printf(TEXT("%s could not be read as JSON (soldier types in it are not shown)."), *FPaths::GetCleanFilename(F)));
				continue;
			}
			auto OneRow = [this, &F](const FString& RowName, const TSharedPtr<FJsonObject>& O)
			{
				if (RowName.IsEmpty() || !O.IsValid()) return;
				FTypeAssignment& A = Types.FindOrAdd(RowName);
				TypeOrder.AddUnique(RowName);
				A.File = F;
				A.Template = Str(Field(Obj(Field(O, TEXT("GeneralStringMap"))), TEXT("SoldierLookOverride")));
			};
			if (Root->Type == EJson::Array)
			{
				for (const TSharedPtr<FJsonValue>& V : Root->AsArray())
				{
					const TSharedPtr<FJsonObject> O = Obj(V);
					OneRow(Str(Field(O, TEXT("RowName"))), O);
				}
			}
			else if (Root->Type == EJson::Object)
			{
				for (const auto& KV : Root->AsObject()->Values) OneRow(KV.Key, Obj(KV.Value));
			}
		}
	}

	bool FModLooks::Save(TArray<FString>& OutWritten, FString& OutError)
	{
		if (bSoldiersDirty)
		{
			const FString P = FilesDir / TEXT("SoldierLookTemplate.json");
			if (!SaveSoldiers(P, OutError)) return false;
			OutWritten.Add(P);
			bSoldiersDirty = false;
		}
		if (bUnitsDirty)
		{
			const FString P = FilesDir / TEXT("UnitLookTemplate.json");
			if (!SaveUnits(P, OutError)) return false;
			OutWritten.Add(P);
			bUnitsDirty = false;
		}
		if (bTypesDirty)
		{
			if (!SaveTypes(OutWritten, OutError)) return false;
			bTypesDirty = false;
		}
		return true;
	}

	bool FModLooks::SaveSoldiers(const FString& Path, FString& OutError) const
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const FSoldierTemplate& T : Soldiers)
		{
			TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetStringField(TEXT("RowName"), T.Name);

			const bool bAnyPart = T.Parts[0].Num() + T.Parts[1].Num() + T.Parts[2].Num() > 0;
			if (!T.From.TrimStartAndEnd().IsEmpty() || bAnyPart)
			{
				TSharedPtr<FJsonObject> L = MakeShared<FJsonObject>();
				if (!T.From.TrimStartAndEnd().IsEmpty()) L->SetStringField(TEXT("From"), T.From.TrimStartAndEnd());
				const TSharedPtr<FJsonObject> P0 = WriteParts(T.Parts[0], SoldierPartNames());
				if (P0->Values.Num() > 0) L->SetObjectField(TEXT("Parts"), P0);
				for (int32 G = 1; G <= 2; ++G)
				{
					const TSharedPtr<FJsonObject> PG = WriteParts(T.Parts[G], SoldierPartNames());
					if (PG->Values.Num() == 0) continue;
					TSharedPtr<FJsonObject> GO = MakeShared<FJsonObject>();
					GO->SetObjectField(TEXT("Parts"), PG);
					L->SetObjectField(G == 1 ? TEXT("Male") : TEXT("Female"), GO);
				}
				// keep unknown keys of Looks
				CopyUnknown(Obj(Field(T.Original, TEXT("Looks"))), L, { TEXT("From"), TEXT("Parts"), TEXT("Male"), TEXT("Female") });
				R->SetObjectField(TEXT("Looks"), L);
			}
			if (!T.HorseFrom.TrimStartAndEnd().IsEmpty() || !T.HorseMesh.IsEmpty() || T.HorseAnims.Num() > 0)
			{
				TSharedPtr<FJsonObject> H = T.HorseMesh.IsEmpty() ? MakeShared<FJsonObject>() : WriteMesh(T.HorseMesh);
				if (!T.HorseFrom.TrimStartAndEnd().IsEmpty()) H->SetStringField(TEXT("From"), T.HorseFrom.TrimStartAndEnd());
				const TSharedPtr<FJsonObject> A = WriteAnims(T.HorseAnims, HorseAnimNames());
				if (A->Values.Num() > 0) H->SetObjectField(TEXT("Anims"), A);
				R->SetObjectField(TEXT("Horse"), H);
			}
			if (T.HasCreature())
			{
				TSharedPtr<FJsonObject> C = T.CreatureMesh.IsEmpty() ? MakeShared<FJsonObject>() : WriteMesh(T.CreatureMesh);
				const TSharedPtr<FJsonObject> A = WriteAnims(T.CreatureAnims, CreatureAnimNames());
				if (A->Values.Num() > 0) C->SetObjectField(TEXT("Anims"), A);
				R->SetObjectField(TEXT("Creature"), C);
			}
			if (!T.AttackSkill.TrimStartAndEnd().IsEmpty()) R->SetStringField(TEXT("AttackSkill"), T.AttackSkill.TrimStartAndEnd());
			if (!T.Vehicle.IsEmpty()) R->SetObjectField(TEXT("Vehicle"), WriteMesh(T.Vehicle));
			CopyUnknown(T.Original, R, { TEXT("RowName"), TEXT("Looks"), TEXT("Horse"), TEXT("Creature"), TEXT("AttackSkill"), TEXT("Vehicle") });
			Rows.Add(MakeShared<FJsonValueObject>(R));
		}
		return WriteJsonFile(Path, Rows, OutError);
	}

	bool FModLooks::SaveUnits(const FString& Path, FString& OutError) const
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const FUnitLook& U : Units)
		{
			TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
			R->SetStringField(TEXT("RowName"), U.Face);
			const bool bColor = !U.HairColor.TrimStartAndEnd().IsEmpty();
			if (!U.Hair.IsEmpty() || bColor)
			{
				TSharedPtr<FJsonObject> H = U.Hair.IsEmpty() ? MakeShared<FJsonObject>() : WriteMesh(U.Hair);
				if (bColor) H->SetStringField(TEXT("Color"), U.HairColor.TrimStartAndEnd());
				R->SetObjectField(TEXT("Hair"), H);
			}
			const TSharedPtr<FJsonObject> P = WriteParts(U.Parts, UnitPartNames());
			if (P->Values.Num() > 0) R->SetObjectField(TEXT("Parts"), P);
			CopyUnknown(U.Original, R, { TEXT("RowName"), TEXT("Hair"), TEXT("Parts") });
			Rows.Add(MakeShared<FJsonValueObject>(R));
		}
		return WriteJsonFile(Path, Rows, OutError);
	}

	bool FModLooks::SaveTypes(TArray<FString>& OutWritten, FString& OutError)
	{
		// Group the changes by file; types not in any file go to Json/DT_SoldierTypeList.json (new partial rows: RowName + GeneralStringMap).
		const FString DefaultFile = FilesDir / TEXT("Json") / TEXT("DT_SoldierTypeList.json");
		TMap<FString, TArray<FString>> ByFile;
		for (const FString& Type : TypeOrder)
		{
			const FTypeAssignment& A = Types[Type];
			if (A.File.IsEmpty() && A.Template.IsEmpty()) continue; // nothing to write
			ByFile.FindOrAdd(A.File.IsEmpty() ? DefaultFile : A.File).Add(Type);
		}
		for (const auto& KV : ByFile)
		{
			const FString& Path = KV.Key;
			TSharedPtr<FJsonValue> Root;
			FString Text;
			if (FPaths::FileExists(Path))
			{
				if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
				{
					OutError = FString::Printf(TEXT("%s could not be read as JSON, so the soldier types were not saved. Fix the file first."), *Path);
					return false;
				}
			}
			const bool bObjectForm = Root.IsValid() && Root->Type == EJson::Object;
			TArray<TSharedPtr<FJsonValue>> Array = Root.IsValid() && Root->Type == EJson::Array ? Root->AsArray() : TArray<TSharedPtr<FJsonValue>>();
			TSharedPtr<FJsonObject> ObjectRoot = bObjectForm ? Root->AsObject() : nullptr;

			for (const FString& Type : KV.Value)
			{
				FTypeAssignment& A = Types[Type];
				TSharedPtr<FJsonObject> Row;
				int32 Index = INDEX_NONE;
				if (bObjectForm)
				{
					for (const auto& R : ObjectRoot->Values) if (R.Key.Equals(Type, ESearchCase::IgnoreCase)) Row = Obj(R.Value);
				}
				else
				{
					for (int32 i = Array.Num() - 1; i >= 0 && !Row.IsValid(); --i) // the later row is the one the game uses
					{
						const TSharedPtr<FJsonObject> O = Obj(Array[i]);
						if (Str(Field(O, TEXT("RowName"))).Equals(Type, ESearchCase::IgnoreCase)) Row = O, Index = i;
					}
				}
				if (!Row.IsValid())
				{
					if (A.Template.IsEmpty()) continue;
					Row = MakeShared<FJsonObject>();
					if (bObjectForm) ObjectRoot->SetObjectField(Type, Row);
					else
					{
						Row->SetStringField(TEXT("RowName"), Type);
						Array.Add(MakeShared<FJsonValueObject>(Row));
						Index = Array.Num() - 1;
					}
				}
				TSharedPtr<FJsonObject> Map = Obj(Field(Row, TEXT("GeneralStringMap")));
				if (!Map.IsValid())
				{
					Map = MakeShared<FJsonObject>();
					if (!A.Template.IsEmpty()) Row->SetObjectField(TEXT("GeneralStringMap"), Map);
				}
				FString ExistingKey = TEXT("SoldierLookOverride");
				for (const auto& M : Map->Values) if (M.Key.Equals(ExistingKey, ESearchCase::IgnoreCase)) ExistingKey = M.Key;
				if (A.Template.IsEmpty()) Map->RemoveField(ExistingKey);
				else Map->SetStringField(ExistingKey, A.Template);

				// A row that only carried the look (RowName + empty GeneralStringMap) is removed again.
				if (A.Template.IsEmpty() && Map->Values.Num() == 0)
				{
					int32 Other = 0;
					for (const auto& F : Row->Values)
					{
						if (!F.Key.Equals(TEXT("RowName"), ESearchCase::IgnoreCase) && !F.Key.Equals(TEXT("GeneralStringMap"), ESearchCase::IgnoreCase)) ++Other;
					}
					if (Other == 0)
					{
						if (bObjectForm) ObjectRoot->RemoveField(Type);
						else if (Index != INDEX_NONE) Array.RemoveAt(Index);
					}
				}
				A.File = Path;
			}

			FString Err;
			if (bObjectForm)
			{
				FString Out;
				TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> W = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out);
				if (!FJsonSerializer::Serialize(ObjectRoot.ToSharedRef(), W) || !FFileHelper::SaveStringToFile(Out + TEXT("\n"), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
				{
					OutError = FString::Printf(TEXT("Could not save %s."), *Path);
					return false;
				}
			}
			else if (!WriteJsonFile(Path, Array, Err))
			{
				OutError = Err;
				return false;
			}
			OutWritten.Add(Path);
		}
		return true;
	}

	FSoldierTemplate* FModLooks::FindSoldier(const FString& Name)
	{
		return Soldiers.FindByPredicate([&Name](const FSoldierTemplate& T) { return T.Name.Equals(Name, ESearchCase::IgnoreCase); });
	}

	FUnitLook* FModLooks::FindUnit(const FString& Face)
	{
		return Units.FindByPredicate([&Face](const FUnitLook& U) { return U.Face.Equals(Face, ESearchCase::IgnoreCase); });
	}

	FString FModLooks::UniqueSoldierName(const FString& Base) const
	{
		auto Taken = [this](const FString& N) { return Soldiers.ContainsByPredicate([&N](const FSoldierTemplate& T) { return T.Name.Equals(N, ESearchCase::IgnoreCase); }); };
		if (!Taken(Base)) return Base;
		for (int32 i = 2;; ++i)
		{
			const FString N = FString::Printf(TEXT("%s_%d"), *Base, i);
			if (!Taken(N)) return N;
		}
	}

	bool FModLooks::RenameSoldier(const FString& OldName, const FString& NewName)
	{
		const FString N = NewName.TrimStartAndEnd();
		if (N.IsEmpty()) return false;
		if (!N.Equals(OldName, ESearchCase::IgnoreCase) && FindSoldier(N)) return false;
		FSoldierTemplate* T = FindSoldier(OldName);
		if (!T) return false;
		T->Name = N;
		for (auto& KV : Types)
		{
			if (KV.Value.Template.Equals(OldName, ESearchCase::IgnoreCase))
			{
				KV.Value.Template = N;
				bTypesDirty = true;
			}
		}
		bSoldiersDirty = true;
		return true;
	}

	void FModLooks::RemoveSoldier(const FString& Name)
	{
		Soldiers.RemoveAll([&Name](const FSoldierTemplate& T) { return T.Name.Equals(Name, ESearchCase::IgnoreCase); });
		for (auto& KV : Types)
		{
			if (KV.Value.Template.Equals(Name, ESearchCase::IgnoreCase))
			{
				KV.Value.Template.Reset();
				bTypesDirty = true;
			}
		}
		bSoldiersDirty = true;
	}

	TArray<FString> FModLooks::TypesUsing(const FString& Template) const
	{
		TArray<FString> Out;
		for (const FString& Type : TypeOrder)
		{
			if (Types[Type].Template.Equals(Template, ESearchCase::IgnoreCase)) Out.Add(Type);
		}
		return Out;
	}

	void FModLooks::AssignType(const FString& Type, const FString& Template, bool bUse)
	{
		FTypeAssignment& A = Types.FindOrAdd(Type);
		TypeOrder.AddUnique(Type);
		if (bUse) A.Template = Template;
		else if (A.Template.Equals(Template, ESearchCase::IgnoreCase)) A.Template.Reset();
		bTypesDirty = true;
	}
}
