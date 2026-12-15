// Language=angelscript

//============================================================================
// CK DYNAMIC - NET AUTOMATION TEST: A CARRIER WHOSE TARGET ARRIVES LATER RESOLVES LATER
//============================================================================
//
// A replicated dynamic-fragment carrier on the subject (root actor X) holds a handle to a
// replicated entity B whose replication driver lives on a DIFFERENT root actor Y
// (ACk_AutoTest_TESTONLY_LateRelevantRoot). Y is not always relevant and the server spawns it
// far away, so the filled carrier reaches the client while B's driver does not exist there.
// The server moves Y in only after a hold, and never touches the carrier again.
//
// Client verdict, with no second host push: the filled carrier lands with B unresolved (else
// the ordering was not produced: a harness failure), then the handle becomes valid and a
// carrier rep-notify fires that sees it valid. Iris must re-apply the carrier once B's driver
// exists here, which needs the handle serializer to report its object reference.
//
// Server control: B is valid, has a replication driver, and is held in the carrier for the
// whole client window (B is destroyed only when the server leg finishes).
//
// Surface: Ck.Dynamic.Net.AS_DynamicFragment_DriverCarrierLateTargetResolves
//============================================================================

class UCk_AutoTest_Net_DynamicFragment_DriverCarrierLateTargetResolves : UCk_AutoTest_NetBase
{
    // WaitUntil fails at 0.9 * this; every PIE world ends at about 30 s.
    default _TimeoutSeconds = 28.0f;

    private const int32 kNoFrameBudget = 1000000;
    private const float kAwayDistance = 200000.0f;

    // LOAD-SENSITIVE: an ordering lever, not a wait for an outcome. The filled carrier must reach the
    // client before Y is moved in; under heavy load it reds as "harness: ... ordering was not produced".
    private const float kHoldAwaySeconds = 3.0f;
    private const float kClientBudgetSeconds = 12.0f;
    private const float kServerHoldSeconds = 14.0f;

    private float _StartSeconds = 0.0f;

    // Server
    private ACk_AutoTest_TESTONLY_LateRelevantRoot _ServerRoot;
    private FCk_Handle_PendingEntityScript _PendingB;
    private FCk_Handle_TESTONLY_Subordinate _ServerB;
    private float _FilledSeconds = -1.0f;
    private float _MovedInSeconds = -1.0f;

    // Client
    private int32 _Notifies = 0;
    private int32 _ValidNotifies = 0;
    private float _FilledSeenSeconds = -1.0f;
    private bool _FirstFilledHandleValid = false;
    private bool _RootPresentAtFirstFill = false;
    private float _RootSeenSeconds = -1.0f;
    private float _ResolvedSeconds = -1.0f;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        _StartSeconds = float(System::GetGameTimeInSeconds());

        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        if (Subject.Has_Fragment(FCk_Fragment_TESTONLY_LateTargetCarrier) == false)
        { Subject.Add_Fragment(FCk_Fragment_TESTONLY_LateTargetCarrier(), ECk_Replication::Replicates); }

        if (utils_net::Get_HasAuthority(Subject))
        {
            _ServerRoot = Cast<ACk_AutoTest_TESTONLY_LateRelevantRoot>(SpawnActor(
                ACk_AutoTest_TESTONLY_LateRelevantRoot, FVector(kAwayDistance, 0.0f, 0.0f), FRotator::ZeroRotator));
            if (ck::Is_NOT_Valid(_ServerRoot))
            { FinishFailure("server: the late-relevant root actor failed to spawn"); return; }

            _ServerRoot.EntityBridge.Promise_OnEntityReady(
                FCk_Delegate_EntityBridge_OnEntityReady(this, n"OnServerRootReady"));
            return;
        }

        if (ck::IsValid(Find_Root()))
        { FinishFailure("harness: B's root actor was already on the client at its first frame" + Describe_Client()); return; }

