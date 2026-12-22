// A relay channel and everything registered on it is one Iris root object with a fixed send limit. These cover the rules
// that keep a pool under it: the replicated-object budget and its growth, the entity-capacity overflow, and the warning.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "UObject/UnrealType.h"

#include "CkActorRelay/CkActorRelay_Actor.h"
#include "CkActorRelay/CkActorRelay_Fragment_Data.h"
#include "CkActorRelay/CkActorRelay_GenericGroupSubsystem.h"
#include "CkActorRelay/CkActorRelay_Utils.h"
#include "CkActorRelay/Settings/CkActorRelay_Settings.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/EntityScript/CkEntityScript_Utils.h"
#include "CkEcs/Fragments/ReplicatedObjects/CkReplicatedObjects_Fragment_Params.h"

#include "CkTests/Net/CkNetAutomation_Common.h"
#include "CkTests/Net/Probes/CkActorRelay_TestPoolGroup_Subsystem.h"
#include "CkTests/Snapshot/CkAutoTest_Snapshot_RelayDependent.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_actorrelay_net_poollimits
{
    constexpr auto kNumPIEClients        = 2;
    constexpr auto kExpectedTotalWorlds  = 2;
    constexpr auto kReadyTimeoutSeconds  = 60.0f;
    constexpr auto kStepTimeoutSeconds   = 30.0;
    const auto MapPath = FString{TEXT("/Engine/Maps/Entry")};

    using FGroup = UCk_ActorRelay_Group_Subsystem_Base_UE;
    using FTestGroup = UCk_ActorRelay_TestPoolGroup_Subsystem_UE;

    // The relay project settings a test changed, put back by Restore.
    struct FSettingsOverride
    {
        TMap<FName, int32> Originals;

        auto Set(FName InName, int32 InValue) -> bool
        {
            auto* Settings = GetMutableDefault<UCk_ActorRelay_ProjectSettings_UE>();
            const auto* Property = FindFProperty<FIntProperty>(Settings->GetClass(), InName);
            if (Property == nullptr)
            { return false; }
            Originals.FindOrAdd(InName, Property->GetPropertyValue_InContainer(Settings));
            Property->SetPropertyValue_InContainer(Settings, InValue);
            return true;
        }

        auto Restore() -> void
        {
            auto* Settings = GetMutableDefault<UCk_ActorRelay_ProjectSettings_UE>();
            for (const auto& [Name, Value] : Originals)
            { FindFProperty<FIntProperty>(Settings->GetClass(), Name)->SetPropertyValue_InContainer(Settings, Value); }
            Originals.Reset();
        }
    };

    auto Count_RegisteredReplicatedObjects(const AActor* InActor) -> int32
    {
        auto Inner = TArray<UObject*>{};
        GetObjectsWithOuter(InActor, Inner, EGetObjectsFlags::None);
        auto Count = 0;
        for (const auto* Object : Inner)
        {
            if (const auto* Replicated = Cast<UCk_Ecs_ReplicatedObject_UE>(Object);
                Replicated != nullptr && InActor->IsReplicatedSubObjectRegistered(Replicated))
            { ++Count; }
        }
        return Count;
    }

    auto Get_EntityCount(const FCk_ActorRelay_ChannelResult& InChannel) -> int32
    { return UCk_Utils_EntityLifetime_UE::Get_LifetimeDependents(InChannel.Get_ChannelEntity()).Num(); }

    auto Describe(const TArray<FCk_ActorRelay_ChannelResult>& InChannels) -> FString
    {
        auto Text = FString::Printf(TEXT("%d ready channels:"), InChannels.Num());
        for (const auto& Channel : InChannels)
        {
            Text += FString::Printf(TEXT(" [%s objects %d entities %d]"), *Channel.Get_ChannelActor()->GetName(),
                Channel.Get_ChannelActor()->Get_ReplicatedObjectCount(), Get_EntityCount(Channel));
        }
        return Text;
    }

    auto Try_Acquire(FGroup& InGroup) -> FCk_ActorRelay_ChannelResult
    {
        auto Pending = InGroup.Request_AcquireChannel();
        return InGroup.Try_ResolvePending(Pending);
    }

    auto Spawn_Under(const FCk_ActorRelay_ChannelResult& InChannel) -> FCk_Handle
    {
        auto Owner = InChannel.Get_ChannelEntity();
        return UCk_Utils_EntityScript_UE::Request_SpawnEntity(
            Owner, UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::StaticClass(), FInstancedStruct{}, {}).Get_EntityUnderConstruction();
    }

    template <typename T_Group>
    auto Get_Group() -> T_Group*
    {
        auto* Server = ck::auto_test::net::Get_ServerWorld();
        return Server != nullptr ? Server->GetSubsystem<T_Group>() : nullptr;
    }

    auto Enqueue_Start(FAutomationTestBase* InTest) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(kNumPIEClients, MapPath));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(kExpectedTotalWorlds, kReadyTimeoutSeconds));
    }

    auto Enqueue_End(FAutomationTestBase* InTest, const TSharedRef<FSettingsOverride>& InSettings) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([InSettings]() -> bool
            {
                InSettings->Restore();
                FTestGroup::Limits = FTestGroup::FLimits{};
                return true;
            }),
            TEXT("the relay settings and the test group's limits are restored")));
    }

    auto Enqueue_WaitUntil(FAutomationTestBase* InTest, TFunction<bool()> InCondition, const TCHAR* InWhat) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest,
            FCk_NetAutoTest_Condition::CreateLambda([Condition = MoveTemp(InCondition)]() -> bool { return Condition(); }),
            kStepTimeoutSeconds, InWhat));
    }

    auto Enqueue_Check(FAutomationTestBase* InTest, TFunction<void()> InCheck, const TCHAR* InWhat) -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([Check = MoveTemp(InCheck)]() -> bool { Check(); return true; }),
            InWhat));
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_GenericGrowsAtBudget,
    "Ck.ActorRelay.Net.GenericGrowsAtBudget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_GenericGrowsAtBudget::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_poollimits;
    using FGeneric = UCk_ActorRelay_GenericGroup_Subsystem_UE;

    constexpr auto Budget = 6;
    constexpr auto MaxChannels = 4;

    const auto Settings = MakeShared<FSettingsOverride>();
    if (NOT TestTrue(TEXT("the Generic budget, channel count and warm count can be set"),
        Settings->Set(TEXT("_GenericMaxReplicatedObjectsPerChannel"), Budget) &&
        Settings->Set(TEXT("_GenericChannelCount"), MaxChannels) &&
        Settings->Set(TEXT("_WarmChannelCount"), 2)))
    { Settings->Restore(); return false; }

    struct FFixture
    {
        int32 Acquires = 0;
        int32 Unresolved = 0;
        int32 OnFullChannel = 0;
        int32 LargestPool = 0;
        FCk_Handle LastSpawned;
        int32 CountBeforeDestroy = 0;
    };
    const auto Fixture = MakeShared<FFixture>();

    Enqueue_Start(this);
    Enqueue_WaitUntil(this, []() -> bool
    {
        const auto* Group = Get_Group<FGeneric>();
        return Group != nullptr && Group->Get_ServerChannels().Num() == 2;
    }, TEXT("the two warm Generic channels are ready"));

    // One spawn per frame, so that each acquire sees what the one before it registered.
    Enqueue_WaitUntil(this, [Fixture]() -> bool
    {
        auto* Group = Get_Group<FGeneric>();
        const auto Channels = Group->Get_ServerChannels();
        Fixture->LargestPool = FMath::Max(Fixture->LargestPool, Group->Get_ChannelCount_Active());

        const auto IsUnderBudget = [](const FCk_ActorRelay_ChannelResult& InChannel)
        { return InChannel.Get_ChannelActor()->Get_ReplicatedObjectCount() < Budget; };
        const auto SomeUnderBudget = Channels.ContainsByPredicate(IsUnderBudget);
        if (Channels.Num() == MaxChannels && NOT SomeUnderBudget)
        { return true; }

        const auto Channel = Try_Acquire(*Group);
        ++Fixture->Acquires;
        if (ck::Is_NOT_Valid(Channel))
        { ++Fixture->Unresolved; return false; }
        if (SomeUnderBudget && NOT IsUnderBudget(Channel))
        { ++Fixture->OnFullChannel; }
        Fixture->LastSpawned = Spawn_Under(Channel);
        return false;
    }, TEXT("the Generic pool grows to its cap as its channels reach the budget"));

    Enqueue_Check(this, [this, Fixture]()
    {
        auto* Group = Get_Group<FGeneric>();
        const auto Channels = Group->Get_ServerChannels();
        AddInfo(FString::Printf(TEXT("%d acquires; %s"), Fixture->Acquires, *Describe(Channels)));

        TestEqual(TEXT("the pool grew to its cap"), Channels.Num(), MaxChannels);
        TestEqual(TEXT("no acquire was left unresolved"), Fixture->Unresolved, 0);
        TestEqual(TEXT("no acquire landed on a full channel while another was under budget"), Fixture->OnFullChannel, 0);

        for (const auto& Channel : Channels)
        {
            TestEqual(FString::Printf(TEXT("[%s] counts what the engine has registered"), *Channel.Get_ChannelActor()->GetName()),
                Channel.Get_ChannelActor()->Get_ReplicatedObjectCount(), Count_RegisteredReplicatedObjects(Channel.Get_ChannelActor().Get()));
        }

        auto Lightest = TNumericLimits<int32>::Max();
        for (const auto& Channel : Channels)
        { Lightest = FMath::Min(Lightest, Channel.Get_ChannelActor()->Get_ReplicatedObjectCount()); }
        const auto OverBudget = Try_Acquire(*Group);
        if (TestTrue(TEXT("at the cap with every channel over budget an acquire still resolves"), ck::IsValid(OverBudget)))
        {
            TestEqual(TEXT("... to the lightest channel"), OverBudget.Get_ChannelActor()->Get_ReplicatedObjectCount(), Lightest);
        }
        TestEqual(TEXT("... and the pool stays at its cap"), Group->Get_ChannelCount_Active(), MaxChannels);

        Fixture->CountBeforeDestroy = 0;
        for (const auto& Channel : Channels)
        { Fixture->CountBeforeDestroy += Channel.Get_ChannelActor()->Get_ReplicatedObjectCount(); }
        UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(Fixture->LastSpawned);
    }, TEXT("the grown pool is checked"));

    Enqueue_WaitUntil(this, [Fixture]() -> bool
    {
        auto Total = 0;
        auto Registered = 0;
        for (const auto& Channel : Get_Group<FGeneric>()->Get_ServerChannels())
        {
            Total += Channel.Get_ChannelActor()->Get_ReplicatedObjectCount();
            Registered += Count_RegisteredReplicatedObjects(Channel.Get_ChannelActor().Get());
        }
        return Total < Fixture->CountBeforeDestroy && Total == Registered;
    }, TEXT("destroying a dependent lowers the count"));

    Enqueue_End(this, Settings);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_FullPoolOverflows,
    "Ck.ActorRelay.Net.FullPoolOverflows",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_FullPoolOverflows::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_poollimits;

    FTestGroup::Limits = FTestGroup::FLimits{true, 2, 1, false};
    AddExpectedErrorPlain(TEXT("Acquires now go over that capacity"), EAutomationExpectedErrorFlags::Contains, 1);

    Enqueue_Start(this);
    Enqueue_WaitUntil(this, []() -> bool
    {
        const auto* Group = Get_Group<FTestGroup>();
        return Group != nullptr && Group->Get_ServerChannels().Num() == 2;
    }, TEXT("both channels of the test group are ready"));

    Enqueue_Check(this, [this]()
    {
        auto* Group = Get_Group<FTestGroup>();
        for (auto Index = 0; Index < 2; ++Index)
        {
            if (const auto Channel = Try_Acquire(*Group);
                TestTrue(TEXT("an acquire resolves while a channel has room"), ck::IsValid(Channel)))
            { Spawn_Under(Channel); }
        }

        TestFalse(TEXT("overflow off: a full pool leaves the acquire pending"), ck::IsValid(Try_Acquire(*Group)));

        FTestGroup::Limits.AllowsOverflow = true;
        for (auto Index = 0; Index < 4; ++Index)
        {
            if (const auto Channel = Try_Acquire(*Group);
                TestTrue(TEXT("overflow on: a full pool still resolves the acquire"), ck::IsValid(Channel)))
            { Spawn_Under(Channel); }
        }

        const auto Channels = Group->Get_ServerChannels();
        AddInfo(Describe(Channels));
        for (const auto& Channel : Channels)
        { TestEqual(TEXT("overflow on: the acquires go to the channel with the fewest entities"), Get_EntityCount(Channel), 3); }
    }, TEXT("the full pool is checked with overflow off and on"));

    Enqueue_End(this, MakeShared<FSettingsOverride>());
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkActorRelayNet_CrowdedChannelWarns,
    "Ck.ActorRelay.Net.CrowdedChannelWarns",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkActorRelayNet_CrowdedChannelWarns::RunTest(const FString& Parameters)
{
    using namespace ck_actorrelay_net_poollimits;

    constexpr auto Threshold = 20;

    const auto Settings = MakeShared<FSettingsOverride>();
    if (NOT TestTrue(TEXT("the warning threshold can be set"),
        Settings->Set(TEXT("_ReplicatedObjectWarningThreshold"), Threshold)))
    { return false; }

    FTestGroup::Limits = FTestGroup::FLimits{true, 1, 0, false};
    // Once per crossing: filled, emptied and filled again.
    AddExpectedErrorPlain(TEXT("replicate as one Iris root object"), EAutomationExpectedErrorFlags::Contains, 2);

    const auto Spawned = MakeShared<TArray<FCk_Handle>>();
    const auto Get_Count = []() -> int32
    {
        const auto* Group = Get_Group<FTestGroup>();
        const auto Channels = Group != nullptr ? Group->Get_ServerChannels() : TArray<FCk_ActorRelay_ChannelResult>{};
        return Channels.IsEmpty() ? 0 : Channels[0].Get_ChannelActor()->Get_ReplicatedObjectCount();
    };
    const auto Enqueue_Fill = [&]()
    {
        Enqueue_WaitUntil(this, [Spawned, Get_Count]() -> bool
        {
            if (Get_Count() > Threshold)
            { return true; }
            if (const auto Channel = Try_Acquire(*Get_Group<FTestGroup>());
                ck::IsValid(Channel))
            { Spawned->Add(Spawn_Under(Channel)); }
            return false;
        }, TEXT("the channel fills past the warning threshold"));
    };

    Enqueue_Start(this);
    Enqueue_WaitUntil(this, []() -> bool { return Get_Group<FTestGroup>() != nullptr; }, TEXT("the test group exists"));
    Enqueue_Fill();
    Enqueue_Check(this, [Spawned]()
    {
        for (auto& Entity : *Spawned)
        { UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(Entity); }
        Spawned->Reset();
    }, TEXT("everything on the channel is destroyed"));
    Enqueue_WaitUntil(this, [Get_Count]() -> bool { return Get_Count() < Threshold / 2; }, TEXT("the channel empties"));
    Enqueue_Fill();

    Enqueue_End(this, Settings);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
