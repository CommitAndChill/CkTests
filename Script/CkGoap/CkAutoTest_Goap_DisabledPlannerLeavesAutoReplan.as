// Language=angelscript

//============================================================================
// CK GOAP - AUTOMATION TEST: a disabled planner leaves the AutoReplan view
//============================================================================
//
// AutoReplan's Disabled early-out used to keep FTag_Goap_Planner_ReplanCandidate,
// so a disabled planner was visited every frame for as long as it stayed disabled
// (BusterBlock parks a dormant NPC by disabling its ten planners). The early-out
// now drops the candidate tag; Request_SetEnableToggle re-marks it.
//
// Shape: the DirtyPropagation fixture. After the first plan, disable the planner
// and dirty the world state, so the planner is a candidate while disabled. A few
// frames later its main-pass visit count must be zero. Re-enabling must then
// replan from the deferred dirty state - a planner that left the view for good
// would also read zero.
//============================================================================

class UCk_AutoTest_Goap_DisabledPlannerLeavesAutoReplan : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 15.0f;

    private FCk_Handle_Goap_Planner    _Planner;
    private FCk_Handle_Goap_WorldState _WS;
    private int32                      _PlanCompleteCount = 0;
    private int64                      _DisabledFrame = 0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        auto Local = InHandle;
        utils_transform::Add(Local, FTransform::Identity, ECk_Replication::DoesNotReplicate);

        _WS = utils_goap_world_state::Create(Local,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Goap.ActionSet.WS"),
            FCk_Goap_WorldState_Spec());
        utils_goap_world_state::Set_Value(_WS,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Goap.ActionSet.WS.AKey"),
            false);

        auto InitialGoal = TArray<FCk_GoapWS_Condition_Authored>();
        InitialGoal.Add(FCk_GoapWS_Condition_Authored(
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Goap.ActionSet.WS.AKey"),
            true));

        auto PlannerParams = FCk_Goap_Planner_Spec(
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Goap.ActionSet.Set"));
        PlannerParams.Set_Goal(InitialGoal);
        PlannerParams.Set_WorldStateSource(_WS);
        _Planner = utils_goap_planner::Add(Local, PlannerParams);
        Assert_True(ck::IsValid(_Planner), "Add Planner should return a valid handle");

        auto LeafAParams = FCk_Goap_Action_Spec(
            UCk_AutoTestAction_Goap_ActionSet_LeafA_GoalIsEffects);
        auto LeafA = utils_goap_planner::AddAction(_Planner, LeafAParams);
        Assert_True(ck::IsValid(LeafA), "AddAction (LeafA) should return a valid handle");

        utils_goap_planner::BindTo_OnPlanComplete(_Planner,
            FCk_Delegate_Goap_OnPlanComplete(this, n"OnPlanComplete"));
    }

    UFUNCTION()
    private void OnPlanComplete(
        FCk_Handle_Goap_Planner InPlanner,
        FCk_Goap_Payload_OnPlanComplete InPayload)
    {
        if (IsFinished()) { return; }

        _PlanCompleteCount = _PlanCompleteCount + 1;
        if (_PlanCompleteCount != 1)
        { return; }

        utils_goap_planner::Request_SetEnableToggle(_Planner, ECk_EnableDisable::Disable);
        utils_goap_world_state::Set_Value(_WS,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Goap.ActionSet.WS.AKey"),
            true);

        // One frame for AutoReplan to visit the disabled candidate and drop it, then measure.
        WaitFrames(3, n"OnDisabledSettled");
    }

    UFUNCTION()
    private void OnDisabledSettled(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto _CkPerfScope = ck::ScopedStat();
        if (IsFinished()) { return; }

        _DisabledFrame = utils_time::Get_FrameCounter();
        WaitFrames(2, n"OnDisabledFrameRecorded");
    }

    UFUNCTION()
    private void OnDisabledFrameRecorded(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto _CkPerfScope = ck::ScopedStat();
        if (IsFinished()) { return; }

        const FName AutoReplanNode = n"class ck::FProcessor_Goap_Planner_AutoReplan";
        const int32 Visited = UCk_Utils_EcsWorld_Subsystem_UE::Get_Debug_ProcessorMainPassEntityCountForFrame(
            this, AutoReplanNode, _DisabledFrame);

        Assert_True(Visited >= 0,
            f"node name wrong: [{AutoReplanNode}] did not resolve in the scheduler debug history for frame [{_DisabledFrame}] (got {Visited})");
        Assert_Equals_Int(Visited, 0,
            f"a disabled planner must not stay in AutoReplan's view (count={Visited})");
        Assert_Equals_Int(_PlanCompleteCount, 1,
            f"a disabled planner must not plan (plan-complete count={_PlanCompleteCount})");
        if (IsFinished()) { return; }

        utils_goap_planner::Request_SetEnableToggle(_Planner, ECk_EnableDisable::Enable);
        WaitUntil(n"Check_ReplanAfterEnable", n"OnReplanAfterEnable");
    }

    UFUNCTION()
    private void Check_ReplanAfterEnable(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(_PlanCompleteCount >= 2);
    }

    UFUNCTION()
    private void OnReplanAfterEnable(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        Assert_Equals_Int(_PlanCompleteCount, 2,
            f"re-enabling must replan from the world-state change made while disabled (plan-complete count={_PlanCompleteCount})");

        FinishSuccess();
    }
}
