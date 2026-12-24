// Language=angelscript

//============================================================================
// CK INVENTORY - AUTOMATION TEST: MASS TRANSFER - ITEM TAKEN WHILE ITS STEP IS QUEUED
//============================================================================
//
// A single transfer of the only item is requested before the drain, so it holds
// the source first and the drain step for the same item waits behind it. By the
// time that step runs the item is gone; the drain must not follow it.
//============================================================================

class UCk_AutoTest_Inventory_MassTransfer_ItemTakenWhileStepQueued_StaysPut : UCk_AutoTest_Base
{
    default _TimeoutSeconds = 10.0f;

    private FCk_Handle_Inventory_DataOnly _Source;
    private FCk_Handle_Inventory_DataOnly _DrainTarget;
    private FCk_Handle_Inventory_DataOnly _OtherTarget;
    private FCk_Handle_Item _TakenItem;
    private bool _TransferCompleted = false;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto _CkPerfScope = ck::ScopedStat();

        _Source = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_SrcA");
        _DrainTarget = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_CandA");
        _OtherTarget = MakeInv(InHandle, n"Inventory.AutoTest_MTFull_CandB");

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

        _TakenItem = InItemsCreated[0];

        _Source.Request_TransferItem_ToDataOnly(
            FCk_Request_Inventory_TransferItem_ToDataOnly(_TakenItem, _OtherTarget),
            FCk_Delegate_Inventory_OnOperationResult_Transfer(this, n"OnTransferComplete"));

        auto Sources = TArray<FCk_Handle_Inventory>();
        Sources.Add(_Source);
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
        Assert_True(_OtherTarget.Get_ContainsItem(_TakenItem), "The taken item stays where the single transfer put it");
        Assert_True(InResult == ECk_Inventory_MassTransfer_Result::Failed_NothingToTransfer,
            f"Nothing was left to move -> Failed_NothingToTransfer (got {InResult})");
        Assert_Equals_Int(InUnitsMoved, 0, "The drain moves nothing");
        Assert_Equals_Int(InItemsFailed, 0, "The taken item is not a failed item");

        FinishSuccess();
    }
}
