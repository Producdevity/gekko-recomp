#include "spin_loop.hpp"

#include "ppc.hpp"

#include <algorithm>
#include <cstring>

namespace gcr {
namespace {

constexpr unsigned kMaxLoop = 32, kMaxFunction = 48, kMaxDepth = 3;
constexpr std::uint32_t kVolatile = 0x00001FF9u; // r0, r3-r12
constexpr unsigned kLinkRegister = 8;

bool rereads_memory(const Image& image, std::uint32_t target, std::uint32_t branch) {
    if (branch - target > 12 * 4) return false;
    std::uint32_t loaded = 0, addressing = 0;
    for (std::uint32_t a = target; a <= branch; a += 4) {
        Insn i{image.read32(a)};
        Op op = decode(i);
        switch (op) {
        case Op::lwz:
        case Op::lhz:
        case Op::lha:
        case Op::lbz:
            if (i.ra()) addressing |= 1u << i.ra();
            loaded |= 1u << i.rd();
            break;
        case Op::cmpi:
        case Op::cmpli:
        case Op::cmp:
        case Op::cmpl: break;
        case Op::andi_rc:
        case Op::andis_rc: loaded |= 1u << i.ra(); break;
        case Op::rlwinm: loaded |= 1u << i.ra(); break;
        case Op::bc:
            if (!(i.bo() & 4)) return false;
            break;
        case Op::b:
            if (i.lk()) return false;
            break;
        default: return false;
        }
    }
    return (loaded & addressing) == 0;
}

std::uint32_t bit(unsigned reg) { return 1u << reg; }
std::uint32_t base(Insn i) { return i.ra() ? bit(i.ra()) : 0; }

// The registers of an instruction that changes nothing else but the condition and carry bits.
bool computes(Insn i, std::uint32_t& reads, std::uint32_t& writes) {
    switch (decode(i)) {
    case Op::lwz:
    case Op::lhz:
    case Op::lha:
    case Op::lbz:
    case Op::addi:
    case Op::addis:
        reads = base(i);
        writes = bit(i.rd());
        return true;
    case Op::lwzx:
    case Op::lhzx:
    case Op::lhax:
    case Op::lbzx:
        reads = base(i) | bit(i.rb());
        writes = bit(i.rd());
        return true;
    case Op::add:
    case Op::subf:
    case Op::mullw:
        reads = bit(i.ra()) | bit(i.rb());
        writes = bit(i.rd());
        return true;
    case Op::neg:
        reads = bit(i.ra());
        writes = bit(i.rd());
        return true;
    case Op::ori:
    case Op::oris:
    case Op::xori:
    case Op::xoris:
    case Op::andi_rc:
    case Op::andis_rc:
    case Op::rlwinm:
    case Op::extsb:
    case Op::extsh:
    case Op::cntlzw:
    case Op::srawi:
        reads = bit(i.rs());
        writes = bit(i.ra());
        return true;
    case Op::or_:
    case Op::and_:
    case Op::andc:
    case Op::nor:
    case Op::xor_:
        reads = bit(i.rs()) | bit(i.rb());
        writes = bit(i.ra());
        return true;
    case Op::cmpi:
    case Op::cmpli:
        reads = bit(i.ra());
        writes = 0;
        return true;
    case Op::cmp:
    case Op::cmpl:
        reads = bit(i.ra()) | bit(i.rb());
        writes = 0;
        return true;
    default: return false;
    }
}

bool yields(const Image& image, std::uint32_t at, const std::vector<Native>& table) {
    return std::any_of(table.begin(), table.end(), [&](const Native& native) {
        return !std::strcmp(native.name, "OSYieldThread") && image.in_text(at + 4 * native.length - 4) &&
               native_at(image, at, native);
    });
}

std::uint32_t target_of(Insn i, std::uint32_t pc) {
    const std::int32_t offset = decode(i) == Op::b ? i.li() : i.bd();
    return (i.aa() ? 0 : pc) + static_cast<std::uint32_t>(offset);
}

// A function that returns without changing more than its own stack frame, volatile registers and the interrupt switch.
bool only_looks(const Image& image, std::uint32_t start, unsigned depth) {
    if (depth == kMaxDepth) return false;
    std::uint32_t last = start;
    for (std::uint32_t pc = start; pc < start + 4 * kMaxFunction && image.in_text(pc); pc += 4) {
        const Insn i{image.read32(pc)};
        std::uint32_t reads, writes;
        switch (decode(i)) {
        case Op::stw:
        case Op::stwu:
        case Op::stmw:
            if (i.ra() != 1) return false;
            break;
        case Op::lmw:
            if (i.ra() != 1) return false;
            break;
        case Op::mfmsr:
        case Op::mtmsr: break;
        case Op::mfspr:
        case Op::mtspr:
            if (i.spr() != kLinkRegister) return false;
            break;
        case Op::b:
        case Op::bc: {
            const std::uint32_t to = target_of(i, pc);
            if (i.lk()) {
                if (!only_looks(image, to, depth + 1)) return false;
            } else {
                if (to <= pc || (decode(i) == Op::bc && !(i.bo() & 4))) return false;
                last = std::max(last, to);
            }
            break;
        }
        case Op::bclr:
            if (i.lk() || !(i.bo() & 4)) return false;
            if ((i.bo() & 0x10) && pc >= last) return true;
            break;
        default:
            if (!computes(i, reads, writes)) return false;
        }
    }
    return false;
}

bool waits_by_yielding(const Image& image, std::uint32_t target, std::uint32_t branch,
                       const std::vector<Native>& table) {
    if (branch - target > kMaxLoop * 4) return false;
    std::uint32_t changed = 0;
    bool yielding = false;
    for (std::uint32_t pc = target; pc <= branch; pc += 4) {
        const Insn i{image.read32(pc)};
        const Op op = decode(i);
        std::uint32_t reads = 0, writes = 0;
        if (op == Op::b || op == Op::bc) {
            const std::uint32_t to = target_of(i, pc);
            if (op == Op::bc && (i.lk() || !(i.bo() & 4))) return false;
            if (i.lk()) {
                const bool yield = yields(image, to, table);
                if (!yield && !only_looks(image, to, 0)) return false;
                yielding |= yield;
                writes = kVolatile;
            } else if (pc != branch && to >= target && to <= branch) {
                return false;
            }
        } else if (!computes(i, reads, writes)) {
            return false;
        }
        changed |= writes;
    }
    if (!yielding) return false;
    // A register that one round passes to the next, such as a counter, changes what the loop does.
    std::uint32_t set = 0;
    for (std::uint32_t pc = target; pc <= branch; pc += 4) {
        const Insn i{image.read32(pc)};
        std::uint32_t reads = 0, writes = 0;
        if (!computes(i, reads, writes) && decode(i) == Op::b && i.lk()) writes = kVolatile;
        if (reads & changed & ~set) return false;
        set |= writes;
    }
    return true;
}

} // namespace

bool is_spin_loop(const Image& image, std::uint32_t target, std::uint32_t branch, const std::vector<Native>& table) {
    return rereads_memory(image, target, branch) || waits_by_yielding(image, target, branch, table);
}

} // namespace gcr
