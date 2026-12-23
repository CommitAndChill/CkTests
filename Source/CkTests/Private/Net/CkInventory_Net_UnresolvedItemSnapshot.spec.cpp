// An inventory snapshot that names an item the client cannot resolve yet must converge once the item arrives, and must
// not hold back the owner's other inventories meanwhile. U's driver lives on a cullable actor, X is an ordinary item.
// Every drop of the unresolved snapshot must also leave its own log line: a packaged build prints the ensure once.
//
// Surface in Session Frontend: Ck.Inventory.Net.UnresolvedItem.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeLock.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "UObject/UObjectHash.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/EntityBridge/CkEntityBridge_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Fragment.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Utils.h"
#include "CkEcs/Net/ReplicatedFragmentContainer/CkReplicatedFragmentContainer.h"

#include "CkInventory/Inventory/CkInventory_Utils.h"
#include "CkInventory/Inventory/DataOnly/CkInventory_DataOnly_Fragment_Data.h"
#include "CkInventory/Item/CkItem_Definition.h"
#include "CkInventory/Item/CkItem_Utils.h"

#include "CkTests/CkTests_Fragment_Data.h"
#include "CkTests/Net/CkAutoTest_CullableItemHost.h"
#include "CkTests/Net/CkAutoTest_NetSubject_SharedOwnerInventories.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_inventory_net_unresolved_item
{
    using FSubject = ACk_AutoTest_NetSubject_SharedOwnerInventories_UE;
    using FItemHost = ACk_AutoTest_CullableItemHost_UE;

    inline constexpr auto TestFlags =
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

    inline constexpr auto UnresolvedItemDefinition = TEXT("/Script/AngelscriptAssets.ItemDef_InvGym_Shield");
    inline constexpr auto ResolvableItemDefinition = TEXT("/Script/AngelscriptAssets.ItemDef_InvGym_Key");

    inline constexpr auto NeverAppliedEnsureText = TEXT("was never applied");
    inline constexpr auto DropLineTag = TEXT("[RepFragmentDrop]");

    inline constexpr auto BuildSeconds = 10.0;
    inline constexpr auto ConvergeSeconds = 10.0;
    inline constexpr auto DropHoldSeconds = 7.0;
    inline constexpr auto DropSeconds = 20.0;
    inline constexpr auto SiblingSeconds = 9.0;
    inline constexpr auto HostHoldFrames = 180;

    // ----------------------------------------------------------------------------------------------------------------

    class FNeverAppliedEnsureWatch final : public FOutputDevice
    {
    public:
        ~FNeverAppliedEnsureWatch() override
        {
            Request_Stop();
        }

        auto Request_Start() -> void
        {
            if (_IsRegistered)
            { return; }

            GLog->AddOutputDevice(this);
            _IsRegistered = true;
        }

        auto Request_Stop() -> void
        {
            if (NOT _IsRegistered)
            { return; }

            GLog->RemoveOutputDevice(this);
            _IsRegistered = false;
        }

        auto Get_NumEnsures() const -> int32
        {
            GLog->FlushThreadedLogs();
            const auto Lock = FScopeLock{&_Mutex};
            return _Ensures.Num();
        }

        auto Get_Ensures() const -> FString
        {
            GLog->FlushThreadedLogs();
            const auto Lock = FScopeLock{&_Mutex};
            return FString::Join(_Ensures, TEXT(" | "));
        }

        auto Get_DropLines() const -> TArray<FString>
        {
            GLog->FlushThreadedLogs();
            const auto Lock = FScopeLock{&_Mutex};
            return _DropLines;
        }

        auto CanBeUsedOnAnyThread() const -> bool override
        {
            return true;
        }

        auto CanBeUsedOnMultipleThreads() const -> bool override
        {
            return true;
        }

    protected:
        // The editor's message-log mirror repeats an ensure under CkEnsures; the CkEnsure entry is the one per occurrence.
        auto Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) -> void override
        {
            if (InText != nullptr && InCategory == FName{TEXT("CkEnsure")} && FCString::Strstr(InText, NeverAppliedEnsureText) != nullptr)
            {
                const auto Lock = FScopeLock{&_Mutex};
                _Ensures.Emplace(InText);
            }

            if (InText != nullptr && (InVerbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Display
                && FCString::Strstr(InText, DropLineTag) != nullptr)
            {
                const auto Lock = FScopeLock{&_Mutex};
                _DropLines.Emplace(InText);
            }
        }

    private:
        bool _IsRegistered = false;
        mutable FCriticalSection _Mutex;
        TArray<FString> _Ensures;
        TArray<FString> _DropLines;
    };

    // ----------------------------------------------------------------------------------------------------------------

    // Times are FPlatformTime::Seconds; below zero means it has not happened.
    struct FState
    {
        FNeverAppliedEnsureWatch Watch;

        FCk_Handle_Item ServerU;

        double UAdded = -1.0;
        double XAdded = -1.0;
        double MovedNear = -1.0;

        double ClientResolvedU = -1.0;
        double ClientAGotU = -1.0;
        double ClientBGotX = -1.0;
    };

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Get_Subject(
            UWorld* InWorld)
        -> FSubject*
    {
        return Cast<FSubject>(ACk_AutoTest_NetSubject::Find(InWorld));
    }

    auto
        Get_Definition(
            const TCHAR* InPath)
        -> const UCk_InventoryItem_Definition*
    {
        return LoadObject<UCk_InventoryItem_Definition>(nullptr, InPath);
    }

    auto
        Get_InventoryA(
            UWorld* InWorld)
        -> FCk_Handle_Inventory
    {
        const auto* Subject = Get_Subject(InWorld);
        return Subject != nullptr ? FCk_Handle_Inventory{Subject->_DataOnly_A} : FCk_Handle_Inventory{};
    }

    auto
        Get_InventoryB(
            UWorld* InWorld)
        -> FCk_Handle_Inventory
    {
        const auto* Subject = Get_Subject(InWorld);
        return Subject != nullptr ? FCk_Handle_Inventory{Subject->_DataOnly_B} : FCk_Handle_Inventory{};
    }

    auto
        Get_Items(
            const FCk_Handle_Inventory& InInventory)
        -> TArray<FCk_Handle_Item>
    {
        return ck::IsValid(InInventory) ? UCk_Utils_Inventory_UE::Get_Items(InInventory) : TArray<FCk_Handle_Item>{};
    }

    auto
        Get_HoldsExactly(
            const FCk_Handle_Inventory& InInventory,
            const TCHAR* InDefinitionPath)
        -> bool
    {
        const auto Items = Get_Items(InInventory);
        return Items.Num() == 1 && ck::IsValid(Items[0])
            && UCk_Utils_Item_UE::Get_Definition(Items[0]) == Get_Definition(InDefinitionPath);
    }

    auto
        Get_U(
            UWorld* InWorld)
        -> FCk_Handle
    {
        auto* Host = FItemHost::Find(InWorld);
        if (Host == nullptr)
        { return {}; }

        auto Found = FCk_Handle{};
        ForEachObjectWithOuter(Host, [&Found](UObject* InObject)
        {
            if (const auto* Driver = Cast<UCk_Fragment_EntityReplicationDriver_Rep>(InObject); Driver != nullptr)
            { Found = Driver->Get_AssociatedEntity(); }
        }, EGetObjectsFlags::None);

        return Found;
    }

    auto
        Get_IsUResolved(
            UWorld* InWorld)
        -> bool
    {
        const auto U = Get_U(InWorld);
        return ck::IsValid(U) && UCk_Utils_Item_UE::Has(U);
    }

    auto
        Get_AHoldsU(
            UWorld* InWorld)
        -> bool
    {
        const auto A = Get_InventoryA(InWorld);
        return Get_HoldsExactly(A, UnresolvedItemDefinition) && FCk_Handle{Get_Items(A)[0]} == Get_U(InWorld);
    }

    auto
        Get_BHoldsX(
            UWorld* InWorld)
        -> bool
    {
        return Get_HoldsExactly(Get_InventoryB(InWorld), ResolvableItemDefinition);
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Describe_Inventory(
            const FCk_Handle_Inventory& InInventory)
        -> FString
    {
        if (ck::Is_NOT_Valid(InInventory))
        { return TEXT("<no inventory>"); }

        auto Names = TArray<FString>{};
        for (const auto& Item : Get_Items(InInventory))
        { Names.Emplace(ck::IsValid(Item) ? GetNameSafe(UCk_Utils_Item_UE::Get_Definition(Item)) : FString{TEXT("<invalid>")}); }

        return FString::Printf(TEXT("%d [%s]"), Names.Num(), *FString::Join(Names, TEXT(", ")));
    }

    auto
        Describe_World(
            const TCHAR* InName,
            UWorld* InWorld)
        -> FString
    {
        return FString::Printf(TEXT("%s: A holds %s, B holds %s, U's host actor present: %d, U is a valid item entity: %d"),
            InName, *Describe_Inventory(Get_InventoryA(InWorld)), *Describe_Inventory(Get_InventoryB(InWorld)),
            FItemHost::Find(InWorld) != nullptr, Get_IsUResolved(InWorld));
    }

    auto
        Describe_Since(
            double InTime,
            double InOrigin)
        -> FString
    {
        return InTime < 0.0 || InOrigin < 0.0 ? FString{TEXT("never")} : FString::Printf(TEXT("%.2fs"), InTime - InOrigin);
    }

    auto
        Describe(
            const FState& InState)
        -> FString
    {
        return FString::Printf(TEXT("%s | %s | since U was added on the host: now %s, client resolved U %s, client A got U %s | "
            "'%s' ensures: %d"),
            *Describe_World(TEXT("server"), ck::auto_test::net::Get_ServerWorld()),
            *Describe_World(TEXT("client"), ck::auto_test::net::Get_ClientWorld(0)),
            *Describe_Since(FPlatformTime::Seconds(), InState.UAdded),
            *Describe_Since(InState.ClientResolvedU, InState.UAdded),
            *Describe_Since(InState.ClientAGotU, InState.UAdded),
            NeverAppliedEnsureText, InState.Watch.Get_NumEnsures());
    }

    auto
        Describe_X(
            const FState& InState)
        -> FString
    {
        if (InState.ClientBGotX < 0.0)
        { return TEXT("client B never got X"); }

        const auto AfterAdd = InState.ClientBGotX - InState.XAdded;

        if (InState.ClientResolvedU < 0.0)
        { return FString::Printf(TEXT("client B got X %.2fs after the host added it, U never resolved on the client"), AfterAdd); }

        const auto AfterU = InState.ClientBGotX - InState.ClientResolvedU;
        return FString::Printf(TEXT("client B got X %.2fs after the host added it, %.2fs %s U resolved on the client"),
            AfterAdd, FMath::Abs(AfterU), AfterU < 0.0 ? TEXT("before") : TEXT("after"));
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Request_Sample(
            FState& InState)
        -> void
    {
        auto* Client = ck::auto_test::net::Get_ClientWorld(0);
        const auto Now = FPlatformTime::Seconds();

        if (InState.ClientResolvedU < 0.0 && Get_IsUResolved(Client))
        { InState.ClientResolvedU = Now; }

        if (InState.ClientAGotU < 0.0 && Get_AHoldsU(Client))
        { InState.ClientAGotU = Now; }

        if (InState.ClientBGotX < 0.0 && Get_BHoldsX(Client))
        { InState.ClientBGotX = Now; }
    }

    // Same build order as UCk_Utils_Item_UE::Create, with the host pinned here instead of by the project's provider.
    auto
        Request_MintU(
            FAutomationTestBase* InTest,
            UWorld* InServer)
        -> FCk_Handle_Item
    {
        auto Owner = UCk_Utils_EntityBridge_UE::TryGet_Entity(Get_Subject(InServer));
        const auto* Definition = Get_Definition(UnresolvedItemDefinition);

        if (ck::Is_NOT_Valid(Owner) || Definition == nullptr)
        {
            InTest->AddError(FString::Printf(TEXT("server: cannot mint U (owner entity valid: %d, definition: %s)"),
                ck::IsValid(Owner), *GetNameSafe(Definition)));
            return {};
        }

        auto Entity = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Owner);
        UCk_Utils_Net_UE::Copy(Owner, Entity);
        UCk_Utils_Net_UE::Request_PinReplicationHost(Entity, FItemHost::Find(InServer));
        UCk_Utils_Item_UE::Add(Entity, Definition);

        auto Spec = FCk_EntityReplicationDriver_Spec{Definition->GetClass()};
        Spec.Set_ConstructionScriptArchetype(Definition);
        UCk_Utils_EntityReplicationDriver_UE::Request_TryReplicateExisting(Entity, Owner, {Spec});

        return UCk_Utils_Item_UE::Cast(Entity);
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Add_StartWithUInA(
            FAutomationTestBase* InTest,
            const TSharedRef<FState>& InState,
            bool InHostInRange)
        -> void
    {
        // CkActorRelay x Iris ambient noise under multi-client PIE; the verdicts are the assertions. Restored in Add_End.
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([InTest, InState, InHostInRange](UWorld* InServer) -> void
            {
                InState->Watch.Request_Start();

                auto SpawnInfo = FActorSpawnParameters{};
                SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

                auto* Host = InServer->SpawnActor<FItemHost>(
                    FItemHost::StaticClass(), FTransform{FItemHost::Get_Location(InHostInRange)}, SpawnInfo);

                if (Host == nullptr)
                { InTest->AddError(TEXT("server: SpawnActor of the item host returned null")); return; }

                Host->Request_SetInRange(InHostInRange);

                if (InServer->SpawnActor<FSubject>(FSubject::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
                { InTest->AddError(TEXT("server: SpawnActor of the owner subject returned null")); }
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest,
            FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
            {
                for (auto* World : {ck::auto_test::net::Get_ServerWorld(), ck::auto_test::net::Get_ClientWorld(0)})
                {
                    if (ck::Is_NOT_Valid(Get_InventoryA(World)) || ck::Is_NOT_Valid(Get_InventoryB(World)))
                    { return false; }
                }
                return true;
            }),
            BuildSeconds, TEXT("server and client: the owner composes inventories A and B")));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([InTest, InState](UWorld* InServer) -> void
            {
                InState->ServerU = Request_MintU(InTest, InServer);

                auto A = Get_InventoryA(InServer);
                UCk_Utils_Inventory_UE::Request_AddItem(A, FCk_Request_Inventory_AddItem{InState->ServerU}, {}, {});
                InState->UAdded = FPlatformTime::Seconds();
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest,
            FCk_NetAutoTest_Condition::CreateLambda([InState]() -> bool
            {
                Request_Sample(*InState);
                return Get_AHoldsU(ck::auto_test::net::Get_ServerWorld());
            }),
            BuildSeconds, TEXT("server control: A holds exactly U")));
    }

    auto
        Add_MoveNear(
            const TSharedRef<FState>& InState)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([InState](UWorld* InServer) -> void
            {
                if (auto* Host = FItemHost::Find(InServer); Host != nullptr)
                { Host->Request_SetInRange(true); }

                InState->MovedNear = FPlatformTime::Seconds();
            })));
    }

    auto
        Add_End(
            FAutomationTestBase* InTest,
            const TSharedRef<FState>& InState)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([InState]() -> bool
            {
                InState->Watch.Request_Stop();
                FAutomationTestBase::bSuppressLogErrors = false;
                FAutomationTestBase::bSuppressLogWarnings = false;
                return true;
            }),
            TEXT("restore log suppression statics")));
    }

    auto
        Report(
            FAutomationTestBase* InTest,
            bool InPassed,
            const FString& InMessage)
        -> void
    {
        if (InPassed)
        { InTest->AddInfo(InMessage); }
        else
        { InTest->AddError(InMessage); }
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_UnresolvedItem_Control_InRangeItemApplies,
    "Ck.Inventory.Net.UnresolvedItem.Control_InRangeItemApplies",
    ck_inventory_net_unresolved_item::TestFlags)

