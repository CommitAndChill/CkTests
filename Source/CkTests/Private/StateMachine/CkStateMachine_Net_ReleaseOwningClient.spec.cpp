// A machine that learns the SM stopped exits its current state, and a server can release an owning client that left.
//
// R1 StoppedMirror.ExitsTheCurrentState - a Running SM in A receives Stopped through the receive-path mirror.
//    Expected: A exited once, no current state, Stopped, OnSmStopped once.
// R2 StoppedMirror.AStopAndRestartInOneFrameReentersTheInitialState - Stopped and Running land in one frame.
//    Expected: A exited once and entered again, Running.
//    R1 and R2 drive a DoesNotReplicate SM on the server world through the receive seam, as
//    CkStateMachine_Net_ParkedRunStatusReleases.spec.cpp does.
// R3 ReleaseOwningClient.TheNextOwnerStartsFresh - an OwningClientAuthoritative pawn SM driven to B by client 0, then
//    unpossessed and released on the server. Expected: both machines exit B and stand Stopped with no state. Client 0
//    possesses it again, starts it and moves it to B: the server follows to B, entering A and B a second time.
//
// Surface in Session Frontend: Ck.StateMachine.Net.StoppedMirror.*, Ck.StateMachine.Net.ReleaseOwningClient.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkStateMachine/Net/CkStateMachine_NetContextUtils.h"
#include "CkStateMachine/StateMachine/CkStateMachine_Fragment.h"
#include "CkStateMachine/StateMachine/CkStateMachine_Fragment_Data.h"
#include "CkStateMachine/StateMachine/CkStateMachine_Utils.h"

