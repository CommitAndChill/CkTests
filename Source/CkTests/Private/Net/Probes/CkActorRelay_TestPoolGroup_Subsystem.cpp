#include "CkTests/Net/Probes/CkActorRelay_TestPoolGroup_Subsystem.h"

#include "CkTests/Net/Probes/CkActorRelay_TestProbe.h"

#include "NativeGameplayTags.h"

// --------------------------------------------------------------------------------------------------------------------

UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_CkTests_ActorRelay_TestPoolGroup, "CkTests.ActorRelay.TestPoolGroup");

UCk_ActorRelay_TestPoolGroup_Subsystem_UE::FLimits UCk_ActorRelay_TestPoolGroup_Subsystem_UE::Limits;

// --------------------------------------------------------------------------------------------------------------------

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    ShouldCreateSubsystem(
        UObject* InOuter) const
    -> bool
{
    return Limits.IsEnabled && Super::ShouldCreateSubsystem(InOuter);
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_GroupTag() const
    -> FGameplayTag
{
    return TAG_CkTests_ActorRelay_TestPoolGroup;
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_ActorClass() const
    -> TSubclassOf<ACk_ActorRelay_UE>
{
    return ACk_ActorRelay_TestProbe_UE::StaticClass();
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_OwnershipPolicy() const
    -> ECk_ActorRelay_OwnershipPolicy
{
    return ECk_ActorRelay_OwnershipPolicy::ServerOwned;
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_ChannelCount() const
    -> int32
{
    return Limits.Channels;
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_PreferredWarmChannelCount() const
    -> int32
{
    return Limits.Channels;
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_MaxEntitiesPerChannel() const
    -> int32
{
    return Limits.MaxEntities;
}

auto
    UCk_ActorRelay_TestPoolGroup_Subsystem_UE::
    Get_AllowsOverflowWhenPoolIsFull() const
    -> bool
{
    return Limits.AllowsOverflow;
}

// --------------------------------------------------------------------------------------------------------------------
