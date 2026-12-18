#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_GroupSubsystem.h"
#include "CkActorRelay/CkActorRelay_Utils.h"
#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Net/Probes/CkActorRelay_TestProbeGroup_Subsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerState.h"

namespace ck_tests_actor_relay_pending_dead_player_state
{
    constexpr auto kEntryMapPath = TEXT("/Engine/Maps/Entry");
    constexpr auto kReadyTimeoutSeconds = 30.0;

    struct FScenario
    {
        TWeakObjectPtr<UCk_ActorRelay_TestProbeGroup_Subsystem_UE> _Group;
        int32 _CallbackCount = 0;
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_ActorRelay_PendingForPlayer_DeadPlayerState,
    "CkTests.UnitTests.CkActorRelay.PendingForPlayer.DeadPlayerStateUnsubscribes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCkTest_ActorRelay_PendingForPlayer_DeadPlayerState::RunTest(const FString&)
{
    using namespace ck_tests_actor_relay_pending_dead_player_state;

    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    const auto Scenario = MakeShared<FScenario>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, kEntryMapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, kReadyTimeoutSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld* InWorld) -> void
        {
            auto* Group = InWorld->GetSubsystem<UCk_ActorRelay_TestProbeGroup_Subsystem_UE>();
            if (NOT TestNotNull(TEXT("SETUP: the probe group exists in the server world"), Group))
            { return; }

            Scenario->_Group = Group;

            if (NOT TestFalse(TEXT("SETUP: nothing waits on the probe group before the test subscribes"),
                Group->_OnChannelReadyChanged.IsBound()))
            { return; }

            auto* Departed = InWorld->SpawnActor<APlayerState>();
            if (NOT TestNotNull(TEXT("SETUP: a player state with no channel pool spawns"), Departed))
            { return; }

            auto Pending = Group->Request_AcquireChannel_ForPlayer(Departed);
            UCk_Utils_PendingActorRelay_UE::Promise_OnAcquired(Pending,
                [Scenario](FCk_ActorRelay_ChannelResult) { ++Scenario->_CallbackCount; });

            if (NOT TestTrue(TEXT("SETUP: the acquire waits, subscribed to channel-ready changes"),
                Group->_OnChannelReadyChanged.IsBound()))
            { return; }

            Departed->Destroy();
            Group->DoBroadcastChannelReadyChanged();

            TestFalse(TEXT("a pending acquire for a destroyed player state unsubscribes on the next channel-ready change"),
                Group->_OnChannelReadyChanged.IsBound());
            TestEqual(TEXT("the dropped acquire never resolves"), Scenario->_CallbackCount, 0);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
