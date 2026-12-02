// A replicated script placed through an ACk_EntitySpawner_UE is rebuilt on a client from its class default plus the
// spawn params the authority sends, never from the spawner's archetype. These rows pin what the archetype spawn path
// sends, what it reports, and that a spawn it cannot derive params for still succeeds. Test scripts:
// Script/CkEntityScript/CkEntityScript_TESTONLY_ArchetypeSpawnParams.as.
//
// Every row places a real spawner on a listen server with one client. The parts that only a networked authority
// exercises (the reports are logged on listen and dedicated servers only) are why Ck.EntityScript.ArchetypeSpawnParams.*
// live here as net rows rather than as standalone ones.
//
// The net harness suppresses log warnings (CkActorRelay x Iris noise), and an unsuppressed warning does not fail a
// C++ automation test either, so the reports are counted by FReportWatch, never by AddExpectedError.
//
// Surface in Session Frontend: Ck.EntitySpawner.Net.*, Ck.EntityScript.ArchetypeSpawnParams.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/OutputDevice.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include "CkCore/Format/CkFormat.h"

#include "CkEcs/EntityScript/CkEntityScript.h"
#include "CkEcs/EntityScript/CkEntityScript_Fragment.h"
#include "CkEcs/Subsystem/CkEcsWorld_Subsystem.h"

#include "CkEntitySpawner/CkEntitySpawner_Actor.h"

#include "CkTests/Net/CkNetAutomation_Common.h"

