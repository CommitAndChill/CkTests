#include "CkTests/Net/CkAutoTest_CullableItemHost.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

// --------------------------------------------------------------------------------------------------------------------

ACk_AutoTest_CullableItemHost_UE::
    ACk_AutoTest_CullableItemHost_UE()
{
    bReplicates = true;
    bAlwaysRelevant = false;
    bReplicateUsingRegisteredSubObjectList = true;
    PrimaryActorTick.bCanEverTick = false;

    auto* Root = CreateDefaultSubobject<USceneComponent>(TEXT("DefaultSceneRoot"));
    Root->SetMobility(EComponentMobility::Movable);
    RootComponent = Root;
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_AutoTest_CullableItemHost_UE::
    Find(
        UWorld* InWorld)
    -> ACk_AutoTest_CullableItemHost_UE*
{
    if (InWorld == nullptr)
    { return nullptr; }

    for (auto It = TActorIterator<ACk_AutoTest_CullableItemHost_UE>(InWorld); It; ++It)
    { return *It; }

    return nullptr;
}

auto
    ACk_AutoTest_CullableItemHost_UE::
    Get_Location(
        bool InInRange)
    -> FVector
{
    return InInRange ? FVector::ZeroVector : FVector{1000000.0, 0.0, 0.0};
}

auto
    ACk_AutoTest_CullableItemHost_UE::
    Request_SetInRange(
        bool InInRange)
    -> void
{
    SetNetCullDistanceSquared(InInRange ? 225000000.0f : 100.0f * 100.0f);
    SetActorLocation(Get_Location(InInRange));
}

// --------------------------------------------------------------------------------------------------------------------
