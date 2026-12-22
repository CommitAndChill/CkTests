// Language=angelscript

//============================================================================
// CK AUTOMATION TEST - NETWORKED INVENTORY: Spatial RELOCATE REACHES THE CLIENT
//============================================================================
//
// The server adds a Shield (1x1) to Spatial inventory A at a known cell, and moves it to another
// cell once the client has had time to receive it. The item stays in the same inventory, so only
// its coordinate changes: the client's grid must follow.
//
// Surface: Ck.Inventory.Net.AS_Spatial_RelocateReachesClient
//============================================================================

class UCk_AutoTest_Net_Spatial_RelocateReachesClient : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 28.0f;
    default _NetSubjectClass = ACk_AutoTest_NetSubject_SharedOwnerInventories_UE;

    private const int32 kFrameBudget = 100000;
    private const float kRelocateDelaySeconds = 2.0f;
    private const float kConvergeSeconds = 10.0f;
    private const FIntPoint kStartCell = FIntPoint(1, 1);
    private const FIntPoint kTargetCell = FIntPoint(3, 3);

    private FCk_Handle_Inventory_Spatial _A;
    private FCk_Handle_Item _Item;
    private FIntPoint _FirstCell;
    private float _ItemSeenSeconds = 0.0f;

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

        _A = SubjectActor._Spatial_A;
        if (ck::Is_NOT_Valid(_A))
        { FinishFailure("the subject's entity script did not populate Spatial inventory A"); return; }

        if (utils_net::Get_HasAuthority(Subject))
        {
            _Item = utils_item::Create(Subject, inv_gym_items::Shield());
            _A.Request_AddItem(FCk_Request_Inventory_AddItem(_Item), Make_Placement(kStartCell),
                FCk_Delegate_Inventory_OnOperationResult_Add(this, n"OnServerAdded"));
            return;
        }

        WaitUntil(n"Check_ClientHoldsItem", n"OnClientHoldsItem", kFrameBudget, kConvergeSeconds);
    }

    // ---- server ----

    UFUNCTION()
    private void OnServerAdded(FCk_Handle_Inventory InInventory, FCk_Handle_Item InItem, ECk_Inventory_OperationResult_Add InResult)
    {
        if (IsFinished()) { return; }

        if (InResult != ECk_Inventory_OperationResult_Add::Success || Get_Cell() != kStartCell)
        { FinishFailure(f"server: the add at {kStartCell} returned {InResult} - {Describe()}"); return; }

        WaitSeconds(kRelocateDelaySeconds, n"OnServerRelocate");
    }

    UFUNCTION()
    private void OnServerRelocate(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        _A.Request_RelocateItem(FCk_Request_Inventory_Spatial_RelocateItem(_Item, Make_Placement(kTargetCell)),
            FCk_Delegate_Inventory_OnOperationResult_Relocate(this, n"OnServerRelocated"));
    }

    UFUNCTION()
    private void OnServerRelocated(
        FCk_Handle_Inventory InInventory,
        FCk_Handle_Item InItem,
        FIntPoint InNewCoord,
        ECk_Inventory_OperationResult_Relocate InResult)
    {
        if (IsFinished()) { return; }
        Assert_True(InResult == ECk_Inventory_OperationResult_Relocate::Success && Is_AtTargetCell(),
            f"server: the relocate to {kTargetCell} returned {InResult} - {Describe()}");
        FinishSuccess();
    }

    // ---- client ----

    UFUNCTION()
    private void Check_ClientHoldsItem(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(_A.Get_NumItems() > 0);
    }

    UFUNCTION()
    private void OnClientHoldsItem(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }

        _Item = _A.Get_Items()[0];
        _FirstCell = Get_Cell();
        _ItemSeenSeconds = float(System::GetGameTimeInSeconds());

        if (_FirstCell == kTargetCell)
        { FinishFailure(f"harness: the add arrived with the new cell - {Describe()}"); return; }

        WaitUntil(n"Check_ClientConvergedOrLate", n"OnClientConvergedOrLate", kFrameBudget);
    }

    UFUNCTION()
    private void Check_ClientConvergedOrLate(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Is_AtTargetCell() || Get_SecondsSinceItemSeen() >= kRelocateDelaySeconds + kConvergeSeconds);
    }

    UFUNCTION()
    private void OnClientConvergedOrLate(FCk_Handle_Timer InTimer, FCk_Chrono InChrono, FCk_Time InDeltaT)
    {
        if (IsFinished()) { return; }
        Assert_True(Is_AtTargetCell(),
            f"client: the item should move from {kStartCell} to {kTargetCell} (first read at {_FirstCell}) - {Get_SecondsSinceItemSeen() :.2}s after it arrived: {Describe()}");
        FinishSuccess();
    }

    // ---- helpers ----

    private FCk_SpatialPlacement Make_Placement(FIntPoint InCell)
    {
        auto Placement = FCk_SpatialPlacement();
        Placement.Set_Coordinate(InCell);
        Placement.Set_Rotation(ECk_CardinalRotation::None);
        return Placement;
    }

    private FIntPoint Get_Cell()
    {
        return utils_inventory_spatial::Get_ItemPlacementCoordinate(_A, _Item);
    }

    private bool Is_AtTargetCell()
    {
        return ck::IsValid(_Item)
            && Get_Cell() == kTargetCell
            && utils_inventory_spatial::Get_ItemAtCoordinate(_A, kTargetCell) == _Item
            && ck::Is_NOT_Valid(utils_inventory_spatial::Get_ItemAtCoordinate(_A, kStartCell));
    }

    private float Get_SecondsSinceItemSeen()
    {
        return float(System::GetGameTimeInSeconds()) - _ItemSeenSeconds;
    }

    private FString Describe()
    {
        auto NumItems = _A.Get_NumItems();
        if (ck::Is_NOT_Valid(_Item))
        { return f"items={NumItems}, item handle invalid"; }

        auto StartOccupied = ck::IsValid(utils_inventory_spatial::Get_ItemAtCoordinate(_A, kStartCell));
        auto TargetHoldsItem = utils_inventory_spatial::Get_ItemAtCoordinate(_A, kTargetCell) == _Item;
        return f"items={NumItems}, item cell={Get_Cell()}, {kStartCell} occupied={StartOccupied}, {kTargetCell} holds the item={TargetHoldsItem}";
    }
}
