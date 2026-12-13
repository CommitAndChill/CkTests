// Language=angelscript

//============================================================================
// CK PATH NETWORK - AUTOMATION TEST: A TIME-LIMITED FRAME STILL SERVES ONE ROUTE
//============================================================================
//
// _MaxRouteQueryMillisecondsPerFrame ends a frame's route allowance once that
// much time went into planning. The limit is checked after a plan, so even a
// budget smaller than any plan must drain the queue at one plan per frame.
//
//   1. Build the L network (the RouteBudgetIsPerFrame fixture) and several
//      followers on it, with a time budget no plan can fit in.
//   2. Every follower issues one FindRoute to the same reachable goal in the
//      SAME frame. That frame is the seed frame.
//   3. Sampled once per frame, the settled count may never exceed the frames
//      elapsed (more means the time budget did not stop the frame, or a pump
//      pass re-armed it) ...
//   4. ... and may never fall more than SampleLag behind them (less means a
//      time-limited frame served nothing, which starves the queue).
//   5. Every route settles, and settles Ready.
//
// The callbacks ride a timer whose position in the frame relative to the route
// processor is not contracted, so both bounds are cumulative and the lower one
// allows for the sample landing before that frame's drain.
//============================================================================

class UCk_AutoTest_PathNetworkFollower_TimeBudgetServesOneRoutePerFrame : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 20.0f;

    private FCk_Handle _Owner;
    private FCk_Handle_PathNetwork _Network;
    private TArray<FCk_Handle_PathNetworkFollower> _Followers;

    private int64 _SeedFrame = 0;
    private int64 _LastSampledFrame = 0;
    private int32 _FramesSampled = 0;
    private FString _Violation = "";
    private FString _Trace = "";

    private const FVector Goal = FVector(450.0, 450.0, 0.0);
    private const FVector Start = FVector(-50.0, 25.0, 0.0);
    private const int32 FollowerCount = 8;
    private const int32 SampleLag = 2;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        auto LocalHandle = InHandle;
        _Owner = InHandle;

        Assert_True(utils_path_network_settings::Get_MaxRouteQueriesPerFrame() > 1,
            "the count budget must allow more than one route per frame, or this test cannot tell the time budget from it");

        // One microsecond: below the cost of any route plan.
        Set_CVarForTest(n"ck.PathNetwork.RouteTimeBudgetMsOverride", "0.001");

        utils_transform::Add(LocalHandle,
            FTransform(FRotator::ZeroRotator, Start, FVector::OneVector),
            ECk_Replication::DoesNotReplicate);

        utils_nav::Request_NavigationRebuild_ForTesting(LocalHandle);

        TArray<FCk_PathNetwork_RibbonPoint> PointsA;
        PointsA.Add(FCk_PathNetwork_RibbonPoint(FVector(0.0, 0.0, 0.0), 100.0));
        PointsA.Add(FCk_PathNetwork_RibbonPoint(FVector(400.0, 0.0, 0.0), 100.0));

        TArray<FCk_PathNetwork_RibbonPoint> PointsB;
        PointsB.Add(FCk_PathNetwork_RibbonPoint(FVector(400.0, 0.0, 0.0), 100.0));
        PointsB.Add(FCk_PathNetwork_RibbonPoint(FVector(400.0, 400.0, 0.0), 100.0));

        TArray<FCk_PathNetwork_Ribbon> Ribbons;
        Ribbons.Add(FCk_PathNetwork_Ribbon(PointsA));
        Ribbons.Add(FCk_PathNetwork_Ribbon(PointsB));

        _Network = utils_path_network::Add(LocalHandle, FCk_PathNetwork_Spec(Ribbons));

        for (int32 i = 0; i < FollowerCount; ++i)
        {
            auto Child = utils_entity_lifetime::Request_CreateEntity(LocalHandle);
            utils_transform::Add(Child,
                FTransform(FRotator::ZeroRotator, Start, FVector::OneVector),
                ECk_Replication::DoesNotReplicate);

            auto FollowerParams = FCk_PathNetworkFollower_Spec();
            FollowerParams.Set_Network(_Network);
            FollowerParams.Set_CorridorWaypointSpacing(100.0);

            _Followers.Add(utils_path_network_follower::Add(Child, FollowerParams));
        }

        WaitUntil(n"Check_NetworkBuilt", n"OnNetworkReadyToRoute");
    }

    UFUNCTION()
    private void Check_NetworkBuilt(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_path_network::Get_IsBuilt(_Network));
    }

    UFUNCTION()
    private void OnNetworkReadyToRoute(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        _SeedFrame = utils_time::Get_FrameCounter();
        _LastSampledFrame = _SeedFrame;

        for (int32 i = 0; i < _Followers.Num(); ++i)
        {
            auto Follower = _Followers[i];
            utils_path_network_follower::Request_FindRoute(Follower,
                FCk_Request_PathNetworkFollower_FindRoute(Goal));
        }

        utils_timer::Create_Tick(_Owner, FCk_Delegate_Timer(this, n"OnFrameSample"));
    }

    UFUNCTION()
    private void OnFrameSample(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        const auto Frame = utils_time::Get_FrameCounter();
        if (Frame <= _LastSampledFrame) { return; }

        _LastSampledFrame = Frame;
        _FramesSampled++;

        const auto FramesElapsed = int32(Frame - _SeedFrame) + 1;
        const auto Settled = Count_WithStatus(ECk_PathNetwork_RouteStatus::Ready)
            + Count_WithStatus(ECk_PathNetwork_RouteStatus::Failed);

        _Trace += f" f+{FramesElapsed - 1}:{Settled}";

        if (_Violation == "")
        {
            if (Settled > FramesElapsed)
            {
                _Violation = f"settled={Settled} after {FramesElapsed} frames: more than one plan ran in a time-limited frame";
            }
            else if (Settled < Math::Min(FramesElapsed - SampleLag, FollowerCount))
            {
                _Violation = f"settled={Settled} after {FramesElapsed} frames: a time-limited frame served no plan";
            }
        }

        if (_FramesSampled < FollowerCount + SampleLag + 1) { return; }

        Do_Adjudicate();
    }

    private void Do_Adjudicate()
    {
        const auto Ready = Count_WithStatus(ECk_PathNetwork_RouteStatus::Ready);
        const auto Expected = FollowerCount;
        const auto Violation = _Violation;
        const auto Trace = _Trace;

        Assert_True(_Violation == "", f"exactly one route per time-limited frame ({Violation}) [trace:{Trace}]");

        Assert_True(Ready == Expected,
            f"every route must settle Ready within the watch window (ready={Ready}, expected={Expected}) [trace:{Trace}]");

        FinishSuccess();
    }

    private int32 Count_WithStatus(ECk_PathNetwork_RouteStatus InStatus)
    {
        int32 Count = 0;

        for (int32 i = 0; i < _Followers.Num(); ++i)
        {
            if (utils_path_network_follower::Get_RouteResult(_Followers[i]).Get_Status() == InStatus)
            { Count++; }
        }

        return Count;
    }
}
