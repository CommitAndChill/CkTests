#pragma once

#include "CoreMinimal.h"

#include "GameFramework/Actor.h"

#include "CkAutoTest_CullableItemHost.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// Cullable replication host for a pinned item. Not a NetSubject: Find_NetSubject returns the first one in the world.
UCLASS()
class CKTESTS_API ACk_AutoTest_CullableItemHost_UE : public AActor
{
    GENERATED_BODY()

public:
    ACk_AutoTest_CullableItemHost_UE();

public:
    static auto
    Find(
        UWorld* InWorld) -> ACk_AutoTest_CullableItemHost_UE*;

    static auto
    Get_Location(
        bool InInRange) -> FVector;

    auto
    Request_SetInRange(
        bool InInRange) -> void;
};

// --------------------------------------------------------------------------------------------------------------------
