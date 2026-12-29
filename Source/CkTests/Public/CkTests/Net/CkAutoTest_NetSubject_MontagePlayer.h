#pragma once

#include "CkTests/Net/CkAutoTest_NetSubject.h"

#include "CkAnimation/MontagePlayer/CkMontagePlayer_Fragment_Data.h"
#include "CkEcsExt/EntityScript/CkEntityScript_WithActor.h"

#include "CkAutoTest_NetSubject_MontagePlayer.generated.h"

class USkeletalMeshComponent;

// --------------------------------------------------------------------------------------------------------------------

// Read off the anim instance: the OnStarted state carries the authored start position, not the real one.
struct FCk_AutoTest_MontageStart
{
    int32 _PlayInstanceId = INDEX_NONE;
    float _Position = -1.0f;
    float _PlayRate = 0.0f;
};

// --------------------------------------------------------------------------------------------------------------------

UCLASS(BlueprintType)
class CKTESTS_API UCk_AutoTest_NetSubject_MontagePlayerEntityScript_UE : public UCk_EntityScript_WithActor_UE
{
    GENERATED_BODY()

public:
    virtual auto
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams) -> ECk_EntityScript_ConstructionFlow override;
};

// --------------------------------------------------------------------------------------------------------------------

// A mannequin with a replicated MontagePlayer. Every machine records its own starts and finishes.
UCLASS()
class CKTESTS_API ACk_AutoTest_NetSubject_MontagePlayer_UE : public ACk_AutoTest_NetSubject
{
    GENERATED_BODY()

public:
    ACk_AutoTest_NetSubject_MontagePlayer_UE();

    static auto
    Find(
        UWorld* InWorld) -> ACk_AutoTest_NetSubject_MontagePlayer_UE*;

    auto
    Request_AddMontagePlayer(
        FCk_Handle& InHandle) -> void;

    auto
    Get_Starts(
        int32 InPlayInstanceId) const -> TArray<FCk_AutoTest_MontageStart>;

protected:
    auto PostInitializeComponents() -> void override;

private:
    UFUNCTION()
    void
    OnStarted(
        FCk_Handle_MontagePlayer InHandle,
        const FCk_MontagePlayer_State& InState);

    UFUNCTION()
    void
    OnFinished(
        FCk_Handle_MontagePlayer InHandle,
        const FCk_MontagePlayer_State& InState,
        ECk_MontagePlayer_FinishReason InReason);

public:
    UPROPERTY(Transient)
    FCk_Handle_MontagePlayer _TestMontagePlayer;

    TArray<FCk_AutoTest_MontageStart> _Starts;
    TArray<int32> _Finished;

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<USkeletalMeshComponent> _Mesh;
};

// --------------------------------------------------------------------------------------------------------------------
