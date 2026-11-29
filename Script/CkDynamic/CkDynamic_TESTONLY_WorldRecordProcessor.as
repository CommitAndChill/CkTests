// Language=angelscript

//============================================================================
// CK DYNAMIC - TEST-ONLY SCRIPT PROCESSOR: records the world it answers for
//============================================================================
//
// Fixture for CkAutoTest_Net_ScriptProcessor_WorldIsOwningWorld. An entity that
// holds the request is answered with what the processor itself sees as its world
// context: GetWorld(), System::IsServer() and the world of
// Gameplay::GetPlayerController(0). Each world's registry hosts its own instance,
// so the record on an entity says which world that registry's processor answered for.
//
// TESTONLY: registered globally like every script processor; its query requires a
// test-only fragment, so outside the test its join is empty and it never enters script.
//============================================================================

struct FCk_TESTONLY_ScriptProcessorWorld_Request
{
    UPROPERTY()
    bool Requested = true;
}

struct FCk_TESTONLY_ScriptProcessorWorld_Record
{
    UPROPERTY()
    TWeakObjectPtr<UWorld> ProcessorWorld;

    UPROPERTY()
    bool ProcessorIsServer = false;

    UPROPERTY()
    bool HasPlayerController = false;

    UPROPERTY()
    TWeakObjectPtr<UWorld> PlayerControllerWorld;
}

class UCk_TESTONLY_ScriptProcessor_RecordsItsWorld : UCk_Processor_Script_Base_UE
{
    default _Group = n"FGroup_Gameplay_Script";
    default _MarkedDirtyBy = FCk_TESTONLY_ScriptProcessorWorld_Request;

    private TArray<FCk_Handle> _Collected;

    UFUNCTION(BlueprintOverride)
    void Configure(FCk_ScriptProcessorQuery& Query)
    {
        Query.Require(FCk_TESTONLY_ScriptProcessorWorld_Request);
    }

    UFUNCTION(BlueprintOverride)
    void ForEachBatch(FCk_ScriptQueryBatch Batch, FCk_Time InDeltaT)
    {
        _Collected.Empty();
        for (int32 Index = 0; Index < Batch.Num(); ++Index)
        { _Collected.Add(Batch.GetHandle(Index)); }

        auto PlayerController = Gameplay::GetPlayerController(0);

        for (int32 Index = 0; Index < _Collected.Num(); ++Index)
        {
            auto Entity = _Collected[Index];
            Entity.Request_TryRemove(FCk_TESTONLY_ScriptProcessorWorld_Request);

            auto& Record = Entity.AddOrGet_Fragment(FCk_TESTONLY_ScriptProcessorWorld_Record);
            Record.ProcessorWorld = GetWorld();
            Record.ProcessorIsServer = System::IsServer();
            Record.HasPlayerController = PlayerController != nullptr;
            if (PlayerController != nullptr)
            { Record.PlayerControllerWorld = PlayerController.GetWorld(); }
        }
    }
}
