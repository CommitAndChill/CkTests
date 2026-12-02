// A replicated script placed through an ACk_EntitySpawner_UE is rebuilt on a client from its class default plus the
// spawn params, so an instance edit the params do not carry exists on the host only. Map Check is where a designer
// hears about it before playing: this row runs the spawner's CheckForErrors and pins which edits it names. Test
// scripts: Script/CkEntityScript/CkEntityScript_TESTONLY_ArchetypeSpawnParams.as.
//
// Surface in Session Frontend: Ck.EntitySpawner.MapCheck.*

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CkCore/Format/CkFormat.h"
#include "CkCore/Macros/CkMacros.h"

#include "CkEcs/EntityScript/CkEntityScript.h"
#include "CkEcs/EntityScript/CkEntityScript_Utils.h"

#include "CkEntitySpawner/CkEntitySpawner_Actor.h"

#include <Engine/World.h>
#include <Logging/IMessageLog.h>
#include <Logging/MessageLog.h>
#include <Logging/TokenizedMessage.h>
#include <Misc/ScopeExit.h>
#include <UObject/SoftObjectPath.h>
#include <UObject/UnrealType.h>

// --------------------------------------------------------------------------------------------------------------------

namespace ck_test_entity_spawner_map_check
{
    constexpr auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    constexpr auto InformEngineOfWorld = false;

    constexpr auto EditedPlainValue = 913;
    constexpr auto EditedExposedValue = 4217;
    constexpr auto EditedMarkedValue = 577;

    const auto ScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_EntityScript");
    const auto LocalScriptClassPath = TEXT("/Script/Angelscript.Ck_TESTONLY_ArchetypeSpawnParams_Local_EntityScript");

    using MessagesType = TArray<TSharedRef<FTokenizedMessage>>;

    // ----------------------------------------------------------------------------------------------------------------

    class FMapCheckCapture final : public IMessageLog
    {
    public:
        virtual void AddMessage(const TSharedRef<FTokenizedMessage>& InMessage, bool InMirrorToOutputLog) override
        { _Messages.Add(InMessage); }

        virtual void AddMessages(const MessagesType& InMessages, bool InMirrorToOutputLog) override
        { _Messages.Append(InMessages); }

        virtual void NewPage(const FText& InTitle) override {}
        virtual void SetCurrentPage(const FText& InTitle) override {}
        virtual void SetCurrentPage(const uint32 InPageIndex) override {}
        virtual void NotifyIfAnyMessages(const FText& InMessage, EMessageSeverity::Type InSeverityFilter, bool InForce) override {}
        virtual void Open() override {}

        // AActor::CheckForErrors compares this before and after its deprecation check, so it must count like a listing.
        virtual int32 NumMessages(EMessageSeverity::Type InSeverityFilter) override
        {
            return _Messages.FilterByPredicate([InSeverityFilter](const TSharedRef<FTokenizedMessage>& InMessage) -> bool
            { return InMessage->GetSeverity() <= InSeverityFilter; }).Num();
        }

        auto Get_Messages() const -> const MessagesType& { return _Messages; }

    private:
        MessagesType _Messages;
    };

    // FMessageLog resolves its sink from this delegate when it is constructed, so rebinding it around one call sees
    // exactly what that call reports while the editor's own MapCheck listing is never written to.
    class FScopedMapCheckCapture
    {
    public:
        UE_NONCOPYABLE(FScopedMapCheckCapture);

        FScopedMapCheckCapture()
            : _Previous(FMessageLog::OnGetLog())
        {
            FMessageLog::OnGetLog().BindLambda(
            [Capture = _Capture, Previous = _Previous](const FName& InLogName) -> TSharedRef<IMessageLog>
            {
                if (InLogName == FName{TEXT("MapCheck")})
                { return Capture; }

                return Previous.Execute(InLogName);
            });
        }

        ~FScopedMapCheckCapture()
        {
            FMessageLog::OnGetLog() = _Previous;
        }

        auto Get_Messages() const -> const MessagesType& { return _Capture->Get_Messages(); }

    private:
        TSharedRef<FMapCheckCapture> _Capture = MakeShared<FMapCheckCapture>();
        FMessageLog::FGetLog _Previous;
    };

    auto
        Describe(
            const MessagesType& InMessages)
        -> FString
    {
        auto Parts = TArray<FString>{};
        for (const auto& Message : InMessages)
        {
            Parts.Add(ck::Format_UE(TEXT("{}: {}"),
                FTokenizedMessage::GetSeverityText(Message->GetSeverity()).ToString(), Message->ToText().ToString()));
        }

        return FString::Join(Parts, TEXT(" | "));
    }

    struct FEdit
    {
        const TCHAR* Member = nullptr;
        int32 Value = 0;
    };
}

// --------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCkTest_EntitySpawner_MapCheck_NamesInstanceEditsThatAreNotSpawnParams,
    "Ck.EntitySpawner.MapCheck.NamesInstanceEditsThatAreNotSpawnParams",
    ck_test_entity_spawner_map_check::TestFlags)

