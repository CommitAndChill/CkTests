// A component archetype handed to UnrealComponent Add is usually built on the spot (NewObject in a
// construction script) and referenced by nothing else. UE's GC does not trace EnTT fragment members, so
// between Add and Setup nothing rooted it: a collect in that window - Setup is held for the whole rebuild
// of a load, and a guest's seamless travel collects in the same PIE process - freed it, and Setup then read
// a dangling archetype (2026-12-17 co-op load crash, UObjectArray Index >= 0).

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CkEcs/EntityLifetime/CkEntityLifetime_Utils.h"
#include "CkEcs/World/CkEcsWorld.h"
#include "UnitTests/CkGcWeakRef_TestBase.h"

#include "CkUnrealComponent/CkUnrealComponent_Fragment.h"
#include "CkUnrealComponent/CkUnrealComponent_Utils.h"

#include "Components/StaticMeshComponent.h"

#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
    FCkTest_UnrealComponent_ArchetypeSurvivesGcBeforeSetup,
    FCkTest_GcWeakRefBase,
    "CkTests.UnitTests.CkUnrealComponent.Archetype.SurvivesGcBeforeSetup",
    ck_test_gc_weak_ref::kTestFlags)

bool FCkTest_UnrealComponent_ArchetypeSurvivesGcBeforeSetup::RunTest(const FString& Parameters)
{
    auto*      Archetype     = NewObject<UStaticMeshComponent>(GetTransientPackage());
    const auto WeakArchetype = TWeakObjectPtr<UActorComponent>{Archetype};

    {
        auto  EcsWorld = ck::FEcsWorld{};
        auto& Registry = EcsWorld.Get_Registry();

        auto Owner     = UCk_Utils_EntityLifetime_UE::Request_CreateEntity(Registry);
        auto Component = UCk_Utils_UnrealComponent_UE::Add(Owner,
            UCk_Utils_UnrealComponent_UE::Make_Params_FromArchetype(Archetype));

        TestTrue(TEXT("Add created the component entity"), ck::IsValid(Component));
        TestTrue(TEXT("the component entity is still waiting for Setup"),
            Component.Has<ck::FTag_UnrealComponent_NeedsSetup>());

        Archetype = nullptr;
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

        TestTrue(TEXT("an archetype reachable only through a component awaiting Setup survives a collect"),
            WeakArchetype.IsValid());
    }

    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

    TestFalse(TEXT("the archetype is released once its component entity is gone"),
        WeakArchetype.IsValid());

    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
