// That a hosted load with a client connected keeps the engine's own Actors alive when they carry an entity: the host's
// GameState, PlayerControllers and PlayerStates get a Ck Entity Bridge at runtime, the load destroys their entities,
// and the seamless travel must still carry the client across on the same connection. The TransitionMap row repeats it
// with a transition map set, which the old world keeps ticking through while it loads. It is not the destination: in
// PIE a one-hop reload of the current map resolves to the current world and the engine aborts the travel.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkAutoTest_Utils.h"
#include "CkCore/Format/CkFormat.h"
#include "CkSnapshot/Subsystem/CkSnapshot_Subsystem.h"
#include "CkTests/Net/CkAutoTest_EntityBridgeSubject.h"
#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Snapshot/CkSnapshot_TestHarness_Common.h"

#include "GameMapsSettings.h"

#include <Engine/NetConnection.h>
#include <Engine/NetDriver.h>
#include <Engine/World.h>
#include <GameFramework/GameStateBase.h>
#include <GameFramework/PlayerController.h>
#include <GameFramework/PlayerState.h>

namespace ck_test_hosted_load_bridged
{
    using namespace ck::auto_test::net;
    using FBridge = UCk_EntityBridge_ActorComponent_UE;

    const FName Slot{TEXT("CkHostedLoadCarriesBridgedActors")};
    const FName TravelCVar{TEXT("net.AllowPIESeamlessTravel")};
    constexpr auto TransitionMapPath = TEXT("/Engine/Maps/Templates/Template_Default.Template_Default");

    // GameState, two PlayerControllers, two PlayerStates.
    constexpr auto ExpectedBridgeCount = 5;

    struct FRun
    {
        TWeakObjectPtr<UWorld> OldServer;
        TWeakObjectPtr<UWorld> OldClient;
        TWeakObjectPtr<UNetConnection> ClientConnection;
        TArray<TWeakObjectPtr<FBridge>> Bridges;
    };

    // Process-wide state the test changes. Restored by the last command, and by the destructor when the latent queue
    // is dropped before reaching it. Config is never saved.
    struct FOverrides
    {
        TOptional<FSoftObjectPath> PreviousTransitionMap;

        ~FOverrides() { Restore(); }

        auto Override_TransitionMap() -> void
        {
            auto* Settings = GetMutableDefault<UGameMapsSettings>();
            if (!PreviousTransitionMap.IsSet()) { PreviousTransitionMap = Settings->TransitionMap; }
            Settings->TransitionMap = FSoftObjectPath{TransitionMapPath};
        }

        auto Restore() -> void
        {
            UCk_Utils_AutoTest_UE::Request_PopCVarOverride(TravelCVar);
            if (PreviousTransitionMap.IsSet())
            {
                GetMutableDefault<UGameMapsSettings>()->TransitionMap = PreviousTransitionMap.GetValue();
                PreviousTransitionMap.Reset();
            }
        }
    };

