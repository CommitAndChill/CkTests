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

// An owner whose spawn params carry a long string, so its replication driver needs many packets to reach a client
// while a cue its authority fires in its first frame is sent at once.
class UCk_AutoTestCue_HeldBackOwner_EntityScript : UCk_AutoTestCue_ReplicaOwner_EntityScript
{
    UPROPERTY(ExposeOnSpawn)
    FString Ballast;
}

//----------------------------------------------------------------------------
// Fixtures for the rows that pin what a relayed cue carries: a handle in its
// spawn params, the player it excludes, and an owner destroyed in the frame
// the cue was sent. The Signal cue counts itself on its owner; the rows use it
// as a handshake between the machines (ServerOnly from the client, or
// ServerAndAllClients from the server).
//----------------------------------------------------------------------------

namespace Ck
{
    asset Asset_AutoTest_Cue_RelayMessage_Tags of UCk_GameplayTags
    {
        GameplayTags.Add(n"AutoTest.Cue.RelayMessage.Signal");
        GameplayTags.Add(n"AutoTest.Cue.RelayMessage.CarriedHandle");
        GameplayTags.Add(n"AutoTest.Cue.RelayMessage.OutlivesOwner");
    }
}

namespace constants_autotest_cue_relay_message
{
    const FName k_HandleTargetTag = n"TAG_CkTestCueRelayHandleTarget";
    const FName k_RecorderTag = n"TAG_CkTestCueRelayRecorder";
}

struct FCk_Fragment_AutoTestCue_SignalRecord
{
    UPROPERTY()
    int32 Count = 0;
}

struct FCk_Fragment_AutoTestCue_CarriedHandleRecord
{
    UPROPERTY()
    int32 Reliable = 0;

    UPROPERTY()
    int32 Unreliable = 0;

    UPROPERTY()
    int32 ReliableSawTarget = 0;

    UPROPERTY()
    int32 UnreliableSawTarget = 0;

    UPROPERTY()
    FString LastSeen;
}

struct FCk_Fragment_AutoTestCue_OutlivesOwnerRecord
{
    UPROPERTY()
    int32 Reliable = 0;

    UPROPERTY()
    int32 Unreliable = 0;
}

USTRUCT()
struct FCk_AutoTestCue_RelayMessage_SpawnParams
{
    UPROPERTY()
    ECk_Cue_ReliabilityPolicy Reliability = ECk_Cue_ReliabilityPolicy::Reliable;

    UPROPERTY()
    FCk_Handle Target;

    FCk_AutoTestCue_RelayMessage_SpawnParams() {}
    FCk_AutoTestCue_RelayMessage_SpawnParams(ECk_Cue_ReliabilityPolicy InReliability, FCk_Handle InTarget)
    {
        Reliability = InReliability;
        Target = InTarget;
    }
}

namespace utils_autotest_cue_relay_message
{
    FGameplayTag Get_SignalCueName()
    {
        return utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.RelayMessage.Signal");
    }

    FGameplayTag Get_CarriedHandleCueName()
    {
        return utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.RelayMessage.CarriedHandle");
    }

    FGameplayTag Get_OutlivesOwnerCueName()
    {
        return utils_gameplay_tag::ResolveGameplayTag(n"AutoTest.Cue.RelayMessage.OutlivesOwner");
    }

    TArray<FCk_Handle> Get_Tagged(const FCk_Handle& InAny, FName InTag)
    {
        auto Tagged = TArray<FCk_Handle>();
        for (auto Candidate : utils_entity_tag::ForEach_Entity(InAny, InTag))
        {
            if (utils_entity_lifetime::Get_IsPendingDestroy(Candidate, ECk_EntityLifetime_DestructionPhase::BeginDestroy))
            { continue; }

            Tagged.Add(Candidate);
        }
        return Tagged;
    }

    FCk_Handle Get_Single(const FCk_Handle& InAny, FName InTag)
    {
        auto Tagged = Get_Tagged(InAny, InTag);
        if (Tagged.Num() != 1)
        { return FCk_Handle(); }

        return Tagged[0];
    }

