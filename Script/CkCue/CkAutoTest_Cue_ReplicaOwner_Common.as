// Language=angelscript

//============================================================================
// CK CUE - AUTOMATION TEST: SHARED FIXTURES FOR CUES OWNED BY A REPLICA
//============================================================================
//
// A Replicates owner script whose authority, in its own DoBeginPlay, fires one
// Reliable and one Unreliable ServerAndAllClients cue at itself: the cue RPC
// leaves in the same server frame as the owner's first replication. Each cue
// counts itself on its lifetime owner, so on a client the count sits on the
// replica, and counts a run that began before the owner had constructed.
//============================================================================

namespace Ck
{
    asset Asset_AutoTest_Cue_ReplicaOwner_Tags of UCk_GameplayTags
    {
        GameplayTags.Add(n"AutoTest.Cue.ReplicaOwner.Reliable");
        GameplayTags.Add(n"AutoTest.Cue.ReplicaOwner.Unreliable");
    }
}

namespace constants_autotest_cue_replica_owner
{
    const FName k_Tag = n"TAG_CkTestCueReplicaOwner";
}

struct FCk_Fragment_AutoTestCue_ReplicaOwnerRecord
{
    UPROPERTY()
    int32 Reliable = 0;

    UPROPERTY()
    int32 Unreliable = 0;

    UPROPERTY()
    int32 BeforeOwnerConstructed = 0;
}

namespace utils_autotest_cue_replica_owner
{
    FCk_Fragment_AutoTestCue_ReplicaOwnerRecord Get_Record(FCk_Handle InOwner)
    {
        if (ck::Is_NOT_Valid(InOwner) || InOwner.Has_Fragment(FCk_Fragment_AutoTestCue_ReplicaOwnerRecord) == false)
        { return FCk_Fragment_AutoTestCue_ReplicaOwnerRecord(); }

        return InOwner.Get_Fragment(FCk_Fragment_AutoTestCue_ReplicaOwnerRecord);
    }

    TArray<FCk_Handle> Get_Owners(const FCk_Handle& InAny)
    {
        auto Owners = TArray<FCk_Handle>();
        for (auto Candidate : utils_entity_tag::ForEach_Entity(InAny, constants_autotest_cue_replica_owner::k_Tag))
        {
            if (utils_entity_lifetime::Get_IsPendingDestroy(Candidate, ECk_EntityLifetime_DestructionPhase::BeginDestroy))
            { continue; }

            Owners.Add(Candidate);
        }
        return Owners;
    }

    void Record(FCk_Handle InCue, bool InReliable)
    {
        auto Owner = utils_entity_lifetime::Get_LifetimeOwner(InCue);
        if (ck::Is_NOT_Valid(Owner))
        { return; }

        auto& Record = Owner.AddOrGet_Fragment(FCk_Fragment_AutoTestCue_ReplicaOwnerRecord);
        if (utils_entity_tag::Has(Owner, constants_autotest_cue_replica_owner::k_Tag) == false)
        { Record.BeforeOwnerConstructed += 1; }

        if (InReliable)
        { Record.Reliable += 1; }
        else
        { Record.Unreliable += 1; }
    }
}

class UCk_AutoTestCue_ReplicaOwner_Reliable : UCk_GenericCue_EntityScript
{
    default _Replication = ECk_Replication::DoesNotReplicate;
    default _LifetimeBehavior = ECk_Cue_LifetimeBehavior::AfterOneFrame;
    default _ConcurrencyPolicy = ECk_Cue_ConcurrencyPolicy::AllowMultiple;

    UFUNCTION(BlueprintOverride)
    FGameplayTag Get_CueName() const
    {
        return utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Reliable");
    }

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        utils_autotest_cue_replica_owner::Record(InHandle, true);
    }
}

class UCk_AutoTestCue_ReplicaOwner_Unreliable : UCk_GenericCue_EntityScript
{
    default _Replication = ECk_Replication::DoesNotReplicate;
    default _LifetimeBehavior = ECk_Cue_LifetimeBehavior::AfterOneFrame;
    default _ConcurrencyPolicy = ECk_Cue_ConcurrencyPolicy::AllowMultiple;

    UFUNCTION(BlueprintOverride)
    FGameplayTag Get_CueName() const
    {
        return utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Unreliable");
    }

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        utils_autotest_cue_replica_owner::Record(InHandle, false);
    }
}

// A replicated transform gives the owner a replicated object besides its driver, as the delivery truck that
// first showed the defect has.
class UCk_AutoTestCue_ReplicaOwner_EntityScript : UCk_GenericEntityScript_UE
{
    default _ShowInPlaceActors = false;
    default _Replication = ECk_Replication::Replicates;

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        utils_entity_tag::Add(InHandle, constants_autotest_cue_replica_owner::k_Tag);
        utils_transform::Add(InHandle, FTransform(FVector(0.0, 0.0, 200.0)), ECk_Replication::Replicates);
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        if (utils_net::Get_HasAuthority(InHandle) == false)
        { return; }

        auto Self = InHandle;
        utils_cue_generic::Request_ExecuteCue(Self,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Reliable"),
            FInstancedStruct(), ECk_Cue_ReliabilityPolicy::Reliable, ECk_Cue_MulticastPolicy::ServerAndAllClients);
        utils_cue_generic::Request_ExecuteCue(Self,
            utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.ReplicaOwner.Unreliable"),
            FInstancedStruct(), ECk_Cue_ReliabilityPolicy::Unreliable, ECk_Cue_MulticastPolicy::ServerAndAllClients);
    }
}
