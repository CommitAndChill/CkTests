#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"

#include "CkCrowd/Agent/CkCrowdAgent_DebugDraw_Processor.h"
#include "CkCrowd/Agent/CkCrowdAgent_DrawAgentRings_Processor.h"
#include "CkCrowd/Agent/CkCrowdAgent_DrawNavStatus_Processor.h"
#include "CkCrowd/Agent/CkCrowdAgent_DrawPlannedPath_Processor.h"
#include "CkCrowd/Agent/CkCrowdAgent_DrawSubFloorSpeed_Processor.h"
#include "CkCrowd/Agent/CkCrowdAgent_Utils.h"
#include "CkCrowd/Settings/CkCrowd_DebugSettings.h"

#include "CkCore/Diagnostics/CkDiagnosticVisibility.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkEcsExt/Transform/CkTransform_Utils.h"

#include "CkNavigation/Utils/CkNav_Utils.h"

#include "CkPhysics/Velocity/CkVelocity_Utils.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

#include "../CkUnitTest_Common.h"

#include <HAL/IConsoleManager.h>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_test_crowd_debug_draw_outer_gate
{
    constexpr auto EntryMapPath = TEXT("/Engine/Maps/Entry");
    constexpr auto ReadyTimeoutSeconds = 30.0f;
    constexpr auto AgentSetupTimeoutSeconds = 10.0f;

    static FCk_Handle_CrowdAgent GAgent;
    static bool GDrawSeparationBeforeTest = false;
    static bool GDrawPathTroubleBeforeTest = false;
    static bool GDrawAgentRingsBeforeTest = false;
    static bool GDrawPlannedPathsBeforeTest = false;

    struct FCVarBeforeTest
    {
        IConsoleVariable* _CVar = nullptr;
        FString _Value;
        EConsoleVariableFlags _Priority = ECVF_SetByConstructor;
    };

    static FCVarBeforeTest GStreamerMode;
    static FCVarBeforeTest GSelectedEntityId;
    static FCVarBeforeTest GSubFloorSpeedCm;

    auto Get_DrawSettings() -> UCk_Crowd_DebugSettings_UE*
    {
        return GetMutableDefault<UCk_Crowd_DebugSettings_UE>();
    }

    auto Get_IsAgentFullyComposed() -> bool
    {
        return ck::IsValid(GAgent) &&
               GAgent.Has<ck::FTag_CrowdAgent_HasProbe>() &&
               GAgent.Has<ck::FFragment_Nav_PathResult>() &&
               GAgent.Has<ck::FFragment_CrowdAgent_PathFollow>() &&
               GAgent.Has<ck::FFragment_CrowdAgent_DesiredVelocity>() &&
               GAgent.Has<ck::FFragment_Velocity>() &&
               GAgent.Has<ck::FFragment_CrowdAgent_PathTrouble>();
    }

    auto Capture_CVar(const TCHAR* InName) -> FCVarBeforeTest
    {
        auto* CVar = IConsoleManager::Get().FindConsoleVariable(InName);
        if (CVar == nullptr)
        { return {}; }

        return FCVarBeforeTest{
            CVar, CVar->GetString(), static_cast<EConsoleVariableFlags>(CVar->GetFlags() & ECVF_SetByMask)};
    }

    auto Restore_CVar(const FCVarBeforeTest& InBeforeTest) -> void
    {
        auto* CVar = InBeforeTest._CVar;
        if (CVar == nullptr)
        { return; }

        const auto CurrentPriority = static_cast<EConsoleVariableFlags>(CVar->GetFlags() & ECVF_SetByMask);
        CVar->Set(*InBeforeTest._Value, CurrentPriority);
        CVar->SetFlags(static_cast<EConsoleVariableFlags>(
            (CVar->GetFlags() & ~ECVF_SetByMask) | InBeforeTest._Priority));
    }

    auto Restore_CVars() -> void
    {
        Restore_CVar(GStreamerMode);
        Restore_CVar(GSelectedEntityId);
        Restore_CVar(GSubFloorSpeedCm);
    }

    class FCk_Latent_RestoreCrowdDebugSettings final : public IAutomationLatentCommand
    {
    public:
        virtual bool Update() override
        {
            if (auto* Settings = Get_DrawSettings())
            {
                Settings->Set_DrawSeparation(GDrawSeparationBeforeTest);
                Settings->Set_DrawPathTrouble(GDrawPathTroubleBeforeTest);
                Settings->Set_DrawAgentRings(GDrawAgentRingsBeforeTest);
                Settings->Set_DrawPlannedPaths(GDrawPlannedPathsBeforeTest);
            }
            return true;
        }
    };

    class FCk_Latent_RestoreCVars final : public IAutomationLatentCommand
    {
    public:
        virtual bool Update() override
        {
            Restore_CVars();
            return true;
        }
    };
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_Crowd_DebugDrawOuterGate_TogglesLive,
    "CkTests.UnitTests.CkCrowd.DebugDraw.OuterGateTogglesLive",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCkTest_Crowd_DebugDrawOuterGate_TogglesLive::RunTest(const FString& Parameters)
{
    using namespace ck_test_crowd_debug_draw_outer_gate;

    GAgent = FCk_Handle_CrowdAgent{};

    GStreamerMode = Capture_CVar(TEXT("ck.Debug.StreamerMode"));
    GSelectedEntityId = Capture_CVar(TEXT("ck.Crowd.SelectedEntityId"));
    GSubFloorSpeedCm = Capture_CVar(TEXT("ck.Crowd.Debug.SubFloorSpeedCm"));
    if (NOT TestNotNull(TEXT("streamer-mode CVar is available"), GStreamerMode._CVar) ||
        NOT TestNotNull(TEXT("selected-agent CVar is available"), GSelectedEntityId._CVar) ||
        NOT TestNotNull(TEXT("sub-floor-speed CVar is available"), GSubFloorSpeedCm._CVar))
    { return false; }

    GStreamerMode._CVar->Set(0, ECVF_SetByCode);
    GSelectedEntityId._CVar->Set(-1, ECVF_SetByCode);
    GSubFloorSpeedCm._CVar->Set(0.0f, ECVF_SetByCode);
    if (NOT TestFalse(TEXT("the test can force diagnostic visibility outside streamer mode"),
        ck::diagnostic_visibility::Is_HiddenForStreamerMode()))
    {
        Restore_CVars();
        return false;
    }

    auto* Settings = Get_DrawSettings();
    if (NOT TestNotNull(TEXT("crowd debug settings CDO is available"), Settings))
    {
        Restore_CVars();
        return false;
    }

    GDrawSeparationBeforeTest = Settings->Get_DrawSeparation();
    GDrawPathTroubleBeforeTest = Settings->Get_DrawPathTrouble();
    GDrawAgentRingsBeforeTest = Settings->Get_DrawAgentRings();
    GDrawPlannedPathsBeforeTest = Settings->Get_DrawPlannedPaths();
    Settings->Set_DrawSeparation(false);
    Settings->Set_DrawPathTrouble(false);
    Settings->Set_DrawAgentRings(false);
    Settings->Set_DrawPlannedPaths(false);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, EntryMapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, ReadyTimeoutSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            auto* Ecs = InServer != nullptr ? InServer->GetSubsystem<UCk_EcsWorld_Subsystem_UE>() : nullptr;
            if (NOT TestNotNull(TEXT("server has an ECS world for crowd composition"), Ecs))
            { return; }

            auto Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity_TransientOwner(InServer, {});
            auto Transform = UCk_Utils_Transform_UE::Add(
                Owner, FTransform{FVector{10000.0f, 10000.0f, 10000.0f}}, ECk_Replication::DoesNotReplicate);
            GAgent = UCk_Utils_CrowdAgent_UE::Add(
                Transform, FCk_CrowdAgent_Spec{42.0f, 192.0f});
            if (NOT TestTrue(TEXT("crowd agent composed through its production utility"), ck::IsValid(GAgent)))
            { return; }

            UCk_Utils_Velocity_UE::Add(Owner,
                FCk_Velocity_Spec{ECk_LocalWorld::World, FVector::ZeroVector}, ECk_Replication::DoesNotReplicate);

            // Crowd owns the movement episode as well as its lazy Nav result. A direct Nav request
            // would create a pending slot without that episode and violate the watchdog contract.
            UCk_Utils_CrowdAgent_UE::Request_MoveTo(
                GAgent, FCk_Request_CrowdAgent_MoveTo{FVector{10100.0f, 10000.0f, 10000.0f}}, {});

        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([]() -> bool
        {
            return Get_IsAgentFullyComposed();
        }),
        AgentSetupTimeoutSeconds,
        TEXT("crowd setup created the production fragments required by both debug processors")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this](UWorld* InServer) -> void
        {
            if (NOT TestTrue(TEXT("crowd agent completed production composition before debug-gate checks"),
                Get_IsAgentFullyComposed()))
            { return; }

            auto* Ecs = InServer != nullptr ? InServer->GetSubsystem<UCk_EcsWorld_Subsystem_UE>() : nullptr;
            if (NOT TestNotNull(TEXT("server retains the ECS world for debug-gate checks"), Ecs))
            { return; }

            auto DebugDraw = ck::FProcessor_CrowdAgent_DebugDraw{Ecs->Get_Registry()};
            auto NavStatus = ck::FProcessor_CrowdAgent_DrawNavStatus{Ecs->Get_Registry()};

            TestEqual(TEXT("disabled separation debug skips the production processor view"),
                DebugDraw.Pump(), 0);

            Get_DrawSettings()->Set_DrawSeparation(true);
            TestEqual(TEXT("enabling separation debug immediately restores the composed agent visit"),
                DebugDraw.Pump(), 1);

            Get_DrawSettings()->Set_DrawSeparation(false);
            TestEqual(TEXT("disabling separation debug again removes the processor visit"),
                DebugDraw.Pump(), 0);

            TestEqual(TEXT("disabled nav-status debug skips the production processor view"),
                NavStatus.Pump(), 0);

            Get_DrawSettings()->Set_DrawPathTrouble(true);
            TestEqual(TEXT("enabling nav-status debug immediately restores the composed agent visit"),
                NavStatus.Pump(), 1);

            Get_DrawSettings()->Set_DrawPathTrouble(false);
            TestEqual(TEXT("disabling nav-status debug again removes the processor visit"),
                NavStatus.Pump(), 0);

            auto AgentRings = ck::FProcessor_CrowdAgent_DrawAgentRings{Ecs->Get_Registry()};
            auto PlannedPath = ck::FProcessor_CrowdAgent_DrawPlannedPath{Ecs->Get_Registry()};
            auto SubFloorSpeed = ck::FProcessor_CrowdAgent_DrawSubFloorSpeed{Ecs->Get_Registry()};

            TestEqual(TEXT("disabled agent rings skip the production processor view"), AgentRings.Pump(), 0);
            TestEqual(TEXT("disabled planned paths skip the production processor view"), PlannedPath.Pump(), 0);
            TestEqual(TEXT("disabled sub-floor markers skip the production processor view"), SubFloorSpeed.Pump(), 0);

            Get_DrawSettings()->Set_DrawAgentRings(true);
            Get_DrawSettings()->Set_DrawPlannedPaths(true);
            TestEqual(TEXT("enabling agent rings immediately restores the composed agent visit"), AgentRings.Pump(), 1);
            TestEqual(TEXT("enabling planned paths immediately restores the composed agent visit"), PlannedPath.Pump(), 1);

            Get_DrawSettings()->Set_DrawAgentRings(false);
            Get_DrawSettings()->Set_DrawPlannedPaths(false);
            GSelectedEntityId._CVar->Set(static_cast<int32>(GetTypeHash(GAgent) & MAX_int32), ECVF_SetByCode);
            TestEqual(TEXT("a selected agent opens the rings gate with the draw-all setting off"), AgentRings.Pump(), 1);
            TestEqual(TEXT("a selected agent opens the path gate with the draw-all setting off"), PlannedPath.Pump(), 1);

            GSelectedEntityId._CVar->Set(-1, ECVF_SetByCode);
            TestEqual(TEXT("clearing the selection closes the rings gate"), AgentRings.Pump(), 0);
            TestEqual(TEXT("clearing the selection closes the path gate"), PlannedPath.Pump(), 0);

            GSubFloorSpeedCm._CVar->Set(10.0f, ECVF_SetByCode);
            TestEqual(TEXT("a sub-floor band immediately restores the composed agent visit"), SubFloorSpeed.Pump(), 1);

            GSubFloorSpeedCm._CVar->Set(0.0f, ECVF_SetByCode);
            TestEqual(TEXT("clearing the sub-floor band removes the processor visit"), SubFloorSpeed.Pump(), 0);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RestoreCrowdDebugSettings());
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RestoreCVars());
    return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
