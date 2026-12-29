#include "CkTests/Net/CkAutoTest_NetSubject_MontagePlayer.h"

#include "CkAnimation/MontagePlayer/CkMontagePlayer_Utils.h"
#include "CkEcs/EntityBridge/CkEntityBridge_Utils.h"

#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

// --------------------------------------------------------------------------------------------------------------------

auto
    UCk_AutoTest_NetSubject_MontagePlayerEntityScript_UE::
    Construct(
        FCk_Handle& InHandle,
        const FInstancedStruct& InSpawnParams)
    -> ECk_EntityScript_ConstructionFlow
{
    const auto Flow = Super::Construct(InHandle, InSpawnParams);

    if (auto* Subject = Cast<ACk_AutoTest_NetSubject_MontagePlayer_UE>(UCk_Utils_EntityBridge_UE::Get_Actor(InHandle)))
    { Subject->Request_AddMontagePlayer(InHandle); }

    return Flow;
}

// --------------------------------------------------------------------------------------------------------------------

ACk_AutoTest_NetSubject_MontagePlayer_UE::
    ACk_AutoTest_NetSubject_MontagePlayer_UE()
{
    _EntityScriptClass = UCk_AutoTest_NetSubject_MontagePlayerEntityScript_UE::StaticClass();

    _Mesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Mesh"));
    _Mesh->SetupAttachment(RootComponent);
    _Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPose;
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    Find(
        UWorld* InWorld)
    -> ACk_AutoTest_NetSubject_MontagePlayer_UE*
{
    return Cast<ACk_AutoTest_NetSubject_MontagePlayer_UE>(ACk_AutoTest_NetSubject::Find(InWorld));
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    PostInitializeComponents()
    -> void
{
    Super::PostInitializeComponents();

    _Mesh->SetSkeletalMeshAsset(LoadObject<USkeletalMesh>(nullptr,
        TEXT("/CkTests/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
    _Mesh->SetAnimInstanceClass(UAnimInstance::StaticClass());
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    Request_AddMontagePlayer(
        FCk_Handle& InHandle)
    -> void
{
    _TestMontagePlayer = UCk_Utils_MontagePlayer_UE::Add(InHandle, FCk_MontagePlayer_Spec{_Mesh}, ECk_Replication::Replicates);

    auto OnStartedDelegate = FCk_Delegate_MontagePlayer_OnStarted{};
    OnStartedDelegate.BindDynamic(this, &ThisClass::OnStarted);
    UCk_Utils_MontagePlayer_UE::BindTo_OnStarted(_TestMontagePlayer, OnStartedDelegate);

    auto OnFinishedDelegate = FCk_Delegate_MontagePlayer_OnFinished{};
    OnFinishedDelegate.BindDynamic(this, &ThisClass::OnFinished);
    UCk_Utils_MontagePlayer_UE::BindTo_OnFinished(_TestMontagePlayer, OnFinishedDelegate);
}

// --------------------------------------------------------------------------------------------------------------------

auto
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    Get_Starts(
        int32 InPlayInstanceId) const
    -> TArray<FCk_AutoTest_MontageStart>
{
    return _Starts.FilterByPredicate([&](const FCk_AutoTest_MontageStart& InStart)
    { return InStart._PlayInstanceId == InPlayInstanceId; });
}

// --------------------------------------------------------------------------------------------------------------------

void
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    OnStarted(
        FCk_Handle_MontagePlayer InHandle,
        const FCk_MontagePlayer_State& InState)
{
    const auto* AnimInstance = _Mesh->GetAnimInstance();
    const auto* Montage = InState.Get_Montage().Get();

    _Starts.Emplace(FCk_AutoTest_MontageStart{
        InState.Get_PlayInstanceId(),
        AnimInstance->Montage_GetPosition(Montage),
        AnimInstance->Montage_GetPlayRate(Montage)});
}

// --------------------------------------------------------------------------------------------------------------------

void
    ACk_AutoTest_NetSubject_MontagePlayer_UE::
    OnFinished(
        FCk_Handle_MontagePlayer InHandle,
        const FCk_MontagePlayer_State& InState,
        ECk_MontagePlayer_FinishReason InReason)
{
    _Finished.Emplace(InState.Get_PlayInstanceId());
}

// --------------------------------------------------------------------------------------------------------------------
