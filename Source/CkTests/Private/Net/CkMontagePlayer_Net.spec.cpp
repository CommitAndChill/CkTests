// BusterBlock#3501. Clock drift is made by moving a world's clock, never by waiting.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkAnimation/MontagePlayer/CkMontagePlayer_Utils.h"

#include "CkTests/Net/CkAutoTest_NetSubject_MontagePlayer.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_montage_player_net
{
    using namespace ck::auto_test::net;
    using FSubject = ACk_AutoTest_NetSubject_MontagePlayer_UE;

    constexpr auto kReadyTimeoutSeconds = 60.0f;
    constexpr auto kStepTimeoutSeconds  = 30.0;
    constexpr auto kWarmUpId = 1;
    constexpr auto kLiveId   = 2;

    struct FContext
    {
        TStrongObjectPtr<UAnimMontage> _Montage;
        TSharedRef<FCk_NetAutoTest_LateJoinResult> _Join = MakeShared<FCk_NetAutoTest_LateJoinResult>();
    };

    auto Get_IsReady(UWorld* InWorld) -> bool
    {
        const auto* Subject = FSubject::Find(InWorld);
        return Subject != nullptr && ck::IsValid(Subject->_TestMontagePlayer);
    }

    auto Get_PlayInstanceId(UWorld* InWorld) -> int32
    {
        return Get_IsReady(InWorld)
            ? UCk_Utils_MontagePlayer_UE::Get_PlayInstanceId(FSubject::Find(InWorld)->_TestMontagePlayer)
            : INDEX_NONE;
    }

    auto Add_WaitUntil(FAutomationTestBase* InTest, TFunction<bool()> InCondition, const TCHAR* InMessage) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest,
            FCk_NetAutoTest_Condition::CreateLambda(MoveTemp(InCondition)), kStepTimeoutSeconds, InMessage));
    }

    auto Add_StartWithSubject(FAutomationTestBase* InTest) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, TEXT("/Engine/Maps/Entry")));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, kReadyTimeoutSeconds));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InServer)
        { InServer->SpawnActor<FSubject>(); })));
        Add_WaitUntil(InTest, []() { return Get_IsReady(Get_ServerWorld()) && Get_IsReady(Get_ClientWorld(0)); },
            TEXT("the subject has a montage player on both machines"));
    }

    auto Add_Play(FAutomationTestBase* InTest, const TSharedRef<FContext>& InContext) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda([InTest, InContext](UWorld* InServer)
        {
            if (NOT InTest->TestTrue(TEXT("SETUP: the server has a montage player"), Get_IsReady(InServer)))
            { return; }

            UCk_Utils_MontagePlayer_UE::Request_Play(FSubject::Find(InServer)->_TestMontagePlayer,
                FCk_Request_MontagePlayer_Play{InContext->_Montage.Get()}, {});
        })));
    }

    auto Add_AdvanceServerClock(double InSeconds) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(FCk_NetAutoTest_ServerAction::CreateLambda([InSeconds](UWorld* InServer)
        { InServer->TimeSeconds += InSeconds; })));
    }

    auto Add_LateJoin(FAutomationTestBase* InTest, const TSharedRef<FContext>& InContext) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RequestLateJoin(InContext->_Join, kReadyTimeoutSeconds));
        Add_WaitUntil(InTest, [InContext]()
        {
            auto* Joiner = InContext->_Join->ClientWorld.Get();
            return Joiner != nullptr && Joiner->GetGameState() != nullptr
                && Get_PlayInstanceId(Joiner) == Get_PlayInstanceId(Get_ServerWorld());
        }, TEXT("the late joiner received the server's montage state"));
    }

    // One play has to go by first: a client that has applied nothing yet takes the next play for one already running.
    auto Add_LivePlayWithClientAhead(FAutomationTestBase* InTest, float InAheadInMontageLengths) -> void
    {
        const auto Context = MakeShared<FContext>();
        Context->_Montage.Reset(LoadObject<UAnimMontage>(nullptr,
            TEXT("/CkTests/Characters/Mannequins/Anims/Unarmed/Attack/AM_NotifyTest.AM_NotifyTest")));
        if (NOT InTest->TestTrue(TEXT("SETUP: the test montage loads"), Context->_Montage.IsValid()))
        { return; }

        Add_StartWithSubject(InTest);
        Add_Play(InTest, Context);
        Add_WaitUntil(InTest, []()
        {
            const auto* Subject = FSubject::Find(Get_ClientWorld(0));
            return Subject != nullptr && Subject->Get_Starts(kWarmUpId).Num() == 1 && Subject->_Finished.Contains(kWarmUpId);
        }, TEXT("the client played the first montage to its end"));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, FCk_NetAutoTest_ServerAction::CreateLambda([Context, InAheadInMontageLengths](UWorld* InClient)
        { InClient->TimeSeconds = Get_ServerWorld()->TimeSeconds + Context->_Montage->GetPlayLength() * InAheadInMontageLengths; })));
        Add_Play(InTest, Context);
        Add_WaitUntil(InTest, []() { return Get_PlayInstanceId(Get_ClientWorld(0)) == kLiveId; },
            TEXT("the client received the second play"));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest, FCk_NetAutoTest_Assertion::CreateLambda([InTest]() -> bool
        {
            const auto* Subject = FSubject::Find(Get_ClientWorld(0));
            const auto Starts = Subject != nullptr ? Subject->Get_Starts(kLiveId) : TArray<FCk_AutoTest_MontageStart>{};
            if (NOT InTest->TestEqual(TEXT("the client starts the montage once"), Starts.Num(), 1))
            { return true; }

            InTest->TestEqual(TEXT("the client starts the montage at its beginning"), Starts[0]._Position, 0.0f);
            InTest->TestEqual(TEXT("the client plays the montage at its normal rate"), Starts[0]._PlayRate, 1.0f);
            return true;
        }), TEXT("the client's start is checked")));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkMontagePlayerNet_LivePlayStartsAtZeroWhenClientClockIsAhead,
    "Ck.MontagePlayer.Net.LivePlayStartsAtZeroWhenClientClockIsAhead",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkMontagePlayerNet_LivePlayStartsAtZeroWhenClientClockIsAhead::RunTest(const FString& Parameters)
{
    ck_montage_player_net::Add_LivePlayWithClientAhead(this, 0.5f);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkMontagePlayerNet_LivePlayIsNotDroppedWhenClientClockIsFarAhead,
    "Ck.MontagePlayer.Net.LivePlayIsNotDroppedWhenClientClockIsFarAhead",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkMontagePlayerNet_LivePlayIsNotDroppedWhenClientClockIsFarAhead::RunTest(const FString& Parameters)
{
    ck_montage_player_net::Add_LivePlayWithClientAhead(this, 3.0f);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkMontagePlayerNet_LateJoinerCatchesUpToRunningMontage,
    "Ck.MontagePlayer.Net.LateJoinerCatchesUpToRunningMontage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkMontagePlayerNet_LateJoinerCatchesUpToRunningMontage::RunTest(const FString& Parameters)
{
    using namespace ck_montage_player_net;

    constexpr auto kMontageSeconds = 600.0f;
    constexpr auto kRunningForSeconds = 100.0;
    constexpr auto kToleranceSeconds = 10.0f;

    auto* Sequence = LoadObject<UAnimSequence>(nullptr,
        TEXT("/CkTests/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
    if (NOT TestNotNull(TEXT("SETUP: the test sequence loads"), Sequence))
    { return true; }

    const auto Context = MakeShared<FContext>();
    Context->_Montage.Reset(UAnimMontage::CreateSlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"),
        0.25f, 0.25f, 1.0f, FMath::CeilToInt32(kMontageSeconds / Sequence->GetPlayLength())));
    if (NOT TestTrue(TEXT("SETUP: the long montage is made"), Context->_Montage.IsValid()))
    { return true; }
    // Replicated by path, as an asset is; a montage made at runtime goes by object reference and arrives as null.
    Context->_Montage->SetFlags(RF_WasLoaded);

    Add_StartWithSubject(this);
    Add_Play(this, Context);
    Add_WaitUntil(this, []() { return Get_PlayInstanceId(Get_ServerWorld()) == kWarmUpId; }, TEXT("the server started the montage"));
    Add_AdvanceServerClock(kRunningForSeconds);
    Add_LateJoin(this, Context);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, FCk_NetAutoTest_Assertion::CreateLambda([=, this]() -> bool
    {
        const auto* Subject = FSubject::Find(Context->_Join->ClientWorld.Get());
        const auto Starts = Subject != nullptr ? Subject->Get_Starts(kWarmUpId) : TArray<FCk_AutoTest_MontageStart>{};
        if (NOT TestEqual(TEXT("the late joiner starts the running montage once"), Starts.Num(), 1))
        { return true; }

        TestTrue(FString::Printf(TEXT("the late joiner starts [%.1f]s in, after the [%.0f]s the montage has run on the server"),
            Starts[0]._Position, kRunningForSeconds),
            Starts[0]._Position >= kRunningForSeconds - kToleranceSeconds &&
            Starts[0]._Position <= kRunningForSeconds + kReadyTimeoutSeconds);
        return true;
    }), TEXT("the late joiner's start is checked")));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkMontagePlayerNet_LateJoinerDoesNotReplayFinishedMontage,
    "Ck.MontagePlayer.Net.LateJoinerDoesNotReplayFinishedMontage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkMontagePlayerNet_LateJoinerDoesNotReplayFinishedMontage::RunTest(const FString& Parameters)
{
    using namespace ck_montage_player_net;

    const auto Context = MakeShared<FContext>();
    Context->_Montage.Reset(LoadObject<UAnimMontage>(nullptr,
        TEXT("/CkTests/Characters/Mannequins/Anims/Unarmed/Attack/AM_NotifyTest.AM_NotifyTest")));
    if (NOT TestTrue(TEXT("SETUP: the test montage loads"), Context->_Montage.IsValid()))
    { return true; }

    Add_StartWithSubject(this);
    Add_AdvanceServerClock(100.0);
    Add_Play(this, Context);
    Add_WaitUntil(this, []()
    {
        const auto* Subject = FSubject::Find(Get_ServerWorld());
        return Subject != nullptr && Subject->_Finished.Contains(kWarmUpId);
    }, TEXT("the montage ended on the server"));
    Add_AdvanceServerClock(100.0);
    Add_LateJoin(this, Context);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, FCk_NetAutoTest_Assertion::CreateLambda([Context, this]() -> bool
    {
        const auto* Subject = FSubject::Find(Context->_Join->ClientWorld.Get());
        if (NOT TestNotNull(TEXT("the late joiner has the subject"), Subject))
        { return true; }

        TestEqual(TEXT("the late joiner never starts the montage that already ended"), Subject->_Starts.Num(), 0);
        TestFalse(TEXT("the late joiner is not playing it"), UCk_Utils_MontagePlayer_UE::Get_IsPlaying(Subject->_TestMontagePlayer));
        return true;
    }), TEXT("the late joiner's silence is checked")));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
