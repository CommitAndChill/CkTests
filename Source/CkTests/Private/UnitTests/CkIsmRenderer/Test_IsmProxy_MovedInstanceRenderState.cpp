#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkCore/Enums/CkEnums.h"
#include "CkCore/Validation/CkIsValid.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Net/CkNet_Utils.h"
#include "CkEcsExt/Transform/CkTransform_Utils.h"

#include "CkIsmRenderer/CkIsmSubsystem.h"
#include "CkIsmRenderer/Proxy/CkIsmProxy_Fragment.h"
#include "CkIsmRenderer/Proxy/CkIsmProxy_Processor.h"
#include "CkIsmRenderer/Proxy/CkIsmProxy_Utils.h"
#include "CkIsmRenderer/Renderer/CkIsmRenderer_TransientFactory.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

// --------------------------------------------------------------------------------------------------------------------

namespace ck_tests_ismproxy_moved_instance_render_state
{
    constexpr auto kTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    constexpr auto kEntryMapPath = TEXT("/Engine/Maps/Entry");
    constexpr auto kMeshPath = TEXT("/Engine/BasicShapes/Cube.Cube");
    constexpr auto kMaterialPath =
        TEXT("/CkFoundation/CkUsf/GeneratedLooks/M_CkUsf_Look_PerInstanceHue.M_CkUsf_Look_PerInstanceHue");
    constexpr auto kReadyTimeoutSeconds = 60.0;
    constexpr auto kTransformTolerance = 1.0e-3;

    // Shader and PSO completion recreate a young proxy on their own, so moves start once it has stopped changing.
    constexpr auto kStableFramesBeforeMoving = 30;
    constexpr auto kMoveCount = 8;

    struct FScenario
    {
        FCk_Handle _Owner;
        FCk_Handle_Transform _Transform;
        FCk_Handle_IsmProxy _Proxy;
        TWeakObjectPtr<UCk_IsmRenderer_Subsystem_UE> _RendererSubsystem;

        // Identity only: never dereferenced, the proxy belongs to the render thread.
        const void* _SceneProxyIdentity = nullptr;
        int32 _StableFrames = 0;
        int32 _MovesSeen = 0;
        int32 _SceneProxyChangesWhileMoving = 0;
    };

    auto MakeAuthorityNetSettings() -> FCk_Net_ConnectionSettings
    {
        return FCk_Net_ConnectionSettings{
            ECk_Replication::DoesNotReplicate,
            ECk_Net_NetModeType::ClientAndHost,
            ECk_Net_EntityNetRole::Authority};
    }

    auto Get_LocationOfMove(int32 InMoveIndex) -> FVector
    {
        return FVector{1000.0 * InMoveIndex, -300.0 * InMoveIndex, 50.0 * InMoveIndex};
    }

    auto TryGet_IsmComponent(const FScenario& InScenario) -> TWeakObjectPtr<UInstancedStaticMeshComponent>
    {
        auto* RendererSubsystem = InScenario._RendererSubsystem.Get();

        if (NOT ck::IsValid(RendererSubsystem) ||
            NOT ck::IsValid(InScenario._Proxy) ||
            NOT InScenario._Proxy.Has<ck::FFragment_IsmProxy_Params>())
        { return {}; }

        return RendererSubsystem->Find_IsmComponent(
            InScenario._Proxy.Get<ck::FFragment_IsmProxy_Params>().Get_IsmRenderer().Get());
    }

    auto TryGet_InstanceLocation(const FScenario& InScenario) -> TOptional<FVector>
    {
        const auto IsmComponent = TryGet_IsmComponent(InScenario);

        if (ck::Is_NOT_Valid(IsmComponent) || NOT InScenario._Proxy.Has<ck::FFragment_IsmProxy>())
        { return {}; }

        const auto InstanceId = InScenario._Proxy.Get<ck::FFragment_IsmProxy>().Get_IsmInstanceIndex();

        if (NOT IsmComponent->IsValidId(InstanceId))
        { return {}; }

        auto InstanceTransform = FTransform{};
        constexpr auto TransformAsWorldSpace = true;

        if (NOT IsmComponent->GetInstanceTransform(
            IsmComponent->GetInstanceIndexForId(InstanceId), InstanceTransform, TransformAsWorldSpace))
        { return {}; }

        return InstanceTransform.GetLocation();
    }

    auto TryGet_SceneProxyIdentity(const FScenario& InScenario) -> const void*
    {
        const auto IsmComponent = TryGet_IsmComponent(InScenario);

        if (ck::Is_NOT_Valid(IsmComponent))
        { return nullptr; }

        return IsmComponent->GetSceneProxy();
    }

