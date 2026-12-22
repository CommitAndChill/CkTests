#pragma once

#include "CoreMinimal.h"

#include "CkEcs/EntityScript/CkEntityScript.h"

#include "CkAutoTest_Snapshot_RelayDependent.generated.h"

// A replicated, snapshot-respawnable script with one replicated child, spawned directly under a relay channel.

UCLASS(BlueprintType)
class CKTESTS_API UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE final : public UCk_EntityScript_UE
{
    GENERATED_BODY()

public:
    UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE();

public:
    auto
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams) -> ECk_EntityScript_ConstructionFlow override;

protected:
    virtual auto Get_IsSnapshotRespawnable() const -> bool override;
};