bool FCkInventoryNet_UnresolvedItem_Control_InRangeItemApplies::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_unresolved_item;

    const auto State = MakeShared<FState>();
    constexpr auto InRange = true;
    Add_StartWithUInA(this, State, InRange);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return State->ClientAGotU >= 0.0;
        }),
        ConvergeSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            Report(this, Get_AHoldsU(ck::auto_test::net::Get_ClientWorld(0)),
                FString::Printf(TEXT("client A should hold exactly U: %s"), *Describe(*State)));
            return true;
        }),
        TEXT("client: A holds exactly U")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_UnresolvedItem_LateItem_AppliesAfterArrival,
    "Ck.Inventory.Net.UnresolvedItem.LateItem_AppliesAfterArrival",
    ck_inventory_net_unresolved_item::TestFlags)

// U arrives after the dispatcher dropped the snapshot, and nothing else on the owner changes.
bool FCkInventoryNet_UnresolvedItem_LateItem_AppliesAfterArrival::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_unresolved_item;

    const auto State = MakeShared<FState>();
    constexpr auto InRange = false;
    Add_StartWithUInA(this, State, InRange);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return FPlatformTime::Seconds() - State->UAdded >= DropHoldSeconds;
        }),
        DropHoldSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            const auto IsUnresolved = Get_Items(Get_InventoryA(Client)).IsEmpty() && NOT Get_IsUResolved(Client);
            Report(this, IsUnresolved, FString::Printf(TEXT("%s: %s"),
                IsUnresolved ? TEXT("end of the hold") : TEXT("harness: U was never unresolved"), *Describe(*State)));
            return true;
        }),
        TEXT("client: A is empty at the end of the hold")));

    Add_MoveNear(State);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return State->ClientAGotU >= 0.0;
        }),
        ConvergeSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            Report(this, Get_AHoldsU(ck::auto_test::net::Get_ClientWorld(0)), FString::Printf(
                TEXT("client A should hold exactly U within %.0fs of U's host coming into range (client A got U %s after the move, "
                    "client resolved U %s after the move): %s"),
                ConvergeSeconds, *Describe_Since(State->ClientAGotU, State->MovedNear),
                *Describe_Since(State->ClientResolvedU, State->MovedNear), *Describe(*State)));
            return true;
        }),
        TEXT("client: A holds exactly U after it arrived")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_UnresolvedItem_SiblingInventoryNotHeldBack,
    "Ck.Inventory.Net.UnresolvedItem.SiblingInventoryNotHeldBack",
    ck_inventory_net_unresolved_item::TestFlags)

