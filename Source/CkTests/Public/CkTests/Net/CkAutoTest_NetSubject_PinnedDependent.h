#pragma once

#include "CoreMinimal.h"

#include "CkEcsExt/EntityScript/CkEntityScript_WithActor.h"

#include "CkTests/Net/CkAutoTest_NetSubject.h"

#include "CkAutoTest_NetSubject_PinnedDependent.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// Always relevant, no entity of its own: the pinned replication host of the owner's dependent child
UCLASS(BlueprintType)
class CKTESTS_API ACk_AutoTest_NetSubject_PinnedHost_UE : public ACk_AutoTest_NetSubject
{
    GENERATED_BODY()

public:
    ACk_AutoTest_NetSubject_PinnedHost_UE();

    static auto
    Find(
        UWorld* InWorld) -> ACk_AutoTest_NetSubject_PinnedHost_UE*;
};

// --------------------------------------------------------------------------------------------------------------------

// Builds, inside its own construction, one Generic child pinned to the PinnedHost actor in its world
UCLASS(BlueprintType)
class CKTESTS_API UCk_AutoTest_NetSubject_PinnedDependent_EntityScript_UE : public UCk_EntityScript_WithActor_UE
{
    GENERATED_BODY()

public:
    virtual auto
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams) -> ECk_EntityScript_ConstructionFlow override;
};

// --------------------------------------------------------------------------------------------------------------------

// Cullable: not always relevant, so moving it out of cull range destroys it and its drivers on a client
UCLASS(BlueprintType)
class CKTESTS_API ACk_AutoTest_NetSubject_PinnedDependent_UE : public ACk_AutoTest_NetSubject
{
    GENERATED_BODY()

public:
    ACk_AutoTest_NetSubject_PinnedDependent_UE();

    static auto
    Find(
        UWorld* InWorld) -> ACk_AutoTest_NetSubject_PinnedDependent_UE*;
};
