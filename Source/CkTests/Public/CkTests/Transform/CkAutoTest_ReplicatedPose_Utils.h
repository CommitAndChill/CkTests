#pragma once

#include "CoreMinimal.h"

#include "Kismet/BlueprintFunctionLibrary.h"

#include "CkEcs/Handle/CkHandle.h"

#include "CkAutoTest_ReplicatedPose_Utils.generated.h"

// --------------------------------------------------------------------------------------------------------------------
//
// Test-only reads of the latest Transform pose an entity's replication driver received, whether or not the Transform
// applied it. Used by the CkTransform replicated pose hold autotests.
//
// --------------------------------------------------------------------------------------------------------------------

UCLASS(NotBlueprintable)
class CKTESTS_API UCk_Utils_AutoTest_ReplicatedPose_UE : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    // False, leaving OutLocation unchanged, when the driver holds no location entry.
    UFUNCTION(BlueprintPure,
              Category = "Ck|Utils|AutoTest",
              DisplayName = "[Ck][AutoTest] Try Get Replicated Location")
    static bool
    TryGet_ReplicatedLocation(
        const FCk_Handle& InHandle,
        FVector& OutLocation);

    // False, leaving OutRotation unchanged, when the driver holds no rotation entry.
    UFUNCTION(BlueprintPure,
              Category = "Ck|Utils|AutoTest",
              DisplayName = "[Ck][AutoTest] Try Get Replicated Rotation")
    static bool
    TryGet_ReplicatedRotation(
        const FCk_Handle& InHandle,
        FRotator& OutRotation);
};

// --------------------------------------------------------------------------------------------------------------------
