// A client's cues reach the host in the order they were sent when none of its relays is up yet, whichever request
// function sent them. The test relay stays unregistered on the client until the test releases it.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkEcs/EntityBridge/CkEntityBridge_Utils.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Net/Probes/CkCue_TestOrderGroup_Subsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_cue_net_clientcueorder
{
    constexpr auto kReadyTimeoutSeconds = 60.0f;
    constexpr auto kStepTimeoutSeconds  = 30.0;
    const auto MapPath = FString{TEXT("/Engine/Maps/Entry")};

    using FExecutor = UCk_CueExecutor_TestOrder_Subsystem_UE;
    using FRelay = ACk_CueRelay_TestOrder_UE;

    constexpr auto kDeadOwnerIndex = 99;

    auto Get_ClientExecutor() -> FExecutor*
    {
        auto* Client = ck::auto_test::net::Get_ClientWorld(0);
        return Client != nullptr ? Client->GetSubsystem<FExecutor>() : nullptr;
    }

    auto Get_ClientPlayerState() -> APlayerState*
    {
        auto* Client = ck::auto_test::net::Get_ClientWorld(0);
        auto* Controller = Client != nullptr ? Client->GetFirstPlayerController() : nullptr;
        return Controller != nullptr ? Controller->PlayerState.Get() : nullptr;
    }

    // On the client: its own relay, or the host player's.
    auto Get_HeldRelay(bool InIsOwn) -> FRelay*
    {
        auto* Client = ck::auto_test::net::Get_ClientWorld(0);
        auto* PlayerState = Get_ClientPlayerState();
        if (Client == nullptr || PlayerState == nullptr)
        { return nullptr; }

        for (auto It = TActorIterator<FRelay>{Client}; It; ++It)
        {
            if (const auto* HeldOwner = It->Get_HeldOwner();
                HeldOwner != nullptr && (HeldOwner == PlayerState) == InIsOwn && UCk_Utils_EntityBridge_UE::Get_HasEntity(*It))
            { return *It; }
        }
        return nullptr;
    }

    auto Params(int32 InIndex) -> FInstancedStruct
    { return FInstancedStruct::Make(FCk_CueOrder_TestParams{InIndex}); }

    auto Get_TransientEntity() -> FCk_Handle
    { return UCk_Utils_EcsWorld_Subsystem_UE::Get_TransientEntity(ck::auto_test::net::Get_ClientWorld(0)); }

    auto Send_Owned(int32 InIndex, const FCk_Handle& InOwner) -> void
    {
        Get_ClientExecutor()->Request_ExecuteCue(InOwner, FExecutor::Get_TestCueName(), Params(InIndex),
            ECk_Cue_ReliabilityPolicy::Reliable, ECk_Cue_MulticastPolicy::ServerOnly);
    }

    auto Send_Ownerless(int32 InIndex) -> void
    {
        Get_ClientExecutor()->Request_ExecuteCue_Transient(FExecutor::Get_TestCueName(), Params(InIndex),
            ECk_Cue_ReliabilityPolicy::Reliable, ECk_Cue_MulticastPolicy::ServerOnly);
    }

    auto Send_Player(int32 InIndex) -> void
    { Get_ClientExecutor()->Request_ExecuteCue_AsOwningPlayer(FExecutor::Get_TestCueName(), Params(InIndex)); }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkCueNet_ClientCueOrderBeforeRelay,
    "Ck.Cue.Net.ClientCueOrderBeforeRelay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkCueNet_ClientCueOrderBeforeRelay::RunTest(const FString& Parameters)
{
    using namespace ck_cue_net_clientcueorder;

    FExecutor::IsEnabled = true;
    FRelay::HoldsOnClients = true;
    FRelay::Arrivals.Reset();

    const auto DoomedOwner = MakeShared<FCk_Handle>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, MapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, kReadyTimeoutSeconds));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
    {
        return Get_ClientExecutor() != nullptr && Get_HeldRelay(true) != nullptr && Get_HeldRelay(false) != nullptr;
    }), kStepTimeoutSeconds, TEXT("both players' relays reached the client and are held there")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, FCk_NetAutoTest_ServerAction::CreateLambda([this, DoomedOwner](UWorld*) -> void
    {
        if (NOT TestNotNull(TEXT("SETUP: the test executor exists on the client"), Get_ClientExecutor()) ||
            NOT TestEqual(TEXT("SETUP: no relay is registered on the client"), Get_ClientExecutor()->Get_ChannelCount_Active(), 0))
        { return; }

        *DoomedOwner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Get_TransientEntity());

        Send_Owned(0, Get_TransientEntity());
        Send_Player(1);
        Send_Owned(kDeadOwnerIndex, *DoomedOwner);
        Send_Ownerless(2);
        Send_Owned(3, Get_TransientEntity());
        Send_Player(4);

        UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(*DoomedOwner);
    })));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, FCk_NetAutoTest_Condition::CreateLambda([DoomedOwner]() -> bool
    { return ck::Is_NOT_Valid(*DoomedOwner); }), kStepTimeoutSeconds, TEXT("the destroyed owner is gone")));

    // The host player's relay registers first: the client then counts a channel but still has none of its own. The next
    // two cues go out before the executor's ticker can replay the ones it cached.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld*) -> void
    {
        auto* Executor = Get_ClientExecutor();
        auto* HostRelay = Get_HeldRelay(false);
        if (NOT TestNotNull(TEXT("SETUP: the test executor is still there"), Executor) ||
            NOT TestNotNull(TEXT("SETUP: the host player's relay is held on the client"), HostRelay) ||
            NOT TestEqual(TEXT("SETUP: no relay registered while the cues waited"), Executor->Get_ChannelCount_Active(), 0))
        { return; }

        HostRelay->Request_Release();
        if (NOT TestEqual(TEXT("SETUP: the released relay is registered at once"), Executor->Get_ChannelCount_Active(), 1))
        { return; }

        Send_Owned(5, Get_TransientEntity());
        Send_Player(6);
    })));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(10));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld*) -> void
    {
        auto* OwnRelay = Get_HeldRelay(true);
        if (NOT TestNotNull(TEXT("SETUP: the client's own relay is still held"), OwnRelay))
        { return; }

        TestEqual(TEXT("nothing reaches the host before the client's own relay is up"), FRelay::Arrivals.Num(), 0);
        Send_Ownerless(7);
        OwnRelay->Request_Release();
        Send_Owned(8, Get_TransientEntity());
    })));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
    { return FRelay::Arrivals.Num() >= 9; }), kStepTimeoutSeconds, TEXT("the cues reach the host")));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(30));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
    {
        const auto Order = FString::JoinBy(FRelay::Arrivals, TEXT(","), [](int32 InIndex) { return FString::FromInt(InIndex); });
        TestEqual(TEXT("the host receives the client's cues in the order they were sent, without the one whose owner died"),
            Order, FString{TEXT("0,1,2,3,4,5,6,7,8")});

        FExecutor::IsEnabled = false;
        FRelay::HoldsOnClients = false;
        FRelay::Arrivals.Reset();
        return true;
    }), TEXT("the arrival order is checked")));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
