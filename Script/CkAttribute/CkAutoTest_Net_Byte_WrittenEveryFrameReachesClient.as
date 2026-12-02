// Language=angelscript

//============================================================================
// CK ATTRIBUTE - NET AUTOMATION TEST: A BYTE WRITTEN EVERY FRAME REACHES THE CLIENT
//============================================================================
//
// The server writes the subject's replicated ByteAttribute.Health from
// FGroup_Gameplay_Script (UCk_TESTONLY_Processor_Attribute_WriteEveryFrame),
// after the attribute composites' slot in FGroup_Gameplay:
//   A. 0 until the client has seen it;
//   B. for 2 s, a new value on every frame, bouncing between 10 and 30;
//   C. then a constant 5.
//
// Server (positive control): the drive wrote on enough frames, and the server
// reads 5 after it.
// Client: from reading 0 until it first reads 5, the value changes to one
// inside [10, 30] at least 3 times. The 5 ends the window, so the client never
// needs the server's clock.
//
// Surface: Ck.Attribute.Net.AS_Byte_WrittenEveryFrameReachesClient
//============================================================================

class UCk_AutoTest_Net_Byte_WrittenEveryFrameReachesClient : UCk_AutoTest_NetBase
{
    default _TimeoutSeconds = 25.0f;

    private FName _AttributeTagName = n"ByteAttribute.Health";
    private const int32 kLow = 10;
    private const int32 kHigh = 30;
    private const int32 kStart = 0;
    private const int32 kEnd = 5;
    private const float kDriveSeconds = 2.0f;
    private const int32 kMinDriveTicks = 10;
    private const int32 kMinChanges = 3;
    private const float kBudgetSeconds = 9.0f;
    private const float kEndBudgetSeconds = 12.0f;

    private bool _IsServer = false;
    private float _PhaseStart = 0.0f;

    private int64 _LastSampleFrame = -1;
    private int32 _Samples = 0;
    private int32 _LastRead = -1;
    private int32 _Changes = 0;
    private int32 _FirstInRange = -1;
    private int32 _LastInRange = -1;
    private bool _SawEnd = false;

    UFUNCTION(BlueprintOverride)
    void DoBeginPlay(FCk_Handle InHandle)
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { FinishFailure("subject entity not found"); return; }

        _IsServer = utils_net::Get_HasAuthority(Subject);

