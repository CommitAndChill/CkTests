// Language=angelscript

//============================================================================
// CK TRANSFORM - NET AUTOMATION TEST: a replicated rotation is eased along the shorter arc
//============================================================================
//
// Three turners whose copies ease replicated rotations on the client (CkTransform_TESTONLY_ReplicatedRotation.as).
// Once the client has each copy at rest on its start pose it tells the server (the Signal cue of
// CkCue/CkAutoTest_Cue_ReplicaOwner_Common.as), and the server turns them:
// - Wrap:   yaw 179 to yaw -179. The client's copy is never more than 2.5 degrees from its start.
// - Pitch:  pitch 80 turned 20 degrees further about the same axis, past straight up (its rotator reads (80, 180, 180)).
//           The copy travels 20 degrees in all (within 0.5) and never leaves that arc by more than 0.5.
// - Tumble: one new rotation every server frame, 1 degree further about the skew axis (1, 1, 1), 150 times. The path
//           crosses yaw 180 and passes within about 7 degrees of straight up. The copy never leaves the arc by more
//           than 0.5 degrees and never steps more than 3 degrees in one frame.
// Every copy comes to rest within 0.5 degrees of its target. Angles are quaternion angles, sampled once per frame.
// Positive control: the server's own turners have no interpolation, only ever hold their start or their target, and end
// exactly on it. The client signals again when it has asserted, so the server keeps the turners until then.
//
// Surface: Ck.Transform.Net.AS_ReplicatedRotation_InterpolatesAlongTheShorterArc
//============================================================================

