#pragma once

#include "CkActorRelay/CkActorRelay_Fragment_Data.h"

#include "CkActorRelay_TestAcquireReceiver.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// Target for the dynamic-delegate overload of Promise_OnAcquired. Appends its Index to the record it was given.
UCLASS()
class CKTESTS_API UCk_ActorRelay_TestAcquireReceiver_UE : public UObject
{
    GENERATED_BODY()

public:
    CK_GENERATED_BODY(UCk_ActorRelay_TestAcquireReceiver_UE);

public:
    UFUNCTION()
    void
    OnAcquired(
        FCk_ActorRelay_ChannelResult InResult);

public:
    int32 Index = 0;
    TSharedPtr<TArray<int32>> Record;
};

// --------------------------------------------------------------------------------------------------------------------