        if (_IsServer)
        {
            Add_Step(          "arm the writer at the start value",          n"Step_Arm");
            Add_Step(          "start the server's start window",            n"Step_MarkPhase");
            Add_Step_WaitUntil("the server reads the start value, or budget", n"Check_ServerReadsStartOrBudget", 0, kBudgetSeconds + 2.0f);
            Add_Step(          "judge the server's start",                   n"Step_JudgeServerStart");
            // LOAD-SENSITIVE: lets the client read the start value before the drive; under load the client reads mid-drive first and reds at its start step.
            Add_Step_WaitSeconds("hold the start for the client", 2.0f);
            Add_Step(          "start the drive",                            n"Step_StartDrive");
            Add_Step_WaitUntil("write every frame until the drive ends",     n"Check_DriveDone", 0, kDriveSeconds + 4.0f);
            Add_Step(          "end the drive at the end value",             n"Step_EndDrive");
            Add_Step(          "start the server's end window",              n"Step_MarkPhase");
            Add_Step_WaitUntil("the server reads the end value, or budget",  n"Check_ServerReadsEndOrBudget", 0, kBudgetSeconds + 2.0f);
            Add_Step(          "judge the server's drive",                   n"Step_JudgeServerDrive");
            // LOAD-SENSITIVE: keeps the server up until the client has read the end value; under load the client loses the session first and reds at its sampling step.
            Add_Step_WaitSeconds("hold the end for the client", 4.0f);
        }
        else
        {
            Add_Step(          "start the client's start window",            n"Step_MarkPhase");
            Add_Step_WaitUntil("the client reads the start value, or budget", n"Check_ClientReadsStartOrBudget", 0, kBudgetSeconds + 2.0f);
            Add_Step(          "judge the client's start",                   n"Step_JudgeClientStart");
            Add_Step(          "start the sampling window",                  n"Step_MarkPhase");
            Add_Step_WaitUntil("sample every frame until the client reads the end value, or budget", n"Check_ClientSampleUntilEnd", 0, kEndBudgetSeconds + 2.0f);
            Add_Step(          "judge the changes",                          n"Step_JudgeClientChanges");
        }
        Run_Steps(InHandle);
    }

    UFUNCTION()
    private void Step_MarkPhase(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        _PhaseStart = float(System::GetGameTimeInSeconds());
    }

    private float Get_PhaseElapsed() const
    {
        return float(System::GetGameTimeInSeconds()) - _PhaseStart;
    }

    UFUNCTION()
    private void Step_Arm(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        auto Subject = Get_SubjectEntity();
        if (Subject.Has_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame) == false)
        { Subject.Add_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame()); }
        auto& Drive = Subject.Get_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame);
        Drive.Attribute = utils_gameplay_tag::ResolveGameplayTag(_AttributeTagName);
        Drive.Low = kLow;
        Drive.High = kHigh;
        Drive.Value = kStart;
        Drive.Driving = false;
    }

    UFUNCTION()
    private void Step_StartDrive(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        auto Subject = Get_SubjectEntity();
        auto& Drive = Subject.Get_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame);
        Drive.Driving = true;
        _PhaseStart = float(System::GetGameTimeInSeconds());
    }

    UFUNCTION()
    private void Check_DriveDone(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_PhaseElapsed() >= kDriveSeconds);
    }

    UFUNCTION()
    private void Step_EndDrive(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        auto Subject = Get_SubjectEntity();
        auto& Drive = Subject.Get_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame);
        Drive.Driving = false;
        Drive.Value = kEnd;
    }

    UFUNCTION()
    private void Check_ServerReadsStartOrBudget(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_Value() == kStart || Get_PhaseElapsed() > kBudgetSeconds);
    }

    UFUNCTION()
    private void Step_JudgeServerStart(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        const int32 Value = Get_Value();
        if (Value != kStart)
        { FinishFailure(f"server: the attribute reads {Value}, not the start value {kStart} the writer holds, so the client leg proves nothing (boundary: test writer)"); }
    }

    UFUNCTION()
    private void Check_ServerReadsEndOrBudget(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_Value() == kEnd || Get_PhaseElapsed() > kBudgetSeconds);
    }

    UFUNCTION()
    private void Step_JudgeServerDrive(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        auto Subject = Get_SubjectEntity();
        const int32 DriveTicks = Subject.Get_Fragment(FCk_TESTONLY_Attribute_WriteEveryFrame).DriveTicks;
        const int32 Value = Get_Value();
        Log(f"[Byte_WrittenEveryFrameReachesClient] server: drove {DriveTicks} frames, then reads {Value}");

        if (DriveTicks < kMinDriveTicks)
        { FinishFailure(f"server: the writer changed the value on {DriveTicks} frames in {kDriveSeconds}s, fewer than {kMinDriveTicks}, so the client leg proves nothing (boundary: test writer)"); return; }

        if (Value != kEnd)
        { FinishFailure(f"server: the attribute reads {Value} after the drive, not the end value {kEnd} (boundary: attribute compute)"); }
    }

    UFUNCTION()
    private void Check_ClientReadsStartOrBudget(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        Res.Set(Get_Value() == kStart || Get_PhaseElapsed() > kBudgetSeconds);
    }

    UFUNCTION()
    private void Step_JudgeClientStart(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        const int32 Value = Get_Value();
        if (Value != kStart)
        { FinishFailure(f"client: never read the start value {kStart} (last read {Value}) (boundary: transport or harness timing)"); }
    }

    UFUNCTION()
    private void Check_ClientSampleUntilEnd(FCk_Handle InHandle, FCk_SharedBool OutResult, FInstancedStruct InPayload)
    {
        auto Res = OutResult;
        const int64 Frame = utils_stats::Get_FrameCount();
        if (Frame == _LastSampleFrame)
        {
            Res.Set(_SawEnd || Get_PhaseElapsed() > kEndBudgetSeconds);
            return;
        }
        _LastSampleFrame = Frame;

        const int32 Value = Get_Value();
        _Samples++;
        if (Value == kEnd)
        { _SawEnd = true; }
        else if (Value != _LastRead && Value >= kLow && Value <= kHigh)
        {
            _Changes++;
            if (_FirstInRange < 0)
            { _FirstInRange = Value; }
            _LastInRange = Value;
        }
        _LastRead = Value;

        Res.Set(_SawEnd || Get_PhaseElapsed() > kEndBudgetSeconds);
    }

    UFUNCTION()
    private void Step_JudgeClientChanges(FCk_Handle InHandle, FInstancedStruct InPayload)
    {
        const FString Numbers = f"[changes={_Changes} samples={_Samples} firstInRange={_FirstInRange} lastInRange={_LastInRange} lastRead={_LastRead}]";
        Log(f"[Byte_WrittenEveryFrameReachesClient] client: {Numbers}");

        if (_SawEnd == false)
        { FinishFailure(f"client: never read the end value {kEnd} within {kEndBudgetSeconds}s {Numbers} (boundary: transport)"); return; }

        if (_Changes < kMinChanges)
        { FinishFailure(f"client: while the server wrote a new value in [{kLow}, {kHigh}] on every frame for {kDriveSeconds}s from FGroup_Gameplay_Script, the client's value changed into that range {_Changes} times before it read {kEnd}, fewer than {kMinChanges} {Numbers} (boundary: attribute publish)"); }
    }

    // -1 when the subject or its attribute is missing.
    private int32 Get_Value()
    {
        auto Subject = Get_SubjectEntity();
        if (ck::Is_NOT_Valid(Subject))
        { return -1; }
        auto Attribute = utils_byte_attribute::TryGet(Subject, utils_gameplay_tag::ResolveGameplayTag(_AttributeTagName));
        if (ck::Is_NOT_Valid(Attribute))
        { return -1; }
        return int32(Attribute.Get_FinalValue(ECk_MinMaxCurrent::Current));
    }
}