#include <initializer_list>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_entity_spawner_net_archetype_spawn_params
{
    constexpr auto TestFlags =
        EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

    // Counts the listen server's own window, so it is also the number of PIE worlds.
    constexpr auto NumPIEClients = 2;
    constexpr auto PIEReadyTimeoutSeconds = 30.0f;
    constexpr auto ConstructTimeoutSeconds = 12.0;

    constexpr auto PlacedExposedValue = 4217;
    constexpr auto PlacedPlainValue = 913;
    constexpr auto PlacedMarkedValue = 577;

    constexpr auto LocationTolerance = 0.01;
    constexpr auto RotationToleranceDegrees = 0.01;

    const auto ScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_EntityScript");
    const auto LocalScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_Local_EntityScript");
    const auto HardRefArrayScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_HardRefArray_EntityScript");
    const auto NotInstancedScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_NotInstanced_EntityScript");
    const auto PlacedAssetPath = TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");

    const auto InstanceEditReport = TEXT("has instance-edited member");
    const auto NothingSentReport = TEXT("none of the archetype's values were sent");

    const auto ScriptMembers = {
        TEXT("SpawnTransformAtConstruct"), TEXT("ExposedValueAtConstruct"), TEXT("ExposedAssetAtConstruct"),
        TEXT("PlainValueAtConstruct"), TEXT("MarkedValue"), TEXT("ExposedValue"), TEXT("ExposedTextures")};

    auto
        Get_Placement()
        -> FTransform
    {
        return FTransform{FRotator{0.0, 63.5, 0.0}, FVector{1530.25, -742.5, 88.0}};
    }

    // ----------------------------------------------------------------------------------------------------------------

    class FReportWatch final : public FOutputDevice
    {
    public:
        auto Reset() -> void
        {
            FScopeLock Lock{&_Guard};
            _Lines.Reset();
        }

        auto Get_Lines(const TCHAR* InContaining) -> TArray<FString>
        {
            GLog->Flush();

            FScopeLock Lock{&_Guard};
            return _Lines.FilterByPredicate([InContaining](const FString& InLine) -> bool
            { return InLine.Contains(InContaining); });
        }

    protected:
        virtual void Serialize(const TCHAR* InText, ELogVerbosity::Type InVerbosity, const FName& InCategory) override
        {
            if ((InVerbosity & ELogVerbosity::VerbosityMask) > ELogVerbosity::Warning)
            { return; }

            const auto Text = FString{InText};
            if (NOT Text.Contains(InstanceEditReport) && NOT Text.Contains(NothingSentReport))
            { return; }

            FScopeLock Lock{&_Guard};
            _Lines.Add(Text);
        }

    private:
        FCriticalSection _Guard;
        TArray<FString> _Lines;
    };

    auto
        Get_ReportWatch()
        -> FReportWatch&
    {
        static FReportWatch Watch;
        return Watch;
    }

    // ----------------------------------------------------------------------------------------------------------------

    auto
        Get_Int(
            const UObject* InObject,
            FName InName)
        -> TOptional<int32>
    {
        const auto* Property = InObject != nullptr ? FindFProperty<FIntProperty>(InObject->GetClass(), InName) : nullptr;
        if (Property == nullptr)
        { return {}; }

        return Property->GetPropertyValue_InContainer(InObject);
    }

    auto
        Get_Object(
            const UObject* InObject,
            FName InName)
        -> UObject*
    {
        const auto* Property = InObject != nullptr ? FindFProperty<FObjectPropertyBase>(InObject->GetClass(), InName) : nullptr;
        if (Property == nullptr)
        { return nullptr; }

        return Property->GetObjectPropertyValue_InContainer(InObject);
    }

    auto
        Get_Transform(
            const UObject* InObject,
            FName InName)
        -> TOptional<FTransform>
    {
        const auto* Property = InObject != nullptr ? FindFProperty<FStructProperty>(InObject->GetClass(), InName) : nullptr;
        if (Property == nullptr || Property->Struct != TBaseStructure<FTransform>::Get())
        { return {}; }

        return *Property->ContainerPtrToValuePtr<FTransform>(InObject);
    }

    auto
        Set_Int(
            FAutomationTestBase& InTest,
            UObject& InObject,
            FName InName,
            int32 InValue)
        -> void
    {
        const auto* Property = FindFProperty<FIntProperty>(InObject.GetClass(), InName);
        if (Property == nullptr)
        {
            InTest.AddError(ck::Format_UE(TEXT("[{}] has no int member [{}] to edit"), InObject.GetClass()->GetName(), InName.ToString()));
            return;
        }

        Property->SetPropertyValue_InContainer(&InObject, InValue);
    }

    auto
        Set_Object(
            FAutomationTestBase& InTest,
            UObject& InObject,
            FName InName,
            UObject* InValue)
        -> void
    {
        const auto* Property = FindFProperty<FObjectPropertyBase>(InObject.GetClass(), InName);
        if (Property == nullptr)
        {
            InTest.AddError(ck::Format_UE(TEXT("[{}] has no object member [{}] to edit"), InObject.GetClass()->GetName(), InName.ToString()));
            return;
        }

        Property->SetObjectPropertyValue_InContainer(&InObject, InValue);
    }

    auto
        Get_ArrayNum(
            const UObject* InObject,
            FName InName)
        -> TOptional<int32>
    {
        const auto* Property = InObject != nullptr ? FindFProperty<FArrayProperty>(InObject->GetClass(), InName) : nullptr;
        if (Property == nullptr)
        { return {}; }

        return FScriptArrayHelper{Property, Property->ContainerPtrToValuePtr<void>(InObject)}.Num();
    }

    auto
        Set_SingleObjectArray(
            FAutomationTestBase& InTest,
            UObject& InObject,
            FName InName,
            UObject* InElement)
        -> void
    {
        const auto* Property = FindFProperty<FArrayProperty>(InObject.GetClass(), InName);
        const auto* Inner = Property != nullptr ? CastField<FObjectPropertyBase>(Property->Inner) : nullptr;
        if (Inner == nullptr)
        {
            InTest.AddError(ck::Format_UE(TEXT("[{}] has no object array member [{}] to edit"), InObject.GetClass()->GetName(), InName.ToString()));
            return;
        }

        auto Helper = FScriptArrayHelper{Property, Property->ContainerPtrToValuePtr<void>(&InObject)};
        Helper.EmptyAndAddValues(1);
        Inner->SetObjectPropertyValue(Helper.GetRawPtr(0), InElement);
    }

    auto
        Describe(
            const UObject* InScript)
        -> FString
    {
        if (InScript == nullptr)
        { return TEXT("no constructed copy"); }

        auto Parts = TArray<FString>{};

        for (const auto* Name : ScriptMembers)
        {
            const auto* Property = InScript->GetClass()->FindPropertyByName(FName{Name});
            if (Property == nullptr)
            { continue; }

            auto Text = FString{};
            Property->ExportTextItem_Direct(Text, Property->ContainerPtrToValuePtr<void>(InScript), nullptr, nullptr, PPF_None);
            Parts.Add(ck::Format_UE(TEXT("{}={}"), Name, Text));
        }

        return FString::Join(Parts, TEXT(", "));
    }

    auto
        Get_IsAtPlacement(
            const TOptional<FTransform>& InSeen)
        -> bool
    {
        const auto Placement = Get_Placement();

        return InSeen.IsSet() &&
            InSeen->GetLocation().Equals(Placement.GetLocation(), LocationTolerance) &&
            InSeen->Rotator().Equals(Placement.Rotator(), RotationToleranceDegrees);
    }

    // ----------------------------------------------------------------------------------------------------------------

    struct FFoundScript
    {
        UCk_EntityScript_UE* Script = nullptr;
        int32 NumCopies = 0;
    };

    // A copy counts once its entity has begun play, so every value Construct and BeginPlay see is settled.
    auto
        Find_Script(
            UWorld* InWorld,
            const UClass* InClass)
        -> FFoundScript
    {
        auto Found = FFoundScript{};

        if (InWorld == nullptr || InClass == nullptr)
        { return Found; }

        auto Transient = UCk_Utils_EcsWorld_Subsystem_UE::TryGet_TransientEntityForWorld(*InWorld);
        if (ck::Is_NOT_Valid(Transient))
        { return Found; }

        Transient.View<ck::FFragment_EntityScript>().ForEach(
            [&](FCk_Entity InEntity, const ck::FFragment_EntityScript& InFragment) -> void
            {
                auto* Script = InFragment.Get_Script().Get();
                if (Script == nullptr || Script->GetClass() != InClass)
                { return; }

                const auto Handle = ck::MakeHandle(InEntity, Transient);
                if (NOT Handle.Has<ck::FTag_EntityScript_HasBegunPlay>() || Handle.Has<ck::FTag_EntityScript_HasEndedPlay>())
                { return; }

                ++Found.NumCopies;

                if (Found.Script == nullptr)
                { Found.Script = Script; }
            });

        return Found;
    }

    // ----------------------------------------------------------------------------------------------------------------

    struct FPlacement
    {
        const TCHAR* ClassPath = nullptr;
        TFunction<void(FAutomationTestBase&, FPlacement&, UObject&)> Edit;
        bool ReplicatesToClient = true;

        TWeakObjectPtr<UClass> Class;
        TStrongObjectPtr<UObject> PlacedAsset;
    };

    using PlacementPtrType = TSharedRef<FPlacement>;

    auto
        Do_StartPIE()
        -> void
    {
        // CkActorRelay x Iris ambient noise under PIE, as in the other net specs. Restored by Do_EndPIE.
        FAutomationTestBase::bSuppressLogErrors = true;
        FAutomationTestBase::bSuppressLogWarnings = true;

        auto& Watch = Get_ReportWatch();
        GLog->RemoveOutputDevice(&Watch);
        Watch.Reset();
        GLog->AddOutputDevice(&Watch);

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
                GLog->RemoveOutputDevice(&Get_ReportWatch());
                FAutomationTestBase::bSuppressLogErrors = false;
                FAutomationTestBase::bSuppressLogWarnings = false;
                return true;
            }),
            TEXT("restore log suppression statics and detach the report watch")));
    }

    auto
        Do_PlaceSpawner(
            FAutomationTestBase& InTest,
            const PlacementPtrType& InPlacement)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_RunOnServer(
            FCk_NetAutoTest_ServerAction::CreateLambda([&InTest, InPlacement](UWorld* InServer) -> void
            {
                auto* ScriptClass = FSoftClassPath(InPlacement->ClassPath).TryLoadClass<UCk_EntityScript_UE>();
                if (ScriptClass == nullptr)
                {
                    InTest.AddError(ck::Format_UE(TEXT("test script [{}] did not resolve - did the AngelScript compile?"),
                        InPlacement->ClassPath));
                    return;
                }
                InPlacement->Class = ScriptClass;

                const auto Placement = Get_Placement();
                auto* Spawner = InServer->SpawnActorDeferred<ACk_EntitySpawner_UE>(ACk_EntitySpawner_UE::StaticClass(), Placement);
                if (Spawner == nullptr)
                {
                    InTest.AddError(TEXT("server: the spawner actor was not created"));
                    return;
                }

                Spawner->EditorOnly_InitializeEntityScript(ScriptClass);

                auto* Archetype = Spawner->Get_EntityScript().Get();
                if (Archetype == nullptr)
                {
                    InTest.AddError(TEXT("server: the spawner has no archetype to edit"));
                    return;
                }

                InPlacement->Edit(InTest, *InPlacement, *Archetype);

                UGameplayStatics::FinishSpawningActor(Spawner, Placement);
            })));
    }

    auto
        Do_AwaitConstructed(
            FAutomationTestBase& InTest,
            const PlacementPtrType& InPlacement)
        -> void
    {
        ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_WaitUntil(&InTest,
            FCk_NetAutoTest_Condition::CreateLambda([InPlacement]() -> bool
            {
                const auto* Class = InPlacement->Class.Get();
                if (Find_Script(ck::auto_test::net::Get_ServerWorld(), Class).Script == nullptr)
                { return false; }

                return NOT InPlacement->ReplicatesToClient ||
                    Find_Script(ck::auto_test::net::Get_ClientWorld(0), Class).Script != nullptr;
            }),
            ConstructTimeoutSeconds,
            TEXT("the placed script has begun play on every machine it reaches")));
    }

    auto
        Get_ServerScript(
            const PlacementPtrType& InPlacement)
        -> FFoundScript
    {
        return Find_Script(ck::auto_test::net::Get_ServerWorld(), InPlacement->Class.Get());
    }

    auto
        Get_ClientScript(
            const PlacementPtrType& InPlacement)
        -> FFoundScript
    {
        return Find_Script(ck::auto_test::net::Get_ClientWorld(0), InPlacement->Class.Get());
    }

    auto
        Describe_Lines(
            const TArray<FString>& InLines)
        -> FString
    {
        return InLines.IsEmpty() ? FString{TEXT("none")} : FString::Join(InLines, TEXT(" | "));
    }

    // The authority builds from the archetype itself, so a host that does not hold the edit means the spawn under test
    // never ran as placed, and nothing the client shows can be read as a verdict.
    auto
        Test_HostHoldsEdit(
            FAutomationTestBase& InTest,
            const FFoundScript& InServer,
            FName InMember,
            int32 InExpected)
        -> bool
    {
        if (InServer.Script == nullptr)
        {
            InTest.AddError(TEXT("[Server] (control) the placed script never began play"));
            return false;
        }

        const auto Seen = Get_Int(InServer.Script, InMember);
        if (Seen.Get(INDEX_NONE) == InExpected)
        { return true; }

        InTest.AddError(ck::Format_UE(TEXT("[Server] (control) the authority's copy has {}={}, its archetype set {} [{}]"),
            InMember.ToString(), Seen.IsSet() ? FString::FromInt(*Seen) : FString{TEXT("<missing>")}, InExpected, Describe(InServer.Script)));
        return false;
    }
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntitySpawnerNet_ClientReceivesArchetypeSpawnParams,
    "Ck.EntitySpawner.Net.ClientReceivesArchetypeSpawnParams",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntitySpawnerNet_ClientReceivesArchetypeSpawnParams::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = ScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement& InPlacement, UObject& InArchetype) -> void
    {
        auto* Asset = LoadObject<UTexture2D>(nullptr, PlacedAssetPath);
        if (Asset == nullptr)
        {
            InTest.AddError(ck::Format_UE(TEXT("engine asset [{}] did not load"), PlacedAssetPath));
            return;
        }

        InPlacement.PlacedAsset.Reset(Asset);
        Set_Int(InTest, InArchetype, TEXT("ExposedValue"), PlacedExposedValue);
        Set_Object(InTest, InArchetype, TEXT("ExposedAsset"), Asset);
    };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            const auto* PlacedAsset = Placement->PlacedAsset.Get();
            const auto Placed = ck::Format_UE(TEXT("placed at {} yaw {}, ExposedValue={}, ExposedAsset={}"),
                Get_Placement().GetLocation().ToString(), Get_Placement().Rotator().Yaw, PlacedExposedValue, GetNameSafe(PlacedAsset));

            const auto Check = [&](const FFoundScript& InFound, const TCHAR* InMachine, const TCHAR* InWhyRed) -> void
            {
                if (InFound.Script == nullptr)
                {
                    AddError(ck::Format_UE(TEXT("[{}] no copy of the placed script began play [{}]"), InMachine, Placed));
                    return;
                }

                const auto AtPlacement = Get_IsAtPlacement(Get_Transform(InFound.Script, TEXT("SpawnTransformAtConstruct")));
                const auto ValueMatches = Get_Int(InFound.Script, TEXT("ExposedValueAtConstruct")).Get(INDEX_NONE) == PlacedExposedValue;
                const auto AssetMatches = Get_Object(InFound.Script, TEXT("ExposedAssetAtConstruct")) == PlacedAsset;

                if (AtPlacement && ValueMatches && AssetMatches)
                { return; }

                AddError(ck::Format_UE(TEXT("[{}] {} - DoConstruct saw [{}], copies={} [{}]"),
                    InMachine, InWhyRed, Describe(InFound.Script), InFound.NumCopies, Placed));
            };

            Check(Get_ServerScript(Placement), TEXT("Server (control)"),
                TEXT("the authority's copy does not hold its own archetype's placement and exposed values"));
            Check(Get_ClientScript(Placement), TEXT("Client"),
                TEXT("the replicated copy holds class defaults, not the archetype's placement and exposed values - "
                     "the archetype spawn sent no spawn params"));

            return true;
        }),
        TEXT("both machines hold the archetype's placement and exposed values at DoConstruct")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported,
    "Ck.EntitySpawner.Net.NonCarriedInstanceEditIsReported",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = ScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement&, UObject& InArchetype) -> void
    { Set_Int(InTest, InArchetype, TEXT("PlainValue"), PlacedPlainValue); };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("PlainValueAtConstruct"), PlacedPlainValue))
            { return true; }

            const auto Client = Get_ClientScript(Placement);
            const auto ClientValue = Get_Int(Client.Script, TEXT("PlainValueAtConstruct"));
            TestTrue(*ck::Format_UE(TEXT("[Client] a member that is not a spawn param keeps its class default 0 (is {}) [{}]"),
                    ClientValue.IsSet() ? FString::FromInt(*ClientValue) : FString{TEXT("<no copy>")}, Describe(Client.Script)),
                ClientValue.Get(INDEX_NONE) == 0);

            const auto Reports = Get_ReportWatch().Get_Lines(InstanceEditReport);
            const auto NamesMember = Reports.ContainsByPredicate([](const FString& InLine) -> bool
            { return InLine.Contains(TEXT("PlainValue")); });

            TestTrue(*ck::Format_UE(TEXT("[Server] a Warning names the instance-edited member PlainValue (reports seen: {})"),
                    Describe_Lines(Reports)),
                NamesMember);

            return true;
        }),
        TEXT("the non-carried instance edit is reported and the client keeps the class default")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported_NotForDoesNotReplicate,
    "Ck.EntitySpawner.Net.NonCarriedInstanceEditIsReported_NotForDoesNotReplicate",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported_NotForDoesNotReplicate::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = LocalScriptClassPath;
    Placement->ReplicatesToClient = false;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement&, UObject& InArchetype) -> void
    { Set_Int(InTest, InArchetype, TEXT("PlainValue"), PlacedPlainValue); };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("PlainValueAtConstruct"), PlacedPlainValue))
            { return true; }

            const auto Reports = Get_ReportWatch().Get_Lines(InstanceEditReport);
            TestTrue(*ck::Format_UE(TEXT("[Server] a DoesNotReplicate script's instance edit is not reported (reports seen: {})"),
                    Describe_Lines(Reports)),
                Reports.IsEmpty());

            return true;
        }),
        TEXT("a DoesNotReplicate script is never reported")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported_NotForCkNotSpawnParam,
    "Ck.EntitySpawner.Net.NonCarriedInstanceEditIsReported_NotForCkNotSpawnParam",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntitySpawnerNet_NonCarriedInstanceEditIsReported_NotForCkNotSpawnParam::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = ScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement&, UObject& InArchetype) -> void
    { Set_Int(InTest, InArchetype, TEXT("MarkedValue"), PlacedMarkedValue); };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("MarkedValue"), PlacedMarkedValue))
            { return true; }

            const auto Client = Get_ClientScript(Placement);
            const auto ClientValue = Get_Int(Client.Script, TEXT("MarkedValue"));
            TestTrue(*ck::Format_UE(TEXT("[Client] a CkNotSpawnParam member keeps its class default 0 (is {}) [{}]"),
                    ClientValue.IsSet() ? FString::FromInt(*ClientValue) : FString{TEXT("<no copy>")}, Describe(Client.Script)),
                ClientValue.Get(INDEX_NONE) == 0);

            const auto Reports = Get_ReportWatch().Get_Lines(InstanceEditReport);
            TestTrue(*ck::Format_UE(TEXT("[Server] an edit of a CkNotSpawnParam member is not reported (reports seen: {})"),
                    Describe_Lines(Reports)),
                Reports.IsEmpty());

            return true;
        }),
        TEXT("a CkNotSpawnParam member is never reported")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityScriptArchetypeSpawnParams_UnretainableStructSendsNothing,
    "Ck.EntityScript.ArchetypeSpawnParams.UnretainableStructSendsNothing",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntityScriptArchetypeSpawnParams_UnretainableStructSendsNothing::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = HardRefArrayScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement& InPlacement, UObject& InArchetype) -> void
    {
        auto* Asset = LoadObject<UTexture2D>(nullptr, PlacedAssetPath);
        if (Asset == nullptr)
        {
            InTest.AddError(ck::Format_UE(TEXT("engine asset [{}] did not load"), PlacedAssetPath));
            return;
        }

        InPlacement.PlacedAsset.Reset(Asset);
        Set_Int(InTest, InArchetype, TEXT("ExposedValue"), PlacedExposedValue);
        Set_SingleObjectArray(InTest, InArchetype, TEXT("ExposedTextures"), Asset);
    };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("ExposedValueAtConstruct"), PlacedExposedValue))
            { return true; }

            const auto Client = Get_ClientScript(Placement);
            TestTrue(*ck::Format_UE(TEXT("[Client] the spawn succeeded with class defaults, nothing of the archetype [{}]"),
                    Describe(Client.Script)),
                Get_Int(Client.Script, TEXT("ExposedValueAtConstruct")).Get(INDEX_NONE) == 0 &&
                Get_ArrayNum(Client.Script, TEXT("ExposedTextures")).Get(INDEX_NONE) == 0);

            const auto Reports = Get_ReportWatch().Get_Lines(NothingSentReport);
            TestTrue(*ck::Format_UE(TEXT("[Server] a Warning says the params struct cannot be retained and nothing was sent "
                    "(reports seen: {})"), Describe_Lines(Reports)),
                NOT Reports.IsEmpty());

            return true;
        }),
        TEXT("a params struct holding hard asset references sends nothing, reports, and the spawn succeeds")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityScriptArchetypeSpawnParams_NonNameStableObjectSendsNothing,
    "Ck.EntityScript.ArchetypeSpawnParams.NonNameStableObjectSendsNothing",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntityScriptArchetypeSpawnParams_NonNameStableObjectSendsNothing::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = ScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement& InPlacement, UObject& InArchetype) -> void
    {
        // A runtime object has no stable name a client can resolve it by.
        auto* RuntimeTexture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
        InPlacement.PlacedAsset.Reset(RuntimeTexture);

        Set_Int(InTest, InArchetype, TEXT("ExposedValue"), PlacedExposedValue);
        Set_Object(InTest, InArchetype, TEXT("ExposedAsset"), RuntimeTexture);
    };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("ExposedValueAtConstruct"), PlacedExposedValue))
            { return true; }

            // All or nothing: a partial struct would hand the client a null where its class default works today.
            const auto Client = Get_ClientScript(Placement);
            TestTrue(*ck::Format_UE(TEXT("[Client] the spawn succeeded with class defaults, nothing of the archetype [{}]"),
                    Describe(Client.Script)),
                Get_Int(Client.Script, TEXT("ExposedValueAtConstruct")).Get(INDEX_NONE) == 0 &&
                Get_Object(Client.Script, TEXT("ExposedAssetAtConstruct")) == nullptr);

            const auto Reports = Get_ReportWatch().Get_Lines(NothingSentReport);
            const auto NamesMember = Reports.ContainsByPredicate([](const FString& InLine) -> bool
            { return InLine.Contains(TEXT("ExposedAsset")); });

            TestTrue(*ck::Format_UE(TEXT("[Server] a Warning names ExposedAsset as not name-stable and says nothing was sent "
                    "(reports seen: {})"), Describe_Lines(Reports)),
                NamesMember);

            return true;
        }),
        TEXT("an exposed member referencing a runtime object sends nothing, reports, and the spawn succeeds")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkEntityScriptArchetypeSpawnParams_NotInstancedSendsNothing,
    "Ck.EntityScript.ArchetypeSpawnParams.NotInstancedSendsNothing",
    ck_entity_spawner_net_archetype_spawn_params::TestFlags)

