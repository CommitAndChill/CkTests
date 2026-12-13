// Language=angelscript

//============================================================================
// CK ISKM RENDERER - AUTOMATION TEST: THE CROWD IS THE LAST WRITER OF A COSMETIC
//============================================================================
//
// A crowd member drags its registered cosmetics to its baked socket every
// frame. The crowd writes an unowned cosmetic transform directly, and queues a
// request when the cosmetic already has queued transform requests, so that the
// crowd pose still lands last.
//
//   1. Two cosmetics ride the same socket of a member that moves every frame.
//   2. The contested one also gets a Request_SetTransform to a far pose every
//      frame, queued before the crowd advances.
//   3. At the start of every frame, both cosmetics sit on the pose the crowd
//      resolved in the previous frame. A direct write on the contested one
//      would be overwritten by the queued far pose.
//   4. The quiet one fires OnUpdate every frame it moves. A write whose updated
//      tag does not reach the consumers would move it silently, and its
//      renderer instance would never follow.
//============================================================================

class UCk_AutoTest_IskmRenderer_BatchedCrowdCosmeticLastWriter : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 15.0f;

    private ACk_Iskm_BatchedCrowd_Actor _Crowd;
    private FCk_Handle_Transform _Quiet;
    private FCk_Handle_Transform _Contested;

    private int64 _LastFrame = 0;
    private int32 _Frames = 0;
    private int32 _QuietUpdates = 0;

    private const FName Socket = n"head";
    private const int32 FrameCount = 20;
    // The first frames only register the cosmetics and reach the first crowd advance.
    private const int32 WarmupFrames = 3;
    private const float32 ToleranceCm = 0.1f;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        auto LocalHandle = InHandle;

        auto Collection = iskm_assets::AnimCollection_Demo();
        if (ck::Is_NOT_Valid(Collection))
        {
            FinishFailure("iskm_assets::AnimCollection_Demo() invalid - registry may need regeneration.");
            return;
        }

        _Crowd = UCk_Utils_IskmBatched_UE::Debug_SpawnScatteredCrowd(
            Collection, FTransform(), 1, 100.0f, 2000.0f, 0, 1.0f);
        if (ck::Is_NOT_Valid(_Crowd))
        {
            FinishFailure("Debug_SpawnScatteredCrowd should return a valid crowd actor");
            return;
        }

        FTransform SocketWorld;
        if (UCk_Utils_IskmBatched_UE::TryGet_CrowdMemberSocketTransform(_Crowd, 0, Socket, SocketWorld) == false)
        {
            FinishFailure(f"the demo collection must bake the [{Socket}] socket for this test to mean anything");
            return;
        }

        _Quiet = Create_Cosmetic(LocalHandle);
        _Contested = Create_Cosmetic(LocalHandle);

        utils_transform::BindTo_OnUpdate(_Quiet, FCk_Delegate_Transform_OnUpdate(this, n"OnQuietUpdated"));

        UCk_Utils_IskmBatched_UE::Register_CrowdMemberCosmetic(_Crowd, 0, _Quiet, Socket, FTransform::Identity);
        UCk_Utils_IskmBatched_UE::Register_CrowdMemberCosmetic(_Crowd, 0, _Contested, Socket, FTransform::Identity);

        utils_timer::Create_Tick(LocalHandle, FCk_Delegate_Timer(this, n"OnTick"));
    }

    // The crowd is an actor, so the sweep of the test's entities does not reach it.
    UFUNCTION(BlueprintOverride)
    void DoEndPlay(FCk_Handle InHandle)
    {
        if (ck::IsValid(_Crowd))
        { _Crowd.DestroyActor(); }
    }

    private FCk_Handle_Transform Create_Cosmetic(FCk_Handle InOwner)
    {
        auto Owner = InOwner;
        auto Cosmetic = utils_entity_lifetime::Request_CreateEntity(Owner);
        return utils_transform::Add(Cosmetic, FTransform::Identity, ECk_Replication::DoesNotReplicate);
    }

    UFUNCTION()
    private void OnQuietUpdated(FCk_Handle_Transform InHandle, FTransform InTransform)
    {
        _QuietUpdates++;
    }

    UFUNCTION()
    private void OnTick(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        const auto Frame = utils_time::Get_FrameCounter();
        if (Frame <= _LastFrame) { return; }

        _LastFrame = Frame;
        _Frames++;

        if (_Frames > WarmupFrames)
        {
            FTransform SocketWorld;
            UCk_Utils_IskmBatched_UE::TryGet_CrowdMemberSocketTransform(_Crowd, 0, Socket, SocketWorld);
            const auto Expected = SocketWorld.GetLocation();

            const auto Quiet = utils_transform::Get_EntityCurrentLocation(_Quiet);
            const auto Contested = utils_transform::Get_EntityCurrentLocation(_Contested);

            if (Quiet.Equals(Expected, ToleranceCm) == false)
            {
                FinishFailure(f"frame {_Frames}: the quiet cosmetic must sit on the member socket; expected {Expected}, got {Quiet}");
                return;
            }

            if (Contested.Equals(Expected, ToleranceCm) == false)
            {
                FinishFailure(f"frame {_Frames}: the crowd pose must land after an earlier same-frame request; expected {Expected}, got {Contested}");
                return;
            }
        }

        if (_Frames >= FrameCount)
        {
            Assert_True(_QuietUpdates >= FrameCount - WarmupFrames,
                f"a cosmetic that moves every frame must report every move (updates={_QuietUpdates}, frames={_Frames})");
            FinishSuccess();
            return;
        }

        UCk_Utils_IskmBatched_UE::Set_CrowdMemberTransform(_Crowd, 0, FTransform(FVector(10.0f * _Frames, 0.0f, 0.0f)));
        utils_transform::Request_SetTransform(_Contested, FTransform(FVector(9000.0f, 9000.0f, 9000.0f)));
    }
}
