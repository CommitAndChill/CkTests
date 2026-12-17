// Language=angelscript

//============================================================================
// CK INTENT - AUTOMATION TEST: A SWAP THAT OPTS IN ADOPTS A HELD BUTTON, ONCE
//============================================================================
//
// The key goes down while the matcher runs no set. Then:
//
//   swap WITHOUT the opt-in -> stays Idle (RequireRePress, unchanged)
//   swap WITH the opt-in    -> Active exactly once, on a real frame
//   release                 -> Idle on the release frame
//
// The Idle half is a negative and rides a settle; the opt-in swap that
// follows is the positive that proves the key really was held and
// deliverable while the first set sat Idle over it.
//============================================================================

class UCk_AutoTest_Intent_LevelSwapAdoptsHeldButton : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 25.0f;

    private FCk_Handle                _Owner;
    private FCk_Handle_InputSource    _Source;
    private FCk_Handle_InputButtonMap _Map;
    private FCk_Handle_IntentSampler  _Sampler;
    private FCk_Handle_InputLayer     _Layer;
    private FCk_Handle_IntentMatcher  _Matcher;

    private FKey _Key;

    private int32                       _CompletionCount     = 0;
    private int32                       _ExpectedCompletions = 0;
    private ECk_Request_OperationResult _LastResult          = ECk_Request_OperationResult::Failed;

    private TArray<ECk_Intent_Phase> _ToPhases;
    private TArray<int32>            _Frames;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        _Key = EKeys::J;

        _Owner  = utils_entity_lifetime::Request_CreateEntity(InHandle);
        _Source = utils_input_source::Add(_Owner, FCk_InputSource_Spec(0));

        TArray<FKey> PhysicalButtons;
        PhysicalButtons.Add(_Key);

        _Map     = utils_input_button_map::Add(_Owner, FCk_InputButtonMap_Spec(PhysicalButtons));
        _Sampler = utils_intent_sampler::Add(_Owner, FCk_IntentSampler_Spec(240));
        _Layer   = utils_input_layer::Create(_Owner, FCk_InputLayer_Spec(_Source, 50));

        auto MatcherParams = FCk_IntentMatcher_Spec();
        MatcherParams.Set_LatchDecayFrames(200);

        FCk_Handle LayerEntity = _Layer;
        _Matcher = utils_intent_matcher::Add(LayerEntity, MatcherParams);

        Assert_True(ck::IsValid(_Map),     "the button map must compose for this test to mean anything");
        Assert_True(ck::IsValid(_Matcher), "the matcher must compose onto the layer");

        utils_intent_matcher::BindTo_OnIntentPhaseChanged(_Matcher,
            FCk_Delegate_IntentMatcher_PhaseChanged(this, n"OnIntentPhaseChanged"),
            ECk_Signal_BindingPolicy::IgnorePayloadInFlight,
            ECk_Signal_PostFireBehavior::DoNothing);

        Add_Step_WaitUntil("the map mints the key and the sampler records",   n"Check_Recording");
        Add_Step(          "press the key while no set runs",                 n"Step_Press");
        Add_Step_WaitUntil("the sampler holds the key",                       n"Check_Held");

        Add_Step(          "swap the level set in WITHOUT the opt-in",        n"Step_SwapPlain");
        Add_Step_WaitUntil("the swap reports its outcome",                    n"Check_SwapAnswered");
        Add_Step_WaitSeconds("give a wrong adoption a window to land in", 0.500f);
        Add_Step(          "assert the held key was not adopted",             n"Step_AssertNotAdopted");

        Add_Step(          "swap the same set in WITH the opt-in",            n"Step_SwapAdopting");
        Add_Step_WaitUntil("the swap reports its outcome",                    n"Check_SwapAnswered");
        Add_Step_WaitUntil("the held key is adopted",                         n"Check_Active");
        Add_Step_WaitSeconds("give a second activation a window to land in", 0.500f);
        Add_Step(          "assert it was adopted exactly once",              n"Step_AssertAdoptedOnce");

        Add_Step(          "let go",                                          n"Step_Release");
        Add_Step_WaitUntil("the row goes Idle",                               n"Check_Idle");
        Add_Step(          "assert the release closed it on a real frame",    n"Step_AssertReleased");

        Run_Steps(InHandle);
    }

    //------------------------------------------------------------------------
    // Steps
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Step_Press(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoInject(ECk_InputSource_EventType::Pressed);
    }

    UFUNCTION()
    private void Step_SwapPlain(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoSwap(false);
    }

    UFUNCTION()
    private void Step_AssertNotAdopted(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        Assert_True(_LastResult == ECk_Request_OperationResult::Succeeded,
            "a set whose terminal resolves on this source must activate");

        Assert_True(utils_intent_matcher::Get_IntentPhase_ByName(_Matcher, n"AS_LevelAdopt") == ECk_Intent_Phase::Idle,
            "without the opt-in a key held since before the swap is not a fresh input");

        Assert_Equals_Int(_ToPhases.Num(), 0, "and no transition fired for it");
    }

    UFUNCTION()
    private void Step_SwapAdopting(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoSwap(true);
    }

    UFUNCTION()
    private void Step_AssertAdoptedOnce(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        Assert_Equals_Int(_ToPhases.Num(), 1, "the opt-in adopts the held key exactly once");

        if (_ToPhases.Num() != 1)
        { return; }

        Assert_True(_ToPhases[0] == ECk_Intent_Phase::Active, "and the transition is into Active");
        Assert_True(_Frames[0] >= 0, "stamped with the frame of the row the first scan read");

        Assert_Equals_Int(utils_intent_matcher::TryGet_ActivationFrame_ByName(_Matcher, n"AS_LevelAdopt"), _Frames[0],
            "the poll surface names the same activation frame the signal carried");
    }

    UFUNCTION()
    private void Step_Release(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoInject(ECk_InputSource_EventType::Released);
    }

    UFUNCTION()
    private void Step_AssertReleased(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        Assert_Equals_Int(_ToPhases.Num(), 2, "an adopted row ends the way any level row does");

        if (_ToPhases.Num() != 2)
        { return; }

        Assert_True(_ToPhases[1] == ECk_Intent_Phase::Idle, "the release writes Idle");
        Assert_True(_Frames[1] > _Frames[0], "on the release row, after the adoption row");
    }

    //------------------------------------------------------------------------
    // Conditions
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Check_Recording(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_input_button_map::Get_ButtonIdsForKey(_Map, _Key).Num() >= 1 &&
                utils_intent_sampler::Get_FrameCount(_Sampler) >= 1);
    }

    UFUNCTION()
    private void Check_Held(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_sampler::Get_HeldKeys(_Sampler).Contains(_Key));
    }

    UFUNCTION()
    private void Check_SwapAnswered(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(_CompletionCount >= _ExpectedCompletions);
    }

    UFUNCTION()
    private void Check_Active(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_matcher::Get_IntentPhase_ByName(_Matcher, n"AS_LevelAdopt") == ECk_Intent_Phase::Active);
    }

    UFUNCTION()
    private void Check_Idle(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_matcher::Get_IntentPhase_ByName(_Matcher, n"AS_LevelAdopt") == ECk_Intent_Phase::Idle);
    }

    //------------------------------------------------------------------------

    UFUNCTION()
    private void OnSwapCompleted(FCk_Handle InRequestOwner, ECk_Request_OperationResult InResult)
    {
        if (IsFinished())
        { return; }

        _LastResult = InResult;
        _CompletionCount += 1;
    }

    UFUNCTION()
    private void OnIntentPhaseChanged(
        FCk_Handle_IntentMatcher InMatcher,
        FName InIntentName,
        FGameplayTag InIntentTag,
        ECk_Intent_Phase InPreviousPhase,
        ECk_Intent_Phase InNewPhase,
        int32 InFrame)
    {
        if (IsFinished() || InIntentName != n"AS_LevelAdopt")
        { return; }

        _ToPhases.Add(InNewPhase);
        _Frames.Add(InFrame);
    }

    //------------------------------------------------------------------------

    private void DoSwap(bool InAdoptHeld)
    {
        auto Parsed = utils_intent_grammar::Parse("ADOPT level", n"AS_LevelAdopt", 0, FGameplayTag());
        Assert_True(Parsed.Get_Outcome() == ECk_SucceededFailed::Succeeded, "the fixture notation must parse");

        TArray<FCk_Intent_Definition> Definitions;
        Definitions.Add(Parsed.Get_Definition());

        TArray<FCk_Intent_ButtonNameRow> Rows;
        Rows.Add(FCk_Intent_ButtonNameRow(n"ADOPT", FCk_Input_ButtonId(ECk_Input_ButtonTier::Physical, _Key.GetKeyName())));

        auto Baked = utils_intent_grammar::Bake(Definitions, Rows, 3);
        Assert_True(Baked.Get_Outcome() == ECk_SucceededFailed::Succeeded, "the fixture set must compile");

        auto Request = FCk_Request_IntentMatcher_SwapSet(Baked.Get_CompiledSet());
        Request.Set_AdoptHeldLevelButtons(InAdoptHeld);

        _ExpectedCompletions += 1;
        utils_intent_matcher::Request_SwapSet(_Matcher, Request,
            FCk_Delegate_Request_OnCompleted(this, n"OnSwapCompleted"));
    }

    private void DoInject(ECk_InputSource_EventType InEventType)
    {
        auto Event = FCk_InputSource_RawEvent(ECk_InputSource_DeviceClass::Keyboard, _Key, InEventType);
        utils_input_source::Request_InjectRawEvent(_Source, FCk_Request_InputSource_InjectRawEvent(Event));
    }
}