bool FCkTest_EntitySpawner_MapCheck_NamesInstanceEditsThatAreNotSpawnParams::RunTest(const FString& Parameters)
{
    using namespace ck_test_entity_spawner_map_check;

    if (NOT TestTrue(TEXT("FMessageLog routes through the MessageLog module (not a commandlet)"), FMessageLog::OnGetLog().IsBound()))
    { return false; }

    auto* ScriptClass = FSoftClassPath{ScriptClassPath}.TryLoadClass<UCk_EntityScript_UE>();
    auto* LocalScriptClass = FSoftClassPath{LocalScriptClassPath}.TryLoadClass<UCk_EntityScript_UE>();

    if (NOT TestNotNull(ck::Format_UE(TEXT("test script [{}] resolves - did the AngelScript compile?"), ScriptClassPath), ScriptClass) ||
        NOT TestNotNull(ck::Format_UE(TEXT("test script [{}] resolves - did the AngelScript compile?"), LocalScriptClassPath), LocalScriptClass))
    { return false; }

    auto* World = UWorld::CreateWorld(EWorldType::Editor, InformEngineOfWorld, TEXT("CkEntitySpawnerMapCheck"));
    if (NOT TestNotNull(TEXT("a hermetic editor world is created"), World))
    { return false; }

    ON_SCOPE_EXIT { World->DestroyWorld(InformEngineOfWorld); };

    const auto Run_Case = [&](const TCHAR* InCase, UClass* InScriptClass, const TArray<FEdit>& InEdits, const FString& InExpectedMembers) -> void
    {
        auto* Spawner = World->SpawnActor<ACk_EntitySpawner_UE>();
        if (NOT TestNotNull(ck::Format_UE(TEXT("{}: the spawner is created"), InCase), Spawner))
        { return; }

        // Spawning into an Editor world queues an end-of-frame preview rebuild; Destroyed() cancels it before any frame
        // runs, so no preview entity is ever built.
        ON_SCOPE_EXIT { Spawner->Destroy(); };

        Spawner->EditorOnly_InitializeEntityScript(InScriptClass);

        auto* Archetype = Spawner->Get_EntityScript().Get();
        if (NOT TestNotNull(ck::Format_UE(TEXT("{}: the spawner owns an archetype"), InCase), Archetype))
        { return; }

        for (const auto& Edit : InEdits)
        {
            const auto* Property = FindFProperty<FIntProperty>(InScriptClass, FName{Edit.Member});
            if (NOT TestNotNull(ck::Format_UE(TEXT("{}: [{}] has an int member [{}]"), InCase, InScriptClass->GetName(), Edit.Member), Property))
            { return; }

            Property->SetPropertyValue_InContainer(Archetype, Edit.Value);
        }

        const auto Members = FString::Join(UCk_Utils_EntityScript_UE::Get_NonCarriedInstanceEdits(Archetype), TEXT(", "));
        TestEqual(ck::Format_UE(TEXT("{}: Get_NonCarriedInstanceEdits returned [{}]"), InCase, Members), Members, InExpectedMembers);

        auto Messages = MessagesType{};
        {
            const FScopedMapCheckCapture Capture;
            static_cast<AActor*>(Spawner)->CheckForErrors();
            Messages = Capture.Get_Messages();
        }

        const auto Reported = Describe(Messages);

        if (InExpectedMembers.IsEmpty())
        {
            TestEqual(ck::Format_UE(TEXT("{}: CheckForErrors added {} MapCheck message(s) [{}]"), InCase, Messages.Num(), Reported),
                Messages.Num(), 0);
            return;
        }

        if (NOT TestEqual(ck::Format_UE(TEXT("{}: CheckForErrors added {} MapCheck message(s) [{}]"), InCase, Messages.Num(), Reported),
                Messages.Num(), 1))
        { return; }

        TestTrue(ck::Format_UE(TEXT("{}: the MapCheck message is a warning [{}]"), InCase, Reported),
            Messages[0]->GetSeverity() == EMessageSeverity::Warning);

        const auto ExpectedText = ck::Format_UE(TEXT("has instance-edited member(s) [{}] that are not spawn params"), InExpectedMembers);
        TestTrue(ck::Format_UE(TEXT("{}: the warning contains [{}], reported [{}]"), InCase, ExpectedText, Reported),
            Reported.Contains(ExpectedText));
    };

    Run_Case(TEXT("plain edit"), ScriptClass,
        {{TEXT("PlainValue"), EditedPlainValue}}, TEXT("PlainValue"));

    Run_Case(TEXT("plain and exposed edits"), ScriptClass,
        {{TEXT("PlainValue"), EditedPlainValue}, {TEXT("ExposedValue"), EditedExposedValue}}, TEXT("PlainValue"));

    Run_Case(TEXT("CkNotSpawnParam edit"), ScriptClass,
        {{TEXT("MarkedValue"), EditedMarkedValue}}, FString{});

    Run_Case(TEXT("non-replicating script"), LocalScriptClass,
        {{TEXT("PlainValue"), EditedPlainValue}}, FString{});

    Run_Case(TEXT("no edits"), ScriptClass,
        {}, FString{});

    return true;
}

// --------------------------------------------------------------------------------------------------------------------

#endif
