// Language=angelscript

//============================================================================
// CK DYNAMIC - TEST-ONLY ROOT ACTOR A CLIENT CAN RECEIVE LATE
//============================================================================
//
// Support for CkAutoTest_Net_DynamicFragment_DriverCarrierLateTargetResolves. A replicated,
// bridged actor that is NOT always relevant, so the spatial filter keeps it (and every
// replication driver it outers) off a client while it stands far away. An entity spawned under
// its entity gets its replication driver on THIS actor, not on the subject that carries the
// handle, which is the cross-actor shape of the StoreDriver's channel-owned carriers.
//============================================================================

class UCk_AutoTest_TESTONLY_LateRelevantRoot_EntityScript : UCk_EntityScript_WithActor_UE
{
}

UCLASS()
class ACk_AutoTest_TESTONLY_LateRelevantRoot : AActor
{
    default bReplicates = true;
    default bAlwaysRelevant = false;
    default bReplicateUsingRegisteredSubObjectList = true;

    UPROPERTY(DefaultComponent, RootComponent)
    USceneComponent SceneRoot;
    default SceneRoot.Mobility = EComponentMobility::Movable;

    UPROPERTY(DefaultComponent)
    UCk_EntityBridge_ActorComponent_UE EntityBridge;

    UFUNCTION(BlueprintOverride)
    void BeginPlay()
    {
        auto _CkPerfScope = ck::ScopedStat();
        EntityBridge.Request_SpawnLinkedEntity(UCk_AutoTest_TESTONLY_LateRelevantRoot_EntityScript);
    }
}

// Replicated carrier on the subject. Fill is written with the handle so a client can tell the
// filled carrier has landed even while the handle inside it is still unresolved.
struct FCk_Fragment_TESTONLY_LateTargetCarrier
{
    UPROPERTY()
    int32 Fill = 0;

    UPROPERTY()
    FCk_Handle_TESTONLY_Subordinate Handle;
}
