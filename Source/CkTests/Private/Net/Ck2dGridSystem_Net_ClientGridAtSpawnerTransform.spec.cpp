// A grid placed through an ACk_EntitySpawner_UE sits at the spawner's transform on a client too. The grid adds its
// Transform from SpawnTransform with DoesNotReplicate (the grid is static, so each machine adds it at the same
// value), which makes SpawnTransform reaching the client as a spawn param the only thing that puts it there.
//
// Surface in Session Frontend: Ck.2dGridSystem.Net.ClientGridAtSpawnerTransform

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

#include "CkCore/Format/CkFormat.h"

#include "CkEcs/EntityScript/CkEntityScript_Fragment.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkEcsExt/Transform/CkTransform_Utils.h"

#include "CkEntitySpawner/CkEntitySpawner_Actor.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

#include "Ck2dGridSystem_Net_TestTypes.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_2d_grid_system_net_client_grid_at_spawner_transform
{
    // Counts the listen server's own window, so it is also the number of PIE worlds.
    constexpr auto NumPIEClients = 2;
    constexpr auto PIEReadyTimeoutSeconds = 30.0f;
    constexpr auto ConstructTimeoutSeconds = 12.0;

    constexpr auto LocationTolerance = 0.01;
    constexpr auto RotationToleranceDegrees = 0.01;

    auto
        Get_Placement()
        -> FTransform
    {
        return FTransform{FRotator{0.0, -37.25, 0.0}, FVector{-2210.5, 1385.75, 42.0}};
    }

    // The grid entity once its script has begun play and its Transform exists.
    auto
        Find_Grid(
            UWorld* InWorld)
        -> FCk_Handle
    {
        if (InWorld == nullptr)
        { return {}; }

        auto Transient = UCk_Utils_EcsWorld_Subsystem_UE::TryGet_TransientEntityForWorld(*InWorld);
        if (ck::Is_NOT_Valid(Transient))
        { return {}; }

        auto Found = FCk_Handle{};

        Transient.View<ck::FFragment_EntityScript>().ForEach(
            [&](FCk_Entity InEntity, const ck::FFragment_EntityScript& InFragment) -> void
            {
                const auto* Script = InFragment.Get_Script().Get();
                if (Script == nullptr || Script->GetClass() != UCk_TESTONLY_2dGridSystem_Placed_EntityScript::StaticClass())
                { return; }

                const auto Handle = ck::MakeHandle(InEntity, Transient);
                if (NOT Handle.Has<ck::FTag_EntityScript_HasBegunPlay>() || NOT UCk_Utils_Transform_UE::Has(Handle))
                { return; }

                if (ck::Is_NOT_Valid(Found))
                { Found = Handle; }
            });

        return Found;
    }

    auto
        Get_GridTransform(
            UWorld* InWorld)
        -> TOptional<FTransform>
    {
        auto Grid = Find_Grid(InWorld);
        if (ck::Is_NOT_Valid(Grid))
        { return {}; }

        return UCk_Utils_Transform_UE::Get_EntityCurrentTransform(UCk_Utils_Transform_UE::Cast(Grid));
    }

    auto
        Describe(
            const TOptional<FTransform>& InTransform)
        -> FString
    {
        if (NOT InTransform.IsSet())
        { return TEXT("no grid"); }

        return ck::Format_UE(TEXT("at {} yaw {}"), InTransform->GetLocation().ToString(), InTransform->Rotator().Yaw);
    }

    auto
        Get_IsAtPlacement(
            const TOptional<FTransform>& InTransform)
        -> bool
    {
        const auto Placement = Get_Placement();

        return InTransform.IsSet() &&
            InTransform->GetLocation().Equals(Placement.GetLocation(), LocationTolerance) &&
            InTransform->Rotator().Equals(Placement.Rotator(), RotationToleranceDegrees);
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCk2dGridSystemNet_ClientGridAtSpawnerTransform,
    "Ck.2dGridSystem.Net.ClientGridAtSpawnerTransform",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCk2dGridSystemNet_ClientGridAtSpawnerTransform::RunTest(const FString& Parameters)
{
    using namespace ck_2d_grid_system_net_client_grid_at_spawner_transform;

    // CkActorRelay x Iris ambient noise under PIE, as in the other net specs. Restored below.
    bSuppressLogErrors = true;
    bSuppressLogWarnings = true;

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(NumPIEClients, FString{TEXT("/Engine/Maps/Entry")}));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(NumPIEClients, PIEReadyTimeoutSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            const auto Placement = Get_Placement();
            auto* Spawner = InServer->SpawnActorDeferred<ACk_EntitySpawner_UE>(ACk_EntitySpawner_UE::StaticClass(), Placement);
            if (Spawner == nullptr)
            {
                AddError(TEXT("server: the spawner actor was not created"));
                return;
            }

            Spawner->EditorOnly_InitializeEntityScript(UCk_TESTONLY_2dGridSystem_Placed_EntityScript::StaticClass());
            UGameplayStatics::FinishSpawningActor(Spawner, Placement);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            return ck::IsValid(Find_Grid(ck::auto_test::net::Get_ServerWorld())) &&
                ck::IsValid(Find_Grid(ck::auto_test::net::Get_ClientWorld(0)));
        }),
        ConstructTimeoutSeconds,
        TEXT("the placed grid has begun play with a Transform on the server and on the client")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this]() -> bool
        {
            const auto Placed = ck::Format_UE(TEXT("spawner {}"), Describe(Get_Placement()));
            const auto Server = Get_GridTransform(ck::auto_test::net::Get_ServerWorld());
            const auto Client = Get_GridTransform(ck::auto_test::net::Get_ClientWorld(0));

            TestTrue(*ck::Format_UE(TEXT("[Server] (control) the grid is at its spawner's transform (grid {}, {})"),
                    Describe(Server), Placed),
                Get_IsAtPlacement(Server));

            TestTrue(*ck::Format_UE(TEXT("[Client] the grid is at its spawner's transform, not the class default "
                    "SpawnTransform (grid {}, server grid {}, {})"), Describe(Client), Describe(Server), Placed),
                Get_IsAtPlacement(Client));

            return true;
        }),
        TEXT("the client grid's Transform equals the spawner's placement")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
        {
            FAutomationTestBase::bSuppressLogErrors = false;
            FAutomationTestBase::bSuppressLogWarnings = false;
            return true;
        }),
        TEXT("restore log suppression statics")));

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