bool FCkInventoryNet_UnresolvedItem_SiblingInventoryNotHeldBack::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_unresolved_item;

    const auto State = MakeShared<FState>();
    constexpr auto InRange = false;
    Add_StartWithUInA(this, State, InRange);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([State](UWorld* InServer) -> void
        {
            auto B = Get_InventoryB(InServer);
            auto Request = FCk_Request_Inventory_AddItemByDefinition{Get_Definition(ResolvableItemDefinition), 1};
            Request.Set_Policy(ECk_Inventory_AddPolicy::ForceNewItem);
            UCk_Utils_Inventory_UE::Request_AddItemByDefinition(B, Request, {}, {});
            State->XAdded = FPlatformTime::Seconds();
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            auto* Server = ck::auto_test::net::Get_ServerWorld();
            return Get_AHoldsU(Server) && Get_BHoldsX(Server);
        }),
        BuildSeconds, TEXT("server control: A holds exactly U and B holds exactly X")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return FPlatformTime::Seconds() - State->XAdded >= SiblingSeconds;
        }),
        SiblingSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            const auto IsUnresolved = State->ClientResolvedU < 0.0;
            Report(this, IsUnresolved, FString::Printf(TEXT("%s: %s"),
                IsUnresolved ? TEXT("end of the hold") : TEXT("harness: U was never unresolved"), *Describe(*State)));
            return true;
        }),
        TEXT("client: U is unresolved for the whole hold")));

    Add_MoveNear(State);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return State->ClientAGotU >= 0.0 && State->ClientBGotX >= 0.0;
        }),
        ConvergeSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);

            const auto ArrivedWhileUnresolved = State->ClientBGotX >= 0.0 && State->ClientBGotX - State->XAdded <= SiblingSeconds
                && State->ClientBGotX < State->MovedNear;

            Report(this, ArrivedWhileUnresolved, FString::Printf(
                TEXT("client B should hold X within %.0fs of the host add while U is out of range: %s"),
                SiblingSeconds, *Describe_X(*State)));

            const auto Ensures = State->Watch.Get_Ensures();
            Report(this, Ensures.Contains(TAG_Inventory_AutoTest_Net_SharedOwner_DataOnly_A.GetTag().ToString())
                    && Ensures.Contains(TEXT("item reference unresolved")), FString::Printf(
                TEXT("the '%s' ensure should name inventory A and its unresolved item: %s"), NeverAppliedEnsureText, *Ensures));

            Report(this, Get_AHoldsU(Client) && Get_BHoldsX(Client), FString::Printf(
                TEXT("the final client state should be A={U}, B={X} (%.2fs after U's host came into range; %s): %s"),
                FPlatformTime::Seconds() - State->MovedNear, *Describe_X(*State), *Describe(*State)));
            return true;
        }),
        TEXT("client: B holds X while U is unresolved, and both inventories converge")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_UnresolvedItem_HostNeverRearmsItsOwnEntry,
    "Ck.Inventory.Net.UnresolvedItem.HostNeverRearmsItsOwnEntry",
    ck_inventory_net_unresolved_item::TestFlags)

