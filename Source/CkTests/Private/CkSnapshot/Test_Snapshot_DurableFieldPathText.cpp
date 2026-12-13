// Pins the exact field-path text and visit order of the two capture audits. That text is what a save report and the
// capture ensures name a lost reference by, and nothing else asserts it.

#include "CkEcs/Snapshot/CkSnapshot_HandleWalk.h"
#include "CkEcs/World/CkEcsWorld.h"
#include "CkEcs/Handle/CkHandle.h"
#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"

#include "Test_Snapshot_DurableFieldPaths_Fixtures.h"

#include "Misc/AutomationTest.h"

#include <StructUtils/InstancedStruct.h>

#if WITH_DEV_AUTOMATION_TESTS

// --------------------------------------------------------------------------------------------------------------------

namespace ck_test_snapshot_durable_field_paths
{
    // Payloads holds a durable struct whose second leaf is filled (so a nested index is not always 0), then a
    // session struct the audits must not enter.
    auto Make_Root(const FCk_Handle& InHandle) -> FCk_Test_FieldPath_Root
    {
        const auto Object = TSoftObjectPtr<UObject>{UObject::StaticClass()};

        auto Leaf = FCk_Test_FieldPath_Leaf{};
        Leaf.Handle = InHandle;
        Leaf.Handles = { InHandle, InHandle };
        Leaf.HandleSet.Add(InHandle);
        Leaf.HandleMap.Add(InHandle, InHandle);
        Leaf.Object = Object;
        Leaf.Objects = { Object, Object };
        Leaf.ObjectSet.Add(Object);
        Leaf.ObjectMap.Add(Object, Object);
        Leaf.ObjectByIndex.Add(7, Object);
        Leaf.Bytes = { 1, 2, 3 };

        auto Durable = FCk_Test_FieldPath_DurablePayload{};
        Durable.Leaves = { FCk_Test_FieldPath_Leaf{}, Leaf };

        auto Session = FCk_Test_FieldPath_SessionPayload{};
        Session.Leaf = Leaf;

        auto Root = FCk_Test_FieldPath_Root{};
        Root.Inner = Leaf;
        Root.Payloads.Add(FInstancedStruct::Make(Durable));
        Root.Payloads.Add(FInstancedStruct::Make(Session));
        Root.HardObjects.Add(UObject::StaticClass());
        return Root;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCk_Snapshot_V3_HandleWalk_DurableFieldPathText_Test,
    "Ck.Snapshot.V3.HandleWalk.DurableFieldPathText",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool
    FCk_Snapshot_V3_HandleWalk_DurableFieldPathText_Test::
    RunTest(
        const FString& /*InParameters*/)
{
    auto EcsWorld = ck::FEcsWorld{};
    auto& CkRegistry = EcsWorld.Get_Registry();
    const auto Entity = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(CkRegistry);

    auto Root = ck_test_snapshot_durable_field_paths::Make_Root(Entity);

    auto HandlePaths = TArray<FString>{};
    ck::snapshot::ForEachDurableHandle(FCk_Test_FieldPath_Root::StaticStruct(), &Root,
        [&](FCk_Handle& /*InHandle*/, const TFunctionRef<FString()>& InGetFieldPath) -> void
        {
            HandlePaths.Add(InGetFieldPath());
        });

    const auto ExpectedHandlePaths = TArray<FString>{
        TEXT("Inner.Handle"),
        TEXT("Inner.Handles[0]"),
        TEXT("Inner.Handles[1]"),
        TEXT("Inner.HandleSet"),
        TEXT("Inner.HandleMap<key>"),
        TEXT("Inner.HandleMap<value>"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[0].Handle"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Handle"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Handles[0]"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Handles[1]"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].HandleSet"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].HandleMap<key>"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].HandleMap<value>")};

    TestEqual(TEXT("Durable handle paths"),
        FString::Join(HandlePaths, TEXT(" | ")), FString::Join(ExpectedHandlePaths, TEXT(" | ")));

    auto ObjectPaths = TArray<FString>{};
    ck::snapshot::ForEachDurableObjectRef(FCk_Test_FieldPath_Root::StaticStruct(), &Root,
        [&](const UObject& /*InObject*/, const TFunctionRef<FString()>& InGetFieldPath) -> void
        {
            ObjectPaths.Add(InGetFieldPath());
        });

    const auto ExpectedObjectPaths = TArray<FString>{
        TEXT("Inner.Object"),
        TEXT("Inner.Objects[0]"),
        TEXT("Inner.Objects[1]"),
        TEXT("Inner.ObjectSet"),
        TEXT("Inner.ObjectMap<key>"),
        TEXT("Inner.ObjectMap<value>"),
        TEXT("Inner.ObjectByIndex<value>"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Object"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Objects[0]"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].Objects[1]"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].ObjectSet"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].ObjectMap<key>"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].ObjectMap<value>"),
        TEXT("Payloads[0]<Ck_Test_FieldPath_DurablePayload>.Leaves[1].ObjectByIndex<value>"),
        TEXT("HardObjects[0]")};

    TestEqual(TEXT("Durable object-reference paths"),
        FString::Join(ObjectPaths, TEXT(" | ")), FString::Join(ExpectedObjectPaths, TEXT(" | ")));

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// --------------------------------------------------------------------------------------------------------------------
