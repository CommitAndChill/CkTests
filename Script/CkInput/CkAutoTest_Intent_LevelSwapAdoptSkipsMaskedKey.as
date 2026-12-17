// Language=angelscript

//============================================================================
// CK INTENT - AUTOMATION TEST: ADOPTION NEVER TAKES A KEY THIS LAYER CANNOT GET
//============================================================================
//
// A layer above consumes the key, the player holds it, and the level set is
// swapped in with the adopt-held opt-in. The held key is not deliverable to
// this layer, so it is not adopted; and adoption is a one-shot at the first
// scan, so lifting the mask afterwards does not adopt it either. A fresh
// press then activates normally, which is the positive that shows the set
// was live the whole time.
//============================================================================

class UCk_AutoTest_Intent_LevelSwapAdoptSkipsMaskedKey : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 25.0f;

    private FCk_Handle                _Owner;
    private FCk_Handle_InputSource    _Source;
    private FCk_Handle_InputButtonMap _Map;
    private FCk_Handle_IntentSampler  _Sampler;
    private FCk_Handle_InputLayer     _Layer;
    private FCk_Handle_InputLayer     _Masker;
    private FCk_Handle_IntentMatcher  _Matcher;

    private FKey _Key;

    private int32                       _CompletionCount = 0;
    private ECk_Request_OperationResult _LastResult      = ECk_Request_OperationResult::Failed;

    private int32 _Activations = 0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        _Key = EKeys::K;

        _Owner  = utils_entity_lifetime::Request_CreateEntity(InHandle);
        _Source = utils_input_source::Add(_Owner, FCk_InputSource_Spec(0));

        TArray<FKey> PhysicalButtons;
        PhysicalButtons.Add(_Key);

        _Map     = utils_input_button_map::Add(_Owner, FCk_InputButtonMap_Spec(PhysicalButtons));
        _Sampler = utils_intent_sampler::Add(_Owner, FCk_IntentSampler_Spec(240));
        _Layer   = utils_input_layer::Create(_Owner, FCk_InputLayer_Spec(_Source, 50));
        _Masker  = utils_input_layer::Create(_Owner, FCk_InputLayer_Spec(_Source, 100));

        auto MatcherParams = FCk_IntentMatcher_Spec();
        MatcherParams.Set_LatchDecayFrames(200);

        FCk_Handle LayerEntity = _Layer;
        _Matcher = utils_intent_matcher::Add(LayerEntity, MatcherParams);

        Assert_True(ck::IsValid(_Map),     "the button map must compose for this test to mean anything");
        Assert_True(ck::IsValid(_Masker),  "the masking layer must be created");
        Assert_True(ck::IsValid(_Matcher), "the matcher must compose onto the layer");

        utils_intent_matcher::BindTo_OnIntentPhaseChanged(_Matcher,
            FCk_Delegate_IntentMatcher_PhaseChanged(this, n"OnIntentPhaseChanged"),
            ECk_Signal_BindingPolicy::IgnorePayloadInFlight,
            ECk_Signal_PostFireBehavior::DoNothing);

        Add_Step_WaitUntil("the map mints the key and the sampler records",   n"Check_Recording");
        Add_Step(          "mask the key from above",                         n"Step_Mask");
        Add_Step_WaitUntil("the mask is in force",                            n"Check_Masked");
        Add_Step(          "press the key under the mask",                    n"Step_Press");
        Add_Step_WaitUntil("the sampler holds the key",                       n"Check_Held");

        Add_Step(          "swap the level set in WITH the opt-in",           n"Step_SwapAdopting");
        Add_Step_WaitUntil("the swap reports its outcome",                    n"Check_SwapAnswered");
        Add_Step(          "lift the mask",                                   n"Step_Unmask");
        Add_Step_WaitUntil("the mask is gone",                                n"Check_Unmasked");
        Add_Step_WaitSeconds("give a wrong adoption a window to land in", 0.500f);
        Add_Step(          "assert nothing was adopted",                      n"Step_AssertNotAdopted");

        Add_Step(          "let go",                                          n"Step_Release");
        Add_Step_WaitUntil("the sampler no longer holds the key",             n"Check_Released");
        Add_Step(          "press again",                                     n"Step_Press");
        Add_Step_WaitUntil("a fresh press activates it",                      n"Check_Active");
        Add_Step(          "let go",                                          n"Step_Release");

        Run_Steps(InHandle);
    }

    //------------------------------------------------------------------------
    // Steps
    //------------------------------------------------------------------------

    UFUNCTION()
    private void Step_Mask(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        utils_input_layer::Request_AddCapture(_Masker, FCk_Request_InputLayer_AddCapture(
            utils_input_layer::Make_KeyCapture(_Key, ECk_InputLayer_CaptureBehavior::Consume)));
    }

    UFUNCTION()
    private void Step_Unmask(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        utils_input_layer::Request_RemoveCapture(_Masker, FCk_Request_InputLayer_RemoveCapture(
            ECk_InputLayer_CaptureMatch::Key, _Key));
    }

    UFUNCTION()
    private void Step_Press(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoInject(ECk_InputSource_EventType::Pressed);
    }

    UFUNCTION()
    private void Step_Release(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        DoInject(ECk_InputSource_EventType::Released);
    }

    UFUNCTION()
    private void Step_SwapAdopting(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        auto Parsed = utils_intent_grammar::Parse("MASKED level", n"AS_LevelAdoptMasked", 0, FGameplayTag());
        Assert_True(Parsed.Get_Outcome() == ECk_SucceededFailed::Succeeded, "the fixture notation must parse");

        TArray<FCk_Intent_Definition> Definitions;
        Definitions.Add(Parsed.Get_Definition());

        TArray<FCk_Intent_ButtonNameRow> Rows;
        Rows.Add(FCk_Intent_ButtonNameRow(n"MASKED", FCk_Input_ButtonId(ECk_Input_ButtonTier::Physical, _Key.GetKeyName())));

        auto Baked = utils_intent_grammar::Bake(Definitions, Rows, 3);
        Assert_True(Baked.Get_Outcome() == ECk_SucceededFailed::Succeeded, "the fixture set must compile");

        auto Request = FCk_Request_IntentMatcher_SwapSet(Baked.Get_CompiledSet());
        Request.Set_AdoptHeldLevelButtons(true);

        utils_intent_matcher::Request_SwapSet(_Matcher, Request,
            FCk_Delegate_Request_OnCompleted(this, n"OnSwapCompleted"));
    }

    UFUNCTION()
    private void Step_AssertNotAdopted(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        Assert_True(_LastResult == ECk_Request_OperationResult::Succeeded,
            "a set whose terminal resolves on this source must activate");

        Assert_Equals_Int(_Activations, 0,
            "a key consumed above this layer is never adopted, and lifting the mask later does not re-arm adoption");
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
    private void Check_Masked(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_input_layer::Get_HasCaptureForKey(_Masker, ECk_InputLayer_CaptureMatch::Key, _Key));
    }

    UFUNCTION()
    private void Check_Unmasked(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_input_layer::Get_HasCaptureForKey(_Masker, ECk_InputLayer_CaptureMatch::Key, _Key) == false);
    }

    UFUNCTION()
    private void Check_Held(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_sampler::Get_HeldKeys(_Sampler).Contains(_Key));
    }

    UFUNCTION()
    private void Check_Released(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_sampler::Get_HeldKeys(_Sampler).Contains(_Key) == false);
    }

    UFUNCTION()
    private void Check_SwapAnswered(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(_CompletionCount >= 1);
    }

    UFUNCTION()
    private void Check_Active(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(utils_intent_matcher::Get_IntentPhase_ByName(_Matcher, n"AS_LevelAdoptMasked") == ECk_Intent_Phase::Active);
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
        if (IsFinished() || InIntentName != n"AS_LevelAdoptMasked")
        { return; }

        if (InNewPhase == ECk_Intent_Phase::Active)
        { _Activations += 1; }
    }

    private void DoInject(ECk_InputSource_EventType InEventType)
    {
        auto Event = FCk_InputSource_RawEvent(ECk_InputSource_DeviceClass::Keyboard, _Key, InEventType);
        utils_input_source::Request_InjectRawEvent(_Source, FCk_Request_InputSource_InjectRawEvent(Event));
    }
}
