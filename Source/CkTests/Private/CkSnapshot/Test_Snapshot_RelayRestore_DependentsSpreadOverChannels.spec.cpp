// Each relay actor is one Iris root, so entities a session spread over the Generic channels must not come back from a
// load under a single one.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

#include "CkActorRelay/CkActorRelay_Actor.h"
#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_GenericGroupSubsystem.h"
#include "CkActorRelay/CkActorRelay_Utils.h"
#include "CkCore/GameplayTag/CkGameplayTag_Utils.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/EntityScript/CkEntityScript_SpawnRecipe.h"
#include "CkEcs/EntityScript/CkEntityScript_Utils.h"
#include "CkEcs/Handle/CkHandle_Utils.h"
#include "CkEcs/Registry/CkRegistry.h"
#include "CkEcs/Registry/CkRegistry_SlotTable.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkAutoTest_Utils.h"
#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Snapshot/CkAutoTest_Snapshot_RelayDependent.h"
#include "CkTests/Snapshot/CkSnapshot_TestHarness_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_test_relay_restore_spread
{
    const auto SlotName = FName{TEXT("CkSnapshot_RelayRestoreSpread_GateSlot")};
    const auto SeamlessTravelFlag = FName{TEXT("net.AllowPIESeamlessTravel")};
    constexpr auto kNumDependents = 12;
    constexpr auto kMinChannels = 2;

    struct FSpread
    {
        TMap<FString, int32> DependentsPerChannel;
        int32 Dependents = 0;
        int32 OutsideEveryChannel = 0;

        auto Get_Fattest() const -> int32
        {
            auto Fattest = 0;
            for (const auto& [Name, Count] : DependentsPerChannel)
            { Fattest = FMath::Max(Fattest, Count); }
            return Fattest;
        }

        auto Get_MaxAllowedPerChannel() const -> int32
        { return FMath::DivideAndRoundUp(kNumDependents, FMath::Max(1, DependentsPerChannel.Num())) + 1; }

        auto ToString() const -> FString
        {
            auto Channels = FString{};
            for (const auto& [Name, Count] : DependentsPerChannel)
            { Channels += FString::Printf(TEXT("%s%s x%d"), Channels.IsEmpty() ? TEXT("") : TEXT(", "), *Name, Count); }
            return FString::Printf(TEXT("%d of %d dependents over %d ready Generic channels [%s], %d under no ready channel"),
                Dependents, kNumDependents, DependentsPerChannel.Num(), *Channels, OutsideEveryChannel);
        }
    };

    auto Get_Channels(UWorld* InServer) -> TArray<FCk_ActorRelay_ChannelResult>
    {
        const auto* Relay = InServer != nullptr ? InServer->GetSubsystem<UCk_ActorRelay_GenericGroup_Subsystem_UE>() : nullptr;
        return Relay != nullptr ? Relay->Get_ServerChannels() : TArray<FCk_ActorRelay_ChannelResult>{};
    }

    auto Read_Spread(UWorld* InServer) -> FSpread
    {
        auto Result = FSpread{};
        const auto Channels = Get_Channels(InServer);
        for (const auto& Channel : Channels)
        { Result.DependentsPerChannel.Add(Channel.Get_ChannelActor()->GetName(), 0); }

        auto* Ecs = InServer != nullptr ? InServer->GetSubsystem<UCk_EcsWorld_Subsystem_UE>() : nullptr;
        if (Ecs == nullptr)
        { return Result; }

        auto& CkRegistry = Ecs->Get_Registry();
        auto* Raw = ck::registry_table::TryResolve(CkRegistry.Get_RegistryHandle());
        if (Raw == nullptr)
        { return Result; }

        for (const auto Entity : Raw->view<ck::FFragment_SpawnRecipe>())
        {
            const auto Handle = ck::MakeHandle(FCk_Entity{Entity}, CkRegistry);
            if (ck::Is_NOT_Valid(Handle) || Handle.Get<ck::FFragment_SpawnRecipe>().Get_ScriptClass().Get()
                    != UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::StaticClass())
            { continue; }

            ++Result.Dependents;
            const auto Owner = UCk_Utils_EntityLifetime_UE::Get_LifetimeOwner(Handle);
            const auto* Channel = Channels.FindByPredicate([&](const FCk_ActorRelay_ChannelResult& InChannel)
            { return InChannel.Get_ChannelEntity() == Owner; });
            if (Channel == nullptr)
            { ++Result.OutsideEveryChannel; continue; }
            ++Result.DependentsPerChannel.FindOrAdd((*Channel).Get_ChannelActor()->GetName());
        }
        return Result;
    }

    auto Request_SpawnDependents(UWorld* InServer) -> void
    {
        const auto Tag = UCk_Utils_GameplayTag_UE::ResolveGameplayTag(TEXT("ActorRelay.Generic"));
        for (auto Index = 0; Index < kNumDependents; ++Index)
        {
            auto Pending = UCk_Utils_ActorRelay_UE::Request_AcquireChannel(InServer, Tag);
            UCk_Utils_PendingActorRelay_UE::Promise_OnAcquired(Pending, [](FCk_ActorRelay_ChannelResult InResult)
            {
                auto Channel = InResult.Get_ChannelEntity();
                if (ck::Is_NOT_Valid(Channel))
                { return; }
                UCk_Utils_EntityScript_UE::Request_SpawnEntity(
                    Channel, UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::StaticClass(), FInstancedStruct{}, {});
            });
        }
    }

    auto Check_Spread(FAutomationTestBase& InTest, UWorld* InServer, const TCHAR* InWhen) -> bool
    {
        const auto Spread = Read_Spread(InServer);
        InTest.AddInfo(FString::Printf(TEXT("%s: %s"), InWhen, *Spread.ToString()));

        const auto AllBack = InTest.TestEqual(
            FString::Printf(TEXT("%s: every dependent exists exactly once"), InWhen), Spread.Dependents, kNumDependents);
        const auto AllOwned = InTest.TestEqual(
            FString::Printf(TEXT("%s: every dependent is owned by a ready Generic channel"), InWhen), Spread.OutsideEveryChannel, 0);
        const auto Balanced = InTest.TestTrue(
            FString::Printf(TEXT("%s: no channel hosts more than %d dependents: %s"),
                InWhen, Spread.Get_MaxAllowedPerChannel(), *Spread.ToString()),
            Spread.Get_Fattest() <= Spread.Get_MaxAllowedPerChannel());
        return AllBack && AllOwned && Balanced;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkSnapshot_RelayRestore_DependentsSpreadOverChannels,
    "Ck.Snapshot.RelayRestore.DependentsSpreadOverChannels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCkSnapshot_RelayRestore_DependentsSpreadOverChannels::RunTest(const FString& Parameters)
{
    using namespace ck_test_relay_restore_spread;

    UGameplayStatics::DeleteGameInSlot(SlotName.ToString(), 0);
    UCk_Utils_AutoTest_UE::Request_PushCVarOverride(SeamlessTravelFlag, TEXT("1"));

    const auto Spawned = MakeShared<bool>(false);

    auto Spec = ck::auto_test::snapshot::FCk_SnapshotRoundTrip_Spec{};
    Spec.SlotName = SlotName;
    Spec.Spawn = FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld*) -> void {});
    Spec.SubjectReady = FCk_NetAutoTest_Assertion::CreateLambda([Spawned]() -> bool
    {
        auto* Server = ck::auto_test::net::Get_ServerWorld();
        if (Get_Channels(Server).Num() < kMinChannels)
        { return false; }
        if (NOT *Spawned)
        {
            *Spawned = true;
            Request_SpawnDependents(Server);
            return false;
        }
        return Read_Spread(Server).Dependents == kNumDependents;
    });
    Spec.Mutate = FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
    {
        TestTrue(TEXT("before the save: at least two Generic channels are ready"), Get_Channels(InServer).Num() >= kMinChannels);
        Check_Spread(*this, InServer, TEXT("before the save"));
    });
    Spec.ReloadSettled = FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
    { return Get_Channels(ck::auto_test::snapshot::Get_PostTravelServerWorld()).Num() >= kMinChannels; });
    Spec.Assert = FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
    { return Check_Spread(*this, ck::auto_test::snapshot::Get_PostTravelServerWorld(), TEXT("after the load")); });

    ck::auto_test::snapshot::EnqueueRoundTrip(this, Spec);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
        {
            UCk_Utils_AutoTest_UE::Request_PopCVarOverride(SeamlessTravelFlag);
            return UGameplayStatics::DeleteGameInSlot(SlotName.ToString(), 0);
        }),
        TEXT("the seamless-travel setting is restored and the slot deleted")));
    return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
