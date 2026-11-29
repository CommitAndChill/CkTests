// Language=angelscript

//============================================================================
// CK DYNAMIC - NET AUTOMATION TEST: a script processor answers for the world that owns its registry
//============================================================================
//
// Every world stamps a request on its own test entity; that world's
// UCk_TESTONLY_ScriptProcessor_RecordsItsWorld answers it with what it sees from inside
// the processor (CkDynamic_TESTONLY_WorldRecordProcessor.as). On the server AND on the
// client the processor's GetWorld() must be that world, System::IsServer() must match the
// world's role, and Gameplay::GetPlayerController(0) must be a controller of that world.
// In a one-process multi-world PIE a processor without its own world falls back to the
// first world with a game instance and answers for the host.
//
// Surface: Ck.Dynamic.Net.AS_ScriptProcessor_WorldIsOwningWorld
//============================================================================

class UCk_AutoTest_Net_ScriptProcessor_WorldIsOwningWorld : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 15.0f;

    private const int32 k_PollBudget = 2000;

    private FCk_Handle _Probe;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _Probe = InHandle;
        _Probe.AddOrGet_Fragment(FCk_TESTONLY_ScriptProcessorWorld_Request);

        WaitUntil(n"Is_Recorded", n"OnRecorded", k_PollBudget);
    }

    UFUNCTION()
    private void Is_Recorded(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Result.Set(_Probe.Has_Fragment(FCk_TESTONLY_ScriptProcessorWorld_Record));
    }

    UFUNCTION()
    private void OnRecorded(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity gone before the record was read"); return; }

        const bool IsServer = utils_net::Get_HasAuthority(Subject);
        FString Machine = "client";
        if (IsServer)
        { Machine = "server"; }

        auto OwnWorld = utils_entity_lifetime::Get_WorldForEntity(_Probe);
        const auto& Record = _Probe.Get_Fragment(FCk_TESTONLY_ScriptProcessorWorld_Record);

        auto ProcessorWorld = Record.ProcessorWorld.Get();
        auto PlayerControllerWorld = Record.PlayerControllerWorld.Get();

        const FString OwnWorldName = Get_WorldName(OwnWorld);
        const FString ProcessorWorldName = Get_WorldName(ProcessorWorld);
        const FString PlayerControllerWorldName = Get_WorldName(PlayerControllerWorld);

        const bool ProcessorWorldIsOwn = OwnWorld != nullptr && ProcessorWorld == OwnWorld;
        const bool IsServerMatches = Record.ProcessorIsServer == IsServer;
        const bool PlayerControllerWorldIsOwn = OwnWorld != nullptr && PlayerControllerWorld == OwnWorld;
        const bool HasPlayerController = Record.HasPlayerController;
        const bool RecordedIsServer = Record.ProcessorIsServer;

        Log(f"[ScriptProcessorWorldTest-{Machine}] own world {OwnWorldName}; processor GetWorld() {ProcessorWorldName}; processor IsServer {RecordedIsServer}; player controller found {HasPlayerController}, its world {PlayerControllerWorldName}");

        Assert_True(ProcessorWorldIsOwn,
            f"{Machine}: the script processor's GetWorld() is {ProcessorWorldName}, expected its own world {OwnWorldName}");
        Assert_True(IsServerMatches,
            f"{Machine}: the script processor's System::IsServer() is {RecordedIsServer}, expected {IsServer}");
        Assert_True(HasPlayerController,
            f"{Machine}: Gameplay::GetPlayerController(0) from the script processor returned none");
        Assert_True(PlayerControllerWorldIsOwn,
            f"{Machine}: Gameplay::GetPlayerController(0) from the script processor is in {PlayerControllerWorldName}, expected {OwnWorldName}");

        FinishSuccess();
    }

    private FString Get_WorldName(UWorld InWorld) const
    {
        if (InWorld == nullptr)
        { return "none"; }

        return InWorld.GetPathName();
    }
}
