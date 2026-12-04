// Language=angelscript

//============================================================================
// CK CUE - NET AUTOMATION TEST: A CUE FIRED AT AN OWNER IN ITS FIRST REPLICATED FRAME RUNS ON THE CLIENT
//============================================================================
//
// The server spawns one Replicates owner per frame under the subject. Each
// owner's authority fires a Reliable and an Unreliable ServerAndAllClients cue
// at itself in its own DoBeginPlay, so the cue RPC can reach the client before
// the owner's replica has been built from its driver. Both cues must run on
// every owner's replica after the replica has constructed, and no ensure may
// fire on any machine.
// Ensures are counted with utils_ensure::Get_EnsureCount(), which is process-wide.
//
// Fixtures: CkAutoTest_Cue_ReplicaOwner_Common.as.
// Surface: Ck.Cue.Net.AS_Cue_ReachesAnOwnerReplicatedInTheSameFrame
//============================================================================

class UCk_AutoTest_Net_Cue_ReachesAnOwnerReplicatedInTheSameFrame : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 20.0f;

    private const int32 k_Owners = 10;
    // A poll budget above any frame budget: the harness polls twice a frame.
    private const int32 k_PollBudget = 6000;
    private const float32 k_ServerHoldSeconds = 3.0f;

    private bool _IsServer = false;
    private int64 _LastFrame = -1;
    private int32 _Spawned = 0;
    private int32 _EnsuresBefore = 0;
    private int32 _BeforeOwnerConstructed = 0;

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

        OutState = f"owners={Owners.Num()} withBothCues={Done} beforeOwnerConstructed={_BeforeOwnerConstructed}";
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
            auto Pending = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_ReplicaOwner_EntityScript, FInstancedStruct());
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
        Log(f"[CueReplicaOwner-server] both cues ran on all {k_Owners} owners at frame {utils_stats::Get_FrameCount()}");
        WaitSeconds(k_ServerHoldSeconds, n"OnServerHeld");
    }

    UFUNCTION()
    private void OnServerHeld(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0,
            "no ensure fired on any machine while the cues reached owners replicated in the same frame");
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
        Result.Set(Get_AllOwnersRanBothCues(State));
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto State = FString();
        Get_AllOwnersRanBothCues(State);
        Log(f"[CueReplicaOwner-client] {State} at frame {utils_stats::Get_FrameCount()}");
        Assert_Equals_Int(_BeforeOwnerConstructed, 0, "every cue began after its replica owner had constructed");
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0, "no ensure fired on the client");
        FinishSuccess();
    }
}
