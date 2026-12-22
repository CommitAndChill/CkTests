#include "CkTests/Snapshot/CkAutoTest_Snapshot_RelayDependent.h"

#include "CkAttribute/FloatAttribute/CkFloatAttribute_Utils.h"
#include "CkCore/Enums/CkEnums.h"

#include <NativeGameplayTags.h>

// --------------------------------------------------------------------------------------------------------------------

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_AutoTest_RelayDependent_Value, "Ck.AutoTest.RelayDependent.Value");

// --------------------------------------------------------------------------------------------------------------------

UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::
    UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE()
{
    _Replication = ECk_Replication::Replicates;
    _InstancingPolicy = ECk_EntityScript_InstancingPolicy::InstancedPerEntity;
}

auto
    UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams)
    -> ECk_EntityScript_ConstructionFlow
{
    const auto Flow = Super::Construct(InHandle, InSpawnParams);

    UCk_Utils_FloatAttribute_UE::Add(InHandle,
        FCk_FloatAttribute_Spec{TAG_AutoTest_RelayDependent_Value, 1.0f}, ECk_Replication::Replicates);

    return Flow;
}

auto
    UCk_AutoTest_Snapshot_RelayDependent_EntityScript_UE::
    Get_IsSnapshotRespawnable() const
    -> bool
{
    return true;
}