bool FCkEntityScriptArchetypeSpawnParams_NotInstancedSendsNothing::RunTest(const FString& Parameters)
{
    using namespace ck_entity_spawner_net_archetype_spawn_params;

    const auto Placement = MakeShared<FPlacement>();
    Placement->ClassPath = NotInstancedScriptClassPath;
    Placement->Edit = [](FAutomationTestBase& InTest, FPlacement&, UObject& InArchetype) -> void
    { Set_Int(InTest, InArchetype, TEXT("ExposedValue"), PlacedExposedValue); };

    Do_StartPIE();
    Do_PlaceSpawner(*this, Placement);
    Do_AwaitConstructed(*this, Placement);

    ADD_LATENT_AUTOMATION_COMMAND(FCk_Latent_AssertCondition(this,
        FCk_NetAutoTest_Assertion::CreateLambda([this, Placement]() -> bool
        {
            if (NOT Test_HostHoldsEdit(*this, Get_ServerScript(Placement), TEXT("ExposedValue"), PlacedExposedValue))
            { return true; }

            // A client's NotInstanced script IS the class default object, which every entity of the class shares.
            const auto* ClassDefault = Placement->Class.IsValid() ? Placement->Class->GetDefaultObject() : nullptr;
            const auto Client = Get_ClientScript(Placement);

            TestTrue(*ck::Format_UE(TEXT("[Client] the replicated entity began play on the shared class default object "
                    "(copies={}, script={})"), Client.NumCopies, GetNameSafe(Client.Script)),
                Client.Script != nullptr && Client.Script == ClassDefault);

            TestTrue(*ck::Format_UE(TEXT("[Client] no params were written into the shared class default object [{}]"),
                    Describe(ClassDefault)),
                Get_Int(ClassDefault, TEXT("ExposedValue")).Get(INDEX_NONE) == 0);

            const auto Reports = Get_ReportWatch().Get_Lines(NothingSentReport);
            TestTrue(*ck::Format_UE(TEXT("[Server] a NotInstanced script is skipped without a report (reports seen: {})"),
                    Describe_Lines(Reports)),
                Reports.IsEmpty());

            return true;
        }),
        TEXT("a NotInstanced script is never derived and its spawn succeeds")));

    Do_EndPIE(*this);

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
