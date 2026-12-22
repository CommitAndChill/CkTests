// Language=angelscript

//============================================================================
// CK AUTOMATION TEST - NETWORKED INVENTORY: A LATE COMPOSED DataOnly INVENTORY APPLIES
//============================================================================
//
// The server composes an extra DataOnly inventory L on the shared owner, puts a Key in it and a
// Shield in sibling A. The client composes its own L seconds later, after the snapshot naming L has
// been waiting longer than the replicated-fragment dispatcher waits. Once L exists on the client,
// both L and A must hold their item.
//
// Surface: Ck.Inventory.Net.AS_DataOnly_LateComposedInventoryApplies
//============================================================================

class UCk_AutoTest_Net_DataOnly_LateComposedInventoryApplies : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 28.0f;
    default _NetSubjectClass = ACk_AutoTest_NetSubject_SharedOwnerInventories_UE;

    private const int32 kFrameBudget = 100000;
    private const float kServerSeconds = 10.0f;
    private const float kComposeDelaySeconds = 7.0f;
    private const float kConvergeSeconds = 8.0f;

    private FCk_Handle_Inventory_DataOnly _A;
    private FCk_Handle_Inventory_DataOnly _L;
    private float _StartSeconds = 0.0f;
    private float _ComposedSeconds = 0.0f;
    private FString _SiblingBeforeCompose;

    // Seconds since this body began; negative means never.
    private float _AGotItemSeconds = -1.0f;
    private float _LGotItemSeconds = -1.0f;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject not found - harness misconfigured?"); return; }

        auto SubjectActor = Cast<ACk_AutoTest_NetSubject_SharedOwnerInventories_UE>(
            utils_entity_bridge::Get_Actor(Subject));
        if (SubjectActor == nullptr)
        { FinishFailure("subject actor is not the shared-owner inventories subject"); return; }

        _A = SubjectActor._DataOnly_A;
        if (ck::Is_NOT_Valid(_A))
        { FinishFailure("the subject's entity script did not populate DataOnly inventory A"); return; }

        _StartSeconds = float(System::GetGameTimeInSeconds());

        if (utils_net::Get_HasAuthority(Subject))
        {
            Compose_L();
            Request_AddOne(_L, inv_gym_items::Key());
            Request_AddOne(_A, inv_gym_items::Shield());
            WaitUntil(n"Check_BothHoldTheirItem", n"OnServerBothHoldTheirItem", kFrameBudget, kServerSeconds);
            return;
        }

        WaitUntil(n"Check_ComposeDelayElapsed", n"OnClientComposeL", kFrameBudget);
    }

    // ---- server ----

    UFUNCTION()
    private void OnServerBothHoldTheirItem(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        FinishSuccess();
    }

    // ---- client ----

    UFUNCTION()
    private void Check_ComposeDelayElapsed(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        Sample();
        auto Res = OutResult;
        Res.Set(Get_Elapsed() >= kComposeDelaySeconds);
    }

    UFUNCTION()
    private void OnClientComposeL(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        _SiblingBeforeCompose = Describe_Inventory(_A);
        Compose_L();
        _ComposedSeconds = Get_Elapsed();

        if (ck::Is_NOT_Valid(_L))
        { FinishFailure("client: composing L returned an invalid inventory"); return; }

        WaitUntil(n"Check_ConvergedOrLate", n"OnClientConvergedOrLate", kFrameBudget);
    }

    UFUNCTION()
    private void Check_ConvergedOrLate(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        Sample();
        auto Res = OutResult;
        Res.Set(Get_BothHoldTheirItem() || Get_Elapsed() - _ComposedSeconds >= kConvergeSeconds);
    }

    UFUNCTION()
    private void OnClientConvergedOrLate(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        Assert_True(Get_BothHoldTheirItem(),
            f"client: L should hold the Key and A the Shield - {Describe()}");
        FinishSuccess();
    }

    // ---- helpers ----

    UFUNCTION()
    private void Check_BothHoldTheirItem(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_BothHoldTheirItem());
    }

    private void Compose_L()
    {
        auto Subject = Get_SubjectEntity();
        auto Params = utils_inventory_data_only::Make_Params_Bounded(
            utils_gameplay_tag::ResolveGameplayTag(n"Inventory.AutoTest_Net_SharedOwner_DataOnly_Late"), 5,
            FCk_Delegate_Inventory_CustomCanAcceptItem_Dynamic());
        _L = utils_inventory_data_only::Add(Subject, Params, ECk_Replication::Replicates);
    }

    private void Request_AddOne(FCk_Handle_Inventory_DataOnly InInventory, UCk_InventoryItem_Definition InDefinition)
    {
        auto Inventory = InInventory;
        auto Request = FCk_Request_Inventory_AddItemByDefinition(InDefinition, 1);
        Request.Set_Policy(ECk_Inventory_AddPolicy::ForceNewItem);
        Inventory.Request_AddItemByDefinition(Request, FCk_Delegate_Inventory_OnOperationResult_AddByDefinition());
    }

    private void Sample()
    {
        if (_AGotItemSeconds < 0.0f && Holds_Only(_A, inv_gym_items::Shield()))
        { _AGotItemSeconds = Get_Elapsed(); }

        if (_LGotItemSeconds < 0.0f && Holds_Only(_L, inv_gym_items::Key()))
        { _LGotItemSeconds = Get_Elapsed(); }
    }

    private float Get_Elapsed()
    {
        return float(System::GetGameTimeInSeconds()) - _StartSeconds;
    }

    private bool Get_BothHoldTheirItem()
    {
        return Holds_Only(_L, inv_gym_items::Key()) && Holds_Only(_A, inv_gym_items::Shield());
    }

    private bool Holds_Only(FCk_Handle_Inventory_DataOnly InInventory, UCk_InventoryItem_Definition InDefinition)
    {
        if (ck::Is_NOT_Valid(InInventory))
        { return false; }

        auto Items = InInventory.Get_Items();
        if (Items.Num() != 1)
        { return false; }
        return ck::IsValid(Items[0]) && utils_item::Get_Definition(Items[0]) == InDefinition;
    }

    private FString Describe_Inventory(FCk_Handle_Inventory_DataOnly InInventory)
    {
        if (ck::Is_NOT_Valid(InInventory))
        { return "<no inventory>"; }

        auto Text = "[";
        for (auto Item : InInventory.Get_Items())
        {
            if (ck::Is_NOT_Valid(Item))
            { Text += " <invalid>"; continue; }
            auto Definition = utils_item::Get_Definition(Item);
            FString DefinitionName = "<null def>";
            if (Definition != nullptr)
            { DefinitionName = Definition.GetName().ToString(); }
            Text += " " + DefinitionName;
        }
        return Text + " ]";
    }

    private FString Describe()
    {
        auto SinceCompose = Get_Elapsed() - _ComposedSeconds;
        return f"{SinceCompose :.2}s after composing L at {_ComposedSeconds :.2}s: L={Describe_Inventory(_L)} A={Describe_Inventory(_A)}; A just before L was composed: {_SiblingBeforeCompose}; first held (-1 = never): L {_LGotItemSeconds :.2}s, A {_AGotItemSeconds :.2}s";
    }
}
