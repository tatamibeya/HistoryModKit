#include "HistoryMarkerNaming.h"
#include "HistoryModMarker.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Internationalization/Regex.h"
#include "Misc/CoreDelegates.h"

namespace HistoryMarkerNaming
{
namespace
{
	struct FForm
	{
		FString Key;       // name without number and direction, e.g. ArmySpawnMarker_Attack
		FString Dir;       // North / South / East / West or empty
		bool bUsesDir = false;
		bool bNumbered = true;
	};

	const TMap<FString, FString>& BaseNames()
	{
		static const TMap<FString, FString> Map = {
			{ TEXT("HistoryArmySpawnMarker"), TEXT("ArmySpawnMarker") },
			{ TEXT("HistoryArmyDefenceWallSpawnMarker"), TEXT("ArmyDefenceWallSpawnMarker") },
			{ TEXT("HistoryArmyDefenceSpawnMarker"), TEXT("ArmyDefenceSpawnMarker") },
			{ TEXT("HistoryArmyDefenceTankSpawnMarker"), TEXT("ArmyDefenceTankSpawnMarker") },
			{ TEXT("HistoryArcherPointMarker"), TEXT("ArcherPointMarker") },
			{ TEXT("HistoryGateMarker"), TEXT("GateMarker") },
			{ TEXT("HistoryDuelMarker"), TEXT("DuelMarker") },
			{ TEXT("HistoryKillZMarker"), TEXT("KillZMarker") },
			{ TEXT("HistoryBattleBoundsMarker"), TEXT("BattleBoundsMarker") },
			{ TEXT("HistoryBattlementCollision"), TEXT("BattlementCollision") },
			{ TEXT("HistoryRoadNavSpline"), TEXT("RoadNavSpline") },
			{ TEXT("HistorySpotMarker"), TEXT("SpotMarker") },
			{ TEXT("HistoryWorldBoundsMarker"), TEXT("WorldBoundsMarker") },
			{ TEXT("HistoryWorldFeatureMarker"), TEXT("WorldFeatureMarker") },
			{ TEXT("HistoryWorldStartMarker"), TEXT("WorldStartMarker") },
		};
		return Map;
	}

	bool IsKitClass(const AActor* A)
	{
		return A && BaseNames().Contains(A->GetClass()->GetName());
	}

	FString Direction(const FVector& V)
	{
		if (FMath::Abs(V.X) >= FMath::Abs(V.Y))
		{
			return V.X > 0 ? TEXT("East") : TEXT("West");
		}
		return V.Y > 0 ? TEXT("North") : TEXT("South");
	}

	/** Battlefield type from the level's bounds marker; false when the level has none. */
	bool FindType(const ULevel* Level, EHistoryBattlefieldType& Out)
	{
		if (!Level) return false;
		for (const AActor* A : Level->Actors)
		{
			if (const AHistoryBattleBoundsMarker* B = Cast<AHistoryBattleBoundsMarker>(A))
			{
				if (IsValid(B)) { Out = B->BattlefieldType; return true; }
			}
		}
		return false;
	}

	FForm FormOf(const AActor* A)
	{
		FForm F;
		const FString Cls = A->GetClass()->GetName();
		const FString* Base = BaseNames().Find(Cls);
		F.Key = Base ? *Base : Cls;
		EHistoryBattlefieldType Type = EHistoryBattlefieldType::Field;
		const bool bHasType = FindType(A->GetLevel(), Type);
		const FVector Fwd = A->GetActorForwardVector();
		if (A->IsA<AHistoryArmyDefenceWallSpawnMarker>())
		{
			F.bUsesDir = true;
			F.Dir = Direction(Fwd);
		}
		else if (const AHistoryArmySpawnMarker* S = Cast<AHistoryArmySpawnMarker>(A))
		{
			if (bHasType && Type != EHistoryBattlefieldType::Field)
			{
				if (S->Side == EHistoryBattleSide::Attacking)
				{
					F.Key += TEXT("_Attack");
					F.bUsesDir = true;
					F.Dir = Direction(-Fwd);
				}
				else
				{
					F.Key += TEXT("_Defence");
				}
			}
		}
		else if (Cast<AHistoryArcherPointMarker>(A))
		{
			F.Key += TEXT("_Wall");
		}
		else if (const AHistoryGateMarker* G = Cast<AHistoryGateMarker>(A))
		{
			if (G->GateKind == EHistoryGateKind::ResistanceBase)
			{
				F.Key += TEXT("_ResistanceBase");
			}
			else
			{
				F.Key += TEXT("_CityGate");
				F.bUsesDir = true;
				F.Dir = Direction(Fwd);
				F.bNumbered = false;
			}
		}
		else if (const AHistorySpotMarker* P = Cast<AHistorySpotMarker>(A))
		{
			if (!P->SpotID.IsNone()) F.Key += TEXT("_") + P->SpotID.ToString();
			F.bNumbered = false;
		}
		else if (const AHistoryWorldFeatureMarker* Ft = Cast<AHistoryWorldFeatureMarker>(A))
		{
			if (!Ft->FeatureID.IsNone()) { F.Key += TEXT("_") + Ft->FeatureID.ToString(); F.bNumbered = false; }
		}
		else if (F.Key == TEXT("KillZMarker") || F.Key == TEXT("BattleBoundsMarker") || F.Key == TEXT("WorldBoundsMarker") || F.Key == TEXT("WorldStartMarker"))
		{
			F.bNumbered = false;
		}
		return F;
	}

