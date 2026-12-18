// A client swapped in by a seamless reload (new controller and player state, no PostLogin) still gets its player channels.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"

#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_GroupSubsystem.h"
#include "CkSnapshot/Subsystem/CkSnapshot_Subsystem.h"

#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Net/Probes/CkActorRelay_TestProbe.h"
#include "CkTests/Net/Probes/CkActorRelay_TestProbeGroup_Subsystem.h"
#include "CkTests/Snapshot/CkSnapshot_TestHarness_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_actorrelay_net_seamlessreload
{
    constexpr auto kNumPIEClients         = 2;
    constexpr auto kReadyTimeoutSeconds   = 60.0f;
    constexpr auto kReloadTimeoutSeconds  = 60.0f;
    constexpr auto kSwapTimeoutSeconds    = 30.0;
    constexpr auto kResolveTimeoutSeconds = 10.0;
    constexpr auto kSettleFrames          = 60;
    constexpr auto kNumCycles             = 2;
    constexpr auto kClientIdx             = 0;
    constexpr auto kPongValueBase         = 700;

    const auto MapPath  = FString{TEXT("/Engine/Maps/Entry")};
    const auto SlotName = FName{TEXT("CkActorRelay_PlayerChannelsAfterSeamlessReload_Slot")};

    struct FState
    {
        TWeakObjectPtr<UWorld> _PreReloadServerWorld;
        TOptional<int32> _PreviousSeamlessTravel;
        bool _Inconclusive = false;
    };

    auto Get_Group(UWorld* InWorld) -> UCk_ActorRelay_TestProbeGroup_Subsystem_UE*
    {
        return InWorld != nullptr ? InWorld->GetSubsystem<UCk_ActorRelay_TestProbeGroup_Subsystem_UE>() : nullptr;
    }

    auto Get_HostController(UWorld* InServer) -> APlayerController*
    {
        if (InServer == nullptr)
        { return nullptr; }

        for (auto It = InServer->GetPlayerControllerIterator(); It; ++It)
        {
            if (auto* PC = It->Get(); PC != nullptr && PC->IsLocalController())
            { return PC; }
        }
        return nullptr;
    }

    auto Get_SwappedClientController(UWorld* InServer) -> APlayerController*
    {
        if (InServer == nullptr)
        { return nullptr; }

        for (auto It = InServer->GetPlayerControllerIterator(); It; ++It)
        {
            auto* PC = It->Get();
            if (PC == nullptr || PC->GetNetConnection() == nullptr)
            { continue; }

            if (PC->HasClientLoadedCurrentWorld() && ck::IsValid(PC->PlayerState))
            { return PC; }
        }
        return nullptr;
    }

    auto Get_ResolvedChannel(UWorld* InWorld, APlayerState* InPlayerState) -> ACk_ActorRelay_TestProbe_UE*
    {
        auto* Group = Get_Group(InWorld);
        if (Group == nullptr || ck::Is_NOT_Valid(InPlayerState))
        { return nullptr; }

        auto Pending = Group->Request_AcquireChannel_ForPlayer(InPlayerState);
        return Cast<ACk_ActorRelay_TestProbe_UE>(Group->Try_ResolvePending(Pending).Get_ChannelActor().Get());
    }

    auto Get_ClientOwningChannel(UWorld* InClient) -> ACk_ActorRelay_TestProbe_UE*
    {
        auto* PC = InClient != nullptr ? InClient->GetFirstPlayerController() : nullptr;
        return PC != nullptr ? Get_ResolvedChannel(InClient, PC->PlayerState) : nullptr;
    }

    auto Get_NumPlayersWithState(UWorld* InServer) -> int32
    {
        auto Count = 0;
        for (auto It = InServer->GetPlayerControllerIterator(); It; ++It)
        {
            if (auto* PC = It->Get(); PC != nullptr && ck::IsValid(PC->PlayerState))
            { ++Count; }
        }
        return Count;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_PlayerChannelsAfterSeamlessReload,
    "Ck.ActorRelay.Net.PlayerChannelsAfterSeamlessReload",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_PlayerChannelsAfterSeamlessReload::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_seamlessreload;

    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    ACk_ActorRelay_TestProbe_UE::Reset_Counters();
    const auto State = MakeShared<FState>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(kNumPIEClients, MapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(kNumPIEClients, kReadyTimeoutSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld*) -> void
        {
            auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("net.AllowPIESeamlessTravel"));
            if (CVar == nullptr)
            { AddError(TEXT("SETUP: console variable net.AllowPIESeamlessTravel not found")); return; }

            State->_PreviousSeamlessTravel = CVar->GetInt();
            CVar->Set(1, ECVF_SetByCode);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            return Get_ClientOwningChannel(ck::auto_test::net::Get_ClientWorld(kClientIdx)) != nullptr;
        }),
        kResolveTimeoutSeconds,
        TEXT("SETUP: before any reload, the client resolves its owning channel")));

    for (auto Cycle = 1; Cycle <= kNumCycles; ++Cycle)
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
            FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
            {
                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                auto* Sub = ck::auto_test::snapshot::Get_SnapshotSubsystem(Server);
                if (Sub == nullptr)
                { AddError(TEXT("SETUP: no snapshot subsystem on the server at save")); return true; }

                State->_PreReloadServerWorld = Server;
                Sub->Request_Save(SlotName, FCk_Delegate_OnSaveComplete{});
                return true;
            }),
            FString::Printf(TEXT("cycle %d: save issued"), Cycle)));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(kSettleFrames));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
            FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
            {
                auto* Sub = ck::auto_test::snapshot::Get_SnapshotSubsystem(ck::auto_test::snapshot::Get_PostTravelServerWorld());
                if (Sub == nullptr)
                { AddError(TEXT("SETUP: no snapshot subsystem on the server at load")); return true; }

                Sub->Request_Load(SlotName, FCk_Delegate_OnLoadComplete{});
                TestTrue(TEXT("Request_Load started a load"), Sub->Get_IsLoadInProgress());
                return true;
            }),
            FString::Printf(TEXT("cycle %d: load issued"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
            {
                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                if (Server == nullptr || Server == State->_PreReloadServerWorld.Get() || NOT Server->HasBegunPlay())
                { return false; }
                if (Server->RemovePIEPrefix(Server->GetOutermost()->GetName()) != MapPath)
                { return false; }
                auto* Sub = ck::auto_test::snapshot::Get_SnapshotSubsystem(Server);
                return Sub != nullptr && NOT Sub->Get_IsLoadInProgress();
            }),
            kReloadTimeoutSeconds,
            FString::Printf(TEXT("SETUP: cycle %d: the server finishes the seamless reload"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
            {
                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                return Get_HostController(Server) != nullptr && Get_SwappedClientController(Server) != nullptr;
            }),
            kSwapTimeoutSeconds,
            FString::Printf(TEXT("SETUP: cycle %d: the client's controller on the server finishes its seamless swap"), Cycle)));

        // The late path runs only when the client loads after the server began play. A client swapped in
        // PostSeamlessTravel (before begin-play) gets channels from begin-play, and the rows below pass without
        // exercising anything. The host is always swapped there, so its controller is the begin-play marker.
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
            FCk_NetAutoTest_Assertion::CreateLambda([this, State, Cycle]() -> bool
            {
                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                const auto* Host = Get_HostController(Server);
                const auto* Client = Get_SwappedClientController(Server);
                if (Host == nullptr || Client == nullptr)
                { State->_Inconclusive = true; return true; }

                AddInfo(FString::Printf(TEXT("cycle %d: host controller [%s] created at %.3f s, client controller [%s] at %.3f s"),
                    Cycle, *Host->GetName(), Host->CreationTime, *Client->GetName(), Client->CreationTime));

                if (Client->CreationTime <= Host->CreationTime)
                {
                    State->_Inconclusive = true;
                    AddError(FString::Printf(TEXT("INCONCLUSIVE: cycle %d: the client's controller was created with the host's, "
                        "before begin-play, so the late-arrival path did not run"), Cycle));
                }
                return true;
            }),
            FString::Printf(TEXT("cycle %d: the client arrived after the reloaded world began play"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
            {
                if (State->_Inconclusive)
                { return true; }

                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                const auto* Client = Get_SwappedClientController(Server);
                return Client != nullptr && Get_ResolvedChannel(Server, Client->PlayerState) != nullptr;
            }),
            kResolveTimeoutSeconds,
            FString::Printf(TEXT("cycle %d: the server resolves a channel for the client's current player state"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
            {
                return State->_Inconclusive
                    || Get_ClientOwningChannel(ck::auto_test::net::Get_ClientWorld(kClientIdx)) != nullptr;
            }),
            kResolveTimeoutSeconds,
            FString::Printf(TEXT("cycle %d: the client resolves its owning channel"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(kClientIdx,
            FCk_NetAutoTest_ServerAction::CreateLambda([State, Cycle](UWorld* InClient) -> void
            {
                if (State->_Inconclusive)
                { return; }

                if (auto* Channel = Get_ClientOwningChannel(InClient))
                { Channel->Server_Pong(kPongValueBase + Cycle); }
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
            {
                return State->_Inconclusive
                    || ACk_ActorRelay_TestProbe_UE::Get_ServerReceiveCount(ck::auto_test::snapshot::Get_PostTravelServerWorld()) > 0;
            }),
            kResolveTimeoutSeconds,
            FString::Printf(TEXT("cycle %d: the server receives the client's Server_Pong"), Cycle)));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
            FCk_NetAutoTest_Assertion::CreateLambda([this, State, Cycle]() -> bool
            {
                if (State->_Inconclusive)
                { return true; }

                auto* Server = ck::auto_test::snapshot::Get_PostTravelServerWorld();
                const auto* Client = Get_SwappedClientController(Server);
                auto* Group = Get_Group(Server);
                if (Client == nullptr || Group == nullptr)
                { AddError(FString::Printf(TEXT("cycle %d: client controller or probe group gone at the census"), Cycle)); return true; }

                TestEqual(FString::Printf(TEXT("cycle %d: exactly one Server_Pong reached the reloaded server"), Cycle),
                    ACk_ActorRelay_TestProbe_UE::Get_ServerReceiveCount(Server), 1);
                TestEqual(FString::Printf(TEXT("cycle %d: the server received this cycle's value"), Cycle),
                    ACk_ActorRelay_TestProbe_UE::Get_LastServerValue(Server), kPongValueBase + Cycle);
                TestTrue(FString::Printf(TEXT("cycle %d: the Server_Pong rode the channel owned by the client's current player state"), Cycle),
                    ACk_ActorRelay_TestProbe_UE::Get_LastServerOwner(Server) == Client->PlayerState.Get());

                const auto WarmPerPlayer = FMath::Clamp(Group->Get_PreferredWarmChannelCount(), 1, Group->Get_ChannelCount());
                const auto NumPlayers = Get_NumPlayersWithState(Server);
                TestEqual(FString::Printf(TEXT("cycle %d: active channels are the live players' warm pools only (%d players x %d)"),
                    Cycle, NumPlayers, WarmPerPlayer),
                    Group->Get_ChannelCount_Active(), NumPlayers * WarmPerPlayer);
                return true;
            }),
            FString::Printf(TEXT("cycle %d: channel census"), Cycle)));
    }

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("net.AllowPIESeamlessTravel"));
                CVar != nullptr && State->_PreviousSeamlessTravel.IsSet())
            { CVar->Set(State->_PreviousSeamlessTravel.GetValue(), ECVF_SetByCode); }
            return true;
        }),
        TEXT("net.AllowPIESeamlessTravel restored")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
