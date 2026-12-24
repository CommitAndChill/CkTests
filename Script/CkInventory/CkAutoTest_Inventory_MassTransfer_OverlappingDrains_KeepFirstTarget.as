// Language=angelscript

//============================================================================
// CK INVENTORY - AUTOMATION TEST: MASS TRANSFER - OVERLAPPING DRAINS
//============================================================================
//
// Two mass transfers drain the same 6-item source into two targets at once. An
// item belongs to whichever operation moved it out of the source: it never leaves
// the target it reached, and it is counted once. How the 6 split is not asserted.
//============================================================================

class UCk_AutoTest_Inventory_MassTransfer_OverlappingDrains_KeepFirstTarget : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 10.0f;

    private FCk_Handle_Inventory_DataOnly _Source;
    private FCk_Handle_Inventory_DataOnly _TargetA;
    private FCk_Handle_Inventory_DataOnly _TargetB;
    private int32 _UnitsToA = 0;
    private int32 _UnitsToB = 0;
    private int32 _Completions = 0;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();

        _Source = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_SrcA");
        _TargetA = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_CandA");
        _TargetB = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_CandB");

        _Source.Request_AddItemByDefinition(
            FCk_Request_Inventory_AddItemByDefinition(inv_gym_items::Key(), 6),
            FCk_Delegate_Inventory_OnOperationResult_AddByDefinition(this, n"OnSeeded"));
    }

    private FCk_Handle_Inventory_DataOnly MakeInv(FCk_Handle InOwner, FName InName)
    {
        auto Params = utils_inventory_data_only::Make_Params(
            utils_gameplay_tag::ResolveGameplayTag(InName),
            FCk_Delegate_Inventory_CustomCanAcceptItem_Dynamic(),
            FCk_Delegate_Inventory_CustomCanStackItems_Dynamic());
        return utils_inventory_data_only::Add(InOwner, Params, ECk_Replication::DoesNotReplicate);
    }

    UFUNCTION()
    private void OnSeeded(
        FCk_Handle_Inventory InInventory,
        ECk_Inventory_OperationResult_AddByDefinition InResult,
        int InAmountAdded,
        const TArray<FCk_Handle_Item>&in InItemsCreated)
    {
        if (IsFinished()) { return; }
        if (InResult != ECk_Inventory_OperationResult_AddByDefinition::Success_AllAdded || _Source.Get_NumItems() != 6)
        {
            FinishFailure(f"Setup: expected 6 separate source item(s) (result={InResult}, num={_Source.Get_NumItems()})");
            return;
        }

        _TargetA.BindTo_OnItemsChanged(FCk_Delegate_Inventory_OnItemsChanged(this, n"OnTargetItemsChanged"));
        _TargetB.BindTo_OnItemsChanged(FCk_Delegate_Inventory_OnItemsChanged(this, n"OnTargetItemsChanged"));

        RequestDrain(_TargetA, n"OnDrainToAComplete");
        RequestDrain(_TargetB, n"OnDrainToBComplete");
    }

    private void RequestDrain(FCk_Handle_Inventory InTarget, FName InOnComplete)
    {
        auto Sources = TArray<FCk_Handle_Inventory>();
        Sources.Add(_Source);
        auto Candidates = TArray<FCk_Handle_Inventory>();
        Candidates.Add(InTarget);
        utils_inventory::Request_MassTransfer(_Source,
            FCk_Request_Inventory_MassTransfer(Sources, FCk_BestTransferTargetParams(Candidates)),
            FCk_Delegate_Inventory_MassTransfer_OnComplete(this, InOnComplete));
    }

    UFUNCTION()
    private void OnTargetItemsChanged(
        FCk_Handle_Inventory InInventory,
        const TArray<FCk_Handle_Item>&in InItemsAdded,
        const TArray<FCk_Handle_Item>&in InItemsRemoved)
    {
        if (IsFinished()) { return; }
        Assert_Equals_Int(InItemsRemoved.Num(), 0, "An item must not leave the target it already reached");
    }

    UFUNCTION()
    private void OnDrainToAComplete(
        FCk_Handle InOperation,
        ECk_Inventory_MassTransfer_Result InResult,
        int InUnitsMoved,
        int InItemsFullyMoved,
        int InItemsFailed)
    {
        if (IsFinished()) { return; }

        _UnitsToA = InUnitsMoved;
        OnDrainComplete(InItemsFailed);
    }

    UFUNCTION()
    private void OnDrainToBComplete(
        FCk_Handle InOperation,
        ECk_Inventory_MassTransfer_Result InResult,
        int InUnitsMoved,
        int InItemsFullyMoved,
        int InItemsFailed)
    {
        if (IsFinished()) { return; }

        _UnitsToB = InUnitsMoved;
        OnDrainComplete(InItemsFailed);
    }

    private void OnDrainComplete(int32 InItemsFailed)
    {
        Assert_Equals_Int(InItemsFailed, 0, "An item the other drain took is not a failed item");

        _Completions += 1;
        if (IsFinished() || _Completions < 2) { return; }

        Assert_Equals_Int(_UnitsToA + _UnitsToB, 6, "Each of the 6 units is moved by exactly one drain");
        Assert_Equals_Int(_Source.Get_NumItems(), 0, "The source is empty");
        Assert_Equals_Int(_TargetA.Get_NumItems(), _UnitsToA, "Target A holds what its drain reported");
        Assert_Equals_Int(_TargetB.Get_NumItems(), _UnitsToB, "Target B holds what its drain reported");

        FinishSuccess();
    }
}