// No dispatcher drains a pending entry on a host, so one left there holds back OnReplicationComplete forever.
bool FCkInventoryNet_UnresolvedItem_HostNeverRearmsItsOwnEntry::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_unresolved_item;

    const auto State = MakeShared<FState>();
    constexpr auto InRange = true;
    Add_StartWithUInA(this, State, InRange);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([State](UWorld* InServer) -> void
        {
            auto B = Get_InventoryB(InServer);
            auto Request = FCk_Request_Inventory_AddItemByDefinition{Get_Definition(ResolvableItemDefinition), 1};
            Request.Set_Policy(ECk_Inventory_AddPolicy::ForceNewItem);
            UCk_Utils_Inventory_UE::Request_AddItemByDefinition(B, Request, {}, {});
            State->XAdded = FPlatformTime::Seconds();
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForCondition(
        FCk_NetAutoTest_Assertion::CreateLambda([State]() -> bool
        {
            Request_Sample(*State);
            return State->ClientAGotU >= 0.0 && State->ClientBGotX >= 0.0;
        }),
        ConvergeSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(HostHoldFrames));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            auto* Client = ck::auto_test::net::Get_ClientWorld(0);
            Report(this, Get_AHoldsU(Client) && Get_BHoldsX(Client),
                FString::Printf(TEXT("control: the client should hold A={U}, B={X}: %s"), *Describe(*State)));

            const auto HostOwner = UCk_Utils_EntityBridge_UE::TryGet_Entity(Get_Subject(ck::auto_test::net::Get_ServerWorld()));
            if (ck::Is_NOT_Valid(HostOwner))
            {
                AddError(TEXT("harness: the host has no owner entity"));
                return true;
            }

            Report(this, NOT HostOwner.Has<ck::FTag_RepFragments_PendingApply>(), FString::Printf(
                TEXT("the host's inventory owner [%s] should not carry FTag_RepFragments_PendingApply"), *HostOwner.ToString()));

            const auto Undrained =
                UCk_Utils_EntityReplicationDriver_UE::TryGet_FirstUndrainedReplicatedFragmentsEntity_IncludingDependents(HostOwner);
            Report(this, ck::Is_NOT_Valid(Undrained), FString::Printf(
                TEXT("the host's inventory owner [%s] should have no undrained replicated fragments (first undrained: [%s])"),
                *HostOwner.ToString(), *Undrained.ToString()));
            return true;
        }),
        TEXT("host: no replicated fragment entry is pending on the inventory owner")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_UnresolvedItem_EveryDropLogsItsOwnLine,
    "Ck.Inventory.Net.UnresolvedItem.EveryDropLogsItsOwnLine",
    ck_inventory_net_unresolved_item::TestFlags)

