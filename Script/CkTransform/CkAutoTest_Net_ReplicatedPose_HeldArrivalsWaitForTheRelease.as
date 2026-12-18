// Language=angelscript

//============================================================================
// CK TRANSFORM - NET AUTOMATION TEST: replicated poses that arrive during a hold wait for its release
//============================================================================
//
// Two interpolating movers. A machine without authority holds both copies (Request_HoldReplicatedPose) once they reach
// the authority's start pose; the server then moves Moving three times and Resting once, and announces the end of its
// moves through Moving's replicated report (stage 3).
// - While held, neither copy moves and both report held, while their replication drivers' latest entries reach the
//   server's latest poses.
// - After the release, each copy converges to its latest replicated location and rotation within 1 s. Resting's only
//   move arrived long before the release: the item came to rest during the hold.
// On the authority the hold is inert: Get_IsReplicatedPoseHeld stays false and every move lands.
// The server starts moving k_ClientHoldLeadSeconds after its movers exist; a client that finds them only after a move
// fails naming that precondition instead of passing on a hold taken too late.
//
// Surface: Ck.Transform.Net.AS_ReplicatedPose_HeldArrivalsWaitForTheRelease
//============================================================================

class UCk_AutoTest_Net_ReplicatedPose_HeldArrivalsWaitForTheRelease : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 25.0f;

    private const int32 k_MovingId = 4501;
    private const int32 k_RestingId = 4502;

    private const FVector k_MovingStart = FVector(0.0, 0.0, 200.0);
    private const FVector k_RestingStart = FVector(0.0, 600.0, 200.0);
    private const FVector k_MovingStep = FVector(150.0, 40.0, 25.0);
    private const float64 k_MovingStepYawDegrees = 50.0;
    private const FVector k_RestingOffset = FVector(-120.0, 80.0, 60.0);
    private const FRotator k_RestingRotation = FRotator(0.0, -70.0, 0.0);
    private const int32 k_MovingMoves = 3;

    private const float64 k_ToleranceCm = 1.0;
    private const float64 k_ToleranceDegrees = 1.0;
    // The drivers' latest entries must have moved at least this far from where they were when the hold was taken.
    private const float64 k_MinDriverTravelCm = 100.0;
    private const int32 k_MinHeldFrames = 10;

    private const float32 k_ClientHoldLeadSeconds = 2.0f;
    private const float32 k_MoveIntervalSeconds = 0.3f;
    private const float32 k_ServerHoldSeconds = 6.0f;
    // Longer than this row holds, so the lease never decides it.
    private const float32 k_HoldSeconds = 15.0f;
    private const float32 k_ConvergeSeconds = 1.0f;
    private const int32 k_PollBudget = 20000;

    private FCk_Handle_Transform _Moving;
    private FCk_Handle_Transform _Resting;

    private bool _IsServer = false;
    private int32 _Stage = 0;
    private int64 _LastFrame = -1;
    private float64 _StageStartSeconds = 0.0;

    // Server
    private int32 _MovingMovesDone = 0;
    private float64 _LastMoveSeconds = 0.0;
    private int32 _ServerChecks = 0;
    private float64 _ServerMaxDeviationCm = 0.0;
    private float64 _ServerMaxDeviationDegrees = 0.0;
    private int32 _ServerHeldChecks = 0;

    // Client
    private FTransform _MovingHeld;
    private FTransform _RestingHeld;
    private FVector _MovingDriverAtHold;
    private FVector _RestingDriverAtHold;
    private int32 _HeldFrames = 0;
    private int32 _NotHeldFrames = 0;
    private float64 _HeldMaxDeviationCm = 0.0;
    private float64 _HeldMaxDeviationDegrees = 0.0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _IsServer = utils_net::Get_HasAuthority(Subject);

        if (_IsServer == false)
        {
            WaitUntil(n"Is_ClientDone", n"OnClientDone", k_PollBudget);
            return;
        }

        Spawn(Subject, k_MovingId, k_MovingStart);
        Spawn(Subject, k_RestingId, k_RestingStart);
        WaitUntil(n"Is_ServerDone", n"OnServerDone", k_PollBudget);
    }

    private void Spawn(FCk_Handle& InOwner, int32 InId, FVector InStart)
    {
        auto Params = FCk_TESTONLY_ReplicatedPose_MoverParams(InId, ECk_Transform_ReplicatedPosePolicy::AlwaysApplied,
            ECk_TESTONLY_ReplicatedPose_ConstructAttach::None, InStart);
        Params.Interpolates = true;
        utils_entity_script::Request_SpawnEntity(InOwner, UCk_TESTONLY_ReplicatedPose_Mover_EntityScript, Params);
    }

    // The first poll of each engine frame (a wait polls more than once per frame).
    private bool Get_IsNewFrame()
    {
        const auto Frame = utils_stats::Get_FrameCount();
        if (Frame == _LastFrame)
        { return false; }

        _LastFrame = Frame;
        return true;
    }

    private float64 Get_Now()
    {
        return float64(System::GetGameTimeInSeconds());
    }

    private void Start_Stage(int32 InStage)
    {
        _Stage = InStage;
        _StageStartSeconds = Get_Now();
    }

    private float64 Get_Degrees(FRotator InA, FRotator InB)
    {
        return Math::RadiansToDegrees(InA.Quaternion().AngularDistance(InB.Quaternion()));
    }

    private void Log_Stage(const FString& InWhat)
    {
        const auto Machine = _IsServer ? "Server" : "Client";
        Log(f"[ReplicatedPoseHoldTest-{Machine}] stage={_Stage} {InWhat}");
    }

    private FString Describe(const FCk_Handle_Transform& InMover)
    {
        const auto Report = utils_replicated_pose_test::Get_Report(InMover);
        auto DriverLocation = FVector::ZeroVector;
        auto DriverRotation = FRotator::ZeroRotator;
        const auto HasLocation = UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(InMover, DriverLocation);
        const auto HasRotation = UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedRotation(InMover, DriverRotation);
        return f"pose={utils_transform::Get_EntityCurrentLocation(InMover)} rotation={utils_transform::Get_EntityCurrentRotation(InMover)} "
            + f"held={utils_transform::Get_IsReplicatedPoseHeld(InMover)} moves={Report.MoveCount} latest={Report.LatestLocation} "
            + f"latestRotation={Report.LatestRotation} driver={HasLocation}:{DriverLocation} driverRotation={HasRotation}:{DriverRotation}";
    }

    //------------------------------------------------------------------------
    // Server
    //------------------------------------------------------------------------

    private void Move_Moving()
    {
        _MovingMovesDone += 1;
        const auto Location = k_MovingStart + k_MovingStep * float64(_MovingMovesDone);
        const auto Rotation = FRotator(0.0, k_MovingStepYawDegrees * float64(_MovingMovesDone), 0.0);
        utils_replicated_pose_test::Request_Move(_Moving, Location, Rotation);
    }

    // The authority's own copy: never held, and every move it made has landed.
    private void Check_ServerLanded(const FCk_Handle_Transform& InMover)
    {
        const auto Report = utils_replicated_pose_test::Get_Report(InMover);
        _ServerChecks += 1;

        if (utils_transform::Get_IsReplicatedPoseHeld(InMover))
        { _ServerHeldChecks += 1; }

        const auto DeviationCm = (utils_transform::Get_EntityCurrentLocation(InMover) - Report.LatestLocation).Size();
        const auto DeviationDegrees = Get_Degrees(utils_transform::Get_EntityCurrentRotation(InMover), Report.LatestRotation);
        _ServerMaxDeviationCm = Math::Max(_ServerMaxDeviationCm, DeviationCm);
        _ServerMaxDeviationDegrees = Math::Max(_ServerMaxDeviationDegrees, DeviationDegrees);
    }

    UFUNCTION()
    private void Is_ServerDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        if (_Stage == 0)
        {
            auto Subject = Get_SubjectEntity();
            _Moving = utils_replicated_pose_test::Find(Subject, k_MovingId);
            _Resting = utils_replicated_pose_test::Find(Subject, k_RestingId);
            if (ck::Is_NOT_Valid(_Moving) || ck::Is_NOT_Valid(_Resting))
            { return; }

            Track_ForCleanup(_Moving);
            Track_ForCleanup(_Resting);

            utils_transform::Request_HoldReplicatedPose(_Moving, FCk_Time(k_HoldSeconds));
            utils_transform::Request_HoldReplicatedPose(_Resting, FCk_Time(k_HoldSeconds));

            Start_Stage(1);
            Log_Stage(f"spawned; held on the authority moving={utils_transform::Get_IsReplicatedPoseHeld(_Moving)} resting={utils_transform::Get_IsReplicatedPoseHeld(_Resting)}");
            Assert_False(utils_transform::Get_IsReplicatedPoseHeld(_Moving), "server: a hold on the authority's Moving is inert");
            Assert_False(utils_transform::Get_IsReplicatedPoseHeld(_Resting), "server: a hold on the authority's Resting is inert");
            return;
        }

        if (_Stage == 1)
        {
            if (Get_Now() - _StageStartSeconds < k_ClientHoldLeadSeconds)
            { return; }

            utils_replicated_pose_test::Request_Move(_Resting, k_RestingStart + k_RestingOffset, k_RestingRotation);
            Move_Moving();
            _LastMoveSeconds = Get_Now();
            Start_Stage(2);
            Log_Stage("moving");
            return;
        }

        if (Get_Now() - _LastMoveSeconds < k_MoveIntervalSeconds)
        { return; }

        Check_ServerLanded(_Moving);
        Check_ServerLanded(_Resting);

        if (_MovingMovesDone < k_MovingMoves)
        {
            Move_Moving();
            _LastMoveSeconds = Get_Now();
            return;
        }

        Start_Stage(3);
        utils_replicated_pose_test::Request_SetStage(_Moving, 3);
        Log_Stage(f"moves done moving: {Describe(_Moving)} | resting: {Describe(_Resting)}");
        Result.Set(true);
    }

    UFUNCTION()
    private void OnServerDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Log_Stage(f"checks={_ServerChecks} heldChecks={_ServerHeldChecks} maxDev={_ServerMaxDeviationCm :.3}cm/{_ServerMaxDeviationDegrees :.3}deg");
        Assert_Equals_Int(_ServerHeldChecks, 0, "server: the authority's copies never report held");
        Assert_True(_ServerMaxDeviationCm <= k_ToleranceCm && _ServerMaxDeviationDegrees <= k_ToleranceDegrees,
            f"server: every move landed on the authority's copy despite its hold (max deviation {_ServerMaxDeviationCm :.3} cm, {_ServerMaxDeviationDegrees :.3} deg)");
        WaitSeconds(k_ServerHoldSeconds, n"OnServerHeld");
    }

    UFUNCTION()
    private void OnServerHeld(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    private bool Get_DriverAtLatest(const FCk_Handle_Transform& InMover, int32 InMoves)
    {
        const auto Report = utils_replicated_pose_test::Get_Report(InMover);
        if (Report.MoveCount < InMoves)
        { return false; }

        auto DriverLocation = FVector::ZeroVector;
        auto DriverRotation = FRotator::ZeroRotator;
        if (UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(InMover, DriverLocation) == false
            || UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedRotation(InMover, DriverRotation) == false)
        { return false; }

        return DriverLocation.Equals(Report.LatestLocation, k_ToleranceCm)
            && Get_Degrees(DriverRotation, Report.LatestRotation) <= k_ToleranceDegrees;
    }

    private float64 Get_DriverTravelCm(const FCk_Handle_Transform& InMover, FVector InDriverAtHold)
    {
        auto DriverLocation = FVector::ZeroVector;
        UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(InMover, DriverLocation);
        return (DriverLocation - InDriverAtHold).Size();
    }

    private void Sample_Held(const FCk_Handle_Transform& InMover, const FTransform& InHeld)
    {
        if (utils_transform::Get_IsReplicatedPoseHeld(InMover) == false)
        { _NotHeldFrames += 1; }

        const auto DeviationCm = (utils_transform::Get_EntityCurrentLocation(InMover) - InHeld.GetLocation()).Size();
        const auto DeviationDegrees = Get_Degrees(utils_transform::Get_EntityCurrentRotation(InMover), InHeld.GetRotation().Rotator());
        _HeldMaxDeviationCm = Math::Max(_HeldMaxDeviationCm, DeviationCm);
        _HeldMaxDeviationDegrees = Math::Max(_HeldMaxDeviationDegrees, DeviationDegrees);
    }

    private bool Get_IsAtLatest(const FCk_Handle_Transform& InMover)
    {
        const auto Report = utils_replicated_pose_test::Get_Report(InMover);
        return utils_transform::Get_EntityCurrentLocation(InMover).Equals(Report.LatestLocation, k_ToleranceCm)
            && Get_Degrees(utils_transform::Get_EntityCurrentRotation(InMover), Report.LatestRotation) <= k_ToleranceDegrees;
    }

    private void Fail_Client(const FString& InWhat)
    {
        Log_Stage(f"FAILED: {InWhat} | moving: {Describe(_Moving)} | resting: {Describe(_Resting)}");
        FinishFailure(f"client stage {_Stage}: {InWhat}");
    }

    UFUNCTION()
    private void Is_ClientDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        if (_Stage == 0)
        {
            auto Subject = Get_SubjectEntity();
            _Moving = utils_replicated_pose_test::Find(Subject, k_MovingId);
            _Resting = utils_replicated_pose_test::Find(Subject, k_RestingId);
            if (ck::Is_NOT_Valid(_Moving) || ck::Is_NOT_Valid(_Resting))
            { return; }

            if (utils_transform::Get_EntityCurrentLocation(_Moving).Equals(k_MovingStart, k_ToleranceCm) == false
                || utils_transform::Get_EntityCurrentLocation(_Resting).Equals(k_RestingStart, k_ToleranceCm) == false)
            { return; }

            const auto MovingMoves = utils_replicated_pose_test::Get_Report(_Moving).MoveCount;
            const auto RestingMoves = utils_replicated_pose_test::Get_Report(_Resting).MoveCount;
            if (MovingMoves != 0 || RestingMoves != 0)
            { Fail_Client(f"precondition: the copies reached their start poses only after the server had moved them (moves {MovingMoves}/{RestingMoves}); the hold was taken too late, raise k_ClientHoldLeadSeconds"); return; }

            _MovingHeld = utils_transform::Get_EntityCurrentTransform(_Moving);
            _RestingHeld = utils_transform::Get_EntityCurrentTransform(_Resting);
            UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(_Moving, _MovingDriverAtHold);
            UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(_Resting, _RestingDriverAtHold);

            utils_transform::Request_HoldReplicatedPose(_Moving, FCk_Time(k_HoldSeconds));
            utils_transform::Request_HoldReplicatedPose(_Resting, FCk_Time(k_HoldSeconds));

            Start_Stage(1);
            Log_Stage(f"held moving: {Describe(_Moving)} | resting: {Describe(_Resting)}");

            if (utils_transform::Get_IsReplicatedPoseHeld(_Moving) == false || utils_transform::Get_IsReplicatedPoseHeld(_Resting) == false)
            { Fail_Client("Request_HoldReplicatedPose on a copy without authority left it not held"); }
            return;
        }

        if (_Stage == 1)
        {
            _HeldFrames += 1;
            Sample_Held(_Moving, _MovingHeld);
            Sample_Held(_Resting, _RestingHeld);

            const auto ServerDone = utils_replicated_pose_test::Get_Report(_Moving).Stage >= 3;
            if (ServerDone == false || Get_DriverAtLatest(_Moving, k_MovingMoves) == false || Get_DriverAtLatest(_Resting, 1) == false)
            { return; }

            const auto MovingTravel = Get_DriverTravelCm(_Moving, _MovingDriverAtHold);
            const auto RestingTravel = Get_DriverTravelCm(_Resting, _RestingDriverAtHold);
            Log_Stage(f"all moves received heldFrames={_HeldFrames} notHeldFrames={_NotHeldFrames} maxDev={_HeldMaxDeviationCm :.3}cm/{_HeldMaxDeviationDegrees :.3}deg driverTravel={MovingTravel :.1}/{RestingTravel :.1}cm moving: {Describe(_Moving)} | resting: {Describe(_Resting)}");

            if (_NotHeldFrames != 0)
            { Fail_Client(f"a copy reported not held on {_NotHeldFrames} of {_HeldFrames} frames before its release"); return; }

            if (_HeldMaxDeviationCm > k_ToleranceCm || _HeldMaxDeviationDegrees > k_ToleranceDegrees)
            { Fail_Client(f"a held copy moved {_HeldMaxDeviationCm :.3} cm / {_HeldMaxDeviationDegrees :.3} deg while replicated poses arrived"); return; }

            if (MovingTravel < k_MinDriverTravelCm || RestingTravel < k_MinDriverTravelCm)
            { Fail_Client(f"the drivers' latest entries moved only {MovingTravel :.1} / {RestingTravel :.1} cm during the hold, so the hold was not exercised"); return; }

            if (_HeldFrames < k_MinHeldFrames)
            { Fail_Client(f"only {_HeldFrames} held frames were sampled"); return; }

            utils_transform::Request_ReleaseReplicatedPose(_Moving);
            utils_transform::Request_ReleaseReplicatedPose(_Resting);
            Start_Stage(2);
            Log_Stage("released");

            if (utils_transform::Get_IsReplicatedPoseHeld(_Moving) || utils_transform::Get_IsReplicatedPoseHeld(_Resting))
            { Fail_Client("a copy still reports held after Request_ReleaseReplicatedPose"); }
            return;
        }

        if (Get_IsAtLatest(_Moving) && Get_IsAtLatest(_Resting))
        {
            Log_Stage(f"converged after {Get_Now() - _StageStartSeconds :.3}s moving: {Describe(_Moving)} | resting: {Describe(_Resting)}");
            Result.Set(true);
            return;
        }

        if (Get_Now() - _StageStartSeconds > k_ConvergeSeconds)
        { Fail_Client(f"{k_ConvergeSeconds :.1} s after the release a copy is not at its latest replicated pose"); }
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        FinishSuccess();
    }
}
