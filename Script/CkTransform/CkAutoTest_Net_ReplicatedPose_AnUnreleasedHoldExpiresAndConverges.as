// Language=angelscript

//============================================================================
// CK TRANSFORM - NET AUTOMATION TEST: a replicated pose hold nobody releases expires by itself and converges
//============================================================================
//
// One interpolating mover. A machine without authority holds its copy with a k_LeaseSeconds lease once it reaches the
// authority's start pose, and never releases it. The server moves it once, k_ClientHoldLeadSeconds after it exists, so
// the move arrives while the copy is held. The copy does not move while held, the hold reports itself gone no earlier
// than k_LeaseSeconds after it was taken (the lease logs one Log-level line naming the entity), and within
// k_ConvergeSeconds of that the copy is at the server's pose.
// A client that finds the mover only after the move, or sees the move arrive only after the lease expired, fails naming
// that precondition: neither run would exercise a pose held across the expiry.
//
// Surface: Ck.Transform.Net.AS_ReplicatedPose_AnUnreleasedHoldExpiresAndConverges
//============================================================================

class UCk_AutoTest_Net_ReplicatedPose_AnUnreleasedHoldExpiresAndConverges : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 20.0f;

    private const int32 k_MoverId = 4503;
    private const FVector k_Start = FVector(0.0, -600.0, 200.0);
    private const FVector k_Target = FVector(250.0, -450.0, 320.0);
    private const FRotator k_TargetRotation = FRotator(0.0, 80.0, 0.0);

    private const float64 k_ToleranceCm = 1.0;
    private const float64 k_ToleranceDegrees = 1.0;

    private const float32 k_ClientHoldLeadSeconds = 1.5f;
    private const float32 k_LeaseSeconds = 3.0f;
    // The lease counts frame deltas and the test observes it on the next frame: allow for float error only below the
    // lease, and for slow frames above it.
    private const float64 k_EarlyExpirySlackSeconds = 0.05;
    private const float64 k_LateExpirySlackSeconds = 1.0;
    private const float32 k_ConvergeSeconds = 1.0f;
    private const float32 k_ServerHoldSeconds = 6.0f;
    private const int32 k_PollBudget = 20000;

    private FCk_Handle_Transform _Mover;

    private bool _IsServer = false;
    private int32 _Stage = 0;
    private int64 _LastFrame = -1;
    private float64 _StageStartSeconds = 0.0;

    // Client
    private FTransform _Held;
    private float64 _HoldSeconds = 0.0;
    private float64 _ExpirySeconds = 0.0;
    private bool _ArrivedWhileHeld = false;
    private int32 _HeldFrames = 0;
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

        auto Params = FCk_TESTONLY_ReplicatedPose_MoverParams(k_MoverId, ECk_Transform_ReplicatedPosePolicy::AlwaysApplied,
            ECk_TESTONLY_ReplicatedPose_ConstructAttach::None, k_Start);
        Params.Interpolates = true;
        utils_entity_script::Request_SpawnEntity(Subject, UCk_TESTONLY_ReplicatedPose_Mover_EntityScript, Params);
        WaitUntil(n"Is_ServerDone", n"OnServerDone", k_PollBudget);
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

    private FString Describe()
    {
        const auto Report = utils_replicated_pose_test::Get_Report(_Mover);
        auto DriverLocation = FVector::ZeroVector;
        const auto HasLocation = UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(_Mover, DriverLocation);
        return f"pose={utils_transform::Get_EntityCurrentLocation(_Mover)} rotation={utils_transform::Get_EntityCurrentRotation(_Mover)} "
            + f"held={utils_transform::Get_IsReplicatedPoseHeld(_Mover)} moves={Report.MoveCount} latest={Report.LatestLocation} "
            + f"latestRotation={Report.LatestRotation} driver={HasLocation}:{DriverLocation}";
    }

    //------------------------------------------------------------------------
    // Server
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Is_ServerDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        if (_Stage == 0)
        {
            _Mover = utils_replicated_pose_test::Find(Get_SubjectEntity(), k_MoverId);
            if (ck::Is_NOT_Valid(_Mover))
            { return; }

            Track_ForCleanup(_Mover);
            Start_Stage(1);
            Log_Stage("spawned");
            return;
        }

        if (Get_Now() - _StageStartSeconds < k_ClientHoldLeadSeconds)
        { return; }

        utils_replicated_pose_test::Request_Move(_Mover, k_Target, k_TargetRotation);
        Start_Stage(2);
        Log_Stage("moved once");
        Result.Set(true);
    }

    UFUNCTION()
    private void OnServerDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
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

    private bool Get_DriverAtTarget()
    {
        auto DriverLocation = FVector::ZeroVector;
        return UCk_Utils_AutoTest_ReplicatedPose_UE::TryGet_ReplicatedLocation(_Mover, DriverLocation)
            && DriverLocation.Equals(k_Target, k_ToleranceCm);
    }

    private void Fail_Client(const FString& InWhat)
    {
        Log_Stage(f"FAILED: {InWhat} | {Describe()}");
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
            _Mover = utils_replicated_pose_test::Find(Get_SubjectEntity(), k_MoverId);
            if (ck::Is_NOT_Valid(_Mover) || utils_transform::Get_EntityCurrentLocation(_Mover).Equals(k_Start, k_ToleranceCm) == false)
            { return; }

            const auto Moves = utils_replicated_pose_test::Get_Report(_Mover).MoveCount;
            if (Moves != 0)
            { Fail_Client(f"precondition: the copy reached its start pose only after the server had moved it ({Moves} moves); raise k_ClientHoldLeadSeconds"); return; }

            _Held = utils_transform::Get_EntityCurrentTransform(_Mover);
            utils_transform::Request_HoldReplicatedPose(_Mover, FCk_Time(k_LeaseSeconds));
            _HoldSeconds = Get_Now();
            Start_Stage(1);
            Log_Stage(f"held for {k_LeaseSeconds :.2}s, never released: {Describe()}");

            if (utils_transform::Get_IsReplicatedPoseHeld(_Mover) == false)
            { Fail_Client("Request_HoldReplicatedPose on a copy without authority left it not held"); }
            return;
        }

        const auto SinceHold = Get_Now() - _HoldSeconds;

        if (_Stage == 1)
        {
            if (utils_transform::Get_IsReplicatedPoseHeld(_Mover))
            {
                _HeldFrames += 1;
                _HeldMaxDeviationCm = Math::Max(_HeldMaxDeviationCm, (utils_transform::Get_EntityCurrentLocation(_Mover) - _Held.GetLocation()).Size());
                _HeldMaxDeviationDegrees = Math::Max(_HeldMaxDeviationDegrees,
                    Get_Degrees(utils_transform::Get_EntityCurrentRotation(_Mover), _Held.GetRotation().Rotator()));

                if (Get_DriverAtTarget())
                { _ArrivedWhileHeld = true; }

                if (SinceHold > k_LeaseSeconds + k_LateExpirySlackSeconds)
                { Fail_Client(f"the hold is still in place {SinceHold :.3} s after a {k_LeaseSeconds :.2} s lease"); }
                return;
            }

            _ExpirySeconds = SinceHold;
            Start_Stage(2);
            Log_Stage(f"expired after {_ExpirySeconds :.3}s heldFrames={_HeldFrames} arrivedWhileHeld={_ArrivedWhileHeld} maxDev={_HeldMaxDeviationCm :.3}cm/{_HeldMaxDeviationDegrees :.3}deg {Describe()}");

            if (_ArrivedWhileHeld == false)
            { Fail_Client("precondition: the server's move did not reach the driver while the copy was held, so the expiry released nothing; lengthen k_LeaseSeconds"); return; }

            if (_ExpirySeconds < float64(k_LeaseSeconds) - k_EarlyExpirySlackSeconds)
            { Fail_Client(f"the hold expired after {_ExpirySeconds :.3} s, before its {k_LeaseSeconds :.2} s lease"); return; }

            if (_HeldMaxDeviationCm > k_ToleranceCm || _HeldMaxDeviationDegrees > k_ToleranceDegrees)
            { Fail_Client(f"the held copy moved {_HeldMaxDeviationCm :.3} cm / {_HeldMaxDeviationDegrees :.3} deg before the lease expired"); }
            return;
        }

        const auto AtTarget = utils_transform::Get_EntityCurrentLocation(_Mover).Equals(k_Target, k_ToleranceCm)
            && Get_Degrees(utils_transform::Get_EntityCurrentRotation(_Mover), k_TargetRotation) <= k_ToleranceDegrees;

        if (AtTarget)
        {
            Log_Stage(f"converged {Get_Now() - _StageStartSeconds :.3}s after the expiry {Describe()}");
            if (utils_transform::Get_IsReplicatedPoseHeld(_Mover))
            { Fail_Client("the copy reports held again after its lease expired"); return; }

            Result.Set(true);
            return;
        }

        if (Get_Now() - _StageStartSeconds > k_ConvergeSeconds)
        { Fail_Client(f"{k_ConvergeSeconds :.1} s after the lease expired the copy is not at the server's pose {k_Target} {k_TargetRotation}"); }
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        FinishSuccess();
    }
}
