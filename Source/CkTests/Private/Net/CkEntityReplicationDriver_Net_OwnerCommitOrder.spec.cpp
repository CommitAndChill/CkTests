// A client replica must not construct, or re-parent, under an owner driver that has not committed on that client.
// The rows build local drivers on the CLIENT world of a 2-world PIE, fill their replicated data by reflection and call
// the rep-notifies in the adverse order, so the order is the test's and never the network's.
//
// Surface in Session Frontend: Ck.EntityReplicationDriver.Net.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/OutputDevice.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include "CkCore/Ensure/CkEnsure_Tracker.h"
#include "CkCore/Format/CkFormat.h"

#include "CkEcs/ContextOwner/CkContextOwner_Utils.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Fragment.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Fragment.h"

#include "CkTests/Net/CkAutoTest_NetSubject_LifetimeTransfer.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_repdriver_owner_commit_order
{
    using FDriver = UCk_Fragment_EntityReplicationDriver_Rep;

    inline constexpr auto TestFlags =
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

    inline constexpr auto NumPIEClients = 2;
    inline constexpr auto PIEReadyTimeoutSeconds = 30.0f;
    inline constexpr auto ConvergeTimeoutSeconds = 10.0;
    inline constexpr auto NeverCommitsWorldSeconds = 15.0;
    inline constexpr auto NeverCommitsWallTimeoutSeconds = 90.0;

    const auto StillWaitingReport = TEXT("still waiting for its owner driver to commit");
    const auto OwnerWaitLine = TEXT("waits for its owner driver to commit");

    const auto Notify_Generic = TEXT("OnRep_ReplicationData");
    const auto Notify_EntityScript = TEXT("OnRep_ReplicationData_EntityScript");

    struct FState
    {
        TWeakObjectPtr<UWorld> Client;
        TStrongObjectPtr<FDriver> OwnerA;
        TStrongObjectPtr<FDriver> OwnerB;
        TStrongObjectPtr<FDriver> Child;

        uint64 EnsuresAtStart = 0;
        uint64 EnsuresAfterChildNotify = 0;

        bool ChildCommittedAfterOwnNotify = false;
        FCk_Handle ChildOwnerAfterOwnNotify;

        bool ChildCommittedBeforePublish = false;
        FCk_Handle ChildOwnerBeforePublish;
        bool OwnerBCommittedAtPublish = false;
        FCk_Handle ChildOwnerAfterPublish;

        double WorldSecondsAtChildNotify = -1.0;

        bool ChildCommittedAfterFirstOwnerCommits = false;
        TArray<FString> WaitLinesAfterFirstOwnerCommits;
        bool ChildAwaitsOwnerCommitAfterUnresolve = false;
    };

    // ----------------------------------------------------------------------------------------------------------------

    class FLineWatch final : public FOutputDevice
    {
    public:
        FLineWatch(
            const TCHAR* InNeedle,
            ELogVerbosity::Type InLeastSevere)
            : _Needle(InNeedle)
            , _LeastSevere(InLeastSevere)
        {
        }

        auto Reset() -> void
        {
            FScopeLock Lock{&_Guard};
            _Lines.Reset();
        }

        auto Get_Lines() -> TArray<FString>
        {
            GLog->Flush();

            FScopeLock Lock{&_Guard};
            return _Lines;
        }

    protected:
        virtual void Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
        {
            if ((InVerbosity & ELogVerbosity::VerbosityMask) > _LeastSevere)
            { return; }

            const auto Text = FString{InText};
            if (NOT Text.Contains(_Needle))
            { return; }

            FScopeLock Lock{&_Guard};
            _Lines.Add(Text);
        }

    private:
        FString _Needle;
        ELogVerbosity::Type _LeastSevere;
        FCriticalSection _Guard;
        TArray<FString> _Lines;
    };

    auto
        Get_ReportWatch()
        -> FLineWatch&
    {
        static FLineWatch Watch{StillWaitingReport, ELogVerbosity::Warning};
        return Watch;
    }

    auto
        Get_WaitWatch()
        -> FLineWatch&
    {
        static FLineWatch Watch{OwnerWaitLine, ELogVerbosity::VeryVerbose};
        return Watch;
    }

    auto
        Get_LinesNaming(
            const TArray<FString>& InLines,
            const TCHAR* InName)
        -> TArray<FString>
    {
        const auto Tag = ck::Format_UE(TEXT("[{}]"), FString{InName});
        return InLines.FilterByPredicate([&Tag](const FString& InLine) { return InLine.Contains(Tag); });
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Get_LifetimeOwnerEnsureCount()
        -> uint64
    {
        auto Count = uint64{0};

        for (const auto& Occurrence : ck::ensure::Get_EnsureOccurrenceTracker().GetSnapshot())
        {
            if (Occurrence.Signature.Expression.Contains(TEXT("Has<ck::FFragment_LifetimeOwner>")))
            { Count += Occurrence.Count; }
        }

        return Count;
    }

    auto
        Check(
            FAutomationTestBase* InTest,
            bool InCondition,
            const FString& InMessage)
        -> bool
    {
        if (NOT InCondition)
        { InTest->AddError(InMessage); }

        return InCondition;
    }

    auto
        Get_Entity(
            const TStrongObjectPtr<FDriver>& InDriver)
        -> FCk_Handle
    {
        return InDriver.IsValid() ? InDriver->Get_AssociatedEntity() : FCk_Handle{};
    }

    auto
        Get_IsCommitted(
            const TStrongObjectPtr<FDriver>& InDriver)
        -> bool
    {
        return InDriver.IsValid() && InDriver->Get_HasPublishedReplicationData();
    }

    auto
        Get_Owner(
            const FCk_Handle& InHandle)
        -> FCk_Handle
    {
        if (ck::Is_NOT_Valid(InHandle, ck::IsValid_Policy_IncludePendingKill{}) || NOT InHandle.Has<ck::FFragment_LifetimeOwner>())
        { return {}; }

        return UCk_Utils_EntityLifetime_UE::Get_LifetimeOwner(InHandle, ECk_PendingKill_Policy::IncludePendingKill);
    }

    // Resolves the world only when every link up to a world-bearing entity has a lifetime owner, so the probe itself can
    // never fire the ensure the rows count.
    auto
        Get_World(
            const FCk_Handle& InHandle,
            FString& OutBrokenAt)
        -> UWorld*
    {
        auto Current = InHandle;

        for (auto Depth = 0; Depth < 64; ++Depth)
        {
            if (ck::Is_NOT_Valid(Current, ck::IsValid_Policy_IncludePendingKill{}))
            {
                OutBrokenAt = TEXT("an invalid entity");
                return nullptr;
            }

            if (Current.Has<TWeakObjectPtr<UWorld>>())
            { return UCk_Utils_EntityLifetime_UE::Get_WorldForEntity(InHandle); }

            if (NOT Current.Has<ck::FFragment_LifetimeOwner>())
            {
                OutBrokenAt = ck::Format_UE(TEXT("[{}], which has no lifetime owner and no world"), Current);
                return nullptr;
            }

            Current = Current.Get<ck::FFragment_LifetimeOwner, ck::IsValid_Policy_IncludePendingKill>().Get_Entity();
        }

        OutBrokenAt = TEXT("a chain deeper than 64");
        return nullptr;
    }

    auto
        Describe_Entity(
            const FState& InState,
            const FCk_Handle& InHandle)
        -> FString
    {
        if (ck::Is_NOT_Valid(InHandle, ck::IsValid_Policy_IncludePendingKill{}))
        { return TEXT("none"); }

        if (InHandle == Get_Entity(InState.OwnerA)) { return TEXT("owner A's entity"); }
        if (InHandle == Get_Entity(InState.OwnerB)) { return TEXT("owner B's entity"); }
        if (InHandle == Get_Entity(InState.Child)) { return TEXT("the child's entity"); }

        if (UCk_Utils_EntityLifetime_UE::Get_IsTransientEntity(InHandle))
        { return TEXT("the transient entity"); }

        return ck::Format_UE(TEXT("an unrelated entity [{}]"), InHandle);
    }

    auto
        Describe_Driver(
            const TStrongObjectPtr<FDriver>& InDriver)
        -> FString
    {
        if (NOT InDriver.IsValid())
        { return TEXT("<no driver>"); }

        return ck::Format_UE(TEXT("[{}] {}"), InDriver->GetName(),
            FString{InDriver->Get_HasPublishedReplicationData() ? TEXT("committed") : TEXT("NOT committed")});
    }

    auto
        Describe_Ensures(
            const FState& InState,
            uint64 InCount)
        -> FString
    {
        return ck::Format_UE(TEXT("{} LifetimeOwner ensure(s) since setup"), InCount - InState.EnsuresAtStart);
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Request_SpawnOuter(
            FAutomationTestBase* InTest,
            UWorld* InClient)
        -> AActor*
    {
        if (InClient == nullptr || NOT InClient->IsNetMode(NM_Client))
        {
            InTest->AddError(TEXT("client world unavailable, or not an NM_Client world"));
            return nullptr;
        }

        auto SpawnInfo = FActorSpawnParameters{};
        SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        SpawnInfo.ObjectFlags |= RF_Transient;

        auto* Outer = InClient->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnInfo);

        if (Outer == nullptr)
        { InTest->AddError(TEXT("client: SpawnActor of the drivers' outer actor returned null")); }

        return Outer;
    }

    auto
        Request_CreateDriver(
            FAutomationTestBase* InTest,
            AActor* InOuter,
            const TCHAR* InName)
        -> FDriver*
    {
        auto* Driver = NewObject<FDriver>(InOuter, FName{InName});

        if (Driver == nullptr || ck::Is_NOT_Valid(Driver->Get_AssociatedEntity()))
        {
            InTest->AddError(ck::Format_UE(TEXT("client: driver [{}] was not created with an associated entity"), FString{InName}));
            return nullptr;
        }

        const auto* Expected = FindFProperty<FIntProperty>(FDriver::StaticClass(), TEXT("_ExpectedNumberOfDependentReplicationDrivers"));

        if (Expected == nullptr)
        {
            InTest->AddError(TEXT("FDriver has no int member [_ExpectedNumberOfDependentReplicationDrivers]"));
            return nullptr;
        }

        Expected->SetPropertyValue_InContainer(Driver, 1);
        return Driver;
    }

    template <typename T_Data>
    auto
        Get_Data(
            FAutomationTestBase* InTest,
            FDriver* InDriver,
            const TCHAR* InPropertyName)
        -> T_Data*
    {
        const auto* Property = FindFProperty<FStructProperty>(FDriver::StaticClass(), InPropertyName);

        if (Property == nullptr || Property->Struct != T_Data::StaticStruct())
        {
            InTest->AddError(ck::Format_UE(TEXT("FDriver has no struct member [{}] of the expected type"), FString{InPropertyName}));
            return nullptr;
        }

        return Property->ContainerPtrToValuePtr<T_Data>(InDriver);
    }

    auto
        Get_Objects(
            FDriver* InDriver)
        -> FCk_EntityReplicationDriver_ReplicateObjects_Data
    {
        return FCk_EntityReplicationDriver_ReplicateObjects_Data{TArray<TWeakObjectPtr<UCk_ReplicatedObject_UE>>{InDriver}};
    }

    auto
        Request_PublishGeneric(
            FAutomationTestBase* InTest,
            FDriver* InDriver,
            FDriver* InOwningDriver)
        -> void
    {
        auto* Data = Get_Data<FCk_EntityReplicationDriver_ReplicationData>(InTest, InDriver, TEXT("_ReplicationData"));
        if (Data == nullptr)
        { return; }

        const auto ConstructionInfos = TArray<FCk_EntityReplicationDriver_Spec>{
            FCk_EntityReplicationDriver_Spec{UCk_AutoTest_LateDependent_LateChild_ConstructionScript_UE::StaticClass()}};

        *Data = FCk_EntityReplicationDriver_ReplicationData{ConstructionInfos, Get_Objects(InDriver)}
            .Set_OwningEntityDriver(InOwningDriver);
    }

    auto
        Request_PublishEntityScript(
            FAutomationTestBase* InTest,
            FDriver* InDriver,
            FDriver* InOwningDriver)
        -> void
    {
        auto* Data = Get_Data<FCk_EntityReplicationDriver_ReplicationData_EntityScript>(InTest, InDriver, TEXT("_ReplicationData_EntityScript"));
        if (Data == nullptr)
        { return; }

        *Data = FCk_EntityReplicationDriver_ReplicationData_EntityScript{
            UCk_AutoTest_LifetimeTransfer_Child_EntityScript_UE::StaticClass(), FInstancedStruct{}, InOwningDriver, Get_Objects(InDriver)};
    }

    auto
        Request_Notify(
            FAutomationTestBase* InTest,
            FDriver* InDriver,
            const TCHAR* InNotify)
        -> void
    {
        auto* Function = InDriver->FindFunction(FName{InNotify});

        if (Function == nullptr)
        {
            InTest->AddError(ck::Format_UE(TEXT("FDriver has no UFUNCTION [{}]"), FString{InNotify}));
            return;
        }

        InDriver->ProcessEvent(Function, nullptr);
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Add_Start()
        -> void
    {
        // CkActorRelay x Iris ambient noise under multi-client PIE; the verdicts are the assertions. Restored in Add_End.
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;

        for (auto* Watch : {&Get_ReportWatch(), &Get_WaitWatch()})
        {
            GLog->RemoveOutputDevice(Watch);
            Watch->Reset();
            GLog->AddOutputDevice(Watch);
        }

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(NumPIEClients, FString{TEXT("/Engine/Maps/Entry")}));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(NumPIEClients, PIEReadyTimeoutSeconds));
    }

    auto
        Add_End(
            FAutomationTestBase* InTest,
            const TSharedRef<FState>& InState)
        -> void
    {
        // Released before PIE ends so no strong reference outlives the client world.
        const auto Release = FCk_NetAutoTest_Assertion::CreateLambda([InState]() -> bool
        {
            InState->OwnerA.Reset();
            InState->OwnerB.Reset();
            InState->Child.Reset();
            return true;
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest, Release, TEXT("release the test drivers")));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

        const auto Restore = FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
        {
            GLog->RemoveOutputDevice(&Get_ReportWatch());
            GLog->RemoveOutputDevice(&Get_WaitWatch());
            FAutomationTestBase::bSuppressLogErrors = false;
            FAutomationTestBase::bSuppressLogWarnings = false;
            return true;
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest, Restore, TEXT("restore log suppression statics")));
    }

    // The checks every construct row makes once the owner has notified.
    auto
        Check_ConstructedUnderOwner(
            FAutomationTestBase* InTest,
            const FState& InState)
        -> bool
    {
        const auto ChildEntity = Get_Entity(InState.Child);
        const auto OwnerEntity = Get_Entity(InState.OwnerA);
        const auto ChildOwner = Get_Owner(ChildEntity);

        auto Passed = Check(InTest, Get_IsCommitted(InState.OwnerA) && Get_IsCommitted(InState.Child),
            ck::Format_UE(TEXT("client: after the owner's notify both drivers should be committed; owner {}, child {}"),
                Describe_Driver(InState.OwnerA), Describe_Driver(InState.Child)));

        Passed = Check(InTest, ck::IsValid(ChildOwner) && ChildOwner == OwnerEntity,
            ck::Format_UE(TEXT("client: the child's lifetime owner should be the owner's entity; it is {}"),
                Describe_Entity(InState, ChildOwner))) && Passed;

        auto BrokenAt = FString{};
        const auto* World = Get_World(ChildEntity, BrokenAt);

        Passed = Check(InTest, World != nullptr && World == InState.Client.Get(),
            ck::Format_UE(TEXT("client: the child's world should resolve to the client world; it resolves to [{}]{}"),
                GetNameSafe(World), BrokenAt.IsEmpty() ? FString{} : ck::Format_UE(TEXT(", chain ends at {}"), BrokenAt))) && Passed;

        Passed = Check(InTest, ck::IsValid(ChildEntity) && UCk_Utils_ContextOwner_UE::Has(ChildEntity),
            ck::Format_UE(TEXT("client: the child should have a ContextOwner; Has = {}"),
                ck::IsValid(ChildEntity) && UCk_Utils_ContextOwner_UE::Has(ChildEntity))) && Passed;

        const auto Ensures = Get_LifetimeOwnerEnsureCount();
        Passed = Check(InTest, Ensures == InState.EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire at any point of the row; {}"),
                Describe_Ensures(InState, Ensures))) && Passed;

        return Passed;
    }

    auto
        Check_ChildWaitedForOwner(
            FAutomationTestBase* InTest,
            const FState& InState)
        -> bool
    {
        auto Passed = Check(InTest, NOT InState.ChildCommittedAfterOwnNotify,
            ck::Format_UE(TEXT("client: after its own notify, with its owner uncommitted, the child should wait; it committed "
                "with lifetime owner {}"), Describe_Entity(InState, InState.ChildOwnerAfterOwnNotify)));

        Passed = Check(InTest, InState.EnsuresAfterChildNotify == InState.EnsuresAtStart,
            ck::Format_UE(TEXT("client: the child's notify should fire no LifetimeOwner ensure; {}"),
                Describe_Ensures(InState, InState.EnsuresAfterChildNotify))) && Passed;

        return Passed;
    }

    auto
        Add_NotifyChildThenOwner(
            FAutomationTestBase* InTest,
            const TSharedRef<FState>& InState,
            bool InEntityScriptChild)
        -> void
    {
        const auto Act = FCk_NetAutoTest_ServerAction::CreateLambda([InTest, InState, InEntityScriptChild](UWorld* InClient) -> void
        {
            InState->Client = InClient;

            auto* Outer = Request_SpawnOuter(InTest, InClient);
            if (Outer == nullptr)
            { return; }

            auto* Owner = Request_CreateDriver(InTest, Outer, TEXT("ReplicaWait_Owner"));
            auto* Child = Request_CreateDriver(InTest, Outer, TEXT("ReplicaWait_Child"));
            if (Owner == nullptr || Child == nullptr)
            { return; }

            InState->OwnerA.Reset(Owner);
            InState->Child.Reset(Child);

            Request_PublishGeneric(InTest, Owner, Owner);

            if (InEntityScriptChild)
            { Request_PublishEntityScript(InTest, Child, Owner); }
            else
            { Request_PublishGeneric(InTest, Child, Owner); }

            InState->EnsuresAtStart = Get_LifetimeOwnerEnsureCount();

            Request_Notify(InTest, Child, InEntityScriptChild ? Notify_EntityScript : Notify_Generic);

            InState->ChildCommittedAfterOwnNotify = Child->Get_HasPublishedReplicationData();
            InState->ChildOwnerAfterOwnNotify = Get_Owner(Child->Get_AssociatedEntity());
            InState->EnsuresAfterChildNotify = Get_LifetimeOwnerEnsureCount();

            Request_Notify(InTest, Owner, Notify_Generic);
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, Act));
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ChildNotifiedBeforeOwnerCommits_WaitsThenConstructs,
    "Ck.EntityReplicationDriver.Net.ChildNotifiedBeforeOwnerCommits_WaitsThenConstructs",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_ChildNotifiedBeforeOwnerCommits_WaitsThenConstructs::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto State = MakeShared<FState>();

    Add_Start();
    Add_NotifyChildThenOwner(this, State, false);

    const auto Committed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        return Get_IsCommitted(State->OwnerA) && Get_IsCommitted(State->Child);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, Committed, ConvergeTimeoutSeconds,
        TEXT("client: owner and child both committed after the owner's notify")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
    {
        const auto Waited = Check_ChildWaitedForOwner(this, *State);
        return Check_ConstructedUnderOwner(this, *State) && Waited;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("a generic child notified before its owner commits waits, then constructs under it")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_EntityScriptChildNotifiedBeforeOwnerCommits_WaitsThenConstructs,
    "Ck.EntityReplicationDriver.Net.EntityScriptChildNotifiedBeforeOwnerCommits_WaitsThenConstructs",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_EntityScriptChildNotifiedBeforeOwnerCommits_WaitsThenConstructs::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto State = MakeShared<FState>();

    Add_Start();
    Add_NotifyChildThenOwner(this, State, true);

    const auto Constructed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        const auto ChildEntity = Get_Entity(State->Child);

        return Get_IsCommitted(State->OwnerA) && Get_IsCommitted(State->Child) && ck::IsValid(ChildEntity)
            && ChildEntity.Has<ck::auto_test::lifetime_transfer::FFragment_LifetimeTransfer_ConstructCount>();
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, Constructed, ConvergeTimeoutSeconds,
        TEXT("client: owner and child committed and the child's script constructed")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
    {
        const auto ChildEntity = Get_Entity(State->Child);
        const auto ConstructCount = ck::IsValid(ChildEntity)
            && ChildEntity.Has<ck::auto_test::lifetime_transfer::FFragment_LifetimeTransfer_ConstructCount>()
            ? ChildEntity.Get<ck::auto_test::lifetime_transfer::FFragment_LifetimeTransfer_ConstructCount>()._Count
            : 0;

        auto Passed = Check_ChildWaitedForOwner(this, *State);
        Passed = Check_ConstructedUnderOwner(this, *State) && Passed;
        Passed = Check(this, ConstructCount == 1,
            ck::Format_UE(TEXT("client: the child's script should have constructed exactly once; Construct ran {} time(s)"),
                ConstructCount)) && Passed;

        return Passed;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("an EntityScript child notified before its owner commits waits, then constructs under it")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ReparentToUncommittedOwner_KeepsOwnerUntilCommit,
    "Ck.EntityReplicationDriver.Net.ReparentToUncommittedOwner_KeepsOwnerUntilCommit",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_ReparentToUncommittedOwner_KeepsOwnerUntilCommit::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto State = MakeShared<FState>();

    Add_Start();

    const auto Act = FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InClient) -> void
    {
        State->Client = InClient;

        auto* Outer = Request_SpawnOuter(this, InClient);
        if (Outer == nullptr)
        { return; }

        auto* OwnerA = Request_CreateDriver(this, Outer, TEXT("ReplicaWait_OwnerA"));
        auto* OwnerB = Request_CreateDriver(this, Outer, TEXT("ReplicaWait_OwnerB"));
        auto* Child = Request_CreateDriver(this, Outer, TEXT("ReplicaWait_Child"));
        if (OwnerA == nullptr || OwnerB == nullptr || Child == nullptr)
        { return; }

        State->OwnerA.Reset(OwnerA);
        State->OwnerB.Reset(OwnerB);
        State->Child.Reset(Child);

        Request_PublishGeneric(this, OwnerA, OwnerA);
        Request_PublishGeneric(this, OwnerB, OwnerB);
        Request_PublishGeneric(this, Child, OwnerA);

        Request_Notify(this, OwnerA, Notify_Generic);
        Request_Notify(this, Child, Notify_Generic);

        State->ChildCommittedBeforePublish = Child->Get_HasPublishedReplicationData();
        State->ChildOwnerBeforePublish = Get_Owner(Child->Get_AssociatedEntity());

        auto* Data = Get_Data<FCk_EntityReplicationDriver_ReplicationData>(this, Child, TEXT("_ReplicationData"));
        if (Data == nullptr)
        { return; }

        Data->Set_OwningEntityDriver(OwnerB);

        State->EnsuresAtStart = Get_LifetimeOwnerEnsureCount();
        State->OwnerBCommittedAtPublish = OwnerB->Get_HasPublishedReplicationData();

        Request_Notify(this, Child, Notify_Generic);

        State->ChildOwnerAfterPublish = Get_Owner(Child->Get_AssociatedEntity());
        State->EnsuresAfterChildNotify = Get_LifetimeOwnerEnsureCount();

        Request_Notify(this, OwnerB, Notify_Generic);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, Act));

    const auto Followed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        return Get_IsCommitted(State->OwnerB) && ck::IsValid(Get_Entity(State->OwnerB))
            && Get_Owner(Get_Entity(State->Child)) == Get_Entity(State->OwnerB);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, Followed, ConvergeTimeoutSeconds,
        TEXT("client: the child follows owner B once B commits")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
    {
        const auto OwnerAEntity = Get_Entity(State->OwnerA);
        const auto ChildOwnerNow = Get_Owner(Get_Entity(State->Child));

        if (NOT Check(this, State->ChildCommittedBeforePublish && State->ChildOwnerBeforePublish == OwnerAEntity,
            ck::Format_UE(TEXT("client: setup should commit the child under owner A first; child committed = {}, lifetime owner {}"),
                State->ChildCommittedBeforePublish, Describe_Entity(*State, State->ChildOwnerBeforePublish))))
        { return false; }

        if (NOT Check(this, NOT State->OwnerBCommittedAtPublish,
            TEXT("client: setup should publish owner B while B is still uncommitted; B was already committed")))
        { return false; }

        auto Passed = Check(this, State->ChildOwnerAfterPublish == OwnerAEntity,
            ck::Format_UE(TEXT("client: publishing uncommitted owner B should leave the child under owner A; its lifetime owner "
                "is {}"), Describe_Entity(*State, State->ChildOwnerAfterPublish)));

        Passed = Check(this, State->EnsuresAfterChildNotify == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: the re-parent notify should fire no LifetimeOwner ensure; {}"),
                Describe_Ensures(*State, State->EnsuresAfterChildNotify))) && Passed;

        Passed = Check(this, Get_IsCommitted(State->OwnerB),
            ck::Format_UE(TEXT("client: owner B should be committed after its notify; it is {}"), Describe_Driver(State->OwnerB))) && Passed;

        Passed = Check(this, ck::IsValid(ChildOwnerNow) && ChildOwnerNow == Get_Entity(State->OwnerB),
            ck::Format_UE(TEXT("client: once B commits the child should be under owner B; its lifetime owner is {}"),
                Describe_Entity(*State, ChildOwnerNow))) && Passed;

        const auto Ensures = Get_LifetimeOwnerEnsureCount();
        Passed = Check(this, Ensures == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire after the publish; {}"),
                Describe_Ensures(*State, Ensures))) && Passed;

        return Passed;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("a re-parent to an uncommitted owner keeps the current owner until it commits")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ChildOfOwnerThatNeverCommits_ReportsOnce,
    "Ck.EntityReplicationDriver.Net.ChildOfOwnerThatNeverCommits_ReportsOnce",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_ChildOfOwnerThatNeverCommits_ReportsOnce::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto State = MakeShared<FState>();

    Add_Start();

    const auto Act = FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InClient) -> void
    {
        State->Client = InClient;

        auto* Outer = Request_SpawnOuter(this, InClient);
        if (Outer == nullptr)
        { return; }

        auto* Owner = Request_CreateDriver(this, Outer, TEXT("ReplicaWait_SilentOwner"));
        auto* Child = Request_CreateDriver(this, Outer, TEXT("ReplicaWait_Child"));
        if (Owner == nullptr || Child == nullptr)
        { return; }

        State->OwnerA.Reset(Owner);
        State->Child.Reset(Child);

        Request_PublishGeneric(this, Child, Owner);

        State->EnsuresAtStart = Get_LifetimeOwnerEnsureCount();

        Request_Notify(this, Child, Notify_Generic);

        State->ChildCommittedAfterOwnNotify = Child->Get_HasPublishedReplicationData();
        State->ChildOwnerAfterOwnNotify = Get_Owner(Child->Get_AssociatedEntity());
        State->EnsuresAfterChildNotify = Get_LifetimeOwnerEnsureCount();
        State->WorldSecondsAtChildNotify = InClient->GetTimeSeconds();
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, Act));

    const auto WorldTimePassed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        const auto* Client = State->Client.Get();
        return Client == nullptr || State->WorldSecondsAtChildNotify < 0.0
            || Client->GetTimeSeconds() - State->WorldSecondsAtChildNotify >= NeverCommitsWorldSeconds;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, WorldTimePassed, NeverCommitsWallTimeoutSeconds,
        TEXT("client: 15 s of world time passed since the child's notify")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
    {
        const auto* Client = State->Client.Get();
        const auto Waited = Client != nullptr && State->WorldSecondsAtChildNotify >= 0.0
            ? Client->GetTimeSeconds() - State->WorldSecondsAtChildNotify
            : -1.0;
        const auto Reports = Get_ReportWatch().Get_Lines();

        auto Passed = Check_ChildWaitedForOwner(this, *State);

        Passed = Check(this, NOT Get_IsCommitted(State->Child) && NOT Get_IsCommitted(State->OwnerA),
            ck::Format_UE(TEXT("client: after {} s of world time the child should still wait for its silent owner; owner {}, child {}"),
                Waited, Describe_Driver(State->OwnerA), Describe_Driver(State->Child))) && Passed;

        Passed = Check(this, Reports.Num() == 1,
            ck::Format_UE(TEXT("client: exactly one Warning containing [{}] should be logged within {} s of world time; "
                "seen {}: [{}]"), FString{StillWaitingReport}, Waited, Reports.Num(), FString::Join(Reports, TEXT(" | ")))) && Passed;

        const auto Ensures = Get_LifetimeOwnerEnsureCount();
        Passed = Check(this, Ensures == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire while the child waits; {}"),
                Describe_Ensures(*State, Ensures))) && Passed;

        return Passed;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("a child whose owner never commits keeps waiting and reports it once")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ParkedChildRetargetedToAnotherOwner_IsNotResumedByTheFirst,
    "Ck.EntityReplicationDriver.Net.ParkedChildRetargetedToAnotherOwner_IsNotResumedByTheFirst",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_ParkedChildRetargetedToAnotherOwner_IsNotResumedByTheFirst::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto ChildName = TEXT("ReplicaRetarget_Child");
    const auto OwnerAName = TEXT("ReplicaRetarget_OwnerA");
    const auto OwnerBName = TEXT("ReplicaRetarget_OwnerB");

    const auto State = MakeShared<FState>();

    Add_Start();

    const auto Act = FCk_NetAutoTest_ServerAction::CreateLambda([this, State, ChildName, OwnerAName, OwnerBName](UWorld* InClient) -> void
    {
        State->Client = InClient;

        auto* Outer = Request_SpawnOuter(this, InClient);
        if (Outer == nullptr)
        { return; }

        auto* OwnerA = Request_CreateDriver(this, Outer, OwnerAName);
        auto* OwnerB = Request_CreateDriver(this, Outer, OwnerBName);
        auto* Child = Request_CreateDriver(this, Outer, ChildName);
        if (OwnerA == nullptr || OwnerB == nullptr || Child == nullptr)
        { return; }

        State->OwnerA.Reset(OwnerA);
        State->OwnerB.Reset(OwnerB);
        State->Child.Reset(Child);

        Request_PublishGeneric(this, OwnerA, OwnerA);
        Request_PublishGeneric(this, OwnerB, OwnerB);
        Request_PublishGeneric(this, Child, OwnerA);

        State->EnsuresAtStart = Get_LifetimeOwnerEnsureCount();

        Request_Notify(this, Child, Notify_Generic);

        auto* Data = Get_Data<FCk_EntityReplicationDriver_ReplicationData>(this, Child, TEXT("_ReplicationData"));
        if (Data == nullptr)
        { return; }

        Data->Set_OwningEntityDriver(OwnerB);
        Request_Notify(this, Child, Notify_Generic);

        Request_Notify(this, OwnerA, Notify_Generic);

        State->ChildCommittedAfterFirstOwnerCommits = Child->Get_HasPublishedReplicationData();
        State->WaitLinesAfterFirstOwnerCommits = Get_LinesNaming(Get_WaitWatch().Get_Lines(), ChildName);
        State->EnsuresAfterChildNotify = Get_LifetimeOwnerEnsureCount();

        Request_Notify(this, OwnerB, Notify_Generic);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, Act));

    const auto Followed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        return Get_IsCommitted(State->OwnerB) && Get_IsCommitted(State->Child) && ck::IsValid(Get_Entity(State->OwnerB))
            && Get_Owner(Get_Entity(State->Child)) == Get_Entity(State->OwnerB);
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, Followed, ConvergeTimeoutSeconds,
        TEXT("client: the child constructs under owner B once B commits")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State, OwnerAName, OwnerBName]() -> bool
    {
        const auto& Lines = State->WaitLinesAfterFirstOwnerCommits;
        const auto NamingA = Get_LinesNaming(Lines, OwnerAName).Num();
        const auto NamingB = Get_LinesNaming(Lines, OwnerBName).Num();

        auto Passed = Check(this, Lines.Num() == 2 && NamingA == 1 && NamingB == 1,
            ck::Format_UE(TEXT("client: after owner A commits the child should have logged exactly two wait lines, one for A and "
                "one for B; seen {} ({} naming A, {} naming B): [{}]"), Lines.Num(), NamingA, NamingB, FString::Join(Lines, TEXT(" | "))));

        Passed = Check(this, NOT State->ChildCommittedAfterFirstOwnerCommits,
            TEXT("client: after owner A commits, the child retargeted to uncommitted owner B should still wait; it committed")) && Passed;

        Passed = Check(this, State->EnsuresAfterChildNotify == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire before owner B commits; {}"),
                Describe_Ensures(*State, State->EnsuresAfterChildNotify))) && Passed;

        const auto ChildEntity = Get_Entity(State->Child);
        const auto ChildOwnerNow = Get_Owner(ChildEntity);

        Passed = Check(this, Get_IsCommitted(State->Child) && ck::IsValid(ChildOwnerNow) && ChildOwnerNow == Get_Entity(State->OwnerB),
            ck::Format_UE(TEXT("client: once B commits the child should be committed under owner B; child {}, lifetime owner {}"),
                Describe_Driver(State->Child), Describe_Entity(*State, ChildOwnerNow))) && Passed;

        Passed = Check(this, ck::IsValid(ChildEntity) && UCk_Utils_ContextOwner_UE::Has(ChildEntity),
            ck::Format_UE(TEXT("client: the child should have a ContextOwner; Has = {}"),
                ck::IsValid(ChildEntity) && UCk_Utils_ContextOwner_UE::Has(ChildEntity))) && Passed;

        const auto Ensures = Get_LifetimeOwnerEnsureCount();
        Passed = Check(this, Ensures == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire at any point of the row; {}"),
                Describe_Ensures(*State, Ensures))) && Passed;

        return Passed;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("a parked child retargeted to another owner is resumed only by the owner it waits on")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityReplicationDriverNet_ParkedChildWhoseOwnerBecomesUnresolved_IsNotReportedAsWaitingOnIt,
    "Ck.EntityReplicationDriver.Net.ParkedChildWhoseOwnerBecomesUnresolved_IsNotReportedAsWaitingOnIt",
    ck_repdriver_owner_commit_order::TestFlags)

