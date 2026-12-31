#pragma once
#include "settings.h"
#include "tip_types.h"

namespace ib::update {
// Called from L4N, never from DllMain, device hooks or game shutdown.
void Begin(bool autoCheck) noexcept;
void DeviceReady() noexcept;
UpdateMenuState MenuAction(UpdateAction action, std::uint64_t generation);
Tip TakeNotice() noexcept;
}
