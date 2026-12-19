// A dependent child pinned to an always-relevant actor outlives its owner's actor leaving a client's relevancy. When the
// owner returns, the client builds a new owner driver with the same expected dependent count, and the surviving child
// must be counted on it again, or the new owner never reaches dependents-replication-complete on that client.
//
// Surface in Session Frontend: Ck.EntityReplicationDriver.Net.PinnedDependent_*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

#include "CkCore/Ensure/CkEnsure_Tracker.h"
#include "CkCore/Format/CkFormat.h"

#include "CkEcs/EntityBridge/CkEntityBridge_Utils.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Fragment.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Fragment.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Utils.h"

#include "CkTests/Net/CkAutoTest_NetSubject_PinnedDependent.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_repdriver_pinned_dependent
{
    using FDriver = UCk_Fragment_EntityReplicationDriver_Rep;

    inline constexpr auto ConvergeSeconds = 15.0;

    struct FState
    {
        FCk_Handle ClientChild;
        uint64 OverCountEnsuresAtStart = 0;
    };

    auto
        Get_OverCountEnsures()
        -> uint64
    {
        auto Count = uint64{0};

        for (const auto& Occurrence : ck::ensure::Get_EnsureOccurrenceTracker().GetSnapshot())
        {
            if (Occurrence.Signature.Expression.Contains(TEXT("_NumSyncedDependentReplicationDrivers <= _ExpectedNumberOfDependentReplicationDrivers")))
            { Count += Occurrence.Count; }
        }

        return Count;
    }

    auto
        Get_Owner(
            UWorld* InWorld)
        -> FCk_Handle
    {
        auto* Subject = ACk_AutoTest_NetSubject_PinnedDependent_UE::Find(InWorld);
        return Subject != nullptr ? UCk_Utils_EntityBridge_UE::TryGet_Entity(Subject) : FCk_Handle{};
    }

    auto
        Get_OwnerDriver(
            const FCk_Handle& InOwner)
        -> FDriver*
    {
        if (ck::Is_NOT_Valid(InOwner) || NOT UCk_Utils_EntityReplicationDriver_UE::Has(InOwner))
        { return nullptr; }

        return InOwner.Get<TObjectPtr<FDriver>>().Get();
    }

    auto
        Get_ChildDriver(
            UWorld* InWorld)
        -> FDriver*
    {
        auto* Host = ACk_AutoTest_NetSubject_PinnedHost_UE::Find(InWorld);
        if (Host == nullptr)
        { return nullptr; }

        auto* Found = static_cast<FDriver*>(nullptr);
        ForEachObjectWithOuter(Host, [&Found](UObject* InObject)
        {
            if (auto* Driver = Cast<FDriver>(InObject); Driver != nullptr && Found == nullptr)
            { Found = Driver; }
        }, EGetObjectsFlags::None);

        return Found;
    }

    auto
        Get_IsComplete(
            const FCk_Handle& InOwner)
        -> bool
    {
        return ck::IsValid(InOwner)
            && UCk_Utils_EntityReplicationDriver_UE::Has(InOwner)
            && UCk_Utils_EntityReplicationDriver_UE::Get_IsReplicationCompleteAllDependents(InOwner);
    }

    auto
        Get_Synced(
            const FDriver* InDriver)
        -> int32
    {
        const auto* Property = FindFProperty<FIntProperty>(FDriver::StaticClass(), TEXT("_NumSyncedDependentReplicationDrivers"));
        return InDriver != nullptr && Property != nullptr ? Property->GetPropertyValue_InContainer(InDriver) : INDEX_NONE;
    }

    auto
        Describe_Client(
            const FState& InState)
        -> FString
    {
        auto* Client = ck::auto_test::net::Get_ClientWorld(0);
        const auto Owner = Get_Owner(Client);
        const auto* OwnerDriver = Get_OwnerDriver(Owner);
        const auto* ChildDriver = Get_ChildDriver(Client);
        const auto Child = ChildDriver != nullptr ? ChildDriver->Get_AssociatedEntity() : FCk_Handle{};
        const auto ChildOwner = ck::IsValid(Child) && Child.Has<ck::FFragment_LifetimeOwner>()
            ? UCk_Utils_EntityLifetime_UE::Get_LifetimeOwner(Child, ECk_PendingKill_Policy::IncludePendingKill)
            : FCk_Handle{};

        return ck::Format_UE(TEXT("client: owner actor [{}], owner entity [{}], owner expected [{}] synced [{}], complete [{}] | "
            "child driver [{}], child entity [{}] (same as before: {}), child lifetime owner [{}] (is the owner: {}), child's "
            "published owner driver is the owner's driver: {} | over-count ensures since start: {}"),
            ACk_AutoTest_NetSubject_PinnedDependent_UE::Find(Client) != nullptr,
            Owner,
            OwnerDriver != nullptr ? OwnerDriver->Get_ExpectedNumberOfDependentReplicationDrivers() : INDEX_NONE,
            Get_Synced(OwnerDriver),
            Get_IsComplete(Owner),
            GetNameSafe(ChildDriver),
            Child,
            ck::IsValid(Child) && Child == InState.ClientChild,
            ChildOwner,
            ck::IsValid(ChildOwner) && ChildOwner == Owner,
            ChildDriver != nullptr && OwnerDriver != nullptr && ChildDriver->Get_OwningEntityDriver() == OwnerDriver,
            Get_OverCountEnsures() - InState.OverCountEnsuresAtStart);
    }

    auto
        Request_SetInRange(
            UWorld* InServer,
            bool InInRange)
        -> void
    {
        auto* Subject = ACk_AutoTest_NetSubject_PinnedDependent_UE::Find(InServer);
        if (Subject == nullptr)
        { return; }

        Subject->SetNetCullDistanceSquared(InInRange ? 225000000.0f : 100.0f * 100.0f);
        Subject->SetActorLocation(InInRange ? FVector::ZeroVector : FVector{1000000.0, 0.0, 0.0});
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_PinnedDependent_OwnerReturnsToRelevancy_CompletesAgain,
    "Ck.EntityReplicationDriver.Net.PinnedDependent_OwnerReturnsToRelevancy_CompletesAgain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkEntityReplicationDriverNet_PinnedDependent_OwnerReturnsToRelevancy_CompletesAgain::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_pinned_dependent;

    // CkActorRelay x Iris ambient noise under multi-client PIE; the verdicts are the assertions. Restored at the end.
    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    const auto State = MakeShared<FState>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InServer) -> void
        {
            State->OverCountEnsuresAtStart = Get_OverCountEnsures();

            auto SpawnInfo = FActorSpawnParameters{};
            SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

            if (InServer->SpawnActor<ACk_AutoTest_NetSubject_PinnedHost_UE>(
                    ACk_AutoTest_NetSubject_PinnedHost_UE::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
            { AddError(TEXT("server: SpawnActor of the pinned host returned null")); }

            if (InServer->SpawnActor<ACk_AutoTest_NetSubject_PinnedDependent_UE>(
                    ACk_AutoTest_NetSubject_PinnedDependent_UE::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
            { AddError(TEXT("server: SpawnActor of the owner subject returned null")); }
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            const auto* Child = Get_ChildDriver(ck::auto_test::net::Get_ServerWorld());
            return Child != nullptr && Child->Get_HasPublishedReplicationData();
        }),
        ConvergeSeconds, TEXT("server: the owner builds its pinned child and publishes it")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            const auto* Child = Get_ChildDriver(Server);
            const auto* OwnerDriver = Get_OwnerDriver(Get_Owner(Server));

            if (Child == nullptr || OwnerDriver == nullptr)
            { AddError(TEXT("server: owner or pinned child driver missing at the cross-check")); return false; }

            TestTrue(TEXT("server: the pinned child is flagged a dependent of its owner (built in the owner's construction)"),
                Child->Get_ReplicationData().Get_IsOwningEntityDriverDependentOnThis());
            TestTrue(TEXT("server: the child's published owner is the owner's driver"),
                Child->Get_OwningEntityDriver() == OwnerDriver);
            TestTrue(FString::Printf(TEXT("server: the owner expects at least 2 dependents (itself and the child), got %d"),
                OwnerDriver->Get_ExpectedNumberOfDependentReplicationDrivers()),
                OwnerDriver->Get_ExpectedNumberOfDependentReplicationDrivers() >= 2);
            TestTrue(TEXT("server: the owner's driver lives on the cullable subject, the child's on the pinned host"),
                OwnerDriver->GetTypedOuter<AActor>() == ACk_AutoTest_NetSubject_PinnedDependent_UE::Find(Server)
                && Child->GetTypedOuter<AActor>() == ACk_AutoTest_NetSubject_PinnedHost_UE::Find(Server));
            return true;
        }),
        TEXT("server cross-check: a flagged dependent on another actor")));

    // ---- Control: first arrival completes -------------------------------------------------------------------

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        { return Get_IsComplete(Get_Owner(ck::auto_test::net::Get_ClientWorld(0))); }),
        ConvergeSeconds, TEXT("control: the owner reaches dependents-replication-complete on the client at first arrival")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            const auto* ChildDriver = Get_ChildDriver(Client);
            State->ClientChild = ChildDriver != nullptr ? ChildDriver->Get_AssociatedEntity() : FCk_Handle{};

            const auto Passed = Get_IsComplete(Get_Owner(Client)) && ck::IsValid(State->ClientChild);
            if (NOT Passed)
            { AddError(ck::Format_UE(TEXT("control failed: {}"), Describe_Client(*State))); }
            return true;
        }),
        TEXT("control: record the client's child")));

    // ---- The owner leaves the client's relevancy; the pinned child stays ------------------------------------

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InServer) -> void { Request_SetInRange(InServer, false); })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            return ACk_AutoTest_NetSubject_PinnedDependent_UE::Find(Client) == nullptr && ck::IsValid(State->ClientChild);
        }),
        ConvergeSeconds, TEXT("the owner's actor leaves the client while the pinned child survives there")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InServer) -> void { Request_SetInRange(InServer, true); })));

    // ---- The owner returns: its new driver must complete again ----------------------------------------------

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        { return Get_IsComplete(Get_Owner(ck::auto_test::net::Get_ClientWorld(0))); }),
        ConvergeSeconds, TEXT("the returned owner reaches dependents-replication-complete on the client")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            const auto Owner = Get_Owner(Client);
            const auto* ChildDriver = Get_ChildDriver(Client);
            const auto Child = ChildDriver != nullptr ? ChildDriver->Get_AssociatedEntity() : FCk_Handle{};
            const auto ChildOwner = ck::IsValid(Child) && Child.Has<ck::FFragment_LifetimeOwner>()
                ? UCk_Utils_EntityLifetime_UE::Get_LifetimeOwner(Child, ECk_PendingKill_Policy::IncludePendingKill)
                : FCk_Handle{};

            const auto Complete = Get_IsComplete(Owner);
            const auto SameChild = ck::IsValid(Child) && Child == State->ClientChild;
            const auto UnderOwner = ck::IsValid(ChildOwner) && ChildOwner == Owner;
            const auto NoOverCount = Get_OverCountEnsures() == State->OverCountEnsuresAtStart;

            if (NOT (Complete && SameChild && UnderOwner && NoOverCount))
            { AddError(ck::Format_UE(TEXT("after the owner returned: {}"), Describe_Client(*State))); }
            else
            { AddInfo(ck::Format_UE(TEXT("after the owner returned: {}"), Describe_Client(*State))); }

            return true;
        }),
        TEXT("the returned owner completes, the child is the same entity and is parented under it")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
        {
            FAutomationTestBase::bSuppressLogErrors = false;
            FAutomationTestBase::bSuppressLogWarnings = false;
            return true;
        }),
        TEXT("restore log suppression statics")));

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