	FString Escape(const FString& S)
	{
		FString Out;
		for (const TCHAR C : S)
		{
			if (FCString::Strchr(TEXT("\\^$.|?*+()[]{}"), C)) Out.AppendChar(TEXT('\\'));
			Out.AppendChar(C);
		}
		return Out;
	}

	bool Matches(const FString& Pattern, const FString& Text)
	{
		FRegexMatcher M(FRegexPattern(Pattern), Text);
		return M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == Text.Len();
	}

	void OtherLabels(const AActor* Self, TSet<FString>& Out)
	{
		if (const ULevel* Level = Self->GetLevel())
		{
			for (const AActor* A : Level->Actors)
			{
				if (A && A != Self && IsValid(A)) Out.Add(A->GetActorLabel());
			}
		}
	}

	FDelegateHandle GAddedHandle;
	FDelegateHandle GPostInitHandle;
	TArray<TWeakObjectPtr<AActor>> GPending;
	bool bTickerQueued = false;

	void ProcessPending()
	{
		bTickerQueued = false;
		TArray<TWeakObjectPtr<AActor>> Work = MoveTemp(GPending);
		GPending.Reset();
		for (const TWeakObjectPtr<AActor>& W : Work)
		{
			AActor* A = W.Get();
			if (!IsValid(A) || A->HasAnyFlags(RF_Transient) || !A->GetLevel()) continue;
			const UWorld* World = A->GetWorld();
			if (!World || World->WorldType != EWorldType::Editor) continue;
			if (HasGoodLabel(A)) continue;
			const FString Label = MakeNewLabel(A);
			if (!Label.IsEmpty() && Label != A->GetActorLabel())
			{
				A->SetActorLabel(Label);
			}
		}
	}
}

FString MakeNewLabel(const AActor* Actor)
{
	if (!IsKitClass(Actor)) return FString();
	const FForm F = FormOf(Actor);
	TSet<FString> Others;
	OtherLabels(Actor, Others);
	const FString DirPart = F.Dir.IsEmpty() ? FString() : TEXT("_") + F.Dir;
	if (F.bNumbered)
	{
		// Next free number of the group (any direction counts as taken).
		const FString Prefix = F.Key + TEXT("_");
		TSet<int32> Used;
		for (const FString& L : Others)
		{
			if (!L.StartsWith(Prefix)) continue;
			FString Rest = L.Mid(Prefix.Len());
			int32 Len = 0;
			while (Len < Rest.Len() && FChar::IsDigit(Rest[Len])) ++Len;
			if (Len > 0 && (Len == Rest.Len() || Rest[Len] == TEXT('_'))) Used.Add(FCString::Atoi(*Rest.Left(Len)));
		}
		int32 N = 1;
		while (Used.Contains(N)) ++N;
		return FString::Printf(TEXT("%s_%02d%s"), *F.Key, N, *DirPart);
	}
	const FString Base = F.Key + DirPart;
	if (!Others.Contains(Base)) return Base;
	for (int32 N = 2; ; ++N)
	{
		const FString L = FString::Printf(TEXT("%s_%02d"), *Base, N);
		if (!Others.Contains(L)) return L;
	}
}

bool HasGoodLabel(const AActor* Actor)
{
	if (!IsKitClass(Actor)) return true;
	const FForm F = FormOf(Actor);
	const FString Label = Actor->GetActorLabel();
	const FString Dirs = F.bUsesDir ? TEXT("(_(North|South|East|West))") : TEXT("");
	const FString Pattern = F.bNumbered
		? Escape(F.Key) + TEXT("_[0-9]{2,}") + (F.bUsesDir ? Dirs + TEXT("?") : FString())
		: Escape(F.Key) + (F.bUsesDir ? Dirs + TEXT("?") : FString()) + TEXT("(_[0-9]{2,})?");
	if (!Matches(Pattern, Label)) return false;
	TSet<FString> Others;
	OtherLabels(Actor, Others);
	return !Others.Contains(Label);
}

void Bind()
{
	if (!GEditor || GAddedHandle.IsValid()) return;
	GAddedHandle = GEditor->OnLevelActorAdded().AddLambda([](AActor* A)
	{
		if (!IsKitClass(A)) return;
		GPending.Add(A);
		if (!bTickerQueued)
		{
			bTickerQueued = true;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { ProcessPending(); return false; }));
		}
	});
}

void Register()
{
	// The module starts before GEditor exists: bind once the engine is up.
	if (GEditor) Bind();
	else GPostInitHandle = FCoreDelegates::OnPostEngineInit.AddStatic(&Bind);
}

void Unregister()
{
	FCoreDelegates::OnPostEngineInit.Remove(GPostInitHandle);
	if (GEditor) GEditor->OnLevelActorAdded().Remove(GAddedHandle);
	GPending.Reset();
}
}