    auto Request_Move(FScenario& InScenario, int32 InMoveIndex) -> void
    {
        UCk_Utils_Transform_UE::Request_SetTransform(
            InScenario._Transform,
            FCk_Request_Transform_SetTransform{FTransform{Get_LocationOfMove(InMoveIndex)}},
            {});
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_IsmProxy_IdenticalPushSendsNothing,
    "CkTests.UnitTests.CkIsmRenderer.IsmProxy.IdenticalPushSendsNothing",
    ck_tests_ismproxy_moved_instance_render_state::kTestFlags)

bool FCkTest_IsmProxy_IdenticalPushSendsNothing::RunTest(const FString&)
{
    using namespace ck_tests_ismproxy_moved_instance_render_state;

    auto* IsmComponent = NewObject<UInstancedStaticMeshComponent>(GetTransientPackage());
    IsmComponent->SetWorldTransform(FTransform{FRotator{0.0, 35.0, 0.0}, FVector{120.0, -40.0, 15.0}});

    const auto First = FTransform{FRotator{17.0, -43.0, 29.0}, FVector{137.0, -251.0, 389.0}, FVector{1.25, 0.75, 2.5}};
    const auto Second = FTransform{First.GetRotation(), First.GetLocation() + FVector{0.0, 0.0, 0.01}, First.GetScale3D()};

    for (const auto TransformAsWorldSpace : {true, false})
    {
        const auto InstanceId = IsmComponent->AddInstanceById(First, TransformAsWorldSpace);

        TestFalse(TEXT("pushing the transform the instance already holds sends nothing"),
            ck_ism_proxy::Request_UpdateInstanceTransform_IfChanged(
                *IsmComponent, InstanceId, First, TransformAsWorldSpace));

        TestTrue(TEXT("a small but real move is pushed"),
            ck_ism_proxy::Request_UpdateInstanceTransform_IfChanged(
                *IsmComponent, InstanceId, Second, TransformAsWorldSpace));

        auto Stored = FTransform{};
        TestTrue(TEXT("the moved instance is readable"),
            IsmComponent->GetInstanceTransform(
                IsmComponent->GetInstanceIndexForId(InstanceId), Stored, TransformAsWorldSpace));
        TestTrue(TEXT("the instance holds the moved transform"), Stored.Equals(Second, kTransformTolerance));

        TestFalse(TEXT("repeating that move sends nothing"),
            ck_ism_proxy::Request_UpdateInstanceTransform_IfChanged(
                *IsmComponent, InstanceId, Second, TransformAsWorldSpace));

        TestTrue(TEXT("moving back to the first transform is pushed"),
            ck_ism_proxy::Request_UpdateInstanceTransform_IfChanged(
                *IsmComponent, InstanceId, First, TransformAsWorldSpace));
    }

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

// Needs a real renderer: without one the component never owns a scene proxy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_IsmProxy_MovedInstanceKeepsSceneProxy,
    "CkTests.UnitTests.CkIsmRenderer.IsmProxy.MovedInstanceKeepsSceneProxy",
    ck_tests_ismproxy_moved_instance_render_state::kTestFlags | EAutomationTestFlags::NonNullRHI)

bool FCkTest_IsmProxy_MovedInstanceKeepsSceneProxy::RunTest(const FString&)
{
    using namespace ck_tests_ismproxy_moved_instance_render_state;

    const auto Scenario = MakeShared<FScenario>();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(1, kEntryMapPath));
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(1, kReadyTimeoutSeconds));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda(
            [this, Scenario](UWorld* InWorld) -> void
            {
                auto* Mesh = LoadObject<UStaticMesh>(nullptr, kMeshPath);
                auto* Material = LoadObject<UMaterialInterface>(nullptr, kMaterialPath);
                auto* RendererSubsystem = InWorld->GetSubsystem<UCk_IsmRenderer_Subsystem_UE>();

                if (NOT TestTrue(TEXT("test mesh loads"), ck::IsValid(Mesh)) ||
                    NOT TestTrue(TEXT("an ISM-usable material loads"), ck::IsValid(Material)) ||
                    NOT TestTrue(TEXT("ISM renderer subsystem exists"), ck::IsValid(RendererSubsystem)))
                { return; }

                const auto Overrides = TArray<FCk_MeshMaterialOverride>{FCk_MeshMaterialOverride{0, Material}};
                auto* RendererData = UCk_Utils_IsmRenderer_TransientFactory_UE::GetOrCreate_ForMeshWithMaterialsAndCustomData(
                    InWorld, Mesh, Overrides, 1, ECk_Mobility::Movable);
                if (NOT TestTrue(TEXT("movable transient ISM renderer is created"), ck::IsValid(RendererData)))
                { return; }

                Scenario->_RendererSubsystem = RendererSubsystem;
                Scenario->_Owner = UCk_Utils_EntityLifetime_UE::Request_CreateEntity_TransientOwner(InWorld);
                UCk_Utils_Net_UE::Add(Scenario->_Owner, MakeAuthorityNetSettings());

                Scenario->_Transform = UCk_Utils_Transform_UE::Add(
                    Scenario->_Owner, FTransform{Get_LocationOfMove(0)}, ECk_Replication::DoesNotReplicate);
                Scenario->_Proxy = UCk_Utils_IsmProxy_UE::Add(Scenario->_Transform, FCk_IsmProxy_Spec{RendererData});
                TestTrue(TEXT("movable ISM proxy is added"), ck::IsValid(Scenario->_Proxy));

                if (GShaderCompilingManager != nullptr)
                { GShaderCompilingManager->FinishAllCompilation(); }
            })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(
        this,
        FCk_NetAutoTest_Condition::CreateLambda(
            [Scenario]() -> bool
            {
                const auto* SceneProxyIdentity = TryGet_SceneProxyIdentity(*Scenario);

                if (SceneProxyIdentity == nullptr || SceneProxyIdentity != Scenario->_SceneProxyIdentity)
                {
                    Scenario->_SceneProxyIdentity = SceneProxyIdentity;
                    Scenario->_StableFrames = 0;
                    return false;
                }

                ++Scenario->_StableFrames;
                return Scenario->_StableFrames >= kStableFramesBeforeMoving;
            }),
        kReadyTimeoutSeconds,
        TEXT("the resting instance has a settled scene proxy")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(
        this,
        FCk_NetAutoTest_Condition::CreateLambda(
            [Scenario]() -> bool
            {
                const auto* SceneProxyIdentity = TryGet_SceneProxyIdentity(*Scenario);

                if (SceneProxyIdentity != Scenario->_SceneProxyIdentity)
                {
                    Scenario->_SceneProxyIdentity = SceneProxyIdentity;
                    ++Scenario->_SceneProxyChangesWhileMoving;
                }

                const auto InstanceLocation = TryGet_InstanceLocation(*Scenario);

                if (NOT InstanceLocation.IsSet() ||
                    NOT InstanceLocation->Equals(Get_LocationOfMove(Scenario->_MovesSeen), kTransformTolerance))
                { return false; }

                if (Scenario->_MovesSeen == kMoveCount)
                { return true; }

                ++Scenario->_MovesSeen;
                Request_Move(*Scenario, Scenario->_MovesSeen);
                return false;
            }),
        kReadyTimeoutSeconds,
        TEXT("every requested move reaches the live instance")));

    // The last move's render update is sent at the end of the frame that applied it.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_TickWorlds(3));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda(
            [this, Scenario]() -> bool
            {
                const auto IsmComponent = TryGet_IsmComponent(*Scenario);

                if (NOT TestTrue(TEXT("the ISM component is live"), ck::IsValid(IsmComponent)))
                { return true; }

                const auto* SceneProxy = IsmComponent->GetSceneProxy();

                if (NOT TestTrue(TEXT("the ISM component has a scene proxy"), SceneProxy != nullptr))
                { return true; }

                if (SceneProxy != Scenario->_SceneProxyIdentity)
                { ++Scenario->_SceneProxyChangesWhileMoving; }

                TestEqual(TEXT("moving an instance does not recreate the component's scene proxy"),
                    Scenario->_SceneProxyChangesWhileMoving, 0);

                FlushRenderingCommands();

                const auto ExpectedCenter = Get_LocationOfMove(kMoveCount);
                TestTrue(TEXT("the scene proxy's bounds followed the moved instance"),
                    SceneProxy->GetBounds().GetBox().IsInsideOrOn(ExpectedCenter) &&
                    NOT SceneProxy->GetBounds().GetBox().IsInsideOrOn(Get_LocationOfMove(0)));

                TestEqual(TEXT("an update-in-place renderer has no per-instance previous transforms to go stale"),
                    IsmComponent->PerInstancePrevTransform.Num(), 0);

                return true;
            }),
        TEXT("moved instance keeps its scene proxy")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());
    return true;
}

#endif