    FCk_Handle Get_SingleOwner(const FCk_Handle& InAny)
    {
        return Get_Single(InAny, constants_autotest_cue_replica_owner::k_Tag);
    }

    void Request_Signal(FCk_Handle InOwner, ECk_Cue_MulticastPolicy InMulticastPolicy)
    {
        auto Owner = InOwner;
        utils_cue_generic::Request_ExecuteCue(Owner, Get_SignalCueName(), FInstancedStruct(),
            ECk_Cue_ReliabilityPolicy::Reliable, InMulticastPolicy);
    }

    void Request_Probe(FCk_Handle InOwner, FGameplayTag InCueName, ECk_Cue_ReliabilityPolicy InReliability,
        FCk_Handle InTarget, ECk_Cue_MulticastPolicy InMulticastPolicy)
    {
        auto Owner = InOwner;
        utils_cue_generic::Request_ExecuteCue(Owner, InCueName,
            FInstancedStruct::Make(FCk_AutoTestCue_RelayMessage_SpawnParams(InReliability, InTarget)),
            InReliability, InMulticastPolicy);
    }

    int32 Get_SignalCount(FCk_Handle InOwner)
    {
        if (ck::Is_NOT_Valid(InOwner) || InOwner.Has_Fragment(FCk_Fragment_AutoTestCue_SignalRecord) == false)
        { return 0; }

        return InOwner.Get_Fragment(FCk_Fragment_AutoTestCue_SignalRecord).Count;
    }

    FCk_Fragment_AutoTestCue_CarriedHandleRecord Get_CarriedHandleRecord(FCk_Handle InOwner)
    {
        if (ck::Is_NOT_Valid(InOwner) || InOwner.Has_Fragment(FCk_Fragment_AutoTestCue_CarriedHandleRecord) == false)
        { return FCk_Fragment_AutoTestCue_CarriedHandleRecord(); }

        return InOwner.Get_Fragment(FCk_Fragment_AutoTestCue_CarriedHandleRecord);
    }

    FCk_Fragment_AutoTestCue_OutlivesOwnerRecord Get_OutlivesOwnerRecord(FCk_Handle InRecorder)
    {
        if (ck::Is_NOT_Valid(InRecorder) || InRecorder.Has_Fragment(FCk_Fragment_AutoTestCue_OutlivesOwnerRecord) == false)
        { return FCk_Fragment_AutoTestCue_OutlivesOwnerRecord(); }

        return InRecorder.Get_Fragment(FCk_Fragment_AutoTestCue_OutlivesOwnerRecord);
    }

    FString Format(const FCk_Fragment_AutoTestCue_CarriedHandleRecord& InRecord)
    {
        return f"reliable={InRecord.Reliable} unreliable={InRecord.Unreliable} reliableSawB={InRecord.ReliableSawTarget} unreliableSawB={InRecord.UnreliableSawTarget} last=[{InRecord.LastSeen}]";
    }
}

class UCk_AutoTestCue_RelayMessage_Signal : UCk_GenericCue_EntityScript
{
    default _Replication = ECk_Replication::DoesNotReplicate;
    default _LifetimeBehavior = ECk_Cue_LifetimeBehavior::AfterOneFrame;
    default _ConcurrencyPolicy = ECk_Cue_ConcurrencyPolicy::AllowMultiple;

    UFUNCTION(BlueprintOverride)
    FGameplayTag Get_CueName() const
    {
        return utils_autotest_cue_relay_message::Get_SignalCueName();
    }

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Owner = utils_entity_lifetime::Get_LifetimeOwner(InHandle);
        if (ck::Is_NOT_Valid(Owner))
        { return; }

        auto& Record = Owner.AddOrGet_Fragment(FCk_Fragment_AutoTestCue_SignalRecord);
        Record.Count += 1;
    }
}

// Counts itself on its owner, per reliability, and whether its Target is this machine's single handle-target entity.
class UCk_AutoTestCue_RelayMessage_CarriedHandle : UCk_GenericCue_EntityScript
{
    UPROPERTY(ExposeOnSpawn)
    ECk_Cue_ReliabilityPolicy Reliability = ECk_Cue_ReliabilityPolicy::Reliable;

    UPROPERTY(ExposeOnSpawn)
    FCk_Handle Target;

