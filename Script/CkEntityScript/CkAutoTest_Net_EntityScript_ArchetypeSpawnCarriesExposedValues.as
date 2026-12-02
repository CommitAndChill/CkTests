// Language=angelscript

//============================================================================
// CK ENTITY SCRIPT - NET AUTOMATION TEST: an archetype spawn carries the archetype's exposed values to a client
//============================================================================
//
// The server builds an archetype of a replicated script, sets its ExposeOnSpawn members away from their class
// defaults, and spawns it under an ActorRelay channel through Request_SpawnEntity_Archetype with EMPTY spawn params,
// the call a placed ACk_EntitySpawner_UE makes. A client rebuilds a replicated script from its class default plus the
// spawn params it receives, so each world passes only when its copy held the archetype's exposed values at
// DoConstruct. Server (control): the authority builds from the archetype itself.
//
// Surface: Ck.EntityScript.Net.AS_EntityScript_ArchetypeSpawnCarriesExposedValues
//============================================================================

class UCk_AutoTest_Net_EntityScript_ArchetypeSpawnCarriesExposedValues : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 25.0f;

    private const int32 kPollBudget = 100000;
    private const float kMaxSeconds = 8.0f;
    // LOAD-SENSITIVE: the server keeps its spawn alive this long so the client can read its replicated copy; under
    // heavy load a client slower than this reds as "no copy of the script arrived".
    private const float kServerHoldSeconds = 10.0f;
    private const int32 kPlacedValue = 4217;
    private const float kLocationTolerance = 0.01f;
    private const float kRotationToleranceDegrees = 0.01f;

    private FCk_Handle _ContextEntity;
    private FCk_Handle_PendingActorRelay _PendingChannel;
    private UCk_TESTONLY_ArchetypeSpawnParams_EntityScript _Archetype;
    private FTransform _PlacedTransform;
    private UTexture2D _PlacedAsset;
    private float _WaitStartTime = -1.0f;
    private float _ServerCheckedTime = -1.0f;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        _ContextEntity = InHandle;

        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject not found - harness misconfigured?"); return; }

        _PlacedAsset = Cast<UTexture2D>(LoadObject(this, "/Engine/EngineResources/DefaultTexture.DefaultTexture"));
        if (ck::Is_NOT_Valid(_PlacedAsset))
        { FinishFailure("the engine default texture failed to load"); return; }

        _PlacedTransform = FTransform(FRotator(0.0f, 63.5f, 0.0f), FVector(1530.25f, -742.5f, 88.0f), FVector(1.0f, 1.0f, 1.0f));

        if (utils_net::Get_HasAuthority(Subject) == false)
        {
            Start_Wait();
            return;
        }

        _Archetype = Cast<UCk_TESTONLY_ArchetypeSpawnParams_EntityScript>(
            NewObject(this, UCk_TESTONLY_ArchetypeSpawnParams_EntityScript));
        _Archetype.SpawnTransform = _PlacedTransform;
        _Archetype.ExposedValue = kPlacedValue;
        _Archetype.ExposedAsset = _PlacedAsset;

        _PendingChannel = utils_actor_relay::Request_AcquireChannel(GameplayTags::ActorRelay_Generic);
        _PendingChannel.Promise_OnAcquired(FCk_Delegate_ActorRelay_Acquired(this, n"OnChannelAcquired"));
    }

    UFUNCTION()
    private void OnChannelAcquired(FCk_ActorRelay_ChannelResult InResult)
    {
        _PendingChannel = FCk_Handle_PendingActorRelay();

        auto Owner = InResult.Get_ChannelEntity();
        if (ck::Is_NOT_Valid(Owner))
        { FinishFailure("server: ActorRelay channel acquired but its entity is invalid"); return; }

        auto Pending = utils_entity_script::Request_SpawnEntity_Archetype(Owner, _Archetype, FInstancedStruct());
        auto Spawned = Pending.Get_EntityUnderConstruction();
        if (ck::Is_NOT_Valid(Spawned))
        { FinishFailure("server: the archetype spawn returned no entity"); return; }

        Track_ForCleanup(Spawned);
        utils_context_owner::Request_OverrideToSelf(Spawned);

        Start_Wait();
    }

    // The predicate also gives up on its own after kMaxSeconds so the continuation can print what this world holds.
    private void Start_Wait()
    {
        _WaitStartTime = System::GetGameTimeInSeconds();
        WaitUntil(n"Check_Constructed", n"OnConstructedOrGaveUp", kPollBudget, kMaxSeconds + 5.0f);
    }

    UFUNCTION()
    private void Check_Constructed(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        auto Script = Find_Script();
        Res.Set((Script != nullptr && Script.HasConstructed)
            || System::GetGameTimeInSeconds() - _WaitStartTime >= kMaxSeconds);
    }

    UFUNCTION()
    private void OnConstructedOrGaveUp(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        const bool IsServer = utils_net::Get_HasAuthority(Get_SubjectEntity());
        const FString Machine = IsServer ? "server (control)" : "client";
        const FString Placed = f"placed archetype: location {_PlacedTransform.GetLocation().ToString()}, yaw {_PlacedTransform.Rotator().Yaw}, ExposedValue {kPlacedValue}, ExposedAsset {_PlacedAsset.GetName().ToString()}";

        auto Script = Find_Script();
        if (Script == nullptr || Script.HasConstructed == false)
        { FinishFailure(f"{Machine}: no constructed copy of the script after {kMaxSeconds}s [{Placed}]"); return; }

        const auto SeenTransform = Script.SpawnTransformAtConstruct;
        const FString SeenAssetName = ck::IsValid(Script.ExposedAssetAtConstruct) ? Script.ExposedAssetAtConstruct.GetName().ToString() : "<none>";
        const FString Seen = f"DoConstruct saw: location {SeenTransform.GetLocation().ToString()}, yaw {SeenTransform.Rotator().Yaw}, ExposedValue {Script.ExposedValueAtConstruct}, ExposedAsset {SeenAssetName}";

        const bool LocationMatches = SeenTransform.GetLocation().Equals(_PlacedTransform.GetLocation(), kLocationTolerance);
        const bool RotationMatches = SeenTransform.Rotator().Equals(_PlacedTransform.Rotator(), kRotationToleranceDegrees);
        const bool ValueMatches = Script.ExposedValueAtConstruct == kPlacedValue;
        const bool AssetMatches = Script.ExposedAssetAtConstruct == _PlacedAsset;

        if (LocationMatches == false || RotationMatches == false || ValueMatches == false || AssetMatches == false)
        {
            if (IsServer)
            { FinishFailure(f"{Machine}: the authority's copy does not hold its archetype's exposed values [{Seen}] [{Placed}]"); }
            else
            { FinishFailure(f"{Machine}: the replicated copy holds class defaults, not the archetype's exposed values - the archetype spawn sent no spawn params [{Seen}] [{Placed}]"); }
            return;
        }

        if (IsServer == false)
        { FinishSuccess(); return; }

        WaitUntil(n"Check_ServerHeld", n"OnServerHeld", kPollBudget, kServerHoldSeconds + 5.0f);
    }

    UFUNCTION()
    private void Check_ServerHeld(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        if (_ServerCheckedTime < 0.0f)
        { _ServerCheckedTime = System::GetGameTimeInSeconds(); }

        auto Res = OutResult;
        Res.Set(System::GetGameTimeInSeconds() - _ServerCheckedTime >= kServerHoldSeconds);
    }

    UFUNCTION()
    private void OnServerHeld(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        FinishSuccess();
    }

    private UCk_TESTONLY_ArchetypeSpawnParams_EntityScript Find_Script()
    {
        for (auto Candidate : utils_entity_tag::ForEach_Entity(_ContextEntity, constants_archetype_spawn_params_test::k_Tag))
        {
            if (ck::IsValid(Candidate))
            { return Cast<UCk_TESTONLY_ArchetypeSpawnParams_EntityScript>(utils_entity_script::TryGet_EntityScript(Candidate)); }
        }

        return nullptr;
    }
}
