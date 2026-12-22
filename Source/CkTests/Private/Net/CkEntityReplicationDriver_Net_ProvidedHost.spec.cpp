// An entity built under an owner that does not replicate replicates only when the replication host provider names a host
// for it. With no host it keeps its owner's replication and gets no driver.
//
// Surface in Session Frontend: Ck.EntityReplicationDriver.Net.ProvidedHost_*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "UObject/UObjectHash.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Fragment.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Utils.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkTests/Net/CkAutoTest_NetSubject_LifetimeTransfer.h"
#include "CkTests/Net/CkAutoTest_NetSubject_PinnedDependent.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_repdriver_provided_host
{
    using FDriver = UCk_Fragment_EntityReplicationDriver_Rep;

    inline constexpr auto ConvergeSeconds = 15.0;

    auto
        Request_CreateNonReplicatingOwner(
            UWorld& InServer)
        -> FCk_Handle
    {
        auto Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(
            UCk_Utils_EcsWorld_Subsystem_UE::TryGet_TransientEntityForWorld(InServer));
        UCk_Utils_Net_UE::Add(Owner, FCk_Net_ConnectionSettings{
            ECk_Replication::DoesNotReplicate, ECk_Net_NetModeType::ClientAndHost, ECk_Net_EntityNetRole::Authority});

        return Owner;
    }

    // The build asks the provider before it returns, so InProvider is installed for the build only
    auto
        Request_BuildWithProvider(
            FCk_Handle& InOwner,
            ck::replication_host::FProvider InProvider)
        -> FCk_Handle
    {
        auto PreviousProvider = ck::replication_host::Exchange(MoveTemp(InProvider));
        const auto Built = UCk_Utils_EntityReplicationDriver_UE::Request_BuildAndReplicate(InOwner,
            FCk_EntityReplicationDriver_Spec{UCk_AutoTest_LateDependent_LateChild_ConstructionScript_UE::StaticClass()});
        ck::replication_host::Exchange(MoveTemp(PreviousProvider));

        return Built;
    }

    auto
        Get_ReplicaOnHost(
            UWorld* InWorld)
        -> FCk_Handle
    {
        auto* Host = ACk_AutoTest_NetSubject_PinnedHost_UE::Find(InWorld);
        if (Host == nullptr)
        { return {}; }

        auto Replica = FCk_Handle{};
        ForEachObjectWithOuter(Host, [&Replica](UObject* InObject)
        {
            if (const auto* Driver = Cast<FDriver>(InObject); Driver != nullptr && ck::Is_NOT_Valid(Replica))
            { Replica = Driver->Get_AssociatedEntity(); }
        }, EGetObjectsFlags::None);

        return Replica;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ProvidedHost_Host_ReplicatesUnderNonReplicatingOwner,
    "Ck.EntityReplicationDriver.Net.ProvidedHost_Host_ReplicatesUnderNonReplicatingOwner",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkEntityReplicationDriverNet_ProvidedHost_Host_ReplicatesUnderNonReplicatingOwner::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_provided_host;

    // CkActorRelay x Iris ambient noise under multi-client PIE; the verdicts are the assertions. Restored at the end.
    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto SpawnInfo = FActorSpawnParameters{};
            SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

            auto* Host = InServer->SpawnActor<ACk_AutoTest_NetSubject_PinnedHost_UE>(
                ACk_AutoTest_NetSubject_PinnedHost_UE::StaticClass(), FTransform::Identity, SpawnInfo);

            if (Host == nullptr)
            { AddError(TEXT("server: SpawnActor of the host returned null")); return; }

            auto Owner = Request_CreateNonReplicatingOwner(*InServer);
            const auto Built = Request_BuildWithProvider(Owner,
                [Owner, Host](const FCk_Handle& InOwner, const TArray<FCk_EntityReplicationDriver_Spec>&) -> AActor*
                { return InOwner == Owner ? Host : nullptr; });

            if (ck::Is_NOT_Valid(Built))
            { AddError(TEXT("server: the entity was not built")); return; }

            TestTrue(TEXT("server: the owner still does not replicate"),
                UCk_Utils_Net_UE::Get_EntityReplication(Owner) == ECk_Replication::DoesNotReplicate);
            TestTrue(TEXT("server: the built entity replicates"),
                UCk_Utils_Net_UE::Get_EntityReplication(Built) == ECk_Replication::Replicates);
            TestTrue(TEXT("server: the built entity has a replication driver"),
                UCk_Utils_EntityReplicationDriver_UE::Has(Built));
            TestTrue(TEXT("server: the built entity's replication host is the provided Actor"),
                UCk_Utils_Net_UE::TryGet_ReplicationHostActor(Built) == Host);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            const auto Replica = Get_ReplicaOnHost(ck::auto_test::net::Get_ClientWorld(0));
            return ck::IsValid(Replica) && Replica.Has<ck::auto_test::lifetime_transfer::FTag_LateDependent_LateChild>();
        }),
        ConvergeSeconds, TEXT("client: the built entity arrives on the provided host and runs its construction script")));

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ProvidedHost_NoHost_KeepsDoesNotReplicate,
    "Ck.EntityReplicationDriver.Net.ProvidedHost_NoHost_KeepsDoesNotReplicate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkEntityReplicationDriverNet_ProvidedHost_NoHost_KeepsDoesNotReplicate::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_provided_host;

    // CkActorRelay x Iris ambient noise under multi-client PIE; the verdicts are the assertions. Restored at the end.
    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto Owner = Request_CreateNonReplicatingOwner(*InServer);
            const auto Built = Request_BuildWithProvider(Owner,
                [](const FCk_Handle&, const TArray<FCk_EntityReplicationDriver_Spec>&) -> AActor* { return nullptr; });

            if (ck::Is_NOT_Valid(Built))
            { AddError(TEXT("server: the entity was not built")); return; }

            TestTrue(TEXT("server: the construction script ran on the built entity"),
                Built.Has<ck::auto_test::lifetime_transfer::FTag_LateDependent_LateChild>());
            TestTrue(TEXT("server: the built entity does not replicate"),
                UCk_Utils_Net_UE::Get_EntityReplication(Built) == ECk_Replication::DoesNotReplicate);
            TestFalse(TEXT("server: the built entity has no replication driver"),
                UCk_Utils_EntityReplicationDriver_UE::Has(Built));
        })));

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
