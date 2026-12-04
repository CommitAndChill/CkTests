// Language=angelscript

//============================================================================
// CK CUE - NET AUTOMATION TEST: A CLIENT'S SERVERANDOTHERCLIENTS CUE SKIPS THAT CLIENT
//============================================================================
//
// The server spawns one Replicates owner. Once the client holds its replica,
// the client fires one Reliable and one Unreliable ServerAndOtherClients cue
// at it. The client runs neither locally when sending, and the server
// multicasts each with the sender's PlayerState as the excluded player. The
// server must run each once. Once it has, it fires a Reliable
// ServerAndAllClients Signal cue at the same owner; on arrival the client must
// have run neither cue. The client signals the server (ServerOnly, at the
// subject) once it has asserted, so the server keeps the owner until then.
// No ensure may fire on any machine.
// Ensures are counted with utils_ensure::Get_EnsureCount(), which is process-wide.
//
// Fixtures: CkAutoTest_Cue_ReplicaOwner_Common.as.
// Surface: Ck.Cue.Net.AS_Cue_SkipsTheClientThatSentIt
//============================================================================

class UCk_AutoTest_Net_Cue_SkipsTheClientThatSentIt : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 30.0f;

    // A poll budget above any frame budget: the harness polls twice a frame.
    private const int32 k_PollBudget = 6000;

    private bool _IsServer = false;
    private FString _Machine = "client";
    private int32 _EnsuresBefore = 0;
    private FString _LastWaitState;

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
            _Machine = "server";
            auto Pending = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_QuietOwner_EntityScript, FInstancedStruct());
            Pending.Promise_OnConstructed(FCk_Delegate_EntityScript_Constructed(this, n"OnOwnerConstructed"));

            WaitUntil(n"Is_ServerRan", n"OnServerRan", k_PollBudget);
            return;
        }

        WaitUntil(n"Is_ClientHoldsReplica", n"OnClientHoldsReplica", k_PollBudget);
    }

    private FCk_Handle Get_Owner()
    {
        return utils_autotest_cue_relay_message::Get_SingleOwner(Get_SubjectEntity());
    }

    private FString Get_State()
    {
        auto Owner = Get_Owner();
        const auto Record = utils_autotest_cue_replica_owner::Get_Record(Owner);
        return f"owner={ck::IsValid(Owner)} reliable={Record.Reliable} unreliable={Record.Unreliable} doneSignals={utils_autotest_cue_relay_message::Get_SignalCount(Owner)} subjectSignals={utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity())}";
    }

    private void Note_WaitState(const FString& InWait)
    {
        const auto State = f"{InWait}: {Get_State()}";
        if (State == _LastWaitState)
        { return; }

        _LastWaitState = State;
        Log(f"[CueSkipsSender-{_Machine}] waiting on {State}");
    }

    //------------------------------------------------------------------------
    // Server
    //------------------------------------------------------------------------

    UFUNCTION()
    private void OnOwnerConstructed(FCk_Handle_EntityScript InEntityScriptHandle)
    {
        Track_ForCleanup(InEntityScriptHandle);
    }

    UFUNCTION()
    private void Is_ServerRan(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("both client cues running on the server");
        const auto Record = utils_autotest_cue_replica_owner::Get_Record(Get_Owner());
        Result.Set(Record.Reliable >= 1 && Record.Unreliable >= 1);
    }

    UFUNCTION()
    private void OnServerRan(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_Owner(), ECk_Cue_MulticastPolicy::ServerAndAllClients);
        const auto ServerState = Get_State();
        Log(f"[CueSkipsSender-server] {ServerState}; sent the done signal at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ClientFinished", n"OnClientFinished", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientFinished(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the client reporting it has asserted");
        Result.Set(utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity()) >= 1);
    }

    UFUNCTION()
    private void OnClientFinished(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto Record = utils_autotest_cue_replica_owner::Get_Record(Get_Owner());
        const auto State = Get_State();
        Assert_Equals_Int(Record.Reliable, 1, f"the server ran the client's Reliable ServerAndOtherClients cue once ({State})");
        Assert_Equals_Int(Record.Unreliable, 1, f"the server ran the client's Unreliable ServerAndOtherClients cue once ({State})");
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0,
            "no ensure fired on any machine while a client's ServerAndOtherClients cues were relayed");
        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Is_ClientHoldsReplica(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the owner's replica");
        Result.Set(ck::IsValid(Get_Owner()));
    }

    UFUNCTION()
    private void OnClientHoldsReplica(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto Owner = Get_Owner();
        utils_cue_generic::Request_ExecuteCue(Owner,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Reliable"),
            FInstancedStruct(), ECk_Cue_ReliabilityPolicy::Reliable, ECk_Cue_MulticastPolicy::ServerAndOtherClients);
        utils_cue_generic::Request_ExecuteCue(Owner,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Unreliable"),
            FInstancedStruct(), ECk_Cue_ReliabilityPolicy::Unreliable, ECk_Cue_MulticastPolicy::ServerAndOtherClients);

        Log(f"[CueSkipsSender-client] sent both cues at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ClientToldDone", n"OnClientToldDone", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientToldDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the server's done signal on the owner's replica");
        Result.Set(utils_autotest_cue_relay_message::Get_SignalCount(Get_Owner()) >= 1);
    }

    UFUNCTION()
    private void OnClientToldDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);

        const auto Record = utils_autotest_cue_replica_owner::Get_Record(Get_Owner());
        const auto State = Get_State();
        Log(f"[CueSkipsSender-client] {State} at frame {utils_stats::Get_FrameCount()}");
        Assert_Equals_Int(Record.Reliable, 0, f"the client that sent the Reliable ServerAndOtherClients cue did not run it ({State})");
        Assert_Equals_Int(Record.Unreliable, 0, f"the client that sent the Unreliable ServerAndOtherClients cue did not run it ({State})");
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0, "no ensure fired on the client");
        FinishSuccess();
    }
}