#include "CkTests/Net/CkAutoTest_NetSubject_StateMachineOwningClientPawn.h"
#include "CkTests/Net/CkAutoTest_Sm_Recorder.h"
#include "CkTests/Net/CkAutoTest_Sm_RecordingState.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_sm_release_owning_client_test
{
    constexpr auto StepTimeoutSeconds = 10.0;

    static FCk_Handle_StateMachine GSm;
    static FCk_Handle              GSmOwner;

    struct FStoppedListener
    {
        int32 _Count = 0;

        auto
        OnStopped(
            FCk_Handle_StateMachine,
            FCk_Sm_Payload_OnStopped)
            -> void
        { ++_Count; }
    };

    auto
        Get_StoppedListener()
        -> FStoppedListener&
    {
        static auto Listener = FStoppedListener{};
        return Listener;
    }

    auto
        Get_A() -> TSubclassOf<UCk_SmState_EntityScript>
    { return UCk_AutoTest_Sm_RecordingState_A::StaticClass(); }

    auto
        Get_B() -> TSubclassOf<UCk_SmState_EntityScript>
    { return UCk_AutoTest_Sm_RecordingState_B::StaticClass(); }

    auto
        Get_EventCount(
            UWorld* InWorld,
            TSubclassOf<UCk_SmState_EntityScript> InState,
            ECk_AutoTest_Sm_EventKind InKind)
        -> int32
    {
        auto* Recorder = InWorld != nullptr ? InWorld->GetSubsystem<UCk_AutoTest_Sm_RecorderSubsystem>() : nullptr;
        if (Recorder == nullptr)
        { return -1; }

        auto Count = 0;
        for (const auto& Event : Recorder->Get_EventsForState(InState))
        {
            if (Event.Kind == InKind)
            { ++Count; }
        }
        return Count;
    }

    auto
        Find_Pawn(
            UWorld* InWorld)
        -> ACk_AutoTest_NetSubject_StateMachineOwningClient_Pawn*
    {
        if (InWorld == nullptr)
        { return nullptr; }

        for (auto It = TActorIterator<ACk_AutoTest_NetSubject_StateMachineOwningClient_Pawn>(InWorld); It; ++It)
        { return *It; }

        return nullptr;
    }

    auto
        Get_PawnSm(
            UWorld* InWorld)
        -> FCk_Handle_StateMachine
    {
        auto* Pawn = Find_Pawn(InWorld);
        return Pawn != nullptr ? Pawn->_TestStateMachine : FCk_Handle_StateMachine{};
    }

    auto
        Get_IsAt(
            const FCk_Handle_StateMachine& InSm,
            TSubclassOf<UCk_SmState_EntityScript> InState)
        -> bool
    { return ck::IsValid(InSm) && UCk_Utils_StateMachine_UE::Get_CurrentStateClass(InSm).Get() == InState.Get(); }

    auto
        Get_IsStoppedWithNoState(
            const FCk_Handle_StateMachine& InSm)
        -> bool
    {
        return ck::IsValid(InSm)
            && UCk_Utils_StateMachine_UE::Get_RunStatus(InSm) == ECk_SmRunStatus::Stopped
            && UCk_Utils_StateMachine_UE::Get_CurrentStateClass(InSm).Get() == nullptr;
    }

    auto
        Do_SetupLocalSm(
            FAutomationTestBase& InTest)
        -> void
    {
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;
        GSm = {};
        GSmOwner = {};
        Get_StoppedListener()._Count = 0;

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, FString{TEXT("/Engine/Maps/Entry")}));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, 30.0f));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([&InTest](UWorld* InServer) -> void
            {
                GSmOwner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity_TransientOwner(InServer, {});
                if (ck::Is_NOT_Valid(GSmOwner))
                { InTest.AddError(TEXT("failed to create the transient owner entity")); return; }

                GSm = UCk_Utils_StateMachine_UE::Add(GSmOwner, FCk_StateMachine_Spec{Get_A()});
                if (ck::Is_NOT_Valid(GSm))
                { InTest.AddError(TEXT("failed to add the SM")); }
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(&InTest,
            FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
            {
                return Get_IsAt(GSm, Get_A()) && UCk_Utils_StateMachine_UE::Get_RunStatus(GSm) == ECk_SmRunStatus::Running;
            }),
            StepTimeoutSeconds,
            TEXT("the SM starts and enters A")));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld*) -> void
            {
                auto Sm = GSm;
                (void)ck::UUtils_Signal_OnSmStopped::Bind<&FStoppedListener::OnStopped>(&Get_StoppedListener(), Sm,
                    ECk_Signal_BindingPolicy::IgnorePayloadInFlight, ECk_Signal_PostFireBehavior::DoNothing);
            })));
    }

    auto
        Do_Teardown(
            FAutomationTestBase& InTest)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld*) -> void
            {
                if (ck::IsValid(GSm))
                {
                    auto Sm = GSm;
                    ck::UUtils_Signal_OnSmStopped::Unbind<&FStoppedListener::OnStopped>(&Get_StoppedListener(), Sm);
                }
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(&InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
            {
                FAutomationTestBase::bSuppressLogErrors = false;
                FAutomationTestBase::bSuppressLogWarnings = false;
                GSm = {};
                GSmOwner = {};
                return true;
            }),
            TEXT("restore log suppression statics")));
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkStateMachineNet_StoppedMirror_ExitsTheCurrentState,
    "Ck.StateMachine.Net.StoppedMirror.ExitsTheCurrentState",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkStateMachineNet_StoppedMirror_ExitsTheCurrentState::RunTest(const FString& Parameters)
{
    using namespace ck_sm_release_owning_client_test;

    Do_SetupLocalSm(*this);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld*) -> void
        {
            auto Entity = FCk_Handle{GSm};
            ck::statemachine::MirrorRunStatus_OrDeferWhileReplaying(Entity, ECk_SmRunStatus::Stopped);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool { return Get_IsStoppedWithNoState(GSm); }),
        StepTimeoutSeconds,
        TEXT("the mirrored Stop exits A")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(5));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            TestTrue(TEXT("Stopped with no current state"), Get_IsStoppedWithNoState(GSm));
            TestEqual(TEXT("A exited exactly once"), Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::DoExitState), 1);
            TestEqual(TEXT("A was entered once"), Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::EnterState), 1);
            TestEqual(TEXT("OnSmStopped fired exactly once"), Get_StoppedListener()._Count, 1);
            TestFalse(TEXT("no exit is left pending"), GSm.Has<ck::FTag_Sm_NeedsStoppedExit>());
            return true;
        }),
        TEXT("a mirrored Stop exits the current state once")));

    Do_Teardown(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkStateMachineNet_StoppedMirror_AStopAndRestartInOneFrameReentersTheInitialState,
    "Ck.StateMachine.Net.StoppedMirror.AStopAndRestartInOneFrameReentersTheInitialState",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkStateMachineNet_StoppedMirror_AStopAndRestartInOneFrameReentersTheInitialState::RunTest(const FString& Parameters)
{
    using namespace ck_sm_release_owning_client_test;

    Do_SetupLocalSm(*this);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld*) -> void
        {
            auto Entity = FCk_Handle{GSm};
            ck::statemachine::MirrorRunStatus_OrDeferWhileReplaying(Entity, ECk_SmRunStatus::Stopped);
            ck::statemachine::MirrorRunStatus_OrDeferWhileReplaying(Entity, ECk_SmRunStatus::Running);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            return Get_IsAt(GSm, Get_A()) && Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::EnterState) == 2;
        }),
        StepTimeoutSeconds,
        TEXT("the restart re-enters A")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(5));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            TestTrue(TEXT("the SM stands in A"), Get_IsAt(GSm, Get_A()));
            TestEqual(TEXT("the SM is Running"),
                static_cast<int32>(UCk_Utils_StateMachine_UE::Get_RunStatus(GSm)), static_cast<int32>(ECk_SmRunStatus::Running));
            TestEqual(TEXT("A exited exactly once"), Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::DoExitState), 1);
            TestEqual(TEXT("A was entered twice"), Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::EnterState), 2);
            TestEqual(TEXT("OnSmStopped fired exactly once"), Get_StoppedListener()._Count, 1);
            return true;
        }),
        TEXT("a Stop and a Start in one frame exit and re-enter the initial state")));

    Do_Teardown(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkStateMachineNet_ReleaseOwningClient_TheNextOwnerStartsFresh,
    "Ck.StateMachine.Net.ReleaseOwningClient.TheNextOwnerStartsFresh",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkStateMachineNet_ReleaseOwningClient_TheNextOwnerStartsFresh::RunTest(const FString& Parameters)
{
    using namespace ck_sm_release_owning_client_test;

    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto SpawnInfo = FActorSpawnParameters{};
            SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            if (InServer->SpawnActor<ACk_AutoTest_NetSubject_StateMachineOwningClient_Pawn>(
                ACk_AutoTest_NetSubject_StateMachineOwningClient_Pawn::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
            { AddError(TEXT("server-side SpawnActor of the owning-client pawn returned null")); }
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));

    const auto Possess = [this]()
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
            {
                auto* Pawn = Find_Pawn(InServer);
                auto* ClientPC = ck::auto_test::net::Get_RemoteClientPlayerController(InServer, 0);
                if (Pawn == nullptr || ClientPC == nullptr)
                { AddError(TEXT("pawn or client[0] PlayerController missing at possession time")); return; }

                ClientPC->Possess(Pawn);
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0,
            FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InClient) -> void
            {
                auto Sm = Get_PawnSm(InClient);
                if (ck::Is_NOT_Valid(Sm))
                { AddError(TEXT("client-side SM missing at start time")); return; }

                UCk_Utils_StateMachine_UE::Request_Start(Sm, {});
                UCk_Utils_StateMachine_UE::Acquire_RelayChannel(Sm);
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0,
            FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InClient) -> void
            {
                auto Sm = Get_PawnSm(InClient);
                UCk_Utils_StateMachine_UE::Request_Transition(Sm, Get_B(), {});
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
            FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
            {
                return Get_IsAt(Get_PawnSm(ck::auto_test::net::Get_ServerWorld()), Get_B())
                    && Get_IsAt(Get_PawnSm(ck::auto_test::net::Get_ClientWorld(0)), Get_B());
            }),
            StepTimeoutSeconds,
            TEXT("the owning client's move to B reaches the server")));
    };

    Possess();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto* Pawn = Find_Pawn(InServer);
            if (Pawn == nullptr || Pawn->GetController() == nullptr)
            { AddError(TEXT("the pawn is not possessed before the leave")); return; }

            Pawn->GetController()->UnPossess();
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InServer) -> void
        {
            auto Sm = Get_PawnSm(InServer);
            UCk_Utils_StateMachine_UE::Request_ReleaseOwningClient(Sm, {});
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            return Get_IsStoppedWithNoState(Get_PawnSm(ck::auto_test::net::Get_ServerWorld()))
                && Get_IsStoppedWithNoState(Get_PawnSm(ck::auto_test::net::Get_ClientWorld(0)));
        }),
        StepTimeoutSeconds,
        TEXT("the release stops the SM on the server and the former owner")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            const auto ServerSm = Get_PawnSm(Server);

            TestEqual(TEXT("the server exited B once"), Get_EventCount(Server, Get_B(), ECk_AutoTest_Sm_EventKind::DoExitState), 1);
            TestEqual(TEXT("the former owner exited B once"), Get_EventCount(Client, Get_B(), ECk_AutoTest_Sm_EventKind::DoExitState), 1);
            TestFalse(TEXT("the server forgot the client's applied seq"),
                ck::IsValid(ServerSm) && ServerSm.Has<ck::FFragment_Sm_ClientReplayState>());
            return true;
        }),
        TEXT("the release ran the exits on both machines")));

    Possess();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(5));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            TestTrue(TEXT("the server stands in B"), Get_IsAt(Get_PawnSm(Server), Get_B()));
            TestEqual(TEXT("the server entered A twice"), Get_EventCount(Server, Get_A(), ECk_AutoTest_Sm_EventKind::EnterState), 2);
            TestEqual(TEXT("the server entered B twice"), Get_EventCount(Server, Get_B(), ECk_AutoTest_Sm_EventKind::EnterState), 2);
            return true;
        }),
        TEXT("the next owner starts the SM fresh and the server follows")));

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

#endif
