// Language=angelscript

//============================================================================
// CK TRANSFORM - TEST-ONLY SUPPORT: replicated turners eased on a machine without authority
//============================================================================
//
// Fixtures for CkAutoTest_Net_ReplicatedRotation_*. A turner is a bare Replicates root with a replicated Transform.
// The authority composes it at its spawn rotation; a machine without authority composes it at identity and adds
// TransformInterpolation, so only replicated rotations move its copy and every one after the first is eased.
//============================================================================

namespace constants_replicated_rotation_test
{
    const FName k_Tag = n"TAG_CkTestReplicatedRotation";
    const float32 k_SmoothRotationSeconds = 0.5f;
    // A change below this between two samples is no change.
    const float64 k_RestStepDegrees = 0.001;
}

struct FCk_TESTONLY_ReplicatedRotation_Local
{
    UPROPERTY()
    int32 Id = 0;
}

struct FCk_TESTONLY_ReplicatedRotation_TurnerParams
{
    UPROPERTY()
    int32 Id = 0;

    UPROPERTY()
    FVector SpawnLocation = FVector::ZeroVector;

    UPROPERTY()
    FRotator SpawnRotation = FRotator::ZeroRotator;

    FCk_TESTONLY_ReplicatedRotation_TurnerParams() {}

    FCk_TESTONLY_ReplicatedRotation_TurnerParams(int32 InId, FVector InSpawnLocation, FRotator InSpawnRotation)
    {
        Id = InId;
        SpawnLocation = InSpawnLocation;
        SpawnRotation = InSpawnRotation;
    }
}

class UCk_TESTONLY_ReplicatedRotation_Turner_EntityScript : UCk_GenericEntityScript_UE
{
    default _ShowInPlaceActors = false;
    default _Replication = ECk_Replication::Replicates;

    UPROPERTY(ExposeOnSpawn)
    int32 Id = 0;

    UPROPERTY(ExposeOnSpawn)
    FVector SpawnLocation = FVector::ZeroVector;

    UPROPERTY(ExposeOnSpawn)
    FRotator SpawnRotation = FRotator::ZeroRotator;

    UFUNCTION(BlueprintOverride)
    ECk_EntityScript_ConstructionFlow DoConstruct(FCk_Handle& InHandle)
    {
        utils_entity_tag::Add(InHandle, constants_replicated_rotation_test::k_Tag);

        const auto HasAuthority = utils_net::Get_HasAuthority(InHandle);
        const auto Start = HasAuthority ? SpawnRotation : FRotator::ZeroRotator;
        utils_transform::Add(InHandle, FTransform(Start, SpawnLocation), ECk_Replication::Replicates);

        if (HasAuthority == false)
        {
            auto Settings = FCk_Transform_Interpolation_Settings();
            Settings.Set_SmoothRotationTime(FCk_Time(constants_replicated_rotation_test::k_SmoothRotationSeconds));
            utils_transform_interpolation::Add(InHandle, Settings);
        }

        auto Local = FCk_TESTONLY_ReplicatedRotation_Local();
        Local.Id = Id;
        InHandle.Add_Fragment(Local);
        return ECk_EntityScript_ConstructionFlow::Finished;
    }
}

// One turner's per-frame samples between a start and a target, both on one great circle.
struct FCk_TESTONLY_ReplicatedRotation_Track
{
    UPROPERTY()
    FQuat Start;

    UPROPERTY()
    FQuat Target;

    UPROPERTY()
    FQuat Previous;

    UPROPERTY()
    int64 PreviousFrame = -1;

    UPROPERTY()
    int32 MovingFrames = 0;

    UPROPERTY()
    int32 RestFrames = 0;

    UPROPERTY()
    float64 MaxTravelDegrees = 0.0;

    UPROPERTY()
    float64 TotalTravelDegrees = 0.0;

    // How far the longest detour via a sample exceeds the direct start-to-target arc.
    UPROPERTY()
    float64 MaxArcExcessDegrees = 0.0;

