#pragma once
#include <cstdint>
#include <string>

namespace d2x {

int runLinuxCompanionUi(uint16_t port);
int installUserAutostart();
int uninstallUserAutostart();

} // namespace d2x
