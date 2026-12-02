// Language=angelscript

//============================================================================
// CK ATTRIBUTE - TEST-ONLY SCRIPT PROCESSOR: a byte written every frame from FGroup_Gameplay_Script
//============================================================================
//
// Fixture for CkAutoTest_Net_Byte_WrittenEveryFrameReachesClient. An AutoTest's
// own steps run from a timer in FGroup_Gameplay_TimeDelta, ahead of the
// attribute composites in FGroup_Gameplay, so a write from there is computed
// and published the frame it is made whatever the scheduler does. This
// processor writes from FGroup_Gameplay_Script instead, after the attribute
// slot, the way gameplay script processors do.
//
// TESTONLY: registered globally like every script processor; its query
// requires a test-only fragment, so outside the AutoTest it visits nothing.
//============================================================================

struct FCk_TESTONLY_Attribute_WriteEveryFrame
{
    UPROPERTY()
    FGameplayTag Attribute;

    UPROPERTY()
    bool Driving = false;

    UPROPERTY()
    int32 Low = 10;

    UPROPERTY()
    int32 High = 30;

    UPROPERTY()
    int32 Step = 4;

    UPROPERTY()
    int32 Value = 0;

    UPROPERTY()
    int32 Direction = 1;

    UPROPERTY()
    int32 DriveTicks = 0;
}

class UCk_TESTONLY_Processor_Attribute_WriteEveryFrame : UCk_Processor_Script_Base_UE
{
    default _Group = n"FGroup_Gameplay_Script";

    private TArray<FCk_Handle> _Collected;

    UFUNCTION(BlueprintOverride)
    void Configure(FCk_ScriptProcessorQuery& Query)
    {
        Query.Require(FCk_TESTONLY_Attribute_WriteEveryFrame);
    }

    UFUNCTION(BlueprintOverride)
    void ForEachBatch(FCk_ScriptQueryBatch Batch, FCk_Time InDeltaT)
    {
        _Collected.Empty();
        for (int32 Index = 0; Index < Batch.Num(); ++Index)
        { _Collected.Add(Batch.GetHandle(Index)); }

        for (int32 Index = 0; Index < _Collected.Num(); ++Index)
        {
            auto Entity = _Collected[Index];
            auto& Drive = Entity.Get_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame);
            auto Attribute = utils_byte_attribute::TryGet(Entity, Drive.Attribute);
            if (ck::Is_NOT_Valid(Attribute))
            { continue; }

            if (Drive.Driving)
            {
                if (Drive.DriveTicks == 0 || Drive.Value < Drive.Low || Drive.Value > Drive.High)
                {
                    Drive.Value = Drive.Low;
                    Drive.Direction = 1;
                }
                else
                {
                    if (Drive.Value + Drive.Direction * Drive.Step > Drive.High
                        || Drive.Value + Drive.Direction * Drive.Step < Drive.Low)
                    { Drive.Direction = -Drive.Direction; }
                    Drive.Value += Drive.Direction * Drive.Step;
                }
                Drive.DriveTicks++;
            }

            if (int32(Attribute.Get_FinalValue(ECk_MinMaxCurrent::Current)) != Drive.Value)
            { utils_byte_attribute::Request_Override(Attribute, uint8(Drive.Value), ECk_MinMaxCurrent::Current); }
        }
    }
}
