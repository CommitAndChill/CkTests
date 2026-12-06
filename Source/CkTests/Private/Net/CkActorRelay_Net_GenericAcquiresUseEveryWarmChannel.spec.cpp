// Each relay actor is one Iris root, so a pool that hands every acquirer the same actor serializes everything
// under that one root. A round of Generic acquires must therefore reach every warm channel.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

#include "CkActorRelay/CkActorRelay_Actor.h"
#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_Utils.h"
#include "CkActorRelay/Settings/CkActorRelay_Settings.h"
#include "CkCore/GameplayTag/CkGameplayTag_Utils.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_actorrelay_net_genericspread
{
    constexpr auto kNumPIEClients          = 2;
    constexpr auto kExpectedTotalWorlds    = 2;
    constexpr auto kReadyTimeoutSeconds    = 60.0f;
    constexpr auto kSpreadTimeoutSeconds   = 20.0;
    constexpr auto kMinWarmChannels        = 2;

    struct FFixture
    {
        int32 Warm = 0;
        int32 Acquires = 0;
        int32 InvalidResults = 0;
        TMap<FString, int32> AcquiresPerChannel;
    };

    auto Acquire_Round(UWorld* InServer, const TSharedRef<FFixture>& InFixture) -> void
    {
        const auto Tag = UCk_Utils_GameplayTag_UE::ResolveGameplayTag(TEXT("ActorRelay.Generic"));
        for (auto Index = 0; Index < InFixture->Warm * 2; ++Index)
        {
            auto Pending = UCk_Utils_ActorRelay_UE::Request_AcquireChannel(InServer, Tag);
            UCk_Utils_PendingActorRelay_UE::Promise_OnAcquired(Pending,
                [InFixture](FCk_ActorRelay_ChannelResult InResult)
                {
                    ++InFixture->Acquires;

                    const auto* Channel = InResult.Get_ChannelActor().Get();
                    if (Channel == nullptr)
                    {
                        ++InFixture->InvalidResults;
                        return;
                    }

                    ++InFixture->AcquiresPerChannel.FindOrAdd(Channel->GetName());
                });
        }
    }

    auto Describe_Landings(const FFixture& InFixture) -> FString
    {
        auto Landings = FString{};
        for (const auto& [ChannelName, Count] : InFixture.AcquiresPerChannel)
        {
            Landings += FString::Printf(TEXT("%s%s x%d"), Landings.IsEmpty() ? TEXT("") : TEXT(", "), *ChannelName, Count);
        }

        return FString::Printf(
            TEXT("%d resolved Generic acquires landed on %d of %d warm channels [%s], %d resolved with no channel actor"),
            InFixture.Acquires, InFixture.AcquiresPerChannel.Num(), InFixture.Warm,
            Landings.IsEmpty() ? TEXT("none") : *Landings, InFixture.InvalidResults);
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_GenericAcquiresUseEveryWarmChannel,
    "Ck.ActorRelay.Net.GenericAcquiresUseEveryWarmChannel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_GenericAcquiresUseEveryWarmChannel::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_genericspread;

    const auto Fixture = MakeShared<FFixture>();
    Fixture->Warm = FMath::Min(
        UCk_Utils_ActorRelay_Settings_UE::Get_WarmChannelCount(),
        UCk_Utils_ActorRelay_Settings_UE::Get_GenericChannelCount());

    if (NOT TestTrue(FString::Printf(
            TEXT("the project keeps at least %d warm Generic relay channels (has %d; one cannot be judged)"),
            kMinWarmChannels, Fixture->Warm),
        Fixture->Warm >= kMinWarmChannels))
    { return true; }

    const auto MapPath = FString{TEXT("/Engine/Maps/Entry")};

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(kNumPIEClients, MapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(kExpectedTotalWorlds, kReadyTimeoutSeconds));

    // Acquires issued before every warm channel is ECS-ready legitimately land on the ready ones, so keep acquiring
    // until all are reached rather than judging a fixed number of acquires.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([Fixture]() -> bool
        {
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            if (Server == nullptr)
            { return false; }

            Acquire_Round(Server, Fixture);
            return Fixture->AcquiresPerChannel.Num() >= Fixture->Warm;
        }),
        kSpreadTimeoutSeconds,
        TEXT("rounds of Generic relay acquires reach every warm channel")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Fixture]() -> bool
        {
            if (Fixture->AcquiresPerChannel.Num() == Fixture->Warm)
            { return true; }

            AddError(Describe_Landings(*Fixture));
            return false;
        }),
        TEXT("Generic relay acquires spread over every warm channel")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
