#pragma once

#include "CkEcs/Handle/CkHandle.h"
#include "CkEcs/Snapshot/CkSnapshot_Posture.h"

#include <StructUtils/InstancedStruct.h>
#include "UObject/SoftObjectPtr.h"

#include "Test_Snapshot_DurableFieldPaths_Fixtures.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// One field per shape the capture audits render a path through.
USTRUCT()
struct FCk_Test_FieldPath_Leaf
{
    GENERATED_BODY()

    UPROPERTY()
    FCk_Handle Handle;

    UPROPERTY()
    TArray<FCk_Handle> Handles;

    UPROPERTY()
    TSet<FCk_Handle> HandleSet;

    UPROPERTY()
    TMap<FCk_Handle, FCk_Handle> HandleMap;

    UPROPERTY()
    TSoftObjectPtr<UObject> Object;

    UPROPERTY()
    TArray<TSoftObjectPtr<UObject>> Objects;

    UPROPERTY()
    TSet<TSoftObjectPtr<UObject>> ObjectSet;

    UPROPERTY()
    TMap<TSoftObjectPtr<UObject>, TSoftObjectPtr<UObject>> ObjectMap;

    // Only one half can hold an object, so the container must still be walked.
    UPROPERTY()
    TMap<int32, TSoftObjectPtr<UObject>> ObjectByIndex;

    // Can hold neither kind of reference.
    UPROPERTY()
    TArray<uint8> Bytes;
};

USTRUCT()
struct FCk_Test_FieldPath_DurablePayload : public FCk_Snapshot_Durable
{
    GENERATED_BODY()

    UPROPERTY()
    TArray<FCk_Test_FieldPath_Leaf> Leaves;
};

USTRUCT()
struct FCk_Test_FieldPath_SessionPayload : public FCk_Snapshot_Session
{
    GENERATED_BODY()

    UPROPERTY()
    FCk_Test_FieldPath_Leaf Leaf;
};

USTRUCT()
struct FCk_Test_FieldPath_Root
{
    GENERATED_BODY()

    UPROPERTY()
    FCk_Test_FieldPath_Leaf Inner;

    UPROPERTY()
    TArray<FInstancedStruct> Payloads;

    // A hard reference takes a different property type than the soft ones in the leaf.
    UPROPERTY()
    TArray<TObjectPtr<UObject>> HardObjects;
};

// --------------------------------------------------------------------------------------------------------------------
