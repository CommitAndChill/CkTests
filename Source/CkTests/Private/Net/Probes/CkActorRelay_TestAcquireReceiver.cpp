#include "CkTests/Net/Probes/CkActorRelay_TestAcquireReceiver.h"

// --------------------------------------------------------------------------------------------------------------------

auto
    UCk_ActorRelay_TestAcquireReceiver_UE::
    OnAcquired(
        FCk_ActorRelay_ChannelResult InResult)
    -> void
{
    if (Record.IsValid())
    { Record->Add(Index); }
}

// --------------------------------------------------------------------------------------------------------------------
