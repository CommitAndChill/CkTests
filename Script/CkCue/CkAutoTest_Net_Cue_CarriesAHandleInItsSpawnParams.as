// Language=angelscript

//============================================================================
// CK CUE - NET AUTOMATION TEST: A CUE CARRIES A HANDLE IN ITS SPAWN PARAMS
//============================================================================
//
// The server spawns two Replicates owners, A and B, and waits until the client
// reports (a ServerOnly Signal cue at the subject) that it has both replicas.
// It then fires at A one Reliable and one Unreliable ServerAndAllClients cue
// whose spawn params carry a handle to B. On each machine each cue must run
// once on A and receive a valid handle that is that machine's B. The client
// signals again once it has asserted, so the server keeps both owners until
// then. No ensure may fire on any machine.
// Ensures are counted with utils_ensure::Get_EnsureCount(), which is process-wide.
//
// Fixtures: CkAutoTest_Cue_ReplicaOwner_Common.as.
// Surface: Ck.Cue.Net.AS_Cue_CarriesAHandleInItsSpawnParams
//============================================================================

class UCk_AutoTest_Net_Cue_CarriesAHandleInItsSpawnParams : UCk_AutoTest_NetBase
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
        if (_IsServer)
        { _Machine = "server"; }
        _EnsuresBefore = utils_ensure::Get_EnsureCount();

        if (_IsServer)
        {
            auto PendingA = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_QuietOwner_EntityScript, FInstancedStruct());
            PendingA.Promise_OnConstructed(FCk_Delegate_EntityScript_Constructed(this, n"OnOwnerConstructed"));
            auto PendingB = utils_entity_script::Request_SpawnEntity(Subject, UCk_AutoTestCue_HandleTarget_EntityScript, FInstancedStruct());
            PendingB.Promise_OnConstructed(FCk_Delegate_EntityScript_Constructed(this, n"OnOwnerConstructed"));

            WaitUntil(n"Is_ClientReady", n"OnClientReady", k_PollBudget);
            return;
        }

        WaitUntil(n"Is_ClientHoldsBothReplicas", n"OnClientHoldsBothReplicas", k_PollBudget);
    }

    private FCk_Handle Get_A()
    {
        return utils_autotest_cue_relay_message::Get_SingleOwner(Get_SubjectEntity());
    }

    private FCk_Handle Get_B()
    {
        return utils_autotest_cue_relay_message::Get_Single(Get_SubjectEntity(), constants_autotest_cue_relay_message::k_HandleTargetTag);
    }

    private FString Get_State()
    {
        const auto Record = utils_autotest_cue_relay_message::Get_CarriedHandleRecord(Get_A());
        return f"a={ck::IsValid(Get_A())} b={ck::IsValid(Get_B())} signals={utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity())} {utils_autotest_cue_relay_message::Format(Record)}";
    }

    private void Note_WaitState(const FString& InWait)
    {
        const auto State = f"{InWait}: {Get_State()}";
        if (State == _LastWaitState)
        { return; }

        _LastWaitState = State;
        Log(f"[CueCarriedHandle-{_Machine}] waiting on {State}");
    }

    private bool Get_BothCuesRan()
    {
        const auto Record = utils_autotest_cue_relay_message::Get_CarriedHandleRecord(Get_A());
        return Record.Reliable >= 1 && Record.Unreliable >= 1;
    }

    private void Assert_BothCuesSawB(const FString& InMachine)
    {
        const auto Record = utils_autotest_cue_relay_message::Get_CarriedHandleRecord(Get_A());
        const auto State = Get_State();
        Assert_Equals_Int(Record.Reliable, 1, f"the Reliable cue ran once on the {InMachine}'s A ({State})");
        Assert_Equals_Int(Record.Unreliable, 1, f"the Unreliable cue ran once on the {InMachine}'s A ({State})");
        Assert_Equals_Int(Record.ReliableSawTarget, 1, f"the Reliable cue's handle was valid and was the {InMachine}'s B ({State})");
        Assert_Equals_Int(Record.UnreliableSawTarget, 1, f"the Unreliable cue's handle was valid and was the {InMachine}'s B ({State})");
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
        Note_WaitState("the client reporting both replicas");
        Result.Set(utils_autotest_cue_relay_message::Get_SignalCount(Get_SubjectEntity()) >= 1);
    }

    UFUNCTION()
    private void OnClientReady(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto A = Get_A();
        auto B = Get_B();
        if (ck::Is_NOT_Valid(A) || ck::Is_NOT_Valid(B))
        { FinishFailure(f"the server does not hold exactly one A and one B ({Get_State()})"); return; }

        const auto CueName = utils_autotest_cue_relay_message::Get_CarriedHandleCueName();
        utils_autotest_cue_relay_message::Request_Probe(A, CueName, ECk_Cue_ReliabilityPolicy::Reliable, B,
            ECk_Cue_MulticastPolicy::ServerAndAllClients);
        utils_autotest_cue_relay_message::Request_Probe(A, CueName, ECk_Cue_ReliabilityPolicy::Unreliable, B,
            ECk_Cue_MulticastPolicy::ServerAndAllClients);

        Log(f"[CueCarriedHandle-server] sent both cues at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ServerRan", n"OnServerRan", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ServerRan(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("both cues running on the server's A");
        Result.Set(Get_BothCuesRan());
    }

    UFUNCTION()
    private void OnServerRan(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto ServerState = Get_State();
        Log(f"[CueCarriedHandle-server] {ServerState} at frame {utils_stats::Get_FrameCount()}");
        Assert_BothCuesSawB("server");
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
            "no ensure fired on any machine while a cue carried a handle in its spawn params");
        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Is_ClientHoldsBothReplicas(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("the replicas of A and B");
        Result.Set(ck::IsValid(Get_A()) && ck::IsValid(Get_B()));
    }

    UFUNCTION()
    private void OnClientHoldsBothReplicas(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        Log(f"[CueCarriedHandle-client] reported both replicas at frame {utils_stats::Get_FrameCount()}");
        WaitUntil(n"Is_ClientRan", n"OnClientRan", k_PollBudget);
    }

    UFUNCTION()
    private void Is_ClientRan(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Note_WaitState("both cues running on the client's A");
        Result.Set(Get_BothCuesRan());
    }

    UFUNCTION()
    private void OnClientRan(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        utils_autotest_cue_relay_message::Request_Signal(Get_SubjectEntity(), ECk_Cue_MulticastPolicy::ServerOnly);
        const auto ClientState = Get_State();
        Log(f"[CueCarriedHandle-client] {ClientState} at frame {utils_stats::Get_FrameCount()}");
        Assert_BothCuesSawB("client");
        Assert_Equals_Int(utils_ensure::Get_EnsureCount() - _EnsuresBefore, 0, "no ensure fired on the client");
        FinishSuccess();
    }
}
