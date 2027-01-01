#pragma once
// The device side of guard.hpp: asks the network side for signs of life and
// restarts Keyra when it hangs, at boot or later (SPEC §8.3).
#include "guard.hpp"

namespace keyra::api::watch {

void bootBegin();  // keeps the last restart's reason; from here boot must finish in guard::kBootMs
void bootDone();
void tick();       // actions task, every pass
guard::Part restartedFor();  // why the guard restarted Keyra last time; None when it did not

}  // namespace keyra::api::watch
