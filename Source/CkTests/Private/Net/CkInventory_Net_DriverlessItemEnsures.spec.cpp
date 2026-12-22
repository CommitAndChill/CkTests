// An item with no replication driver can never resolve on a client, so a replicated inventory that lists it costs the
// owner its whole inventory snapshot there. The host must say so once per item, however often the inventory is dirtied.
//
// Surface in Session Frontend: Ck.Inventory.Net.DriverlessItem_*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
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
#include "CkTests/Net/CkNetAutomation_Common.h"

#include <atomic>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_inventory_net_driverless_item
{
    inline constexpr auto ConvergeSeconds = 15.0;
    inline constexpr auto EnsureText = TEXT("that has no ReplicationDriver; clients can never resolve it");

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
        auto Serialize(const TCHAR* InText, ELogVerbosity::Type, const FName& InCategory) -> void override
        {
            if (InText != nullptr && InCategory == FName{TEXT("CkEnsure")} && FCString::Strstr(InText, EnsureText) != nullptr)
            { ++_NumEnsures; }
        }

    private:
        std::atomic<int32> _NumEnsures{0};
    };

    struct FState
    {
        TStrongObjectPtr<UCk_InventoryItem_Definition> Definition;
        TUniquePtr<FEnsureWatch> Watch;
        FCk_Handle_Inventory Source;
        FCk_Handle_Item Item;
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
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkInventoryNet_DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce,
    "Ck.Inventory.Net.DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkInventoryNet_DriverlessItem_MovedIntoReplicatedInventory_EnsuresOnce::RunTest(const FString& Parameters)
{
    using namespace ck_inventory_net_driverless_item;

    // The ensure under test, the client's dropped snapshot and multi-client PIE noise; the verdicts are the assertions.
    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    const auto State = MakeShared<FState>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(2, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(2, 30.0f));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto SpawnInfo = FActorSpawnParameters{};
            SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

            if (InServer->SpawnActor<ACk_AutoTest_NetSubject_Inventory_UE>(
                    ACk_AutoTest_NetSubject_Inventory_UE::StaticClass(), FTransform::Identity, SpawnInfo) == nullptr)
            { AddError(TEXT("server: SpawnActor of the inventory subject returned null")); }
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool { return Get_IsReplicatePassDone(Get_Target()); }),
        ConvergeSeconds, TEXT("server: the subject's replicated inventory is up and has replicated once")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, State](UWorld* InServer) -> void
        {
            auto Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(
                UCk_Utils_EcsWorld_Subsystem_UE::TryGet_TransientEntityForWorld(*InServer));
            UCk_Utils_Net_UE::Add(Owner, FCk_Net_ConnectionSettings{
                ECk_Replication::DoesNotReplicate, ECk_Net_NetModeType::ClientAndHost, ECk_Net_EntityNetRole::Authority});

            State->Source = UCk_Utils_Inventory_DataOnly_UE::Add(Owner,
                UCk_Utils_Inventory_DataOnly_UE::Make_Params_Bounded(TAG_Inventory_AutoTest_Net.GetTag(), 5, {}, {}),
                ECk_Replication::DoesNotReplicate);

            State->Definition.Reset(UCk_Utils_Item_UE::GetOrCreate_TransientItemDefinition(GetTransientPackage(),
                TEXT("Ck_DriverlessItemTestDef"), FCk_InventoryItem_CoreInfo{}, {}));

            // Composed on a plain entity: Create would ask the host project's replication host provider
            auto ItemEntity = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Owner);
            State->Item = UCk_Utils_Item_UE::Add(ItemEntity, State->Definition.Get());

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

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
