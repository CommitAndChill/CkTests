#pragma once

#include "CkGrid/2dGridSystem/Authoring/Ck2dGridSystem_EntityScript.h"

#include "Ck2dGridSystem_Net_TestTypes.generated.h"

// --------------------------------------------------------------------------------------------------------------------

// A placed grid whose Spec lives in its class defaults, as the BusterBlock fixture grids carry theirs, without a
// data asset: the client rebuilds the script from this class default, so the Spec must be there, not on the archetype.
UCLASS(NotBlueprintable, HideDropdown)
class UCk_TESTONLY_2dGridSystem_Placed_EntityScript : public UCk_2dGridSystem_EntityScript
{
    GENERATED_BODY()

public:
    UCk_TESTONLY_2dGridSystem_Placed_EntityScript();
};

// --------------------------------------------------------------------------------------------------------------------
