#include "CkCore/Macros/CkMacros.h"

#include "CkEcs/Net/ReplicatedFragmentContainer/CkReplicatedFragmentContainer.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_ReplicatedFragments_DropLineCap_FivePerWindowTotalKeepsCounting,
    "Ck.ReplicatedFragments.DropLineCap.FivePerWindowTotalKeepsCounting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FCkTest_ReplicatedFragments_DropLineCap_FivePerWindowTotalKeepsCounting::RunTest(const FString& Parameters)
{
    constexpr auto WindowStart = 1000.0;
    constexpr auto JustInsideWindow = WindowStart + 59.0;
    constexpr auto WindowEnd = WindowStart + 60.0;

    auto Report = ck::FRepFragments_DropReport{};

    for (auto Drop = 0; Drop < 5; ++Drop)
    {
        TestTrue(FString::Printf(TEXT("drop %d of the window prints"), Drop + 1),
            ck::TryAdmit_RepFragmentDropLine(Report, WindowStart + Drop));
    }

    TestFalse(TEXT("the sixth drop of the window does not print"), ck::TryAdmit_RepFragmentDropLine(Report, WindowStart + 5.0));
    TestFalse(TEXT("a drop just inside the window does not print"), ck::TryAdmit_RepFragmentDropLine(Report, JustInsideWindow));
    TestEqual(TEXT("suppressed drops are counted"), Report._NumDrops, 7);

    TestTrue(TEXT("the first drop after the window prints"), ck::TryAdmit_RepFragmentDropLine(Report, WindowEnd));
    TestEqual(TEXT("the total carries across windows"), Report._NumDrops, 8);

    for (auto Drop = 0; Drop < 4; ++Drop)
    {
        TestTrue(FString::Printf(TEXT("drop %d of the second window prints"), Drop + 2),
            ck::TryAdmit_RepFragmentDropLine(Report, WindowEnd + 1.0));
    }
    TestFalse(TEXT("the second window has the same budget"), ck::TryAdmit_RepFragmentDropLine(Report, WindowEnd + 1.0));

    auto OtherReport = ck::FRepFragments_DropReport{};
    TestTrue(TEXT("another fragment type has its own budget"), ck::TryAdmit_RepFragmentDropLine(OtherReport, WindowEnd + 1.0));

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_DEV_AUTOMATION_TESTS