        Subject.BindTo_OnRepNotify(FCk_Fragment_TESTONLY_LateTargetCarrier,
            FCk_DynamicFragment_OnRepNotify(this, n"OnRepNotify"));
        WaitUntil(n"Check_ClientDone", n"OnClientDone", kNoFrameBudget);
    }

    private float Get_ElapsedSeconds() const
    { return float(System::GetGameTimeInSeconds()) - _StartSeconds; }

    private ACk_AutoTest_TESTONLY_LateRelevantRoot Find_Root()
    {
        auto Actors = TArray<AActor>();
        Gameplay::GetAllActorsOfClass(ACk_AutoTest_TESTONLY_LateRelevantRoot, Actors);
        if (Actors.Num() == 0)
        { return nullptr; }
        return Cast<ACk_AutoTest_TESTONLY_LateRelevantRoot>(Actors[0]);
    }

    private FCk_Fragment_TESTONLY_LateTargetCarrier Get_Carrier()
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject) || Subject.Has_Fragment(FCk_Fragment_TESTONLY_LateTargetCarrier) == false)
        { return FCk_Fragment_TESTONLY_LateTargetCarrier(); }
        return Subject.Get_Fragment(FCk_Fragment_TESTONLY_LateTargetCarrier);
    }

    //------------------------------------------------------------------------
    // Server
    //------------------------------------------------------------------------

    UFUNCTION()
    private void OnServerRootReady(AActor InActor, FCk_Handle InEntity)
    {
        if (IsFinished()) { return; }
        if (ck::Is_NOT_Valid(InEntity))
        { FinishFailure("server: the late-relevant root bridged no entity"); return; }

        _PendingB = utils_entity_script::Request_SpawnEntity(
            InEntity, UBb_AutoTest_TESTONLY_Subordinate_EntityScript, FInstancedStruct());
        utils_pending_entity_script::Promise_OnConstructed(
            _PendingB, FCk_Delegate_EntityScript_Constructed(this, n"OnSubordinateConstructed"));
    }

    UFUNCTION()
    private void OnSubordinateConstructed(FCk_Handle_EntityScript InEntityScriptHandle)
    {
        _PendingB = FCk_Handle_PendingEntityScript();
        if (IsFinished()) { return; }
        Track_ForCleanup(FCk_Handle(InEntityScriptHandle));

        _ServerB = InEntityScriptHandle.As_TESTONLY_Subordinate(ECk_SanityCheck::UnChecked);
        if (ck::Is_NOT_Valid(_ServerB))
        { FinishFailure("server (control): B did not resolve to FCk_Handle_TESTONLY_Subordinate"); return; }

        if (utils_entity_replication_driver::Has(FCk_Handle(_ServerB)) == false)
        { FinishFailure("server (control): B has no replication driver, so its handle would cross as null"); return; }

        auto Subject = Get_SubjectEntity();
        auto& Carrier = Subject.AddOrGet_Fragment(FCk_Fragment_TESTONLY_LateTargetCarrier);
        Carrier.Fill = 1;
        Carrier.Handle = _ServerB;
        Subject.Request_MarkReplicationDirty(FCk_Fragment_TESTONLY_LateTargetCarrier);
        _FilledSeconds = Get_ElapsedSeconds();

        WaitUntil(n"Check_ServerHoldDone", n"OnServerHoldDone", kNoFrameBudget);
    }

    UFUNCTION()
    private void Check_ServerHoldDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        const auto Elapsed = Get_ElapsedSeconds();
        if (_MovedInSeconds < 0.0f && Elapsed >= _FilledSeconds + kHoldAwaySeconds)
        {
            _ServerRoot.SetActorLocation(FVector::ZeroVector);
            _MovedInSeconds = Elapsed;
        }
        Result.Set(Elapsed >= kServerHoldSeconds);
    }

    UFUNCTION()
    private void OnServerHoldDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        const auto Carrier = Get_Carrier();
        if (ck::Is_NOT_Valid(_ServerB) || utils_entity_replication_driver::Has(FCk_Handle(_ServerB)) == false)
        { FinishFailure("server (control): B lost its validity or its replication driver during the client window"); return; }
        if (Carrier.Fill != 1 || (FCk_Handle(Carrier.Handle) == FCk_Handle(_ServerB)) == false)
        { FinishFailure("server (control): the carrier no longer holds B"); return; }

        FinishSuccess();
    }

    //------------------------------------------------------------------------
    // Client
    //------------------------------------------------------------------------

    private bool Get_BExistsHere()
    {
        auto Root = Find_Root();
        if (ck::Is_NOT_Valid(Root))
        { return false; }

        auto RootEntity = utils_entity_bridge::TryGet_Entity(Root);
        if (ck::Is_NOT_Valid(RootEntity))
        { return false; }

        for (auto Dependent : utils_entity_lifetime::Get_LifetimeDependents(RootEntity))
        {
            if (ck::IsValid(Dependent.As_TESTONLY_Subordinate(ECk_SanityCheck::UnChecked)))
            { return true; }
        }
        return false;
    }

    private void Observe()
    {
        const auto Elapsed = Get_ElapsedSeconds();
        if (_RootSeenSeconds < 0.0f && ck::IsValid(Find_Root()))
        { _RootSeenSeconds = Elapsed; }

        const auto Carrier = Get_Carrier();
        if (Carrier.Fill == 1 && _FilledSeenSeconds < 0.0f)
        {
            _FilledSeenSeconds = Elapsed;
            _FirstFilledHandleValid = ck::IsValid(Carrier.Handle);
            _RootPresentAtFirstFill = ck::IsValid(Find_Root());
        }
        if (_ResolvedSeconds < 0.0f && ck::IsValid(Carrier.Handle))
        { _ResolvedSeconds = Elapsed; }
    }

    UFUNCTION()
    private void OnRepNotify(FCk_Handle InHandle, FCk_DynamicFragment_RepNotifyInfo InInfo)
    {
        _Notifies++;
        Observe();
        if (ck::IsValid(Get_Carrier().Handle))
        { _ValidNotifies++; }
    }

    private FString Describe_Client()
    {
        const auto Carrier = Get_Carrier();
        return f" [carrier fill={Carrier.Fill} handleValid={ck::IsValid(Carrier.Handle)}"
            + f" BExistsOnClient={Get_BExistsHere()} rootSeen t={_RootSeenSeconds}"
            + f" filledSeen t={_FilledSeenSeconds} firstFilledHandleValid={_FirstFilledHandleValid}"
            + f" rootPresentAtFirstFill={_RootPresentAtFirstFill} resolved t={_ResolvedSeconds}"
            + f" notifies={_Notifies} notifiesWithValidHandle={_ValidNotifies} t={Get_ElapsedSeconds()}]";
    }

    UFUNCTION()
    private void Check_ClientDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Result = OutResult;
        Observe();
        Result.Set((_ResolvedSeconds >= 0.0f && _ValidNotifies > 0) || Get_ElapsedSeconds() > kClientBudgetSeconds);
    }

    UFUNCTION()
    private void OnClientDone(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        Observe();

        const FString State = Describe_Client();
        Print("[LateTargetCarrierNetRow] client" + State);

        if (_FilledSeenSeconds < 0.0f)
        { FinishFailure("client: the filled carrier never arrived" + State); return; }

        if (_RootPresentAtFirstFill || _FirstFilledHandleValid)
        { FinishFailure("harness: B's root reached the client with or before the filled carrier, so the late-target ordering was not produced" + State); return; }

        if (_ResolvedSeconds < 0.0f)
        { FinishFailure("client: the carrier's handle to B never became valid after B arrived, and nothing re-applied the carrier" + State); return; }

        if (_ValidNotifies == 0)
        { FinishFailure("client: the carrier's handle became valid but no carrier rep-notify saw it" + State); return; }

        FinishSuccess();
    }
}
