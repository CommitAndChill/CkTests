// An item with no replication driver can never resolve on a client, so a replicated inventory that lists it costs the
// owner its whole inventory snapshot there. The host must say so once per item, however often the inventory is dirtied,
// and must leave a log line per item: a packaged build prints the ensure once.
//
// Surface in Session Frontend: Ck.Inventory.Net.DriverlessItem_*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "UObject/StrongObjectPtr.h"

#include "CkCore/Format/CkFormat.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"
#include "CkEcs/Net/EntityReplicationDriver/CkEntityReplicationDriver_Utils.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkInventory/Inventory/CkInventory_Fragment.h"
#include "CkInventory/Inventory/CkInventory_Utils.h"
#include "CkInventory/Inventory/DataOnly/CkInventory_DataOnly_Utils.h"
#include "CkInventory/Item/CkItem_Definition.h"
#include "CkInventory/Item/CkItem_Utils.h"

#include "CkTests/CkTests_Fragment_Data.h"
#include "CkTests/Net/CkAutoTest_NetSubject_Inventory.h"
#include "CkTests/Net/CkAutoTest_NetSubject_InventoryEntityScript.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

#include <atomic>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_inventory_net_driverless_item
{
    inline constexpr auto ConvergeSeconds = 15.0;
    inline constexpr auto EnsureText = TEXT("that has no ReplicationDriver; clients can never resolve it");
    inline constexpr auto LineTag = TEXT("[DriverlessItem]");

    inline constexpr auto FirstLoggedDefinition = TEXT("Ck_DriverlessItemLogTestDef_First");
    inline constexpr auto SecondLoggedDefinition = TEXT("Ck_DriverlessItemLogTestDef_Second");

    class FEnsureWatch final : public FOutputDevice
    {
    public:
        FEnsureWatch()
        {
            GLog->AddOutputDevice(this);
        }

        ~FEnsureWatch() override
        {
            GLog->RemoveOutputDevice(this);
        }

        auto Get_NumEnsures() const -> int32
        {
            return _NumEnsures.load();
        }

        auto Get_Lines() const -> TArray<FString>
        {
            GLog->FlushThreadedLogs();
            const auto Lock = FScopeLock{&_Mutex};
            return _Lines;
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
            if (InText != nullptr && InCategory == FName{TEXT("CkEnsure")} && FCString::Strstr(InText, EnsureText) != nullptr)
            { ++_NumEnsures; }

            if (InText != nullptr && (InVerbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Display
                && FCString::Strstr(InText, LineTag) != nullptr)
            {
                const auto Lock = FScopeLock{&_Mutex};
                _Lines.Emplace(InText);
            }
        }

    private:
        std::atomic<int32> _NumEnsures{0};
        mutable FCriticalSection _Mutex;
        TArray<FString> _Lines;
    };

    struct FState
    {
        TStrongObjectPtr<UCk_InventoryItem_Definition> Definition;
        TUniquePtr<FEnsureWatch> Watch;
        FCk_Handle_Inventory Source;
        FCk_Handle_Item Item;
        TArray<TStrongObjectPtr<UCk_InventoryItem_Definition>> LoggedDefinitions;
    };

    auto
        Get_Target()
        -> FCk_Handle_Inventory_DataOnly
    {
        auto* Server = ck::auto_test::net::Get_ServerWorld();
        if (Server == nullptr)
        { return {}; }

        for (auto It = TActorIterator<ACk_AutoTest_NetSubject_Inventory_UE>(Server); It; ++It)
        { return It->_TestInventory; }

        return {};
    }

    auto
        Get_IsReplicatePassDone(
            const FCk_Handle_Inventory& InInventory)
        -> bool
    {
        return ck::IsValid(InInventory) && NOT InInventory.Has<ck::FTag_Inventory_MayRequireReplication>();
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Request_CreateHostOnlyOwner(
            UWorld& InServer)
        -> FCk_Handle
    {
        auto Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(
            UCk_Utils_EcsWorld_Subsystem_UE::TryGet_TransientEntityForWorld(InServer));
        UCk_Utils_Net_UE::Add(Owner, FCk_Net_ConnectionSettings{
            ECk_Replication::DoesNotReplicate, ECk_Net_NetModeType::ClientAndHost, ECk_Net_EntityNetRole::Authority});
        return Owner;
    }

    // Composed on a plain entity: Create would ask the host project's replication host provider
    auto
        Request_MintDriverlessItem(
            const FCk_Handle& InOwner,
            const UCk_InventoryItem_Definition* InDefinition)
        -> FCk_Handle_Item
    {
        auto ItemEntity = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(InOwner);
        return UCk_Utils_Item_UE::Add(ItemEntity, InDefinition);
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Add_StartWithSubject(
            FAutomationTestBase* InTest)
        -> void
    {
        // The ensure under test, the client's dropped snapshot and multi-client PIE noise; the verdicts are the assertions.
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([InTest](UWorld* InServer) -> void
            {
                auto SpawnInfo = FActorSpawnParameters{};
                SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

                if (InServer->SpawnActor<ACk_AutoTest_NetSubject_Inventory_UE>(
                        ACk_AutoTest_NetSubject_Inventory_UE::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
                { InTest->AddError(TEXT("server: SpawnActor of the inventory subject returned null")); }
            })));

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(InTest,
            FCk_NetAutoTest_Condition::CreateLambda([]() -> bool { return Get_IsReplicatePassDone(Get_Target()); }),
            ConvergeSeconds, TEXT("server: the subject's replicated inventory is up and has replicated once")));
    }

    auto
        Add_End(
            FAutomationTestBase* InTest)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
            {
                FAutomationTestBase::bSuppressLogErrors = false;
                FAutomationTestBase::bSuppressLogWarnings = false;
                return true;
            }),
            TEXT("restore log suppression statics")));
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce,
    "Ck.Inventory.Net.DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkInventoryNet_DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_driverless_item;

    const auto State = MakeShared<FState>();

    Add_StartWithSubject(this);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InServer) -> void
        {
            auto Owner = Request_CreateHostOnlyOwner(*InServer);

            State->Source = UCk_Utils_Inventory_DataOnly_UE::Add(Owner,
                UCk_Utils_Inventory_DataOnly_UE::Make_Params_Bounded(TAG_Inventory_AutoTest_Net.GetTag(), 5, {}, {}),
                ECk_Replication::DoesNotReplicate);

            State->Definition.Reset(UCk_Utils_Item_UE::GetOrCreate_TransientItemDefinition(GetTransientPackage(),
                TEXT("Ck_DriverlessItemTestDef"), FCk_InventoryItem_CoreInfo{}, {}));

            State->Item = Request_MintDriverlessItem(Owner, State->Definition.Get());

            UCk_Utils_Inventory_UE::Request_AddItem(State->Source, FCk_Request_Inventory_AddItem{State->Item}, {}, {});
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
        { return ck::IsValid(State->Source) && UCk_Utils_Inventory_UE::Get_NumItems(State->Source) == 1; }),
        ConvergeSeconds, TEXT("server: the non-replicating owner's inventory holds the item")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld*) -> void
        {
            if (ck::Is_NOT_Valid(State->Item) || ck::Is_NOT_Valid(Get_Target()))
            { AddError(TEXT("server: no item or no replicated inventory to transfer into")); return; }

            TestFalse(TEXT("server: the item has no replication driver before the transfer"),
                UCk_Utils_EntityReplicationDriver_UE::Has(State->Item));

            State->Watch = MakeUnique<FEnsureWatch>();
            UCk_Utils_Inventory_UE::Request_TransferItem_ToDataOnly(State->Source,
                FCk_Request_Inventory_TransferItem_ToDataOnly{State->Item, Get_Target()}, {}, {});
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            const auto Target = Get_Target();
            return Get_IsReplicatePassDone(Target)
                && UCk_Utils_Inventory_UE::Get_NumItems(Target) == 1
                && NOT Target.Has<ck::FTag_Inventory_MayHaveChanged>();
        }),
        ConvergeSeconds, TEXT("server: the replicated inventory holds the item and has replicated it")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld*) -> void
        {
            auto Target = FCk_Handle_Inventory{Get_Target()};
            if (ck::Is_NOT_Valid(Target) || NOT State->Watch.IsValid())
            { AddError(TEXT("server: the transfer did not run")); return; }

            const auto Items = UCk_Utils_Inventory_UE::Get_Items(Target);
            TestTrue(TEXT("server: the same item entity moved into the replicated inventory"),
                Items.Num() == 1 && Items[0] == State->Item);
            TestEqual(TEXT("server: ensures after the first replicate pass"), State->Watch->Get_NumEnsures(), 1);

            UCk_Utils_Inventory_UE::Request_TryReplicateInventory(Target);
            TestTrue(TEXT("server: the inventory is dirty again"), Target.Has<ck::FTag_Inventory_MayRequireReplication>());
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool { return Get_IsReplicatePassDone(Get_Target()); }),
        ConvergeSeconds, TEXT("server: the second replicate pass ran")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            const auto Target = Get_Target();
            TestEqual(TEXT("server: ensures after the second replicate pass"),
                State->Watch.IsValid() ? State->Watch->Get_NumEnsures() : INDEX_NONE, 1);
            TestTrue(TEXT("server: the item is still listed"),
                ck::IsValid(Target) && UCk_Utils_Inventory_UE::Get_NumItems(Target) == 1);
            State->Watch.Reset();
            return true;
        }),
        TEXT("the host ensures once per driverless item")));

    Add_End(this);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_DriverlessItem_EveryItemLogsItsOwnLine,
    "Ck.Inventory.Net.DriverlessItem_EveryItemLogsItsOwnLine",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkInventoryNet_DriverlessItem_EveryItemLogsItsOwnLine::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_driverless_item;

    const auto State = MakeShared<FState>();

    Add_StartWithSubject(this);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InServer) -> void
        {
            auto Target = FCk_Handle_Inventory{Get_Target()};
            if (ck::Is_NOT_Valid(Target))
            { AddError(TEXT("server: no replicated inventory to add into")); return; }

            const auto Owner = Request_CreateHostOnlyOwner(*InServer);
            State->Watch = MakeUnique<FEnsureWatch>();

            for (const auto* Name : {FirstLoggedDefinition, SecondLoggedDefinition})
            {
                const auto& Definition = State->LoggedDefinitions.Emplace_GetRef(UCk_Utils_Item_UE::GetOrCreate_TransientItemDefinition(
                    GetTransientPackage(), Name, FCk_InventoryItem_CoreInfo{}, {}));

                UCk_Utils_Inventory_UE::Request_AddItem(Target,
                    FCk_Request_Inventory_AddItem{Request_MintDriverlessItem(Owner, Definition.Get())}, {}, {});
            }
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([State]() -> bool
        { return State->Watch.IsValid() && State->Watch->Get_NumEnsures() >= 2; }),
        ConvergeSeconds, TEXT("server: both driverless items were reported")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, State]() -> bool
        {
            if (NOT State->Watch.IsValid())
            { return true; }

            const auto Lines = State->Watch->Get_Lines();
            const auto Seen = FString::Join(Lines, TEXT(" | "));

            TestEqual(FString::Printf(TEXT("server: Display lines with %s for two driverless items, seen: %s"), LineTag, *Seen),
                Lines.Num(), 2);

            const auto Inventory = FString::Printf(TEXT("inventory-name=[%s]"), *TAG_Inventory_AutoTest_Net.GetTag().ToString());
            const auto OwnerScript = FString::Printf(TEXT("owner-script=[%s]"),
                *UCk_AutoTest_NetSubject_InventoryEntityScript_UE::StaticClass()->GetName());

            for (const auto* Name : {FirstLoggedDefinition, SecondLoggedDefinition})
            {
                const auto Definition = FString::Printf(TEXT("definition=[%s]"), Name);
                const auto NumNaming = Lines.FilterByPredicate([&](const FString& InLine)
                { return InLine.Contains(Definition) && InLine.Contains(Inventory) && InLine.Contains(OwnerScript); }).Num();

                TestEqual(FString::Printf(TEXT("server: lines with %s, %s and %s, seen: %s"), *Definition, *Inventory, *OwnerScript, *Seen),
                    NumNaming, 1);
            }

            State->Watch.Reset();
            return true;
        }),
        TEXT("the host logs one line per driverless item")));

    Add_End(this);
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
