// A route's first waypoint must sit on the surface the walker stands on.
//
// Detour takes a start that lies numerically outside its polygon from the polygon's edge, which
// follows the coarse nav geometry. On a slope that put waypoint zero well below (or above) the walker
// at the same X/Y, and the walker steered straight at it without ever arriving
// (chainkemists/BusterBlock#3480). FindPathSync corrects it with AlignStartHeight, pinned here.
//
// What is NOT covered here: Detour producing the wrong height. That needs a built navmesh.

#include "CkNavigation/Nav/CkNav_Algorithm.h"
#include "CkNavigation/Nav/CkNav_Fragment_Data.h"

#include "../CkUnitTest_Common.h"

// --------------------------------------------------------------------------------------------------------------------

using ck::tests::kCkUnitTestFlags;

namespace ck_test_nav_route_start_height
{
    const auto SurfaceStart = FVector{100.0, 200.0, 50.0};
    const auto Corner       = FVector{400.0, 200.0, 60.0};

    auto Make_Route(
        const FVector& InFirst) -> FCk_Nav_PathResult
    {
        auto Route = FCk_Nav_PathResult{};
        FCk_Nav_Algorithm::PrependWaypoints(Route, TArray<FVector>{InFirst, Corner});
        return Route;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_NavRouteStartHeight_StartMovesOntoTheSurface,
    "CkTests.UnitTests.CkNavigation.Nav.RouteStartHeight.StartMovesOntoTheSurface",
    kCkUnitTestFlags)

bool FCkTest_NavRouteStartHeight_StartMovesOntoTheSurface::RunTest(const FString& Parameters)
{
    using namespace ck_test_nav_route_start_height;

    for (const auto OffsetUu : {-40.0, -10.0, 0.0, 10.0, 40.0})
    {
        auto Route = Make_Route(SurfaceStart + FVector{0.5, 0.0, OffsetUu});
        const auto CorrectionUu = FCk_Nav_Algorithm::AlignStartHeight(Route, SurfaceStart);

        TestEqual(FString::Printf(TEXT("a start [%.0f]uu off the surface reports its correction"), OffsetUu),
            CorrectionUu, -OffsetUu);
        TestEqual(TEXT("the start takes the surface height and keeps its X/Y"),
            Route.Get_Waypoints()[0], SurfaceStart + FVector{0.5, 0.0, 0.0});
        TestEqual(TEXT("the next corner is untouched"), Route.Get_Waypoints()[1], Corner);
    }

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_NavRouteStartHeight_OtherPointsAreLeftAlone,
    "CkTests.UnitTests.CkNavigation.Nav.RouteStartHeight.OtherPointsAreLeftAlone",
    kCkUnitTestFlags)

bool FCkTest_NavRouteStartHeight_OtherPointsAreLeftAlone::RunTest(const FString& Parameters)
{
    using namespace ck_test_nav_route_start_height;

    const auto Elsewhere = SurfaceStart + FVector{5.0, 0.0, -40.0};
    auto Route = Make_Route(Elsewhere);

    TestEqual(TEXT("a first waypoint that is not the start gets no correction"),
        FCk_Nav_Algorithm::AlignStartHeight(Route, SurfaceStart), 0.0);
    TestEqual(TEXT("and does not move"), Route.Get_Waypoints()[0], Elsewhere);

    auto EmptyRoute = FCk_Nav_PathResult{};
    TestEqual(TEXT("an empty route has nothing to correct"),
        FCk_Nav_Algorithm::AlignStartHeight(EmptyRoute, SurfaceStart), 0.0);
    TestEqual(TEXT("and stays empty"), EmptyRoute.Get_Waypoints().Num(), 0);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------
