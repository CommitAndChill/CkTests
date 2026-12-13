// Dynamic fragment removal: removing one fragment leaves the entity's others readable, and removing the last one
// leaves nothing for Get_AllFragments to report. Pure C++; no PIE / world.

#include "CkDynamic/CkDynamic_Utils.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/World/CkEcsWorld.h"

#include "../../CkSnapshot/Test_Snapshot_DynamicFragment_Fixtures.h"

#include <Misc/AutomationTest.h>
#include <StructUtils/InstancedStruct.h>

#if WITH_DEV_AUTOMATION_TESTS

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCk_DynamicFragment_Remove_KeepsOtherFragments_Test,
    "Ck.CkDynamic.DynamicFragment.RemoveKeepsOtherFragments",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool
    FCk_DynamicFragment_Remove_KeepsOtherFragments_Test::
    RunTest(
        const FString& /*InParameters*/)
{
    auto EcsWorld = ck::FEcsWorld{};
    auto Entity = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(EcsWorld.Get_Registry());

    const auto* PureDataType = FCk_Test_DynFrag_PureData::StaticStruct();
    const auto* SessionType  = FCk_Test_DynFrag_SessionMarker::StaticStruct();

    auto PureData = FCk_Test_DynFrag_PureData{};
    PureData.Count = 3;
    UCk_Utils_DynamicFragment_UE::Add_Fragment(
        Entity, FInstancedStruct::Make(PureData), ECk_Replication::DoesNotReplicate);

    auto Session = FCk_Test_DynFrag_SessionMarker{};
    Session.RequestCount = 11;
    UCk_Utils_DynamicFragment_UE::Add_Fragment(
        Entity, FInstancedStruct::Make(Session), ECk_Replication::DoesNotReplicate);

    TestEqual(TEXT("both fragments are reported before any removal"),
        UCk_Utils_DynamicFragment_UE::Get_AllFragments(Entity).Num(), 2);

    const auto NoCompletion = FCk_Delegate_Request_OnCompleted{};

    TestTrue(TEXT("removing the first fragment succeeds"),
        UCk_Utils_DynamicFragment_UE::Request_TryRemove(Entity, SessionType, NoCompletion) == ECk_SucceededFailed::Succeeded);
    TestFalse(TEXT("the removed fragment is gone"), UCk_Utils_DynamicFragment_UE::Has_Fragment(Entity, SessionType));

    const auto Remaining = UCk_Utils_DynamicFragment_UE::Get_AllFragments(Entity);
    if (NOT TestEqual(TEXT("exactly one fragment is left"), Remaining.Num(), 1))
    { return false; }

    const auto* RemainingData = Remaining[0].GetPtr<FCk_Test_DynFrag_PureData>();
    if (NOT TestNotNull(TEXT("the one left is the fragment that was not removed"), RemainingData))
    { return false; }
    TestEqual(TEXT("its value is unchanged"), RemainingData->Count, 3);

    TestTrue(TEXT("removing the last fragment succeeds"),
        UCk_Utils_DynamicFragment_UE::Request_TryRemove(Entity, PureDataType, NoCompletion) == ECk_SucceededFailed::Succeeded);
    TestFalse(TEXT("the last fragment is gone"), UCk_Utils_DynamicFragment_UE::Has_Fragment(Entity, PureDataType));
    TestEqual(TEXT("no fragment is reported after the last removal"),
        UCk_Utils_DynamicFragment_UE::Get_AllFragments(Entity).Num(), 0);

    TestTrue(TEXT("removing an absent fragment reports failure"),
        UCk_Utils_DynamicFragment_UE::Request_TryRemove(Entity, PureDataType, NoCompletion) == ECk_SucceededFailed::Failed);

    // The entity must still accept the type it just lost.
    UCk_Utils_DynamicFragment_UE::Add_Fragment(
        Entity, FInstancedStruct::Make(PureData), ECk_Replication::DoesNotReplicate);
    TestEqual(TEXT("a fragment added after the last removal is reported"),
        UCk_Utils_DynamicFragment_UE::Get_AllFragments(Entity).Num(), 1);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_DEV_AUTOMATION_TESTS
