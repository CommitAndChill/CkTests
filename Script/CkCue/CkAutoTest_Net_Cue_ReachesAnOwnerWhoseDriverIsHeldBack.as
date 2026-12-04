// Language=angelscript

//============================================================================
// CK CUE - NET AUTOMATION TEST: A CUE REACHES AN OWNER WHOSE DRIVER ARRIVES AFTER THE CUE WAS SENT
//============================================================================
//
// The server spawns Replicates owners whose spawn params carry a large string,
// so each owner's replication driver is sent over many packets while the cues
// its authority fires in its own DoBeginPlay are sent at once. A cue that
// travels apart from its owner reaches the client before the owner's driver
// exists there and is lost. Every owner's replica must run both cues once it
// has constructed, and no ensure may fire on any machine.
// Ensures are counted with utils_ensure::Get_EnsureCount(), which is process-wide.
//
// Fixtures: CkAutoTest_Cue_ReplicaOwner_Common.as.
// Surface: Ck.Cue.Net.AS_Cue_ReachesAnOwnerWhoseDriverIsHeldBack
//============================================================================

class UCk_AutoTest_Net_Cue_ReachesAnOwnerWhoseDriverIsHeldBack : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 30.0f;

    private const int32 k_Owners = 3;
    // Below the Iris string limit (65535 / 3 characters) and many packets long.
    private const int32 k_BallastCharacters = 16000;
    // A poll budget above any frame budget: the harness polls twice a frame.
    private const int32 k_PollBudget = 6000;
    // Frames a client waits for the cues once every owner has constructed. A cue that travels with its
    // owner runs within a frame or two of construction; a lost one never runs.
    private const int32 k_ClientGraceFrames = 120;
    private const float32 k_ServerHoldSeconds = 3.0f;

    private bool _IsServer = false;
    private int64 _LastFrame = -1;
    private int32 _Spawned = 0;
    private int32 _EnsuresBefore = 0;
    private int32 _BeforeOwnerConstructed = 0;
    private int64 _AllConstructedFrame = -1;
    private FString _Ballast;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _IsServer = utils_net::Get_HasAuthority(Subject);
        _EnsuresBefore = utils_ensure::Get_EnsureCount();

        if (_IsServer)
        {
            for (auto Index = 0; Index < k_BallastCharacters; ++Index)
            { _Ballast += "x"; }

            WaitUntil(n"Is_ServerDone", n"OnServerDone", k_PollBudget);
            return;
        }

        WaitUntil(n"Is_ClientDone", n"OnClientDone", k_PollBudget);
    }

    private bool Get_IsNewFrame()
    {
        const auto Frame = utils_stats::Get_FrameCount();
        if (Frame == _LastFrame)
        { return false; }

        _LastFrame = Frame;
        return true;
    }

    private bool Get_AllOwnersRanBothCues(FString& OutState)
    {
        auto Owners = utils_autotest_cue_replica_owner::Get_Owners(Get_SubjectEntity());
        auto Done = 0;
        _BeforeOwnerConstructed = 0;
        for (auto Owner : Owners)
        {
            const auto Record = utils_autotest_cue_replica_owner::Get_Record(Owner);
            if (Record.Reliable >= 1 && Record.Unreliable >= 1)
            { Done += 1; }
            _BeforeOwnerConstructed += Record.BeforeOwnerConstructed;
        }

        OutState = f"owners={Owners.Num()}/{k_Owners} withBothCues={Done} beforeOwnerConstructed={_BeforeOwnerConstructed}";
        return Owners.Num() == k_Owners && Done == k_Owners;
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

        if (_Spawned < k_Owners)
        {
            auto Subject = Get_SubjectEntity();
            auto Pending = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_HeldBackOwner_EntityScript,
                UCk_AutoTestCue_HeldBackOwner_EntityScript::Params(_Ballast));
            Pending.Promise_OnConstructed(FCk_Delegate_EntityScript_Constructed(this, n"OnOwnerConstructed"));
            _Spawned += 1;
            return;
        }

        auto State = FString();
        Result.Set(Get_AllOwnersRanBothCues(State));
    }

    UFUNCTION()
    private void OnOwnerConstructed(FCk_Handle_EntityScript InEntityScriptHandle)
    {
        Track_ForCleanup(InEntityScriptHandle);
    }

    UFUNCTION()
    private void OnServerDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Log(f"[CueHeldBackOwner-server] both cues ran on all {k_Owners} owners at frame {utils_stats::Get_FrameCount()}");
        WaitSeconds(k_ServerHoldSeconds, n"OnServerHeld");
    }

    UFUNCTION()
    private void OnServerHeld(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0,
            "no ensure fired on any machine while the cues reached owners whose drivers were held back");
        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Is_ClientDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        auto State = FString();
        if (Get_AllOwnersRanBothCues(State))
        { Result.Set(true); return; }

        if (utils_autotest_cue_replica_owner::Get_Owners(Get_SubjectEntity()).Num() < k_Owners)
        { return; }

        const auto Frame = utils_stats::Get_FrameCount();
        if (_AllConstructedFrame < 0)
        { _AllConstructedFrame = Frame; }

        Result.Set(Frame - _AllConstructedFrame >= k_ClientGraceFrames);
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto State = FString();
        const auto AllRan = Get_AllOwnersRanBothCues(State);
        Log(f"[CueHeldBackOwner-client] {State} at frame {utils_stats::Get_FrameCount()}");
        Assert_True(AllRan, f"every owner's replica ran both cues within {k_ClientGraceFrames} frames of constructing ({State})");
        Assert_Equals_Int(_BeforeOwnerConstructed, 0, f"every cue began after its replica owner had constructed ({State})");
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0, "no ensure fired on the client");
        FinishSuccess();
    }
}
