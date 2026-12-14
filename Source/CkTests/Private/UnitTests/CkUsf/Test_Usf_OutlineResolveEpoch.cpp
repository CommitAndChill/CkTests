#include "Misc/AutomationTest.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/World/CkEcsWorld.h"
#include "CkUsf/Outline/CkUsf_Outline_Fragment.h"
#include "CkUsf/Outline/CkUsf_Outline_Processor.h"
#include "CkUsf/Outline/CkUsf_Outline_ProjectSettings.h"
#include "CkUsf/Outline/CkUsf_Outline_Utils.h"

#include "../CkUnitTest_Common.h"

// The outline resolve pass writes a still-claimed winner in place and removes only what no claim reached.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_Usf_OutlineResolveEpoch,
    "CkTests.UnitTests.CkUsf.OutlineResolveEpoch",
    ck::tests::kCkUnitTestFlags)

bool FCkTest_Usf_OutlineResolveEpoch::RunTest(const FString& Parameters)
{
    auto EcsWorld = ck::FEcsWorld{};
    auto& Registry = EcsWorld.Get_Registry();

    auto ClearPass = ck::FProcessor_Usf_OutlineResolved_Clear{Registry};
    auto ResolvePass = ck::FProcessor_Usf_OutlineClaims_Resolve{Registry};
    const auto RunPass = [&]()
    {
        ClearPass.Tick(FCk_Time::ZeroSecond());
        ResolvePass.Tick(FCk_Time::ZeroSecond());
    };

    auto Source = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Registry);
    auto Root = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Registry);
    auto Child = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Root);
    const auto InteractionTag =
        UCk_Utils_Usf_Outline_Settings_UE::Get_GameplayInteractionOutlineTag();
    const auto SelectionTag = UCk_Utils_Usf_Outline_Settings_UE::Get_SelectionOutlineTag();

    UCk_Utils_Usf_Outline_UE::Set_OutlineClaim(
        Root, Source, InteractionTag, ECk_Usf_OutlineScope::EntityAndDependents, {});
    RunPass();
    TestTrue(TEXT("a subtree claim reaches the dependent"),
        Child.Has<ck::FFragment_Usf_OutlineResolved>());

    const auto FirstEpoch = Child.Get<ck::FFragment_Usf_OutlineResolved>().Get_ResolveEpoch();
    RunPass();
    TestTrue(TEXT("a still-claimed dependent keeps its outline across passes"),
        Child.Has<ck::FFragment_Usf_OutlineResolved>());
    TestTrue(TEXT("the next pass re-publishes the winner in place"),
        Child.Get<ck::FFragment_Usf_OutlineResolved>().Get_ResolveEpoch() != FirstEpoch);

    UCk_Utils_Usf_Outline_UE::Set_OutlineClaim(
        Child, Source, SelectionTag, ECk_Usf_OutlineScope::EntityOnly, {});
    RunPass();
    TestTrue(TEXT("a higher layer still wins over the previous pass's winner"),
        Child.Get<ck::FFragment_Usf_OutlineResolved>().Get_OutlineTag().MatchesTagExact(SelectionTag));

    UCk_Utils_Usf_Outline_UE::Clear_OutlineClaim(Child, Source, SelectionTag, {});
    RunPass();
    TestTrue(TEXT("dropping the winning claim reveals the lower one in the same pass"),
        Child.Get<ck::FFragment_Usf_OutlineResolved>().Get_OutlineTag().MatchesTagExact(InteractionTag));

    UCk_Utils_Usf_Outline_UE::Clear_OutlineClaim(Root, Source, InteractionTag, {});
    RunPass();
    TestFalse(TEXT("an unclaimed root loses its outline in the pass its claim went away"),
        Root.Has<ck::FFragment_Usf_OutlineResolved>());
    TestFalse(TEXT("an unclaimed dependent loses its outline in the same pass"),
        Child.Has<ck::FFragment_Usf_OutlineResolved>());

    return true;
}