    UPROPERTY()
    float64 MaxDegreesPerFrame = 0.0;

    void Begin(FQuat InStart, FQuat InTarget, FQuat InCurrent, int64 InFrame)
    {
        Start = InStart;
        Target = InTarget;
        Previous = InCurrent;
        PreviousFrame = InFrame;
        MovingFrames = 0;
        RestFrames = 0;
        MaxTravelDegrees = 0.0;
        TotalTravelDegrees = 0.0;
        MaxArcExcessDegrees = 0.0;
        MaxDegreesPerFrame = 0.0;
    }

    void Sample(FQuat InCurrent, int64 InFrame)
    {
        const auto Step = utils_replicated_rotation_test::Get_Degrees(Previous, InCurrent);
        const auto Frames = Math::Max(1.0, float64(InFrame - PreviousFrame));
        const auto FromStart = utils_replicated_rotation_test::Get_Degrees(Start, InCurrent);
        const auto ToTarget = utils_replicated_rotation_test::Get_Degrees(InCurrent, Target);
        const auto Direct = utils_replicated_rotation_test::Get_Degrees(Start, Target);

        MaxDegreesPerFrame = Math::Max(MaxDegreesPerFrame, Step / Frames);
        TotalTravelDegrees += Step;
        MaxTravelDegrees = Math::Max(MaxTravelDegrees, FromStart);
        MaxArcExcessDegrees = Math::Max(MaxArcExcessDegrees, FromStart + ToTarget - Direct);

        if (Step > constants_replicated_rotation_test::k_RestStepDegrees)
        {
            MovingFrames += 1;
            RestFrames = 0;
        }
        else
        { RestFrames += 1; }

        Previous = InCurrent;
        PreviousFrame = InFrame;
    }

    bool Get_IsRestingNear(FQuat InRotation, float64 InToleranceDegrees, int32 InRestFrames) const
    {
        return RestFrames >= InRestFrames && utils_replicated_rotation_test::Get_Degrees(Previous, InRotation) <= InToleranceDegrees;
    }

    FString Format() const
    {
        return f"moving={MovingFrames} maxTravel={MaxTravelDegrees :.3} total={TotalTravelDegrees :.3} arcExcess={MaxArcExcessDegrees :.3} maxPerFrame={MaxDegreesPerFrame :.3} toTarget={utils_replicated_rotation_test::Get_Degrees(Previous, Target) :.3}";
    }
}

namespace utils_replicated_rotation_test
{
    float64 Get_Degrees(FQuat InA, FQuat InB)
    {
        return Math::RadiansToDegrees(InA.AngularDistance(InB));
    }

    FQuat Get_Rotation(const FCk_Handle_Transform& InTurner)
    {
        return utils_transform::Get_EntityCurrentTransform(InTurner).GetRotation();
    }

    // The live turner with InId on InAny's machine; invalid while it has not arrived.
    FCk_Handle_Transform Find(const FCk_Handle& InAny, int32 InId)
    {
        for (auto Candidate : utils_entity_tag::ForEach_Entity(InAny, constants_replicated_rotation_test::k_Tag))
        {
            if (utils_entity_lifetime::Get_IsPendingDestroy(Candidate, ECk_EntityLifetime_DestructionPhase::BeginDestroy))
            { continue; }

            if (Candidate.Has_Fragment(FCk_TESTONLY_ReplicatedRotation_Local) == false || utils_transform::Has(Candidate) == false)
            { continue; }

            if (Candidate.Get_Fragment(FCk_TESTONLY_ReplicatedRotation_Local).Id == InId)
            { return Candidate.As_Transform(); }
        }

        return FCk_Handle_Transform();
    }

    // Authority only.
    void Request_Turn(FCk_Handle_Transform& InTurner, FQuat InRotation)
    {
        auto Request = FCk_Request_Transform_SetRotation(InRotation.Rotator());
        Request.Set_LocalWorld(ECk_LocalWorld::World);
        utils_transform::Request_SetRotation(InTurner, Request);
    }
}
