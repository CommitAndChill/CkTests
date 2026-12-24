#pragma once

#include "CkCue/CkCueRelay_Actor.h"
#include "CkCue/CkCueSubsystem_Base.h"

#include "CkCue_TestOrderGroup_Subsystem.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// Only the index crosses the wire.
USTRUCT()
struct CKTESTS_API FCk_CueOrder_TestParams
{
    GENERATED_BODY()

    UPROPERTY()
    int32 Index = 0;
};

// --------------------------------------------------------------------------------------------------------------------

// Cue relay that records the cues reaching the host instead of running them. On a client it stays unregistered while
// HoldsOnClients is set: a relay whose Owner is unknown is not filed under any player.
UCLASS()
class CKTESTS_API ACk_CueRelay_TestOrder_UE : public ACk_CueRelay_UE
{
    GENERATED_BODY()

public:
    CK_GENERATED_BODY(ACk_CueRelay_TestOrder_UE);

public:
    static bool HoldsOnClients;
    static TArray<int32> Arrivals;

public:
    auto
    OnRep_Owner() -> void override;

    // Registers the relay before it returns.
    auto
    Request_Release() -> void;

    auto
    Get_HeldOwner() const -> AActor*;

protected:
    auto
    BeginPlay() -> void override;

    auto
    Server_RequestExecuteCue_AsOwningPlayer_Implementation(
        FGameplayTag InCueName,
        const FInstancedStruct& InSpawnParams) -> void override;

    auto
    Server_RequestExecuteCue_ServerOnly_Reliable_Implementation(
        FCk_Handle InOwnerEntity,
        FGameplayTag InCueName,
        const FInstancedStruct& InSpawnParams) -> void override;

private:
    auto
    DoTryHold() -> void;

private:
    TWeakObjectPtr<AActor> _HeldOwner;
    bool _IsReleased = false;
};

// --------------------------------------------------------------------------------------------------------------------

// Exists only in worlds created while a test asked for it.
UCLASS(NotBlueprintable)
class CKTESTS_API UCk_CueExecutor_TestOrder_Subsystem_UE : public UCk_CueExecutor_Subsystem_Base_UE
{
    GENERATED_BODY()

public:
    CK_GENERATED_BODY(UCk_CueExecutor_TestOrder_Subsystem_UE);

public:
    static bool IsEnabled;

public:
    static auto
    Get_TestCueName() -> FGameplayTag;

public:
    auto
    ShouldCreateSubsystem(
        UObject* InOuter) const -> bool override;

    auto
    Get_GroupTag() const -> FGameplayTag override;

    auto
    Get_ActorClass() const -> TSubclassOf<ACk_ActorRelay_UE> override;

    auto
    Get_CueSubsystemClass() const -> TSubclassOf<UCk_CueSubsystem_Base_UE> override;

    auto
    Get_DedicatedServerPolicy() const -> ECk_Cue_DedicatedServerPolicy override;
};

// --------------------------------------------------------------------------------------------------------------------
