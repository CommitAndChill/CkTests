// Language=angelscript

//============================================================================
// CK INVENTORY - AUTOMATION TEST: MASS TRANSFER - ITEM MOVED BETWEEN REQUESTED SOURCES
//============================================================================
//
// A single transfer moves the only item from one requested source to the other
// while the drain step for it is queued. The item is still in a source the drain
// was asked to empty, so it must reach the target.
//============================================================================

class UCk_AutoTest_Inventory_MassTransfer_ItemMovedBetweenSources_StillMoves : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 10.0f;

    private FCk_Handle_Inventory_DataOnly _Source;
    private FCk_Handle_Inventory_DataOnly _OtherSource;
    private FCk_Handle_Inventory_DataOnly _DrainTarget;
    private FCk_Handle_Item _Item;
    private bool _TransferCompleted = false;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();

        _Source = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_SrcA");
        _OtherSource = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_SrcB");
        _DrainTarget = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_CandA");

        _Source.Request_AddItemByDefinition(
            FCk_Request_Inventory_AddItemByDefinition(inv_gym_items::Key(), 1),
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
        if (InResult != ECk_Inventory_OperationResult_AddByDefinition::Success_AllAdded || _Source.Get_NumItems() != 1)
        {
            FinishFailure(f"Setup: expected 1 separate source item(s) (result={InResult}, num={_Source.Get_NumItems()})");
            return;
        }

        _Item = InItemsCreated[0];

        _Source.Request_TransferItem_ToDataOnly(
            FCk_Request_Inventory_TransferItem_ToDataOnly(_Item, _OtherSource),
            FCk_Delegate_Inventory_OnOperationResult_Transfer(this, n"OnTransferComplete"));

        auto Sources = TArray<FCk_Handle_Inventory>();
        Sources.Add(_Source);
        Sources.Add(_OtherSource);
        auto Candidates = TArray<FCk_Handle_Inventory>();
        Candidates.Add(_DrainTarget);
        utils_inventory::Request_MassTransfer(_Source,
            FCk_Request_Inventory_MassTransfer(Sources, FCk_BestTransferTargetParams(Candidates)),
            FCk_Delegate_Inventory_MassTransfer_OnComplete(this, n"OnDrainComplete"));
    }

    UFUNCTION()
    private void OnTransferComplete(
        FCk_Handle_Inventory InSource,
        FCk_Handle_Item InSourceItem,
        FCk_Handle_Inventory InTarget,
        int InAmountTransferred,
        FCk_Handle_Item InTargetItem,
        ECk_Inventory_OperationResult_Transfer InResult)
    {
        if (IsFinished()) { return; }
        if (InResult != ECk_Inventory_OperationResult_Transfer::Success)
        {
            FinishFailure(f"Setup: the single transfer must succeed (got {InResult})");
            return;
        }
        _TransferCompleted = true;
    }

    UFUNCTION()
    private void OnDrainComplete(
        FCk_Handle InOperation,
        ECk_Inventory_MassTransfer_Result InResult,
        int InUnitsMoved,
        int InItemsFullyMoved,
        int InItemsFailed)
    {
        if (IsFinished()) { return; }

        Assert_True(_TransferCompleted, "The single transfer ran before the drain finished");
        Assert_True(_DrainTarget.Get_ContainsItem(_Item), "The item reaches the drain target from the other source");
        Assert_True(InResult == ECk_Inventory_MassTransfer_Result::Success,
            f"The item moved -> Success (got {InResult})");
        Assert_Equals_Int(InUnitsMoved, 1, "The drain moves the item once");
        Assert_Equals_Int(InItemsFailed, 0, "No item fails");

        FinishSuccess();
    }
}
