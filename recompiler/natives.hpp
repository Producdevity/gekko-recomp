#pragma once

#include "image.hpp"
#include "ppc.hpp"

#include <cstdint>
#include <cstring>
#include <vector>

namespace gcr {

// Replaced with hle_<name> where the length and the FNV-1a hash of the big-endian code match. The Nop rows
// maintain caches, which the runtime doesn't have.
struct Native {
    const char* name;
    std::uint32_t length;
    std::uint64_t hash;
    // In main.dol of Luigi's Mansion (GLME01), or of the game a flag below names.
    std::uint32_t address = 0;
    // A match needs these functions at these offsets from its start.
    std::vector<std::pair<const char*, std::int32_t>> callees = {};
    // Matched only as a callee or in a spin loop, never replaced.
    bool support = false;
    bool sunshine = false;
    // The hash ignores the low halves of addi and addis, which hold the function's own address.
    bool own_address = false;
    // Calls to it return twice.
    bool save_context = false;
    // The hash also ignores b and bl displacements.
    bool branches = false;
    // Not replaced: the empty function its bl at this word offset calls becomes hle_<name>.
    std::uint32_t hook = 0;
    bool wii = false;
    // Not replaced: hle_<name>(c, start) runs at its entry, then its own code.
    bool entry = false;
    // hle_<name>(c, start), for return addresses inside the original.
    bool takes_start = false;
};
inline const std::vector<Native>& natives() {
    static const std::vector<Native> table = {
        {"Nop", 12, 0xe9a85c93393f51a2ull}, // dcbi
        {"Nop", 13, 0xf61bc4c7797677cbull}, // dcbf, sc
        {"Nop", 13, 0xb51ef5ff50c2888bull}, // dcbst, sc
        {"Nop", 12, 0x3bf1d077618b7a05ull}, // dcbf
        {"Nop", 14, 0x732b427446a14e9bull}, // icbi, sync, isync
        // Wii SDK
        {"Nop", 11, 0xbfe159313cae075cull}, // dcbi
        {"Nop", 12, 0x0d88862f7ae8a4a5ull}, // dcbf, sc
        {"Nop", 12, 0xe50cb664f517a5e5ull}, // dcbst, sc
        {"Nop", 11, 0x74657e4e0fcbebebull}, // dcbf
        {"Nop", 11, 0xa38427bcb0dafdabull}, // dcbst
        {"Nop", 13, 0x93f4315b682f48c5ull}, // icbi, sync, isync
        // RealMode (OSInit)
        {"Nop", 6, 0xd627d276e5f441cdull},
        {"PSMTXConcat", 51, 0xdb56846e3ee4c5f4ull, 0x801E1C00u, {}, false, false, true},
        {"PSVECAdd", 9, 0x4e12e953c55ebcc6ull, 0x801E2604u},
        {"PSVECSubtract", 9, 0xc512e4a523a86756ull, 0x801E2628u},
        {"PSVECScale", 8, 0x526a2ed552021b9dull, 0x801E264Cu},
        {"PSVECNormalize", 18, 0x1b105c3f1ccd0be2ull, 0x801E266Cu},
        {"PSVECSquareMag", 6, 0x071bc586521686d5ull, 0x801E26B4u},
        {"PSVECCrossProduct", 15, 0x791fcd579bc15a2dull, 0x801E2778u},
        {"PSVECMag", 34, 0x9caad3f143f882aeull, 0x801E26D0u, {{"PSVECSquareMag", -0x1C}}},
        // GXLoadPosMtxImm and GXLoadNrmMtxImm point these at the write-gather pipe.
        {"WriteMTXPS4x3", 13, 0x1d8ae6deb52ce135ull, 0x801FA0D8u},
        {"WriteMTXPS3x3from3x4", 13, 0xd7ee603c6fc9a035ull, 0x801FA10Cu},
        // Luigi's Mansion, down to EntryKey
        {"VecNormalizeSafe",
         33,
         0x1774485574e4b210ull,
         0x800781F8u,
         {{"PSVECMag", 0x16A4D8}, {"PSVECSquareMag", 0x16A4BC}},
         false,
         false,
         false,
         false,
         false,
         0,
         false,
         false,
         true},
        {"NameHashFind", 35, 0x0a89ae810df9e534ull, 0x800BCD5Cu},
        {"NameParamGet", 39, 0xbb5fb9ed494d050full, 0x800BCA88u, {{"NameHashFind", 0x2D4}}},
        {"FindEntryByKey",
         43,
         0xcbd07d63414578a4ull,
         0x80097F00u,
         {{"EntryRange", 0x519E0}, {"EntryRangeFrom", 0x4DB00}, {"EntryKey", 0x51D5C}},
         false,
         false,
         false,
         false,
         false,
         0,
         false,
         false,
         true},
        {"EntryRange", 13, 0xe59fbdc0b398ce33ull, 0x800E98E0u, {}, true},
        {"EntryRangeFrom", 5, 0x3cb617eefc8a3b09ull, 0x800E5A00u, {}, true},
        {"EntryKey", 7, 0xd36f356ba97bc390ull, 0x800E9C5Cu, {}, true},
        // MSL (trigf.c)
        {"sinf", 105, 0x43a71a02e94cc073ull, 0x8033C7E4u, {{"fabsf", -0x5C0}}, false, true},
        {"cosf", 101, 0x8c9c2212b77d1f7cull, 0x8033C650u, {{"fabsf", -0x42C}}, false, true},
        {"fabsf", 2, 0x82c9549d12bf368bull, 0x8033C224u, {}, true, true},
        // MSL (e_sqrt.c); its code holds the address of __float_nan.
        {"sqrt", 146, 0xe71c12f708bfb267ull, 0x802E8620u, {}, false, false, false, false, false, 0, true},
        {"OSGetTime", 6, 0x6a047f5472bb2669ull},
        // The first is from the GameCube SDK, the second from the Wii SDK.
        {"OSYieldThread", 13, 0x0a1604274b6ce623ull, 0, {}, true, false, false, false, true},
        {"OSYieldThread", 15, 0x0edfaa32e067ba14ull, 0, {}, true, false, false, false, true},
        // OSLoadContext of newer SDKs
        {"OSSaveContext", 32, 0x3ceb7c42d7aa573full, 0, {}, false, false, false, true},
        {"OSLoadContext", 54, 0xf64e7ffb0cdbb98eull, 0, {}, false, false, true},
        {"OSLoadContext", 54, 0x4a074bf3b107809aull, 0, {}, false, false, true},
        // Mario Party 4's coroutines (process.c)
        {"gcsetjmp", 29, 0x5db3a0e46e86b404ull, 0, {}, false, false, false, true},
        {"gclongjmp", 32, 0x43e4594820690c1eull},
        // Called once a module's relocations are applied or undone. The first pair is from newer SDKs, the second from
        // 2002.
        {"OSNotifyLink", 184, 0xf96eaf7d16917d70ull, 0, {}, false, false, true, false, true, 174},
        {"OSNotifyUnlink", 117, 0xde950d7dc5db0d89ull, 0, {}, false, false, true, false, true, 30},
        {"OSNotifyLink", 148, 0xdb387159d3161281ull, 0, {}, false, false, true, false, true, 139},
        {"OSNotifyUnlink", 37, 0x31fad102be6ca48eull, 0, {}, false, false, true, false, true, 29},
        // Wii SDK
        {"OSNotifyLink", 186, 0x4092729fd98ffae9ull, 0, {}, false, false, true, false, true, 176},
        {"OSNotifyUnlink", 117, 0xbe02d31c39783666ull, 0, {}, false, false, true, false, true, 30},
        // AXFX's high-quality reverb callback
        {"ReverbHiExp",
         329,
         0xd304bc91c2f7da89ull,
         0x801A3880u,
         {{"savegpr_25", 0x1394EC}, {"restgpr_25", 0x139538}},
         false,
         false,
         false,
         false,
         true,
         0,
         true},
        {"savegpr_25", 8, 0x54517949c4d7c430ull, 0x802DCD6Cu, {}, true, false, false, false, false, 0, true},
        {"restgpr_25", 8, 0x42d481c008333620ull, 0x802DCDB8u, {}, true, false, false, false, false, 0, true},
        // These join a ReverbHiExp that still runs on the reverb worker.
        {"ReverbJoin", 103, 0x0c29b15676898f17ull, 0, {}, false, false, true, false, true, 0, false, true},
        {"ReverbJoin", 52, 0x1260b99a8be30b01ull, 0, {}, false, false, true, false, true, 0, false, true},
        {"ReverbJoin", 45, 0x7b6939435b4b6561ull, 0, {}, false, false, true, false, true, 0, false, true},
        {"ReverbJoin", 21, 0x2655dd7702a25808ull, 0, {}, false, false, true, false, true, 0, false, true},
        // AXRegisterAuxACallback, AXRegisterAuxBCallback, AXRegisterAuxCCallback
        {"ReverbJoin", 25, 0x6dbc25ae0e439878ull, 0, {}, false, false, true, false, true, 0, false, true},
        {"ReverbJoin", 25, 0x32ff6e6e15bb8520ull, 0, {}, false, false, true, false, true, 0, false, true},
        {"ReverbJoin", 25, 0x8b7ba16df961d518ull, 0, {}, false, false, true, false, true, 0, false, true},
        // nw4r AxManager::AuxCallbackFunc; its code holds the address of the bus's FX list.
        {"AuxFxEnter", 247, 0x5c12d04961939f4full, 0, {}, false, false, true, false, true, 0, false, true},
        // New Super Mario Bros. Wii's draw pass
        {"DrawPass", 13, 0x51c6799855658b1full},
        // Its world map scene's draw, which must run in the tick that copies the screen for the map menu's background.
        {"MapCapture", 41, 0x0ede004c24ccd0d3ull},
    };
    return table;
}
inline std::uint64_t code_hash(const Image& image, std::uint32_t at, std::uint32_t length, bool own_address = false,
                               bool branches = false) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::uint32_t k = 0; k < length; ++k) {
        std::uint32_t word = image.read32(at + 4 * k);
        if (own_address && (word >> 26 == 14 || word >> 26 == 15)) word &= 0xFFFF0000u;
        if (branches && word >> 26 == 18) word &= 0xFC000003u;
        for (int shift = 24; shift >= 0; shift -= 8) {
            h ^= (word >> shift) & 0xFF;
            h *= 1099511628211ull;
        }
    }
    return h;
}
inline bool native_at(const Image& image, std::uint32_t at, const Native& native) {
    return code_hash(image, at, native.length, native.own_address, native.branches) == native.hash;
}
// Compilers leave a nop or zeros after a function's last instruction, such as RealMode's rfi.
inline bool same_length(const Image& image, std::uint32_t start, std::uint32_t end, const Native& native) {
    const std::uint32_t last = start + 4 * native.length;
    while (end > last && is_padding(image.read32(end - 4))) end -= 4;
    return end == last;
}
inline const Native* native_for(const Image& image, std::uint32_t start, std::uint32_t end,
                                const std::vector<Native>& table = natives()) {
    for (const auto& nat : table) {
        if (nat.support || nat.hook || nat.entry || !same_length(image, start, end, nat) ||
            !native_at(image, start, nat))
            continue;
        bool callees = true;
        for (const auto& [name, offset] : nat.callees)
            for (const auto& other : table)
                if (!std::strcmp(other.name, name) &&
                    !native_at(image, start + static_cast<std::uint32_t>(offset), other))
                    callees = false;
        if (callees) return &nat;
    }
    return nullptr;
}
inline const Native* entry_for(const Image& image, std::uint32_t start, std::uint32_t end) {
    for (const auto& nat : natives())
        if (nat.entry && same_length(image, start, end, nat) && native_at(image, start, nat)) return &nat;
    return nullptr;
}
inline const Native* hook_for(const Image& image, std::uint32_t start, std::uint32_t end, std::uint32_t& target) {
    for (const auto& nat : natives()) {
        if (!nat.hook || !same_length(image, start, end, nat) || !native_at(image, start, nat)) continue;
        const std::uint32_t at = start + 4 * nat.hook, word = image.read32(at);
        if ((word & 0xFC000003u) != 0x48000001u) continue;
        std::uint32_t li = word & 0x03FFFFFCu;
        if (li & 0x02000000u) li |= 0xFC000000u;
        target = at + li;
        if (image.in_text(target) && image.read32(target) == 0x4E800020u) return &nat;
    }
    return nullptr;
}

} // namespace gcr
