#pragma once

#include "gcrt/devices.hpp"

#include <cstdint>
#include <string>

namespace gcrt {

// Call after the DOL is loaded. boot_bin is the DATA partition's boot.bin; the NAND is kept in saves/nand.
bool wii_boot(const std::uint8_t* boot_bin, const std::string& saves, RemoteSource remotes, PadMotor motor,
              std::string& error);

} // namespace gcrt
