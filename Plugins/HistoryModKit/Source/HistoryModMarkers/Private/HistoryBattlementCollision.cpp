#include "HistoryBattlementCollision.h"
#include "Components/BoxComponent.h"
#include "Engine/CollisionProfile.h"

AHistoryBattlementCollision::AHistoryBattlementCollision()
{
	PrimaryActorTick.bCanEverTick = false;
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	RootComponent = Box;
	Box->SetMobility(EComponentMobility::Static);
	Box->SetBoxExtent(HalfExtent, false);
	Box->ShapeColor = FColor(255, 140, 40);
	Box->SetLineThickness(3.f);
	Box->SetHiddenInGame(true);
	Box->bDrawOnlyIfSelected = false;
	ApplyBattlementCollision(Box);
}

void AHistoryBattlementCollision::ApplyBattlementCollision(UBoxComponent* B)
{
	if (!B)
	{
		return;
	}
	// Battle_CityWall001 BoxTopSmall: Custom, QueryOnly, WorldDynamic, GenerateOverlapEvents, CanCharacterStepUpOn Yes.
	B->SetCollisionProfileName(UCollisionProfile::CustomCollisionProfileName);
	B->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	B->SetCollisionObjectType(ECC_WorldDynamic);
	B->SetGenerateOverlapEvents(true);
	B->CanCharacterStepUpOn = ECB_Yes;
	B->SetCollisionResponseToAllChannels(ECR_Block);
	// Traces: Visibility, Camera, MouseClick (GameTraceChannel2) ignored.
	B->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
	B->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	B->SetCollisionResponseToChannel(ECC_GameTraceChannel2, ECR_Ignore);
	// Objects: ArrowGunBullet (GameTraceChannel3) ignored. WorldStatic, WorldDynamic, Pawn, PhysicsBody, Vehicle, Destructible,
	// BattleAttackedPawn (1), CannonBullet (4), BattleAttackingPawn (5) blocked (SetCollisionResponseToAllChannels above).
	B->SetCollisionResponseToChannel(ECC_GameTraceChannel3, ECR_Ignore);
}

void AHistoryBattlementCollision::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (Box)
	{
		HalfExtent = HalfExtent.ComponentMax(FVector(1.f));
		Box->SetBoxExtent(HalfExtent);
		ApplyBattlementCollision(Box); // fixed: an edit of the component's collision is put back
	}
}

#if WITH_EDITOR
void AHistoryBattlementCollision::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	if (Box)
	{
		Box->SetBoxExtent(HalfExtent.ComponentMax(FVector(1.f)));
		ApplyBattlementCollision(Box);
	}
}
#endif
