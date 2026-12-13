// Language=angelscript

//============================================================================
// CK ISKM RENDERER - AUTOMATION TEST: ANIM TICK OPTION AND POOLED TICK STATE
//============================================================================
//
// A renderer may opt out of animating proxies nobody sees
// (_AnimTickOption = OnlyTickPoseWhenRendered). All proxies here stand far
// below the world, so none is ever rendered, with or without a real RHI.
//
//   1. A default renderer keeps advancing its sequence while unseen.
//   2. An opted-in renderer holds its start time, but already shows the pose
//      of that time. Without the one-off refresh in the PlayAnimation handler
//      it would still be in the reference pose.
//   3. Its component stops ticking once it is back in the pool.
//   4. With the option set back to the default, the next proxy gets the same
//      component and animates again. A stale option or a tick left off would
//      freeze it.
//============================================================================

class UCk_AutoTest_IskmRenderer_AnimTickOption : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 20.0f;

    private FCk_Handle _TestEntity;
    private UCk_IskmRenderer_Data _OptedInData;

    private FCk_Handle_IskmProxy _Advancing;
    private FCk_Handle_IskmProxy _Reference;
    private FCk_Handle_IskmProxy _Unposed;
    private FCk_Handle_IskmProxy _OptedIn;
    private FCk_Handle_IskmProxy _Recycled;

    private USkeletalMeshComponent _PooledComponent;

    private const FName Bone = n"hand_r";
    private const float32 StartAt = 0.2f;
    private const float32 AdvancedBySeconds = 0.05f;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();

        auto DefaultData = iskm_assets::RendererData_Demo();
        auto Collection = iskm_assets::AnimCollection_Demo();
        if (ck::Is_NOT_Valid(DefaultData) || ck::Is_NOT_Valid(Collection))
        {
            FinishFailure("the demo renderer content is invalid - registry may need regeneration.");
            return;
        }

        _TestEntity = InHandle;
        _OptedInData = NewObject(this, UCk_IskmRenderer_Data);
        _OptedInData._AnimCollection = Collection;
        _OptedInData._AnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;

        _Advancing = Spawn_Proxy(InHandle, DefaultData);
        Play(_Advancing, 1.0f);

        // Paused at the start time, so its ticking default renderer gives the pose to compare against.
        _Reference = Spawn_Proxy(InHandle, DefaultData);
        Play(_Reference, 0.0f);

        _Unposed = Spawn_Proxy(InHandle, DefaultData);

        _OptedIn = Spawn_Proxy(InHandle, _OptedInData);
        Play(_OptedIn, 1.0f);

        WaitUntil(n"Check_DefaultAdvanced", n"OnDefaultAdvanced");
    }

    private FCk_Handle_IskmProxy Spawn_Proxy(FCk_Handle InOwner, UCk_IskmRenderer_Data InData)
    {
        auto Owner = InOwner;
        const auto FarBelow = FTransform(FVector(0.0f, 0.0f, -500000.0f));
        auto Renderer = utils_iskm_renderer::Create(Owner, InData);
        return utils_iskm_proxy::Create(Owner, FarBelow, FCk_IskmProxy_Spec(Renderer, FarBelow));
    }

    private void Play(FCk_Handle_IskmProxy InProxy, float32 InPlayRate)
    {
        auto Proxy = InProxy;
        auto Request = FCk_Request_IskmProxy_PlayAnimation(assets::load::MF_Unarmed_Jog_Fwd());
        Request.Set_Loop(true);
        Request.Set_StartAt(StartAt);
        Request.Set_PlayRate(InPlayRate);
        utils_iskm_proxy::Request_PlayAnimation(Proxy, Request);
    }

    private bool Get_HasAdvanced(FCk_Handle_IskmProxy InProxy) const
    {
        return ck::IsValid(utils_iskm_proxy::Get_PlayingAnimation(InProxy))
            && Math::Abs(utils_iskm_proxy::Get_PlayTime(InProxy) - StartAt) > AdvancedBySeconds;
    }

    private FVector Get_BoneLocation(FCk_Handle_IskmProxy InProxy) const
    {
        return utils_iskm_proxy::Get_SocketTransform(
            InProxy, Bone, ECk_IskmProxy_TransformSpace::Component).GetLocation();
    }

    UFUNCTION()
    private void Check_DefaultAdvanced(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_HasAdvanced(_Advancing)
            && ck::IsValid(utils_iskm_proxy::Get_PlayingAnimation(_Reference))
            && ck::IsValid(utils_iskm_proxy::Get_PlayingAnimation(_OptedIn)));
    }

    UFUNCTION()
    private void OnDefaultAdvanced(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        const auto OptedInPlayTime = utils_iskm_proxy::Get_PlayTime(_OptedIn);
        Assert_True(Math::Abs(OptedInPlayTime - StartAt) < 0.001f,
            f"an unseen opted-in proxy must hold its start time (expected {StartAt}, got {OptedInPlayTime})");

        const auto OptedIn = Get_BoneLocation(_OptedIn);
        const auto Reference = Get_BoneLocation(_Reference);
        const auto Unposed = Get_BoneLocation(_Unposed);
        Assert_True((Reference - Unposed).Size() > 5.0f,
            f"the sequence must move [{Bone}] away from the reference pose for this test to mean anything");
        Assert_True((OptedIn - Reference).Size() < 1.0f,
            f"an unseen opted-in proxy must already hold the requested pose (expected {Reference}, got {OptedIn}, reference pose {Unposed})");

        auto AnimInstance = utils_iskm_proxy::Get_AnimInstance(_OptedIn);
        if (ck::IsValid(AnimInstance))
        { _PooledComponent = AnimInstance.GetOwningComponent(); }
        if (ck::Is_NOT_Valid(_PooledComponent))
        {
            FinishFailure("the opted-in proxy has no component to follow through the pool");
            return;
        }

        utils_entity_lifetime::Request_DestroyEntity(_OptedIn);
        WaitUntil(n"Check_PooledTickOff", n"OnPooled");
    }

    UFUNCTION()
    private void Check_PooledTickOff(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(ck::Is_NOT_Valid(_OptedIn) && _PooledComponent.IsComponentTickEnabled() == false);
    }

    UFUNCTION()
    private void OnPooled(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        _OptedInData._AnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

        _Recycled = Spawn_Proxy(_TestEntity, _OptedInData);
        Play(_Recycled, 1.0f);
        WaitUntil(n"Check_RecycledAdvanced", n"OnRecycledAdvanced");
    }

    UFUNCTION()
    private void Check_RecycledAdvanced(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_HasAdvanced(_Recycled));
    }

    UFUNCTION()
    private void OnRecycledAdvanced(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        auto AnimInstance = utils_iskm_proxy::Get_AnimInstance(_Recycled);
        Assert_True(ck::IsValid(AnimInstance) && AnimInstance.GetOwningComponent() == _PooledComponent,
            "the second proxy must borrow the pooled component, or nothing about reuse was tested");

        FinishSuccess();
    }
}
