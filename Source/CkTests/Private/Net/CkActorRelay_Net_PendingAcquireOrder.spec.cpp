// Acquires that wait for a channel resolve in the order they were made. A full one-channel pool keeps them waiting;
// lifting its entity limit makes them resolvable.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkActorRelay/CkActorRelay_Actor.h"
#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_Utils.h"
#include "CkEcs/EntityScript/CkEntityScript_Utils.h"

#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Net/Probes/CkActorRelay_TestAcquireReceiver.h"
#include "CkTests/Net/Probes/CkActorRelay_TestPoolGroup_Subsystem.h"
#include "CkTests/Net/Probes/CkActorRelay_TestProbeGroup_Subsystem.h"
#include "CkTests/Snapshot/CkAutoTest_Snapshot_RelayDependent.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "UObject/StrongObjectPtr.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_actorrelay_net_pendingacquireorder
{
    constexpr auto kReadyTimeoutSeconds = 60.0f;
    constexpr auto kStepTimeoutSeconds  = 30.0;
    const auto MapPath = FString{TEXT("/Engine/Maps/Entry")};

    using FGroup = UCk_ActorRelay_Group_Subsystem_Base_UE;
    using FPoolGroup = UCk_ActorRelay_TestPoolGroup_Subsystem_UE;
    using FPlayerGroup = UCk_ActorRelay_TestProbeGroup_Subsystem_UE;
    using FRecord = TSharedRef<TArray<int32>>;

    template <typename T_Group>
    auto Get_Group() -> T_Group*
    {
        auto* Server = ck::auto_test::net::Get_ServerWorld();
        return Server != nullptr ? Server->GetSubsystem<T_Group>() : nullptr;
    }

    auto Get_HostPlayerState() -> APlayerState*
    {
        auto* Server = ck::auto_test::net::Get_ServerWorld();
        auto* Controller = Server != nullptr ? Server->GetFirstPlayerController() : nullptr;
        return Controller != nullptr ? Controller->PlayerState.Get() : nullptr;
    }

    auto Spawn_Under(const FCk_ActorRelay_ChannelResult& InChannel) -> void
    {
        auto Owner = InChannel.Get_ChannelEntity();
        UCk_Utils_EntityScript_UE::Request_SpawnEntity(
            Owner, UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::StaticClass(), FInstancedStruct{}, {});
    }

    auto Acquire(FCk_Handle_PendingActorRelay InPending, TFunction<void(FCk_ActorRelay_ChannelResult)> InCallback) -> void
    { UCk_Utils_PendingActorRelay_UE::Promise_OnAcquired(InPending, MoveTemp(InCallback)); }

    auto Acquire_Recorded(FCk_Handle_PendingActorRelay InPending, const FRecord& InRecord, int32 InIndex) -> void
    { Acquire(InPending, [InRecord, InIndex](FCk_ActorRelay_ChannelResult) { InRecord->Add(InIndex); }); }

    auto Format(const TArray<int32>& InOrder) -> FString
    { return FString::JoinBy(InOrder, TEXT(","), [](int32 InIndex) { return FString::FromInt(InIndex); }); }

    // Opens a one-machine PIE with a one-channel server pool, fills it to its limit of one entity, and runs InBody.
    auto Enqueue_WithFullPool(FAutomationTestBase* InTest, TFunction<void(FPoolGroup&)> InBody) -> void
    {
        FPoolGroup::Limits = FPoolGroup::FLimits{true, 1, 1, false};

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, MapPath));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, kReadyTimeoutSeconds));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest, FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            const auto* Group = Get_Group<FPoolGroup>();
            return Group != nullptr && Group->Get_ServerChannels().Num() == 1;
        }), kStepTimeoutSeconds, TEXT("the test group's channel is ready")));
        // The channel can resolve before its ready broadcast; these rows make that broadcast themselves.
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda(
            [InTest, Body = MoveTemp(InBody)](UWorld*) -> void
            {
                auto* Group = Get_Group<FPoolGroup>();
                if (NOT InTest->TestNotNull(TEXT("SETUP: the test group exists"), Group))
                { return; }

                auto Filler = Group->Request_AcquireChannel();
                const auto Channel = Group->Try_ResolvePending(Filler);
                if (NOT InTest->TestTrue(TEXT("SETUP: the empty channel resolves"), ck::IsValid(Channel)))
                { return; }
                Spawn_Under(Channel);

                auto Probe = Group->Request_AcquireChannel();
                if (NOT InTest->TestFalse(TEXT("SETUP: the full pool leaves an acquire waiting"),
                    ck::IsValid(Group->Try_ResolvePending(Probe))))
                { return; }

                Body(*Group);
            })));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest, FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
        {
            FPoolGroup::Limits = FPoolGroup::FLimits{};
            return true;
        }), TEXT("the test group's limits are restored")));
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PendingAcquireOrder_RequestOrder,
    "Ck.ActorRelay.Net.PendingAcquireOrder.RequestOrder",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PendingAcquireOrder_RequestOrder::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_pendingacquireorder;

    Enqueue_WithFullPool(this, [this](FPoolGroup& InGroup) -> void
    {
        const auto Record = MakeShared<TArray<int32>>();
        auto Receivers = TArray<TStrongObjectPtr<UCk_ActorRelay_TestAcquireReceiver_UE>>{};

        for (auto Index = 0; Index < 6; ++Index)
        {
            if (Index % 2 == 0)
            {
                Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, Index);
                continue;
            }

            auto* Receiver = Receivers.Emplace_GetRef(NewObject<UCk_ActorRelay_TestAcquireReceiver_UE>()).Get();
            Receiver->Index = Index;
            Receiver->Record = Record;

            auto Delegate = FCk_Delegate_ActorRelay_Acquired{};
            Delegate.BindDynamic(Receiver, &UCk_ActorRelay_TestAcquireReceiver_UE::OnAcquired);
            auto Pending = InGroup.Request_AcquireChannel();
            UCk_Utils_PendingActorRelay_UE::Promise_OnAcquired(Pending, Delegate);
        }
        TestEqual(TEXT("every acquire waits while the pool is full"), Format(*Record), FString{});

        FPoolGroup::Limits.MaxEntities = 0;
        InGroup.DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("both overloads resolve in the order they were requested"), Format(*Record), FString{TEXT("0,1,2,3,4,5")});

        InGroup.DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("a resolved acquire does not run again"), Record->Num(), 6);
    });

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PendingAcquireOrder_LaterAcquireDoesNotOvertake,
    "Ck.ActorRelay.Net.PendingAcquireOrder.LaterAcquireDoesNotOvertake",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PendingAcquireOrder_LaterAcquireDoesNotOvertake::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_pendingacquireorder;

    Enqueue_WithFullPool(this, [this](FPoolGroup& InGroup) -> void
    {
        const auto Record = MakeShared<TArray<int32>>();
        for (auto Index = 0; Index < 3; ++Index)
        { Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, Index); }

        // No broadcast: a channel resolves up to 0.1 s before it announces itself.
        FPoolGroup::Limits.MaxEntities = 0;
        Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, 3);
        TestEqual(TEXT("an acquire made before the broadcast runs after the ones already waiting"),
            Format(*Record), FString{TEXT("0,1,2,3")});
    });

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PendingAcquireOrder_NestedTakesItsParentsPlace,
    "Ck.ActorRelay.Net.PendingAcquireOrder.NestedTakesItsParentsPlace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PendingAcquireOrder_NestedTakesItsParentsPlace::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_pendingacquireorder;

    Enqueue_WithFullPool(this, [this](FPoolGroup& InGroup) -> void
    {
        const auto Record = MakeShared<TArray<int32>>();
        auto* Group = &InGroup;

        Acquire(InGroup.Request_AcquireChannel(), [Record, Group](FCk_ActorRelay_ChannelResult) -> void
        {
            Record->Add(0);
            Acquire_Recorded(Group->Request_AcquireChannel(), Record, 1);
        });
        // This one refills the channel, so the acquire it makes has to wait.
        Acquire(InGroup.Request_AcquireChannel(), [Record, Group](FCk_ActorRelay_ChannelResult InChannel) -> void
        {
            Record->Add(2);
            Spawn_Under(InChannel);
            Acquire_Recorded(Group->Request_AcquireChannel(), Record, 3);
        });
        Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, 4);

        FPoolGroup::Limits.MaxEntities = 2;
        InGroup.DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("an acquire made in a callback resolves at once when it can, and holds back the ones behind it when it cannot"),
            Format(*Record), FString{TEXT("0,1,2")});

        FPoolGroup::Limits.MaxEntities = 0;
        InGroup.DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("a waiting acquire made in a callback keeps its parent's place"),
            Format(*Record), FString{TEXT("0,1,2,3,4")});
    });

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PendingAcquireOrder_NestedBroadcastRunsNothingTwice,
    "Ck.ActorRelay.Net.PendingAcquireOrder.NestedBroadcastRunsNothingTwice",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PendingAcquireOrder_NestedBroadcastRunsNothingTwice::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_pendingacquireorder;

    Enqueue_WithFullPool(this, [this](FPoolGroup& InGroup) -> void
    {
        const auto Record = MakeShared<TArray<int32>>();
        const auto HasBroadcast = MakeShared<bool>(false);
        auto* Group = &InGroup;

        Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, 0);
        Acquire(InGroup.Request_AcquireChannel(), [Record, HasBroadcast, Group](FCk_ActorRelay_ChannelResult) -> void
        {
            Record->Add(1);
            if (*HasBroadcast)
            { return; }
            *HasBroadcast = true;
            Group->DoBroadcastChannelReadyChanged();
        });
        Acquire_Recorded(InGroup.Request_AcquireChannel(), Record, 2);

        FPoolGroup::Limits.MaxEntities = 0;
        InGroup.DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("a broadcast made in a callback runs every acquire once, in order"),
            Format(*Record), FString{TEXT("0,1,2")});
    });

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PendingAcquireOrder_StuckPlayerBlocksNobodyElse,
    "Ck.ActorRelay.Net.PendingAcquireOrder.StuckPlayerBlocksNobodyElse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PendingAcquireOrder_StuckPlayerBlocksNobodyElse::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_pendingacquireorder;

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, MapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, kReadyTimeoutSeconds));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
    {
        auto* Group = Get_Group<FPlayerGroup>();
        auto* Host = Get_HostPlayerState();
        if (Group == nullptr || Host == nullptr)
        { return false; }
        auto Pending = Group->Request_AcquireChannel_ForPlayer(Host);
        return ck::IsValid(Group->Try_ResolvePending(Pending));
    }), kStepTimeoutSeconds, TEXT("the host player's channel is ready")));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InWorld) -> void
    {
        auto* Group = Get_Group<FPlayerGroup>();
        auto* Host = Get_HostPlayerState();
        auto* WithoutPool = InWorld->SpawnActor<APlayerState>();
        if (NOT TestNotNull(TEXT("SETUP: the player-owned test group exists"), Group) ||
            NOT TestNotNull(TEXT("SETUP: a player state with no channel pool spawns"), WithoutPool))
        { return; }

        Group->Set_MaxEntitiesPerChannelForTest(1);
        auto Filler = Group->Request_AcquireChannel_ForPlayer(Host);
        const auto Channel = Group->Try_ResolvePending(Filler);
        if (NOT TestTrue(TEXT("SETUP: the host player's channel resolves"), ck::IsValid(Channel)))
        { return; }
        Spawn_Under(Channel);

        const auto Record = MakeShared<TArray<int32>>();
        Acquire_Recorded(Group->Request_AcquireChannel_ForPlayer(WithoutPool), Record, 0);
        Acquire_Recorded(Group->Request_AcquireChannel_ForPlayer(Host), Record, 1);
        Acquire_Recorded(Group->Request_AcquireChannel_ForPlayer(WithoutPool), Record, 2);
        Acquire_Recorded(Group->Request_AcquireChannel_ForPlayer(Host), Record, 3);
        TestEqual(TEXT("SETUP: all four acquires wait"), Format(*Record), FString{});

        Group->Set_MaxEntitiesPerChannelForTest(0);
        Group->DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("the host's acquires resolve in order past a player whose channel never comes"),
            Format(*Record), FString{TEXT("1,3")});

        WithoutPool->Destroy();
        Group->DoBroadcastChannelReadyChanged();
        TestEqual(TEXT("the other player's acquires never resolve"), Record->Num(), 2);
    })));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
