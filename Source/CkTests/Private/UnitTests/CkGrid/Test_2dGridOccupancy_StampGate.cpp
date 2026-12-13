#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"

#include "CkCore/Enums/CkEnums.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"

#include "CkGrid/2dGridSystem/Grid/Ck2dGridSystem_Utils.h"
#include "CkGrid/2dGridSystem/Occupancy/Ck2dGridOccupancy_Fragment.h"
#include "CkGrid/2dGridSystem/Occupancy/Ck2dGridOccupancy_Utils.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

// --------------------------------------------------------------------------------------------------------------------
//
// Pins the dirty gate on FProcessor_2dGridOccupancy_StampCells through a real PIE scheduler.
//
// (a) An idle grid is not walked. StampCells' view requires FTag_2dGridOccupancy_NeedsStamp, so a grid without
//     the tag is provably not visited. The test asserts the tag is gone once stamping settles and stays gone
//     over several ticks, on the changed grid and on an untouched second grid.
// (b) Add, move (remove + add, the shape Request_Place and client SyncReplication use), a raw
//     Request_DestroyEntity on the placement entity (bypassing Request_RemovePlacement), and occupant
//     destruction all still restamp. Add and the move/raw-destroy cases are asserted after a fixed
//     StampBoundFrames, the un-gated timing (a placement destroyed on tick N un-stamps on tick N+1); the
//     occupant case has an extra destroy hop and uses WaitUntil, as the existing occupancy test does.
//
// --------------------------------------------------------------------------------------------------------------------

namespace ck_test_grid_occupancy_stamp_gate
{
    constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    constexpr auto EntryMapPath = TEXT("/Engine/Maps/Entry");
    constexpr auto ReadyTimeoutSeconds = 30.0;
    // Latent updates after a server action: at least two world ticks, the un-gated removal timing (N, N+1).
    constexpr auto StampBoundFrames = 3;
    constexpr auto IdleFrames = 5;

    struct FScenario
    {
        FCk_Handle _Owner;
        FCk_Handle_2dGridSystem _GridA;
        FCk_Handle_2dGridSystem _GridB;
        FCk_Handle _MovedOccupant;
        FCk_Handle _DestroyedOccupant;
        FCk_Handle _IdleOccupant;
        FCk_Handle_2dGridPlacement _FirstPlacement;
        FCk_Handle_2dGridPlacement _MovedPlacement;
        FCk_Handle_2dGridPlacement _OccupantPlacement;
        FCk_Handle_2dGridPlacement _IdlePlacement;
    };

    auto
        MakeGridParams(
            const FIntPoint& InDimensions) -> FCk_2dGridSystem_Spec
    {
        return FCk_2dGridSystem_Spec{InDimensions, FVector2D{100.0f, 100.0f}};
    }

    auto
        MakeAuthorityNetSettings() -> FCk_Net_ConnectionSettings
    {
        return FCk_Net_ConnectionSettings{
            ECk_Replication::DoesNotReplicate,
            ECk_Net_NetModeType::ClientAndHost,
            ECk_Net_EntityNetRole::Authority};
    }

    auto
        Get_IsMarked(
            const FCk_Handle_2dGridSystem& InGrid) -> bool
    {
        return ck::IsValid(InGrid) && InGrid.Has<ck::FTag_2dGridOccupancy_NeedsStamp>();
    }