    // The harness wait advances on timeout. Always run the same inspection as an explicit assertion.
    void Await(FAutomationTestBase& Test, const TCHAR* Label, TFunction<FString()> Inspect)
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(FCk_NetAutoTest_Assertion::CreateLambda([&Test, Inspect]()
        { return Test.HasAnyErrors() || Inspect().IsEmpty(); }), 60.f));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(&Test, FCk_NetAutoTest_Assertion::CreateLambda([&Test, Label, Inspect]()
        {
            if (Test.HasAnyErrors()) { return true; }
            return Test.TestEqual(Label, Inspect(), FString{});
        }), Label));
    }

    auto Get_EngineActors(UWorld& World) -> TArray<AActor*>
    {
        auto Result = TArray<AActor*>{};
        Result.Add(World.GetGameState());
        for (auto It = World.GetPlayerControllerIterator(); It; ++It) { Result.Add(It->Get()); }
        if (auto* GameState = World.GetGameState())
        {
            for (APlayerState* PlayerState : GameState->PlayerArray) { Result.Add(PlayerState); }
        }
        return Result;
    }

    auto Do_Bridge(FAutomationTestBase& Test, AActor* Actor, FRun& Run) -> void
    {
        if (!Test.TestNotNull(TEXT("engine Actor to bridge"), Actor)) { return; }
        if (Actor->FindComponentByClass<FBridge>() != nullptr)
        {
            Test.AddError(ck::Format_UE(TEXT("[{}] already carries a Ck Entity Bridge; this test needs the engine's "
                "bridge-free framework classes"), Actor));
            return;
        }
        auto* Bridge = NewObject<FBridge>(Actor);
        Bridge->RegisterComponent();
        Bridge->Request_SpawnLinkedEntity(UCk_AutoTest_EntityBridge_LocalEntityScript_UE::StaticClass());
        Run.Bridges.Add(Bridge);
    }

    auto Check_HostedLoad(const FRun& Run) -> FString
    {
        auto* Server = Get_ServerWorld();
        auto* Client = Get_ClientWorld(0);
        if (!IsValid(Server) || !IsValid(Client)) { return TEXT("a PIE world is missing"); }

        auto* Connection = Run.ClientConnection.Get();
        const auto* ServerDriver = Server->GetNetDriver();
        if (!Connection || !ServerDriver || !ServerDriver->ClientConnections.Contains(Connection))
        { return TEXT("the host's connection to the client is not the one from before the load"); }
        if (Connection->GetConnectionState() != USOCK_Open) { return TEXT("the host's connection to the client is not open"); }

        auto* Sub = ck::auto_test::snapshot::Get_SnapshotSubsystem(Server);
        if (!Sub || Sub->Get_IsLoadInProgress()) { return TEXT("load unfinished"); }
        const auto Result = Sub->Get_LastLoadReport().Get_Result();
        if (Result != ECk_SnapshotResult::Success && Result != ECk_SnapshotResult::Succeeded_WithLoss)
        { return ck::Format_UE(TEXT("load finished with [{}]"), Result); }

        if (Server == Run.OldServer.Get() || Client == Run.OldClient.Get() || !Server->HasBegunPlay() ||
            !Client->HasBegunPlay() || Server->GetNetMode() != NM_ListenServer || Client->GetNetMode() != NM_Client)
        { return TEXT("listen-server/client travel to fresh worlds incomplete"); }

        const auto* ClientDriver = Client->GetNetDriver();
        if (!ClientDriver || !ClientDriver->ServerConnection || ClientDriver->ServerConnection->GetConnectionState() != USOCK_Open)
        { return TEXT("the client's connection to the host is not open"); }
        return {};
    }

    void Do_RunHostedLoad(FAutomationTestBase& Test, bool UseTransitionMap)
    {
        auto Run = MakeShared<FRun>();
        auto Overrides = MakeShared<FOverrides>();
        UCk_Utils_AutoTest_UE::Request_PushCVarOverride(TravelCVar, TEXT("1"));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, TEXT("/Engine/Maps/Entry")));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.f));
        Await(Test, TEXT("The client is logged in on the host"), []() -> FString
        {
            auto* Server = Get_ServerWorld();
            if (!IsValid(Server) || !Server->GetGameState()) { return TEXT("no host GameState"); }
            if (Server->GetNumPlayerControllers() != 2 || Server->GetGameState()->PlayerArray.Num() != 2)
            { return TEXT("the host does not have two PlayerControllers and two PlayerStates"); }
            const auto* Driver = Server->GetNetDriver();
            if (!Driver || Driver->ClientConnections.Num() != 1) { return TEXT("the host does not have one client connection"); }
            return Get_AllClientsHaveLocalPlayerState() ? FString{} : FString{TEXT("the client has no PlayerState yet")};
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda([&Test, Run](UWorld* World)
        {
            if (Test.HasAnyErrors()) { return; }
            for (auto* Actor : Get_EngineActors(*World)) { Do_Bridge(Test, Actor, *Run); }
            Test.TestEqual(TEXT("Bridges added to the GameState, both PlayerControllers and both PlayerStates"),
                Run->Bridges.Num(), ExpectedBridgeCount);
        })));
        Await(Test, TEXT("Every engine Actor's entity is Ready"), [Run]() -> FString
        {
            for (const auto& Bridge : Run->Bridges)
            {
                if (!Bridge.IsValid()) { return TEXT("a bridge was destroyed"); }
                if (Bridge->Get_State() != ECk_EntityBridge_State::Ready)
                { return ck::Format_UE(TEXT("the bridge on [{}] is [{}]"), Bridge->GetOwner(), Bridge->Get_State()); }
            }
            return {};
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda(
            [&Test, Run, Overrides, UseTransitionMap](UWorld* Server)
        {
            if (Test.HasAnyErrors()) { return; }
            Run->OldServer = Server;
            Run->OldClient = Get_ClientWorld(0);
            Run->ClientConnection = Server->GetNetDriver()->ClientConnections[0];
            auto* Sub = ck::auto_test::snapshot::Get_SnapshotSubsystem(Server);
            if (!Test.TestNotNull(TEXT("Save subsystem"), Sub)) { return; }
            Sub->Request_Save(Slot, {});
            if (!Test.TestTrue(TEXT("Save succeeded"), Sub->Get_LastSaveReport().Get_Result() == ECk_SnapshotResult::Success))
            { return; }
            if (UseTransitionMap) { Overrides->Override_TransitionMap(); }
            Sub->Request_Load(Slot, {});
            Test.TestTrue(TEXT("Real asynchronous reload started"), Sub->Get_IsLoadInProgress());
        })));
        Await(Test, TEXT("The load finished on fresh worlds with the client still on its connection"),
            [Run]() { return Check_HostedLoad(*Run); });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(&Test, FCk_NetAutoTest_Assertion::CreateLambda([Overrides]()
        {
            Overrides->Restore();
            return true;
        }), TEXT("Restore PIE seamless travel and the transition map")));
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCkSnapshotTravel_HostedLoadCarriesBridgedActors,
    "Ck.Snapshot.Travel.HostedLoadCarriesBridgedActors",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCkSnapshotTravel_HostedLoadCarriesBridgedActors::RunTest(const FString&)
{
    ck_test_hosted_load_bridged::Do_RunHostedLoad(*this, false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCkSnapshotTravel_HostedLoadCarriesBridgedActors_TransitionMap,
    "Ck.Snapshot.Travel.HostedLoadCarriesBridgedActors_TransitionMap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCkSnapshotTravel_HostedLoadCarriesBridgedActors_TransitionMap::RunTest(const FString&)
{
    ck_test_hosted_load_bridged::Do_RunHostedLoad(*this, true);
    return true;
}

#endif