class UCk_AutoTest_Net_ReplicatedRotation_InterpolatesAlongTheShorterArc : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 25.0f;

    private const int32 k_WrapId = 4201;
    private const int32 k_PitchId = 4202;
    private const int32 k_TumbleId = 4203;

    private const FRotator k_WrapStart = FRotator(0.0, 179.0, 0.0);
    private const FRotator k_WrapTarget = FRotator(0.0, -179.0, 0.0);
    private const FRotator k_PitchStart = FRotator(80.0, 0.0, 0.0);
    // FRotator pitch turns about -Y.
    private const FVector k_PitchAxis = FVector(0.0, -1.0, 0.0);
    private const float64 k_PitchTurnDegrees = 20.0;
    private const FRotator k_TumbleStart = FRotator(70.0, 150.0, 30.0);
    private const FVector k_TumbleAxis = FVector(1.0, 1.0, 1.0);
    private const float64 k_TumbleDegreesPerFrame = 1.0;
    private const int32 k_TumbleFrames = 150;

    private const float64 k_MaxWrapTravelDegrees = 2.5;
    private const float64 k_ArcToleranceDegrees = 0.5;
    private const float64 k_LandToleranceDegrees = 0.5;
    // An eased copy steps 1x the commanded rate while replication delivers at least once per smoothing time (0.5 s)
    // and gap / 0.5 s times it after a longer gap; 3x is the headroom. Stepping Euler angles across yaw 180 moves
    // 358 * dt / 0.5 s in a frame (about 12 degrees at 60 fps).
    // LOAD-SENSITIVE: a replication gap over 1.5 s lets a correct copy catch up faster than 3 degrees per frame;
    // reds under load as a per-frame step above 3 degrees with no arc excess.
    private const float64 k_MaxTumbleDegreesPerFrame = 3.0;
    private const float64 k_AtStartDegrees = 0.05;
    private const float64 k_ExactDegrees = 0.01;
    private const int32 k_RestFrames = 3;
    // Fewer moving frames and the samples could have missed a sweep; holds while a frame is under a third of the
    // smoothing time.
    private const int32 k_MinMovingFrames = 3;
    private const int32 k_PollBudget = 20000;

    private const FVector k_WrapLocation = FVector(0.0, 0.0, 200.0);
    private const FVector k_PitchLocation = FVector(0.0, 300.0, 200.0);
    private const FVector k_TumbleLocation = FVector(0.0, -300.0, 200.0);

    private FCk_Handle_Transform _Wrap;
    private FCk_Handle_Transform _Pitch;
    private FCk_Handle_Transform _Tumble;

    private FCk_TESTONLY_ReplicatedRotation_Track _WrapTrack;
    private FCk_TESTONLY_ReplicatedRotation_Track _PitchTrack;
    private FCk_TESTONLY_ReplicatedRotation_Track _TumbleTrack;

    private bool _IsServer = false;
    private int64 _LastFrame = -1;
    private int32 _TumbleStep = 0;
    private int32 _ServerOffPoseSamples = 0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _IsServer = utils_net::Get_HasAuthority(Subject);

        if (_IsServer == false)
        {
            WaitUntil(n"Is_ClientAtStart", n"OnClientAtStart", k_PollBudget);
            return;
        }

        Spawn(Subject, k_WrapId, k_WrapLocation, k_WrapStart);
        Spawn(Subject, k_PitchId, k_PitchLocation, k_PitchStart);
        Spawn(Subject, k_TumbleId, k_TumbleLocation, k_TumbleStart);
        WaitUntil(n"Is_ClientReady", n"OnClientReady", k_PollBudget);
    }

    private void Spawn(FCk_Handle& InOwner, int32 InId, FVector InLocation, FRotator InRotation)
    {
        auto Params = FCk_TESTONLY_ReplicatedRotation_TurnerParams(InId, InLocation, InRotation);
        utils_entity_script::Request_SpawnEntity(InOwner, UCk_TESTONLY_ReplicatedRotation_Turner_EntityScript, Params);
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

    private FQuat Get_PitchTarget() const
    {
        return FQuat(k_PitchAxis, Math::DegreesToRadians(k_PitchTurnDegrees)) * k_PitchStart.Quaternion();
    }

    private FQuat Get_TumbleRotation(int32 InStep) const
    {
        const auto Angle = Math::DegreesToRadians(k_TumbleDegreesPerFrame * float64(InStep));
        return FQuat(k_TumbleAxis.GetSafeNormal(), Angle) * k_TumbleStart.Quaternion();
    }

    private int32 Get_SignalCount()
    {
        return utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity());
    }

    private float64 Get_Degrees(FQuat InA, FQuat InB)
    {
        return utils_replicated_rotation_test::Get_Degrees(InA, InB);
    }

    private void Log_Line(const FString& InWhat)
    {
        const auto Machine = _IsServer ? "Server" : "Client";
        Log(f"[ReplicatedRotationTest-{Machine}] frame={utils_stats::Get_FrameCount()} {InWhat}");
    }

    //------------------------------------------------------------------------
    // Server
    //------------------------------------------------------------------------

    private void Find_OnServer(FCk_Handle_Transform& InOutTurner, int32 InId)
    {
        if (ck::IsValid(InOutTurner))
        { return; }

        InOutTurner = utils_replicated_rotation_test::Find(Get_SubjectEntity(), InId);
        if (ck::IsValid(InOutTurner))
        { Track_ForCleanup(InOutTurner); }
    }

    UFUNCTION()
    private void Is_ClientReady(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Find_OnServer(_Wrap, k_WrapId);
        Find_OnServer(_Pitch, k_PitchId);
        Find_OnServer(_Tumble, k_TumbleId);
        Result.Set(ck::IsValid(_Wrap) && ck::IsValid(_Pitch) && ck::IsValid(_Tumble) && Get_SignalCount() >= 1);
    }

    UFUNCTION()
    private void OnClientReady(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Assert_True(utils_transform_interpolation::Has(_Wrap) == false && utils_transform_interpolation::Has(_Pitch) == false
            && utils_transform_interpolation::Has(_Tumble) == false, "server: its own turners do not interpolate");

        utils_replicated_rotation_test::Request_Turn(_Wrap, k_WrapTarget.Quaternion());
        utils_replicated_rotation_test::Request_Turn(_Pitch, Get_PitchTarget());
        Log_Line("wrap and pitch turned, tumbling");
        WaitUntil(n"Is_Tumbled", n"OnTumbled", k_PollBudget);
    }

    // Positive control: the authority applies a rotation outright, so a turned turner is only ever at its start or its
    // target.
    private void Check_ServerHolds()
    {
        const auto Wrap = utils_replicated_rotation_test::Get_Rotation(_Wrap);
        const auto Pitch = utils_replicated_rotation_test::Get_Rotation(_Pitch);
        const auto WrapOnPose = Get_Degrees(Wrap, k_WrapStart.Quaternion()) <= k_ExactDegrees || Get_Degrees(Wrap, k_WrapTarget.Quaternion()) <= k_ExactDegrees;
        const auto PitchOnPose = Get_Degrees(Pitch, k_PitchStart.Quaternion()) <= k_ExactDegrees || Get_Degrees(Pitch, Get_PitchTarget()) <= k_ExactDegrees;
        if (WrapOnPose == false || PitchOnPose == false)
        { _ServerOffPoseSamples += 1; }
    }

    UFUNCTION()
    private void Is_Tumbled(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        Check_ServerHolds();
        _TumbleStep += 1;
        utils_replicated_rotation_test::Request_Turn(_Tumble, Get_TumbleRotation(_TumbleStep));
        Result.Set(_TumbleStep >= k_TumbleFrames);
    }

    UFUNCTION()
    private void OnTumbled(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Log_Line(f"tumbled {_TumbleStep} steps");
        WaitUntil(n"Is_ClientDone", n"OnClientDone", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        Check_ServerHolds();
        Result.Set(Get_SignalCount() >= 2);
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto Wrap = Get_Degrees(utils_replicated_rotation_test::Get_Rotation(_Wrap), k_WrapTarget.Quaternion());
        const auto Pitch = Get_Degrees(utils_replicated_rotation_test::Get_Rotation(_Pitch), Get_PitchTarget());
        const auto Tumble = Get_Degrees(utils_replicated_rotation_test::Get_Rotation(_Tumble), Get_TumbleRotation(k_TumbleFrames));
        Log_Line(f"done offPose={_ServerOffPoseSamples} wrap={Wrap :.4} pitch={Pitch :.4} tumble={Tumble :.4}");

        Assert_True(_ServerOffPoseSamples == 0, f"server: a turner was between its start and its target on {_ServerOffPoseSamples} frames");
        Assert_True(Wrap <= k_ExactDegrees, f"server: the wrap turner is {Wrap :.4} degrees off its target");
        Assert_True(Pitch <= k_ExactDegrees, f"server: the pitch turner is {Pitch :.4} degrees off its target");
        Assert_True(Tumble <= k_ExactDegrees, f"server: the tumble turner is {Tumble :.4} degrees off its last rotation");
        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    // False when the copy is found without interpolation, which is a broken fixture rather than a finding.
    private bool Find_OnClient(FCk_Handle_Transform& InOutTurner, FCk_TESTONLY_ReplicatedRotation_Track& InOutTrack,
        int32 InId, FQuat InStart, FQuat InTarget)
    {
        if (ck::IsValid(InOutTurner))
        { return true; }

        InOutTurner = utils_replicated_rotation_test::Find(Get_SubjectEntity(), InId);
        if (ck::Is_NOT_Valid(InOutTurner))
        { return true; }

        if (utils_transform_interpolation::Has(InOutTurner) == false)
        { return false; }

        InOutTrack.Begin(InStart, InTarget, utils_replicated_rotation_test::Get_Rotation(InOutTurner), utils_stats::Get_FrameCount());
        return true;
    }

    private void Sample_All()
    {
        const auto Frame = utils_stats::Get_FrameCount();
        _WrapTrack.Sample(utils_replicated_rotation_test::Get_Rotation(_Wrap), Frame);
        _PitchTrack.Sample(utils_replicated_rotation_test::Get_Rotation(_Pitch), Frame);
        _TumbleTrack.Sample(utils_replicated_rotation_test::Get_Rotation(_Tumble), Frame);
    }

    UFUNCTION()
    private void Is_ClientAtStart(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        const auto Found = Find_OnClient(_Wrap, _WrapTrack, k_WrapId, k_WrapStart.Quaternion(), k_WrapTarget.Quaternion())
            && Find_OnClient(_Pitch, _PitchTrack, k_PitchId, k_PitchStart.Quaternion(), Get_PitchTarget())
            && Find_OnClient(_Tumble, _TumbleTrack, k_TumbleId, Get_TumbleRotation(0), Get_TumbleRotation(k_TumbleFrames));
        if (Found == false)
        { FinishFailure("client: a turner's copy has no TransformInterpolation (fixture)"); return; }

        if (ck::Is_NOT_Valid(_Wrap) || ck::Is_NOT_Valid(_Pitch) || ck::Is_NOT_Valid(_Tumble))
        { return; }

        Sample_All();
        Result.Set(_WrapTrack.Get_IsRestingNear(_WrapTrack.Start, k_AtStartDegrees, k_RestFrames)
            && _PitchTrack.Get_IsRestingNear(_PitchTrack.Start, k_AtStartDegrees, k_RestFrames)
            && _TumbleTrack.Get_IsRestingNear(_TumbleTrack.Start, k_AtStartDegrees, k_RestFrames));
    }

    UFUNCTION()
    private void OnClientAtStart(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto Frame = utils_stats::Get_FrameCount();
        _WrapTrack.Begin(_WrapTrack.Start, _WrapTrack.Target, utils_replicated_rotation_test::Get_Rotation(_Wrap), Frame);
        _PitchTrack.Begin(_PitchTrack.Start, _PitchTrack.Target, utils_replicated_rotation_test::Get_Rotation(_Pitch), Frame);
        _TumbleTrack.Begin(_TumbleTrack.Start, _TumbleTrack.Target, utils_replicated_rotation_test::Get_Rotation(_Tumble), Frame);

        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        Log_Line("at start, signalled");
        WaitUntil(n"Is_ClientLanded", n"OnClientLanded", k_PollBudget);
    }

    // At most 1 degree separates the last two tumble rotations, so resting within 0.5 of the last one means it arrived.
    UFUNCTION()
    private void Is_ClientLanded(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(false);

        if (Get_IsNewFrame() == false || IsFinished())
        { return; }

        Sample_All();
        Result.Set(_WrapTrack.MovingFrames > 0 && _WrapTrack.Get_IsRestingNear(_WrapTrack.Target, k_LandToleranceDegrees, k_RestFrames)
            && _PitchTrack.MovingFrames > 0 && _PitchTrack.Get_IsRestingNear(_PitchTrack.Target, k_LandToleranceDegrees, k_RestFrames)
            && _TumbleTrack.MovingFrames > 0 && _TumbleTrack.Get_IsRestingNear(_TumbleTrack.Target, k_LandToleranceDegrees, k_RestFrames));
    }

    UFUNCTION()
    private void OnClientLanded(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Log_Line(f"wrap {_WrapTrack.Format()}");
        Log_Line(f"pitch {_PitchTrack.Format()}");
        Log_Line(f"tumble {_TumbleTrack.Format()}");

        Assert_True(_WrapTrack.MaxTravelDegrees <= k_MaxWrapTravelDegrees,
            f"client wrap: the copy went {_WrapTrack.MaxTravelDegrees :.2} degrees from its start for a 2 degree turn (limit {k_MaxWrapTravelDegrees})");
        Assert_True(_PitchTrack.TotalTravelDegrees <= k_PitchTurnDegrees + k_ArcToleranceDegrees
            && _PitchTrack.TotalTravelDegrees >= k_PitchTurnDegrees - k_ArcToleranceDegrees,
            f"client pitch: the copy travelled {_PitchTrack.TotalTravelDegrees :.2} degrees for a {k_PitchTurnDegrees} degree turn");
        Assert_True(_PitchTrack.MaxArcExcessDegrees <= k_ArcToleranceDegrees,
            f"client pitch: the copy left the arc by {_PitchTrack.MaxArcExcessDegrees :.2} degrees");
        Assert_True(_TumbleTrack.MaxArcExcessDegrees <= k_ArcToleranceDegrees,
            f"client tumble: the copy left the arc by {_TumbleTrack.MaxArcExcessDegrees :.2} degrees");
        Assert_True(_TumbleTrack.MaxDegreesPerFrame <= k_MaxTumbleDegreesPerFrame,
            f"client tumble: the copy stepped {_TumbleTrack.MaxDegreesPerFrame :.2} degrees in one frame for {k_TumbleDegreesPerFrame} commanded (limit {k_MaxTumbleDegreesPerFrame})");
        Assert_True(_WrapTrack.MovingFrames >= k_MinMovingFrames && _PitchTrack.MovingFrames >= k_MinMovingFrames,
            f"client: the copies moved on too few frames to sample the path (wrap {_WrapTrack.MovingFrames}, pitch {_PitchTrack.MovingFrames}, need {k_MinMovingFrames})");

        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        FinishSuccess();
    }
}
