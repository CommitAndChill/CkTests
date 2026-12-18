#include "CkTests/Transform/CkAutoTest_ReplicatedPose_Utils.h"

#include "CkEcs/Net/CkNet_Utils.h"

#include "CkEcsExt/Transform/CkTransform_Fragment.h"

// --------------------------------------------------------------------------------------------------------------------

bool
    UCk_Utils_AutoTest_ReplicatedPose_UE::
    TryGet_ReplicatedLocation(
        const FCk_Handle& InHandle,
        FVector& OutLocation)
{
    if (ck::Is_NOT_Valid(InHandle))
    { return false; }

    const auto* Location = UCk_Utils_Net_UE::TryGetContainerFragmentData<FCk_RepData_Location>(InHandle);
    if (Location == nullptr)
    { return false; }

    OutLocation = Location->Value;
    return true;
}

bool
    UCk_Utils_AutoTest_ReplicatedPose_UE::
    TryGet_ReplicatedRotation(
        const FCk_Handle& InHandle,
        FRotator& OutRotation)
{
    if (ck::Is_NOT_Valid(InHandle))
    { return false; }

    const auto* Rotation = UCk_Utils_Net_UE::TryGetContainerFragmentData<FCk_RepData_Rotation>(InHandle);
    if (Rotation == nullptr)
    { return false; }

    OutRotation = Rotation->Value.Rotator();
    return true;
}

// --------------------------------------------------------------------------------------------------------------------
