#include "CkTests/Net/Probes/CkCue_TestOrderGroup_Subsystem.h"

#include "NativeGameplayTags.h"

// --------------------------------------------------------------------------------------------------------------------

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CkTests_Cue_TestOrderGroup, "CkTests.Cue.TestOrderGroup");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CkTests_Cue_TestOrder, "CkTests.Cue.TestOrder");

bool ACk_CueRelay_TestOrder_UE::HoldsOnClients = false;
TArray<int32> ACk_CueRelay_TestOrder_UE::Arrivals;

bool UCk_CueExecutor_TestOrder_Subsystem_UE::IsEnabled = false;

// --------------------------------------------------------------------------------------------------------------------

namespace ck_cue_test_order_group
{
    auto Record(const FInstancedStruct& InSpawnParams) -> void
    {
        if (const auto* Params = InSpawnParams.GetPtr<FCk_CueOrder_TestParams>();
            Params != nullptr)
        { ACk_CueRelay_TestOrder_UE::Arrivals.Add(Params->Index); }
    }
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_CueRelay_TestOrder_UE::
    BeginPlay()
    -> void
{
    DoTryHold();
    Super::BeginPlay();
}

auto
    ACk_CueRelay_TestOrder_UE::
    OnRep_Owner()
    -> void
{
    DoTryHold();
    Super::OnRep_Owner();
}

auto
    ACk_CueRelay_TestOrder_UE::
    DoTryHold()
    -> void
{
    if (NOT HoldsOnClients || _IsReleased || GetNetMode() != NM_Client || GetOwner() == nullptr)
    { return; }

    _HeldOwner = GetOwner();
    SetOwner(nullptr);
}

auto
    ACk_CueRelay_TestOrder_UE::
    Request_Release()
    -> void
{
    _IsReleased = true;
    SetOwner(_HeldOwner.Get());

    // Registers now instead of on the relay's next retry. Through reflection because the notify is private.
    if (auto* Notify = FindFunction(TEXT("OnRep_GroupSubsystemClass"));
        Notify != nullptr)
    { ProcessEvent(Notify, nullptr); }
}

auto
    ACk_CueRelay_TestOrder_UE::
    Get_HeldOwner() const
    -> AActor*
{
    return _HeldOwner.Get();
}

auto
    ACk_CueRelay_TestOrder_UE::
    Server_RequestExecuteCue_AsOwningPlayer_Implementation(
        FGameplayTag InCueName,
        const FInstancedStruct& InSpawnParams)
    -> void
{
    ck_cue_test_order_group::Record(InSpawnParams);
}

auto
    ACk_CueRelay_TestOrder_UE::
    Server_RequestExecuteCue_ServerOnly_Reliable_Implementation(
        FCk_Handle InOwnerEntity,
        FGameplayTag InCueName,
        const FInstancedStruct& InSpawnParams)
    -> void
{
    ck_cue_test_order_group::Record(InSpawnParams);
}

// --------------------------------------------------------------------------------------------------------------------

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    Get_TestCueName()
    -> FGameplayTag
{
    return TAG_CkTests_Cue_TestOrder;
}

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    ShouldCreateSubsystem(
        UObject* InOuter) const
    -> bool
{
    return IsEnabled && Super::ShouldCreateSubsystem(InOuter);
}

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    Get_GroupTag() const
    -> FGameplayTag
{
    return TAG_CkTests_Cue_TestOrderGroup;
}

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    Get_ActorClass() const
    -> TSubclassOf<ACk_ActorRelay_UE>
{
    return ACk_CueRelay_TestOrder_UE::StaticClass();
}

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    Get_CueSubsystemClass() const
    -> TSubclassOf<UCk_CueSubsystem_Base_UE>
{
    return UCk_GenericCueSubsystem_UE::StaticClass();
}

auto
    UCk_CueExecutor_TestOrder_Subsystem_UE::
    Get_DedicatedServerPolicy() const
    -> ECk_Cue_DedicatedServerPolicy
{
    return ECk_Cue_DedicatedServerPolicy::GameplayRelevant;
}

// --------------------------------------------------------------------------------------------------------------------