    auto
        Get_IsStampedBy(
            const FCk_Handle_2dGridSystem& InGrid,
            const FIntPoint& InCoordinate,
            const FCk_Handle_2dGridPlacement& InPlacement) -> bool
    {
        return UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(InGrid, InCoordinate)
            && UCk_Utils_2dGridOccupancy_UE::Get_PlacementAt(InGrid, InCoordinate) == InPlacement;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkGrid_OccupancyStampGate_IdleSkippedChangesRestamp,
    "Ck.Grid.OccupancyStampGate.IdleSkippedChangesRestamp",
    ck_test_grid_occupancy_stamp_gate::TestFlags)

bool FCkGrid_OccupancyStampGate_IdleSkippedChangesRestamp::RunTest(const FString& Parameters)
{
    using namespace ck_test_grid_occupancy_stamp_gate;

    auto Scenario = MakeShared<FScenario>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, EntryMapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, ReadyTimeoutSeconds));

    // --- Add: marks the grid synchronously and stamps.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld* InWorld) -> void
        {
            Scenario->_Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity_TransientOwner(InWorld);
            if (NOT TestTrue(TEXT("transient test owner was created"), ck::IsValid(Scenario->_Owner)))
            { return; }

            UCk_Utils_Net_UE::Add(Scenario->_Owner, MakeAuthorityNetSettings());

            Scenario->_GridA = UCk_Utils_2dGridSystem_UE::Create(
                Scenario->_Owner, FTransform::Identity, MakeGridParams(FIntPoint{8, 8}));
            Scenario->_GridB = UCk_Utils_2dGridSystem_UE::Create(
                Scenario->_Owner, FTransform{FVector{2000.0, 0.0, 0.0}}, MakeGridParams(FIntPoint{4, 4}));

            Scenario->_MovedOccupant = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Scenario->_Owner);
            Scenario->_DestroyedOccupant = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Scenario->_Owner);
            Scenario->_IdleOccupant = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Scenario->_Owner);

            if (NOT TestTrue(TEXT("both grids and all occupants were created"),
                ck::IsValid(Scenario->_GridA) && ck::IsValid(Scenario->_GridB)
                    && ck::IsValid(Scenario->_MovedOccupant)
                    && ck::IsValid(Scenario->_DestroyedOccupant)
                    && ck::IsValid(Scenario->_IdleOccupant)))
            { return; }

            Scenario->_FirstPlacement = UCk_Utils_2dGridOccupancy_UE::Request_AddPlacement(
                Scenario->_GridA,
                Scenario->_MovedOccupant,
                FIntPoint{1, 1},
                ECk_CardinalRotation::None,
                TArray<FIntPoint>{FIntPoint{1, 1}, FIntPoint{2, 1}},
                {});
            Scenario->_IdlePlacement = UCk_Utils_2dGridOccupancy_UE::Request_AddPlacement(
                Scenario->_GridB,
                Scenario->_IdleOccupant,
                FIntPoint{0, 0},
                ECk_CardinalRotation::None,
                TArray<FIntPoint>{FIntPoint{0, 0}},
                {});

            TestTrue(TEXT("Request_AddPlacement marks Grid A synchronously"), Get_IsMarked(Scenario->_GridA));
            TestTrue(TEXT("Request_AddPlacement marks Grid B synchronously"), Get_IsMarked(Scenario->_GridB));
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(StampBoundFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestTrue(TEXT("first placement is stamped on both cells"),
                    Get_IsStampedBy(Scenario->_GridA, FIntPoint{1, 1}, Scenario->_FirstPlacement)
                    && Get_IsStampedBy(Scenario->_GridA, FIntPoint{2, 1}, Scenario->_FirstPlacement))
                && TestTrue(TEXT("Grid B placement is stamped"),
                    Get_IsStampedBy(Scenario->_GridB, FIntPoint{0, 0}, Scenario->_IdlePlacement));
        }),
        TEXT("add restamps within the un-gated bound")));

    // --- Idle: the mark is consumed and nothing re-adds it, so StampCells does not visit either grid.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(IdleFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestFalse(TEXT("idle Grid A carries no NeedsStamp tag, so StampCells skips it"),
                    Get_IsMarked(Scenario->_GridA))
                && TestFalse(TEXT("idle Grid B carries no NeedsStamp tag, so StampCells skips it"),
                    Get_IsMarked(Scenario->_GridB))
                && TestTrue(TEXT("skipping an idle grid keeps its stamps"),
                    Get_IsStampedBy(Scenario->_GridA, FIntPoint{1, 1}, Scenario->_FirstPlacement)
                    && Get_IsStampedBy(Scenario->_GridB, FIntPoint{0, 0}, Scenario->_IdlePlacement));
        }),
        TEXT("idle grids are not walked")));

    // --- Move: remove + re-add for the same occupant.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld*) -> void
        {
            if (ck::Is_NOT_Valid(Scenario->_GridA) || ck::Is_NOT_Valid(Scenario->_FirstPlacement))
            { AddError(TEXT("move stage requires Grid A and the first placement")); return; }

            UCk_Utils_2dGridOccupancy_UE::Request_RemovePlacement(Scenario->_FirstPlacement, {});
            Scenario->_MovedPlacement = UCk_Utils_2dGridOccupancy_UE::Request_AddPlacement(
                Scenario->_GridA,
                Scenario->_MovedOccupant,
                FIntPoint{5, 5},
                ECk_CardinalRotation::None,
                TArray<FIntPoint>{FIntPoint{5, 5}, FIntPoint{5, 6}},
                {});
            TestTrue(TEXT("moved placement was created"), ck::IsValid(Scenario->_MovedPlacement));
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(StampBoundFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestFalse(TEXT("old footprint (1,1) is un-stamped"),
                    UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(Scenario->_GridA, FIntPoint{1, 1}))
                && TestFalse(TEXT("old footprint (2,1) is un-stamped"),
                    UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(Scenario->_GridA, FIntPoint{2, 1}))
                && TestTrue(TEXT("new footprint is stamped by the moved placement"),
                    Get_IsStampedBy(Scenario->_GridA, FIntPoint{5, 5}, Scenario->_MovedPlacement)
                    && Get_IsStampedBy(Scenario->_GridA, FIntPoint{5, 6}, Scenario->_MovedPlacement))
                && TestFalse(TEXT("Grid A mark is consumed after the move"), Get_IsMarked(Scenario->_GridA))
                && TestFalse(TEXT("an untouched grid is never marked by another grid's change"),
                    Get_IsMarked(Scenario->_GridB));
        }),
        TEXT("move restamps within the un-gated bound")));

    // --- Raw destroy of the placement entity: no Request_RemovePlacement, only the EndPlay marker sees it.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld*) -> void
        {
            if (ck::Is_NOT_Valid(Scenario->_MovedPlacement))
            { AddError(TEXT("raw-destroy stage requires the moved placement")); return; }

            auto PlacementBase = FCk_Handle{Scenario->_MovedPlacement};
            UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(PlacementBase);

            TestFalse(TEXT("a raw destroy does not mark the grid synchronously (the EndPlay window does)"),
                Get_IsMarked(Scenario->_GridA));
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(StampBoundFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestFalse(TEXT("raw-destroyed placement's (5,5) is un-stamped"),
                    UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(Scenario->_GridA, FIntPoint{5, 5}))
                && TestFalse(TEXT("raw-destroyed placement's (5,6) is un-stamped"),
                    UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(Scenario->_GridA, FIntPoint{5, 6}))
                && TestFalse(TEXT("Grid A mark is consumed after the raw destroy"), Get_IsMarked(Scenario->_GridA));
        }),
        TEXT("a placement destroyed outside Request_RemovePlacement still un-stamps")));

    // --- Occupant destruction: the death-watch destroys the placement one hop later.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld*) -> void
        {
            if (ck::Is_NOT_Valid(Scenario->_GridA) || ck::Is_NOT_Valid(Scenario->_DestroyedOccupant))
            { AddError(TEXT("occupant stage requires Grid A and its occupant")); return; }

            Scenario->_OccupantPlacement = UCk_Utils_2dGridOccupancy_UE::Request_AddPlacement(
                Scenario->_GridA,
                Scenario->_DestroyedOccupant,
                FIntPoint{3, 3},
                ECk_CardinalRotation::None,
                TArray<FIntPoint>{FIntPoint{3, 3}},
                {});
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(StampBoundFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestTrue(TEXT("occupant placement is stamped"),
                Get_IsStampedBy(Scenario->_GridA, FIntPoint{3, 3}, Scenario->_OccupantPlacement));
        }),
        TEXT("occupant placement stamps within the un-gated bound")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Scenario](UWorld*) -> void
        {
            if (ck::Is_NOT_Valid(Scenario->_DestroyedOccupant))
            { AddError(TEXT("occupant stage requires a valid occupant")); return; }

            auto OccupantToDestroy = Scenario->_DestroyedOccupant;
            UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(OccupantToDestroy);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([Scenario]() -> bool
        {
            return NOT UCk_Utils_2dGridOccupancy_UE::Get_IsOccupied(Scenario->_GridA, FIntPoint{3, 3});
        }),
        ReadyTimeoutSeconds,
        TEXT("destroying the occupant un-stamps its placement")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(IdleFrames));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Scenario]() -> bool
        {
            return TestFalse(TEXT("Grid A settles unmarked"), Get_IsMarked(Scenario->_GridA))
                && TestFalse(TEXT("Grid B stayed unmarked throughout"), Get_IsMarked(Scenario->_GridB))
                && TestTrue(TEXT("Grid B stamp survived every Grid A change"),
                    Get_IsStampedBy(Scenario->_GridB, FIntPoint{0, 0}, Scenario->_IdlePlacement));
        }),
        TEXT("grids settle unmarked after every change")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([Scenario](UWorld*) -> void
        {
            auto OwnerToDestroy = Scenario->_Owner;
            UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(OwnerToDestroy);
        })));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
