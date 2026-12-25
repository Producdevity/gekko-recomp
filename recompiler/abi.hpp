// EABI register masks; bit n is register n.
#pragma once

#include <cstdint>

namespace gcr::abi {

constexpr std::uint32_t kVolatileGpr = 0x00001FF9u;   // r0, r3..r12
constexpr std::uint32_t kSharedGpr = 0x00002006u;     // r1, r2, r13
constexpr std::uint32_t kVolatileFpr = 0x00003FFFu;   // f0..f13
constexpr std::uint32_t kVolatileCr = 0xFFF000FFu;    // cr0, cr1, cr5..cr7; bit i = CR bit i
// CR1 flags floating-point arguments to varargs calls. The other CR fields and XER[CA] carry no argument or result.
constexpr std::uint32_t kAbiCr = 0x000000F0u;
// r3, r4, f1, f2 and the shared r1, r2, r13
constexpr std::uint32_t kRetGpr = 0x0000201Eu, kRetFpr = 0x00000006u;

} // namespace gcr::abi
