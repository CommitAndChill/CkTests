// That an entity's death destroys its bridged Actor in normal play, and does not while the entity's world is under the
// Teardown hold: the world disposes of its own Actors, and the ones the engine carries through a seamless travel must
// survive the load that destroyed their entities.
//
// Surface in Session Frontend: Ck.EntityBridge.Lifetime.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkCore/Format/CkFormat.h"

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkTests/Net/CkAutoTest_EntityBridgeSubject.h"
#include "CkTests/Net/CkNetAutomation_Common.h"

#include "Engine/World.h"

#include <tuple>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_entity_bridge_lifetime
{
    // The listen server's own world; no remote client.
    constexpr auto NumPIEClients = 1;
    constexpr auto PIEReadyTimeoutSeconds = 30.0f;
    constexpr auto BridgeReadyTimeoutSeconds = 15.0;
    constexpr auto DestructionTimeoutSeconds = 15.0;

    using SubjectType = ACk_AutoTest_EntityBridgeSubject_LocalScript;

    struct FRun
    {
        TWeakObjectPtr<SubjectType> _SubjectA;
        TWeakObjectPtr<SubjectType> _SubjectB;
        FCk_Handle _EntityB;
    };

    auto
        Do_StartPIE()
        -> void
    {
        // CkActorRelay x Iris ambient noise under PIE, as in the other net specs. Restored by Do_EndPIE.
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_StartPIEMultiClient(NumPIEClients, FString{TEXT("/Engine/Maps/Entry")}));
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitForPIEReady(NumPIEClients, PIEReadyTimeoutSeconds));
    }

    auto
        Do_EndPIE(
            FAutomationTestBase& InTest)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_EndPIE());

        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(&InTest,
            FCk_NetAutoTest_Assertion::CreateLambda([]() -> bool
            {
                FAutomationTestBase::bSuppressLogErrors = false;
                FAutomationTestBase::bSuppressLogWarnings = false;
                return true;
            }),
            TEXT("restore log suppression statics")));
    }

    auto
        Do_Spawn(
            FAutomationTestBase& InTest,
            UWorld* InWorld)
        -> SubjectType*
    {
        auto SpawnInfo = FActorSpawnParameters{};
        SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

        auto* Subject = InWorld->SpawnActor<SubjectType>(SubjectType::StaticClass(), FTransform::Identity, SpawnInfo);

        if (ck::Is_NOT_Valid(Subject))
        { InTest.AddError(TEXT("spawn of the bridged subject returned null")); }

        return Subject;
    }

    auto
        Get_IsReady(
            const TWeakObjectPtr<SubjectType>& InSubject)
        -> bool
    {
        return InSubject.IsValid() && InSubject->Get_EntityBridge()->Get_State() == ECk_EntityBridge_State::Ready;
    }

    auto
        Get_IsDestroyed(
            const TWeakObjectPtr<SubjectType>& InSubject)
        -> bool
    {
        return NOT InSubject.IsValid() || InSubject->IsActorBeingDestroyed();
    }

    auto
        Do_SetLoadHold(
            UWorld* InWorld,
            ECk_EcsWorld_LoadHold InHold)
        -> bool
    {
        if (ck::Is_NOT_Valid(InWorld, ck::IsValid_Policy_NullptrOnly{}))
        { return false; }

        auto* EcsWorld = InWorld->GetSubsystem<UCk_EcsWorld_Subsystem_UE>();

        if (ck::Is_NOT_Valid(EcsWorld))
        { return false; }

        EcsWorld->Set_LoadHold(InHold);
        return true;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityBridgeLifetime_WorldTeardownKeepsActor,
    "Ck.EntityBridge.Lifetime.WorldTeardownKeepsActor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCkEntityBridgeLifetime_WorldTeardownKeepsActor::RunTest(const FString& Parameters)
{
    using namespace ck_entity_bridge_lifetime;

    auto Run = MakeShared<FRun>();

    Do_StartPIE();

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Run](UWorld* InServer) -> void
        {
            Run->_SubjectA = Do_Spawn(*this, InServer);
            Run->_SubjectB = Do_Spawn(*this, InServer);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([Run]() -> bool
        {
            return Get_IsReady(Run->_SubjectA) && Get_IsReady(Run->_SubjectB);
        }),
        BridgeReadyTimeoutSeconds,
        TEXT("both subjects' entities are Ready")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Run](UWorld*) -> void
        {
            if (NOT Run->_SubjectA.IsValid())
            {
                AddError(TEXT("subject A is missing before the control destroy"));
                return;
            }

            auto EntityA = Run->_SubjectA->Get_EntityBridge()->Get_Entity();

            if (NOT TestTrue(TEXT("subject A has an entity before the control destroy"), ck::IsValid(EntityA)))
            { return; }

            UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(EntityA);
        })));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([Run]() -> bool
        {
            return Get_IsDestroyed(Run->_SubjectA);
        }),
        DestructionTimeoutSeconds,
        TEXT("control, no hold: subject A's Actor is destroyed with its entity")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([this, Run](UWorld* InServer) -> void
        {
            if (NOT Run->_SubjectB.IsValid())
            {
                AddError(TEXT("subject B is missing before the held destroy"));
                return;
            }

            Run->_EntityB = Run->_SubjectB->Get_EntityBridge()->Get_Entity();

            if (NOT TestTrue(TEXT("subject B has an entity before the held destroy"), ck::IsValid(Run->_EntityB)))
            { return; }

            if (NOT TestTrue(TEXT("the Teardown hold was set on the server's ECS world"),
                    Do_SetLoadHold(InServer, ECk_EcsWorld_LoadHold::Teardown)))
            { return; }

            auto EntityB = Run->_EntityB;
            UCk_Utils_EntityLifetime_UE::Request_DestroyEntity(EntityB);
        })));

    // Plain ck::IsValid turns false when the Teardown tag lands, a tick before FProcessor_EntityBridge_Destroy runs.
    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(this,
        FCk_NetAutoTest_Condition::CreateLambda([Run]() -> bool
        {
            return ck::Is_NOT_Valid(Run->_EntityB, ck::IsValid_Policy_IncludePendingKill{});
        }),
        DestructionTimeoutSeconds,
        TEXT("under the Teardown hold: subject B's entity is gone from the registry")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Run]() -> bool
        {
            TestTrue(TEXT("control: subject A's Actor was destroyed with its entity"), Get_IsDestroyed(Run->_SubjectA));
            TestTrue(TEXT("subject B's entity is gone from the registry"),
                ck::Is_NOT_Valid(Run->_EntityB, ck::IsValid_Policy_IncludePendingKill{}));
            TestFalse(TEXT("subject B's Actor survived its entity's destruction under the Teardown hold"),
                Get_IsDestroyed(Run->_SubjectB));

            return true;
        }),
        TEXT("a world teardown destroys the entity and leaves its Actor to the world")));

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
        FCk_NetAutoTest_ServerAction::CreateLambda([](UWorld* InServer) -> void
        {
            std::ignore = Do_SetLoadHold(InServer, ECk_EcsWorld_LoadHold::None);
        })));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