bool FCkInventoryNet_UnresolvedItem_EveryDropLogsItsOwnLine::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_unresolved_item;

    const auto State = MakeShared<FState>();
    constexpr auto InRange = false;
    Add_StartWithUInA(this, State, InRange);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool { return State->Watch.Get_NumEnsures() >= 1; }),
        DropSeconds, TEXT("client: the owner's snapshot is dropped a first time")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnClient(0,
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InClient) -> void
        {
            auto Owner = UCk_Utils_EntityBridge_UE::TryGet_Entity(Get_Subject(InClient));
            if (ck::Is_NOT_Valid(Owner)
                || NOT UCk_Utils_Net_UE::TryReapplyContainerFragment<FCk_RepData_Inventory_DataOnly_NamedItems>(Owner))
            { AddError(TEXT("client: the dropped snapshot could not be made pending again")); }
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool { return State->Watch.Get_NumEnsures() >= 2; }),
        DropSeconds, TEXT("client: the owner's snapshot is dropped a second time")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            const auto Fragment = FString::Printf(TEXT("fragment=[%s]"),
                *FCk_RepData_Inventory_DataOnly_NamedItems::StaticStruct()->GetName());
            const auto Script = FString::Printf(TEXT("script=[%s]"),
                *UCk_AutoTest_NetSubject_SharedOwnerInventoriesEntityScript_UE::StaticClass()->GetName());
            const auto Inventory = TAG_Inventory_AutoTest_Net_SharedOwner_DataOnly_A.GetTag().ToString();

            const auto Lines = State->Watch.Get_DropLines().FilterByPredicate(
                [&](const FString& InLine) { return InLine.Contains(Fragment); });
            const auto Seen = FString::Join(Lines, TEXT(" | "));

            Report(this, Lines.Num() == 2, FString::Printf(
                TEXT("two drops (%d ensures) should each log one Display line with %s and %s; seen %d: %s"),
                State->Watch.Get_NumEnsures(), DropLineTag, *Fragment, Lines.Num(), *Seen));

            for (auto Index = 0; Index < Lines.Num(); ++Index)
            {
                Report(this, Lines[Index].Contains(FString::Printf(TEXT("count=[%d]"), Index + 1)),
                    FString::Printf(TEXT("drop line %d should carry count=[%d]: %s"), Index + 1, Index + 1, *Lines[Index]));

                Report(this, Lines[Index].Contains(TEXT("reason=[waiting on")) && Lines[Index].Contains(Inventory)
                        && Lines[Index].Contains(TEXT("item reference unresolved")), FString::Printf(
                    TEXT("drop line %d should name inventory [%s] and its unresolved item: %s"), Index + 1, *Inventory, *Lines[Index]));

                Report(this, Lines[Index].Contains(Script),
                    FString::Printf(TEXT("drop line %d should carry %s: %s"), Index + 1, *Script, *Lines[Index]));
            }
            return true;
        }),
        TEXT("client: every drop logs its own line")));

    Add_End(this, State);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
