// Language=angelscript

//============================================================================
// CK TRANSFORM INTERPOLATION - AUTOMATION TEST: A ROTATION OFFSET TAKES THE SHORTER ARC
//============================================================================
//
// An entity at yaw 179 is given the rotation-offset goal (0, -358, 0), the same change of orientation as 2 degrees of
// yaw. Sampled once per frame until the goal is consumed (the rotation stops changing), it must never be more than
// 2.5 degrees (quaternion angle) from where it started, and must come to rest within 0.5 degrees of yaw -179.
// Stepping the offset as Euler angles sweeps 358 degrees the long way round instead.
//
// Surface: Project.Functional Tests.CkTests.AutoTests.AutoTests_CkTests_Level.Ck_AutoTest_TransformInterpolation_RotationOffsetTakesTheShorterArc
//============================================================================

class UCk_AutoTest_TransformInterpolation_RotationOffsetTakesTheShorterArc : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 5.0f;

    private const FRotator k_Start = FRotator(0.0, 179.0, 0.0);
    private const FRotator k_Offset = FRotator(0.0, -358.0, 0.0);
    private const FRotator k_Target = FRotator(0.0, -179.0, 0.0);
    private const float32 k_SmoothRotationSeconds = 0.5f;
    private const float64 k_MaxTravelDegrees = 2.5;
    private const float64 k_LandToleranceDegrees = 0.5;
    private const float64 k_RestStepDegrees = 0.001;
    private const int32 k_RestFrames = 3;
    // Fewer moving frames and the samples could have missed a sweep; holds while a frame is under a third of the
    // smoothing time.
    private const int32 k_MinMovingFrames = 3;
    private const int32 k_PollBudget = 2000;

    private FCk_Handle_Transform _Transform;
    private FQuat _Start;
    private FQuat _Target;
    private FQuat _Previous;
    private int64 _LastFrame = -1;
    private int32 _MovingFrames = 0;
    private int32 _RestFrames = 0;
    private float64 _MaxTravelDegrees = 0.0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        auto LocalHandle = InHandle;

        _Transform = utils_transform::Add(LocalHandle, FTransform(k_Start), ECk_Replication::DoesNotReplicate);

        auto Settings = FCk_Transform_Interpolation_Settings();
        Settings.Set_Strategy(ECk_Interpolation_Strategy::Linear);
        Settings.Set_SmoothRotationTime(FCk_Time(k_SmoothRotationSeconds));
        auto Interp = utils_transform_interpolation::Add(LocalHandle, Settings);

        _Start = k_Start.Quaternion();
        _Target = k_Target.Quaternion();
        _Previous = _Start;

        utils_transform_interpolation::Request_SetInterpolationGoal_RotationOffset(Interp, k_Offset);
        WaitUntil(n"Is_GoalConsumed", n"OnGoalConsumed", k_PollBudget);
    }

    private float64 Get_Degrees(FQuat InA, FQuat InB)
    {
        return Math::RadiansToDegrees(InA.AngularDistance(InB));
    }

    UFUNCTION()
    private void Is_GoalConsumed(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        // A wait polls more than once per frame.
        const auto Frame = utils_stats::Get_FrameCount();
        if (Frame == _LastFrame)
        { return; }
        _LastFrame = Frame;

        const auto Current = utils_transform::Get_EntityCurrentTransform(_Transform).GetRotation();
        const auto Step = Get_Degrees(_Previous, Current);
        _Previous = Current;
        _MaxTravelDegrees = Math::Max(_MaxTravelDegrees, Get_Degrees(_Start, Current));

        if (Step > k_RestStepDegrees)
        {
            _MovingFrames += 1;
            _RestFrames = 0;
            return;
        }

        _RestFrames += 1;
        Result.Set(_MovingFrames > 0 && _RestFrames >= k_RestFrames);
    }

    UFUNCTION()
    private void OnGoalConsumed(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto ToTarget = Get_Degrees(_Previous, _Target);
        Log(f"[RotationOffsetShorterArc] moving={_MovingFrames} maxTravel={_MaxTravelDegrees :.3} toTarget={ToTarget :.3}");

        Assert_True(_MaxTravelDegrees <= k_MaxTravelDegrees,
            f"on its way the rotation went {_MaxTravelDegrees :.2} degrees from its start for a 2 degree change (limit {k_MaxTravelDegrees})");
        Assert_True(ToTarget <= k_LandToleranceDegrees,
            f"the rotation came to rest {ToTarget :.3} degrees from yaw -179 (limit {k_LandToleranceDegrees})");
        Assert_True(_MovingFrames >= k_MinMovingFrames,
            f"the rotation moved on {_MovingFrames} frames, too few to sample the path (need {k_MinMovingFrames})");
        FinishSuccess();
    }
}