bool FCkEntityReplicationDriverNet_ParkedChildWhoseOwnerBecomesUnresolved_IsNotReportedAsWaitingOnIt::RunTest(const FString& Parameters)
{
    using namespace ck_repdriver_owner_commit_order;

    const auto ChildName = TEXT("ReplicaUnresolved_Child");

    const auto State = MakeShared<FState>();

    Add_Start();

    const auto Act = FCk_NetAutoTest_ServerAction::CreateLambda([this, State, ChildName](UWorld* InClient) -> void
    {
        State->Client = InClient;

        auto* Outer = Request_SpawnOuter(this, InClient);
        if (Outer == nullptr)
        { return; }

        auto* Owner = Request_CreateDriver(this, Outer, TEXT("ReplicaUnresolved_OwnerA"));
        auto* Child = Request_CreateDriver(this, Outer, ChildName);
        if (Owner == nullptr || Child == nullptr)
        { return; }

        State->OwnerA.Reset(Owner);
        State->Child.Reset(Child);

        Request_PublishGeneric(this, Child, Owner);

        State->EnsuresAtStart = Get_LifetimeOwnerEnsureCount();

        Request_Notify(this, Child, Notify_Generic);

        auto* Data = Get_Data<FCk_EntityReplicationDriver_ReplicationData>(this, Child, TEXT("_ReplicationData"));
        if (Data == nullptr)
        { return; }

        Data->Set_OwningEntityDriver(static_cast<FDriver*>(nullptr));
        Request_Notify(this, Child, Notify_Generic);

        const auto ChildEntity = Child->Get_AssociatedEntity();

        State->ChildCommittedAfterOwnNotify = Child->Get_HasPublishedReplicationData();
        State->ChildOwnerAfterOwnNotify = Get_Owner(ChildEntity);
        State->ChildAwaitsOwnerCommitAfterUnresolve = ck::IsValid(ChildEntity)
            && ChildEntity.Has<ck::FFragment_EntityReplicationDriver_AwaitingOwnerCommit>();
        State->EnsuresAfterChildNotify = Get_LifetimeOwnerEnsureCount();
        State->WorldSecondsAtChildNotify = InClient->GetTimeSeconds();
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0, Act));

    const auto WorldTimePassed = FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
    {
        const auto* Client = State->Client.Get();
        return Client == nullptr || State->WorldSecondsAtChildNotify < 0.0
            || Client->GetTimeSeconds() - State->WorldSecondsAtChildNotify >= NeverCommitsWorldSeconds;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this, WorldTimePassed, NeverCommitsWallTimeoutSeconds,
        TEXT("client: 15 s of world time passed since the child's owner became unresolved")));

    const auto Verdict = FCk_NetAutoTest_Assertion::CreateLambda([this, State, ChildName]() -> bool
    {
        const auto* Client = State->Client.Get();
        const auto Waited = Client != nullptr && State->WorldSecondsAtChildNotify >= 0.0
            ? Client->GetTimeSeconds() - State->WorldSecondsAtChildNotify
            : -1.0;
        const auto Reports = Get_LinesNaming(Get_ReportWatch().Get_Lines(), ChildName);
        const auto ChildEntity = Get_Entity(State->Child);
        const auto AwaitsNow = ck::IsValid(ChildEntity) && ChildEntity.Has<ck::FFragment_EntityReplicationDriver_AwaitingOwnerCommit>();

        auto Passed = Check_ChildWaitedForOwner(this, *State);

        Passed = Check(this, Reports.IsEmpty(),
            ck::Format_UE(TEXT("client: a child whose owner became unresolved should not be reported as waiting on its old "
                "owner; {} Warning(s) containing [{}] within {} s of world time: [{}]"),
                Reports.Num(), FString{StillWaitingReport}, Waited, FString::Join(Reports, TEXT(" | ")))) && Passed;

        Passed = Check(this, NOT State->ChildAwaitsOwnerCommitAfterUnresolve && NOT AwaitsNow,
            ck::Format_UE(TEXT("client: the child's entity should drop its owner-commit wait once its owner is unresolved; "
                "has it after the notify = {}, after {} s = {}"), State->ChildAwaitsOwnerCommitAfterUnresolve, Waited, AwaitsNow)) && Passed;

        Passed = Check(this, NOT Get_IsCommitted(State->Child),
            ck::Format_UE(TEXT("client: with no resolved owner the child should still be waiting; child {}"),
                Describe_Driver(State->Child))) && Passed;

        const auto Ensures = Get_LifetimeOwnerEnsureCount();
        Passed = Check(this, Ensures == State->EnsuresAtStart,
            ck::Format_UE(TEXT("client: no LifetimeOwner ensure may fire while the child waits; {}"),
                Describe_Ensures(*State, Ensures))) && Passed;

        return Passed;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this, Verdict,
        TEXT("a parked child whose owner becomes unresolved is not reported as waiting on it")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
