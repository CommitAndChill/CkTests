// Language=angelscript

//============================================================================
// CK CUE - NET AUTOMATION TEST: A CUE SENT IN THE FRAME ITS OWNER IS DESTROYED
//============================================================================
//
// The server spawns one Replicates owner and waits until the client reports
// (a ServerOnly Signal cue at the subject) that it holds the replica. In one
// frame the server then fires one Reliable and one Unreliable
// ServerAndAllClients cue at the owner and requests the owner's destruction.
// Each cue counts itself on the test entity of its machine, which outlives
// the owner. Asserted on both transports: each machine ran each cue at most
// once, the owner is gone on each machine, and no ensure fired. The counts
// are logged, not asserted ([CueThenDestroy-server] / [CueThenDestroy-client]),
// so the two transports can be compared under ck.Cue.SendOnOwnerDriver 0 and 1.
// The spawn processor cancels a spawn whose owner is pending destroy, so the
// server is expected to log zero runs.
// Ensures are counted with utils_ensure::Get_EnsureCount(), which is process-wide.
//
// Fixtures: CkAutoTest_Cue_ReplicaOwner_Common.as.
// Surface: Ck.Cue.Net.AS_Cue_SentInTheFrameItsOwnerIsDestroyed
//============================================================================

class UCk_AutoTest_Net_Cue_SentInTheFrameItsOwnerIsDestroyed : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 30.0f;

    // A poll budget above any frame budget: the harness polls twice a frame.
    private const int32 k_PollBudget = 6000;

    private bool _IsServer = false;
    private FString _Machine = "client";
    private int32 _EnsuresBefore = 0;
    private FCk_Handle _Recorder;
    private FCk_Handle _Owner;
    private FString _LastWaitState;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _IsServer = utils_net::Get_HasAuthority(Subject);
        _EnsuresBefore = utils_ensure::Get_EnsureCount();
        _Recorder = InHandle;
        utils_entity_tag::Add(_Recorder, constants_autotest_cue_relay_message::k_RecorderTag);

        if (_IsServer)
        {
            _Machine = "server";
            auto Pending = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_QuietOwner_EntityScript, FInstancedStruct());
            Pending.Promise_OnConstructed(FCk_Delegate_EntityScript_Constructed(this, n"OnOwnerConstructed"));

            WaitUntil(n"Is_ClientReady", n"OnClientReady", k_PollBudget);
            return;
        }

        WaitUntil(n"Is_ClientHoldsReplica", n"OnClientHoldsReplica", k_PollBudget);
    }

    private FString Get_State()
    {
        const auto Record = utils_autotest_cue_relay_message::Get_OutlivesOwnerRecord(_Recorder);
        const auto Owners = utils_autotest_cue_replica_owner::Get_Owners(Get_SubjectEntity()).Num();
        const auto SendOnOwnerDriver = System::GetConsoleVariableIntValue("ck.Cue.SendOnOwnerDriver");
        return f"reliable={Record.Reliable} unreliable={Record.Unreliable} ownerValid={ck::IsValid(_Owner)} ownersHere={Owners} signals={utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity())} sendOnOwnerDriver={SendOnOwnerDriver}";
    }

    private void Note_WaitState(const FString& InWait)
    {
        const auto State = f"{InWait}: {Get_State()}";
        if (State == _LastWaitState)
        { return; }

        _LastWaitState = State;
        Log(f"[CueThenDestroy-{_Machine}] waiting on {State}");
    }

    private bool Get_OwnerGone()
    {
        return ck::Is_NOT_Valid(_Owner) && utils_autotest_cue_replica_owner::Get_Owners(Get_SubjectEntity()).Num() == 0;
    }

    private void Assert_Invariants()
    {
        const auto Record = utils_autotest_cue_relay_message::Get_OutlivesOwnerRecord(_Recorder);
        const auto State = Get_State();
        Log(f"[CueThenDestroy-{_Machine}] {State} frame={utils_stats::Get_FrameCount()}");
        Assert_True(Record.Reliable <= 1, f"the {_Machine} ran the Reliable cue at most once ({State})");
        Assert_True(Record.Unreliable <= 1, f"the {_Machine} ran the Unreliable cue at most once ({State})");
        Assert_True(Get_OwnerGone(), f"the owner is gone on the {_Machine} ({State})");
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
    private void Is_ClientReady(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the client reporting the replica");
        Result.Set(utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity()) >= 1);
    }

    UFUNCTION()
    private void OnClientReady(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        _Owner = utils_autotest_cue_relay_message::Get_SingleOwner(Get_SubjectEntity());
        if (ck::Is_NOT_Valid(_Owner))
        { FinishFailure(f"the server does not hold exactly one owner ({Get_State()})"); return; }

        const auto CueName = utils_autotest_cue_relay_message::Get_OutlivesOwnerCueName();
        utils_autotest_cue_relay_message::Request_Probe(_Owner, CueName, ECk_Cue_ReliabilityPolicy::Reliable, FCk_Handle(),
            ECk_Cue_MulticastPolicy::ServerAndAllClients);
        utils_autotest_cue_relay_message::Request_Probe(_Owner, CueName, ECk_Cue_ReliabilityPolicy::Unreliable, FCk_Handle(),
            ECk_Cue_MulticastPolicy::ServerAndAllClients);
        auto Owner = _Owner;
        utils_entity_lifetime::Request_DestroyEntity(Owner);

        Log(f"[CueThenDestroy-server] sent both cues and destroyed the owner at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ServerOwnerGone", n"OnServerOwnerGone", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ServerOwnerGone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the owner being gone on the server");
        Result.Set(Get_OwnerGone());
    }

    UFUNCTION()
    private void OnServerOwnerGone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Assert_Invariants();
        WaitUntil(n"Is_ClientFinished", n"OnClientFinished", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientFinished(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the client reporting it has asserted");
        Result.Set(utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity()) >= 2);
    }

    UFUNCTION()
    private void OnClientFinished(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0,
            "no ensure fired on any machine while a cue was sent in the frame its owner was destroyed");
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
        _Owner = utils_autotest_cue_relay_message::Get_SingleOwner(Get_SubjectEntity());
        Result.Set(ck::IsValid(_Owner));
    }

    UFUNCTION()
    private void OnClientHoldsReplica(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        Log(f"[CueThenDestroy-client] reported the replica at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ClientOwnerGone", n"OnClientOwnerGone", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientOwnerGone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the owner's replica being gone");
        Result.Set(Get_OwnerGone());
    }

    UFUNCTION()
    private void OnClientOwnerGone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        Assert_Invariants();
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0, "no ensure fired on the client");
        FinishSuccess();
    }
}
