// Language=angelscript

//============================================================================
// CK ENTITY SCRIPT - TEST-ONLY: scripts spawned from an archetype whose values a client must (or must not) receive
//============================================================================
//
// A client rebuilds a replicated script from its class default plus the spawn params it receives, never from the
// archetype the authority spawned. The members below cover each case the archetype spawn path decides on: exposed
// values (carried), a plain member (host only, reported), a member opted out with CkNotSpawnParam (host only,
// silent), an array of hard asset references (the params struct cannot be retained, nothing is sent) and a
// NotInstanced script
// (never derived). Used by CkEntitySpawner_Net_ArchetypeSpawnParams.spec.cpp and
// CkAutoTest_Net_EntityScript_ArchetypeSpawnCarriesExposedValues.
//============================================================================

namespace constants_archetype_spawn_params_test
{
    const FName k_Tag = n"TAG_CkAutoTest_ArchetypeSpawnParams";
}

class UCk_TESTONLY_ArchetypeSpawnParams_EntityScript : UCk_GenericEntityScript_UE
{
    default _Replication = ECk_Replication::Replicates;

    UPROPERTY(ExposeOnSpawn)
    FTransform SpawnTransform = FTransform::Identity;

    UPROPERTY(ExposeOnSpawn)
    int32 ExposedValue = 0;

    UPROPERTY(ExposeOnSpawn)
    UTexture2D ExposedAsset;

    UPROPERTY()
    int32 PlainValue = 0;

    UPROPERTY(meta = (CkNotSpawnParam))
    int32 MarkedValue = 0;

    // What DoConstruct saw: the contract is that a client's copy holds the spawn values by then, not later.
    UPROPERTY(Transient)
    bool HasConstructed = false;

    UPROPERTY(Transient)
    FTransform SpawnTransformAtConstruct = FTransform::Identity;

    UPROPERTY(Transient)
    int32 ExposedValueAtConstruct = 0;

    UPROPERTY(Transient)
    UTexture2D ExposedAssetAtConstruct;

    UPROPERTY(Transient)
    int32 PlainValueAtConstruct = 0;

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        utils_entity_tag::Add(InHandle, constants_archetype_spawn_params_test::k_Tag);

        HasConstructed = true;
        SpawnTransformAtConstruct = SpawnTransform;
        ExposedValueAtConstruct = ExposedValue;
        ExposedAssetAtConstruct = ExposedAsset;
        PlainValueAtConstruct = PlainValue;

        return ECk_EntityScript_ConstructionFlow::Finished;
    }
}

class UCk_TESTONLY_ArchetypeSpawnParams_Local_EntityScript : UCk_TESTONLY_ArchetypeSpawnParams_EntityScript
{
    default _Replication = ECk_Replication::DoesNotReplicate;
}

// The params generator weakens a direct object or class member in the struct, but not one inside a container, so
// this array is what keeps the struct from being retained.
class UCk_TESTONLY_ArchetypeSpawnParams_HardRefArray_EntityScript : UCk_TESTONLY_ArchetypeSpawnParams_EntityScript
{
    UPROPERTY(ExposeOnSpawn)
    TArray<UTexture2D> ExposedTextures;
}

// No DoConstruct and no recorded state: a NotInstanced script is the archetype itself on the authority and the class
// default object on a client, so writing to it would write into an object every entity of the class shares.
class UCk_TESTONLY_ArchetypeSpawnParams_NotInstanced_EntityScript : UCk_GenericEntityScript_UE
{
    default _Replication = ECk_Replication::Replicates;
    default _InstancingPolicy = ECk_EntityScript_InstancingPolicy::NotInstanced;

    UPROPERTY(ExposeOnSpawn)
    FTransform SpawnTransform = FTransform::Identity;

    UPROPERTY(ExposeOnSpawn)
    int32 ExposedValue = 0;
}
