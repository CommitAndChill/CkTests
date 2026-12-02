#include "Ck2dGridSystem_Net_TestTypes.h"

#include "CkGrid/2dGridSystem/Authoring/Ck2dGridSystem_Spec.h"

#include "UObject/UnrealType.h"

// --------------------------------------------------------------------------------------------------------------------

UCk_TESTONLY_2dGridSystem_Placed_EntityScript::
    UCk_TESTONLY_2dGridSystem_Placed_EntityScript()
{
    // Spec is private to the framework script, and a test must not widen its access.
    auto* SpecProperty = FindFProperty<FObjectPropertyBase>(UCk_2dGridSystem_EntityScript::StaticClass(), TEXT("Spec"));
    if (SpecProperty == nullptr)
    { return; }

    SpecProperty->SetObjectPropertyValue_InContainer(this,
        CreateDefaultSubobject<UCk_2dGridSystem_AuthoringSpec>(TEXT("Spec")));
}

// --------------------------------------------------------------------------------------------------------------------
