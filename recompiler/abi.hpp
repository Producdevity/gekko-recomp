// EABI register masks: which registers calls and returns pass. Bit n is register n.
#pragma once

#include <cstdint>

namespace gcr::abi {

constexpr std::uint32_t kVolatileGpr = 0x00001FF9u;   // r0, r3..r12
constexpr std::uint32_t kSharedGpr = 0x00002006u;     // r1, r2, r13
constexpr std::uint32_t kVolatileFpr = 0x00003FFFu;   // f0..f13
constexpr std::uint32_t kVolatileCr = 0xFFF000FFu;    // cr0, cr1, cr5..cr7; bit i = CR bit i
// Calls write back CR1, which flags floating-point arguments to varargs calls, but no other CR field
// nor XER[CA]: they carry no argument or result.
constexpr std::uint32_t kAbiCr = 0x000000F0u;
// What a caller reads after a return: r3, r4, f1, f2 and the shared r1, r2, r13.
constexpr std::uint32_t kRetGpr = 0x0000201Eu, kRetFpr = 0x00000006u;

} // namespace gcr::abi
