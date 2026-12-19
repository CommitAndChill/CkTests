#include "CkTests/Net/CkAutoTest_NetSubject_PinnedDependent.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Utils.h"

#include "CkTests/Net/CkAutoTest_NetSubject_LifetimeTransfer.h"

#include "EngineUtils.h"
#include "Engine/World.h"

// --------------------------------------------------------------------------------------------------------------------

ACk_AutoTest_NetSubject_PinnedHost_UE::
    ACk_AutoTest_NetSubject_PinnedHost_UE()
{
    _EntityScriptClass = nullptr;
}

auto
    ACk_AutoTest_NetSubject_PinnedHost_UE::
    Find(
        UWorld* InWorld)
    -> ACk_AutoTest_NetSubject_PinnedHost_UE*
{
    if (InWorld == nullptr)
    { return nullptr; }

    for (auto It = TActorIterator<ACk_AutoTest_NetSubject_PinnedHost_UE>(InWorld); It; ++It)
    { return *It; }

    return nullptr;
}

// --------------------------------------------------------------------------------------------------------------------

auto
    UCk_AutoTest_NetSubject_PinnedDependent_EntityScript_UE::
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams)
    -> ECk_EntityScript_ConstructionFlow
{
    const auto Flow = Super::Construct(InHandle, InSpawnParams);

    if (NOT UCk_Utils_Net_UE::Get_IsEntityNetMode_Host(InHandle))
    { return Flow; }

    auto* Host = ACk_AutoTest_NetSubject_PinnedHost_UE::Find(UCk_Utils_EntityLifetime_UE::Get_WorldForEntity(InHandle));

    CK_ENSURE_IF_NOT(ck::IsValid(Host), TEXT("No PinnedHost actor in the world of [{}]; its dependent child is not built"), InHandle)
    { return Flow; }

    auto Child = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(InHandle);
    UCk_Utils_Net_UE::Copy(InHandle, Child);
    UCk_Utils_Net_UE::Request_PinReplicationHost(Child, Host);
    UCk_Utils_EntityReplicationDriver_UE::Request_TryReplicateExisting(Child, InHandle,
        {FCk_EntityReplicationDriver_Spec{UCk_AutoTest_LateDependent_LateChild_ConstructionScript_UE::StaticClass()}});

    return Flow;
}

// --------------------------------------------------------------------------------------------------------------------

ACk_AutoTest_NetSubject_PinnedDependent_UE::
    ACk_AutoTest_NetSubject_PinnedDependent_UE()
{
    bAlwaysRelevant = false;
    _EntityScriptClass = UCk_AutoTest_NetSubject_PinnedDependent_EntityScript_UE::StaticClass();
}

auto
    ACk_AutoTest_NetSubject_PinnedDependent_UE::
    Find(
        UWorld* InWorld)
    -> ACk_AutoTest_NetSubject_PinnedDependent_UE*
{
    if (InWorld == nullptr)
    { return nullptr; }

    for (auto It = TActorIterator<ACk_AutoTest_NetSubject_PinnedDependent_UE>(InWorld); It; ++It)
    { return *It; }

    return nullptr;
}
