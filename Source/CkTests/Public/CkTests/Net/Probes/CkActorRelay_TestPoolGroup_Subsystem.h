#pragma once

#include "CkActorRelay/CkActorRelay_GroupSubsystem.h"

#include "CkActorRelay_TestPoolGroup_Subsystem.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// ServerOwned group whose pool limits a test sets. It exists only in worlds created while a test asked for it, so no other
// test gets its channels.
UCLASS()
class CKTESTS_API UCk_ActorRelay_TestPoolGroup_Subsystem_UE : public UCk_ActorRelay_Group_Subsystem_Base_UE
{
    GENERATED_BODY()

public:
    CK_GENERATED_BODY(UCk_ActorRelay_TestPoolGroup_Subsystem_UE);

public:
    struct FLimits
    {
        bool IsEnabled = false;
        int32 Channels = 1;
        int32 MaxEntities = 0;
        bool AllowsOverflow = false;
    };

    static FLimits Limits;

public:
    auto
    ShouldCreateSubsystem(
        UObject* InOuter) const -> bool override;

public:
    auto
    Get_GroupTag() const -> FGameplayTag override;

    auto
    Get_ActorClass() const -> TSubclassOf<ACk_ActorRelay_UE> override;

    auto
    Get_OwnershipPolicy() const -> ECk_ActorRelay_OwnershipPolicy override;

    auto
    Get_ChannelCount() const -> int32 override;

    auto
    Get_PreferredWarmChannelCount() const -> int32 override;

    auto
    Get_MaxEntitiesPerChannel() const -> int32 override;

    auto
    Get_AllowsOverflowWhenPoolIsFull() const -> bool override;
};

// --------------------------------------------------------------------------------------------------------------------