    default _Replication = ECk_Replication::DoesNotReplicate;
    default _LifetimeBehavior = ECk_Cue_LifetimeBehavior::AfterOneFrame;
    default _ConcurrencyPolicy = ECk_Cue_ConcurrencyPolicy::AllowMultiple;

    UFUNCTION(BlueprintOverride)
    FGameplayTag Get_CueName() const
    {
        return utils_autotest_cue_relay_message::Get_CarriedHandleCueName();
    }

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Owner = utils_entity_lifetime::Get_LifetimeOwner(InHandle);
        if (ck::Is_NOT_Valid(Owner))
        { return; }

        auto Targets = utils_autotest_cue_relay_message::Get_Tagged(InHandle, constants_autotest_cue_relay_message::k_HandleTargetTag);
        const auto TargetValid = ck::IsValid(Target);
        auto IsTarget = false;
        if (TargetValid && Targets.Num() == 1)
        { IsTarget = Target == Targets[0]; }

        auto& Record = Owner.AddOrGet_Fragment(FCk_Fragment_AutoTestCue_CarriedHandleRecord);
        Record.LastSeen = f"valid={TargetValid} targetsHere={Targets.Num()} isTarget={IsTarget}";

        if (Reliability == ECk_Cue_ReliabilityPolicy::Reliable)
        {
            Record.Reliable += 1;
            if (IsTarget)
            { Record.ReliableSawTarget += 1; }
        }
        else
        {
            Record.Unreliable += 1;
            if (IsTarget)
            { Record.UnreliableSawTarget += 1; }
        }
    }
}

// Counts itself, per reliability, on every entity tagged as a recorder in its world, so the count outlives its owner.
class UCk_AutoTestCue_RelayMessage_OutlivesOwner : UCk_GenericCue_EntityScript
{
    UPROPERTY(ExposeOnSpawn)
    ECk_Cue_ReliabilityPolicy Reliability = ECk_Cue_ReliabilityPolicy::Reliable;

    UPROPERTY(ExposeOnSpawn)
    FCk_Handle Target;

    default _Replication = ECk_Replication::DoesNotReplicate;
    default _LifetimeBehavior = ECk_Cue_LifetimeBehavior::AfterOneFrame;
    default _ConcurrencyPolicy = ECk_Cue_ConcurrencyPolicy::AllowMultiple;

    UFUNCTION(BlueprintOverride)
    FGameplayTag Get_CueName() const
    {
        return utils_autotest_cue_relay_message::Get_OutlivesOwnerCueName();
    }

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        return ECk_EntityScript_ConstructionFlow::Finished;
    }

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Recorders = utils_autotest_cue_relay_message::Get_Tagged(InHandle, constants_autotest_cue_relay_message::k_RecorderTag);
        for (int32 Index = 0; Index < Recorders.Num(); ++Index)
        {
            auto Recorder = Recorders[Index];
            auto& Record = Recorder.AddOrGet_Fragment(FCk_Fragment_AutoTestCue_OutlivesOwnerRecord);
            if (Reliability == ECk_Cue_ReliabilityPolicy::Reliable)
            { Record.Reliable += 1; }
            else
            { Record.Unreliable += 1; }
        }
    }
}

// A Replicates owner that fires nothing itself, so every cue it records was fired by the test.
class UCk_AutoTestCue_QuietOwner_EntityScript : UCk_GenericEntityScript_UE
{
    default _ShowInPlaceActors = false;
    default _Replication = ECk_Replication::Replicates;

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        utils_entity_tag::Add(InHandle, constants_autotest_cue_replica_owner::k_Tag);
        return ECk_EntityScript_ConstructionFlow::Finished;
    }
}

// A second Replicates entity, found by its own tag, that a cue's spawn params point at.
class UCk_AutoTestCue_HandleTarget_EntityScript : UCk_GenericEntityScript_UE
{
    default _ShowInPlaceActors = false;
    default _Replication = ECk_Replication::Replicates;

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        utils_entity_tag::Add(InHandle, constants_autotest_cue_relay_message::k_HandleTargetTag);
        return ECk_EntityScript_ConstructionFlow::Finished;
    }
}
