#include "register_flow.hpp"

#include "ppc.hpp"

#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gcr {
namespace {

// Bit n is rn, bit 32 + n is fn.
using Mask = std::uint64_t;
constexpr Mask kPreserved = 0xFFFFC000FFFFC000ull;
constexpr unsigned kHelperBase = 11, kMaxHelper = 48;
constexpr int kIndexed = 1 << 20;

Mask r(unsigned n) { return Mask{1} << n; }
Mask f(unsigned n) { return Mask{1} << (32 + n); }
Mask r_or_zero(unsigned n) { return n ? r(n) : 0; }

struct Effect {
    Mask reads = 0, writes = 0;
    // A whole-register load or store: value is what it moves.
    Mask value = 0;
    bool load = false, store = false;
    unsigned base = 0;
    int offset = 0;
};

Effect memory(Insn i, bool load, bool fp, bool update, bool indexed, bool whole, int offset) {
    Effect e;
    const Mask value = fp ? f(i.rd()) : r(i.rd());
    e.reads = (update ? r(i.ra()) : r_or_zero(i.ra())) | (indexed ? r(i.rb()) : 0) | (load ? 0 : value);
    e.writes = (load ? value : 0) | (update ? r(i.ra()) : 0);
    if (whole) {
        e.value = value;
        e.load = load;
        e.store = !load;
        e.base = i.ra();
        e.offset = indexed ? kIndexed : offset;
    }
    return e;
}

Effect effect(Insn i) {
    const Mask a = r(i.ra()), b = r(i.rb()), d = r(i.rd());
    const Mask fa = f(i.ra()), fb = f(i.rb()), fc = f(i.rc()), fd = f(i.rd());
    switch (decode(i)) {
    case Op::mulli:
    case Op::subfic:
    case Op::addic:
    case Op::addic_rc:
    case Op::neg:
    case Op::subfze:
    case Op::addze:
    case Op::subfme:
    case Op::addme: return {a, d};
    case Op::addi:
    case Op::addis: return {r_or_zero(i.ra()), d};
    case Op::cmpli:
    case Op::cmpi:
    case Op::twi: return {a, 0};
    case Op::cmp:
    case Op::cmpl:
    case Op::tw: return {a | b, 0};
    case Op::rlwimi: return {d | a, a};
    case Op::rlwinm:
    case Op::ori:
    case Op::oris:
    case Op::xori:
    case Op::xoris:
    case Op::andi_rc:
    case Op::andis_rc:
    case Op::cntlzw:
    case Op::srawi:
    case Op::extsh:
    case Op::extsb: return {d, a};
    case Op::rlwnm:
    case Op::slw:
    case Op::srw:
    case Op::sraw:
    case Op::and_:
    case Op::andc:
    case Op::nor:
    case Op::eqv:
    case Op::xor_:
    case Op::orc:
    case Op::or_:
    case Op::nand: return {d | b, a};
    case Op::subfc:
    case Op::addc:
    case Op::mulhwu:
    case Op::subf:
    case Op::mulhw:
    case Op::subfe:
    case Op::adde:
    case Op::mullw:
    case Op::add:
    case Op::divwu:
    case Op::divw: return {a | b, d};
    case Op::mfcr:
    case Op::mfmsr:
    case Op::mfspr:
    case Op::mftb:
    case Op::mfsr: return {0, d};
    case Op::mfsrin: return {b, d};
    case Op::mtcrf:
    case Op::mtmsr:
    case Op::mtspr:
    case Op::mtsr: return {d, 0};
    case Op::mtsrin: return {d | b, 0};
    case Op::dcbst:
    case Op::dcbf:
    case Op::dcbtst:
    case Op::dcbt:
    case Op::dcbi:
    case Op::icbi:
    case Op::dcbz:
    case Op::dcbz_l: return {r_or_zero(i.ra()) | b, 0};

    case Op::lwz: return memory(i, true, false, false, false, true, i.simm());
    case Op::stw: return memory(i, false, false, false, false, true, i.simm());
    case Op::lbz:
    case Op::lhz:
    case Op::lha: return memory(i, true, false, false, false, false, 0);
    case Op::stb:
    case Op::sth: return memory(i, false, false, false, false, false, 0);
    case Op::lwzu:
    case Op::lbzu:
    case Op::lhzu:
    case Op::lhau: return memory(i, true, false, true, false, false, 0);
    case Op::stwu:
    case Op::stbu:
    case Op::sthu: return memory(i, false, false, true, false, false, 0);
    case Op::lwarx:
    case Op::lwzx:
    case Op::lbzx:
    case Op::lhzx:
    case Op::lhax:
    case Op::lwbrx:
    case Op::lhbrx:
    case Op::eciwx: return memory(i, true, false, false, true, false, 0);
    case Op::stwcx:
    case Op::stwx:
    case Op::stbx:
    case Op::sthx:
    case Op::stwbrx:
    case Op::sthbrx:
    case Op::ecowx: return memory(i, false, false, false, true, false, 0);
    case Op::lwzux:
    case Op::lbzux:
    case Op::lhzux:
    case Op::lhaux: return memory(i, true, false, true, true, false, 0);
    case Op::stwux:
    case Op::stbux:
    case Op::sthux: return memory(i, false, false, true, true, false, 0);
    case Op::lfd: return memory(i, true, true, false, false, true, i.simm());
    case Op::stfd: return memory(i, false, true, false, false, true, i.simm());
    case Op::psq_l: return memory(i, true, true, false, false, true, i.psq_d());
    case Op::psq_st: return memory(i, false, true, false, false, true, i.psq_d());
    case Op::lfdx:
    case Op::psq_lx: return memory(i, true, true, false, true, true, 0);
    case Op::stfdx:
    case Op::psq_stx: return memory(i, false, true, false, true, true, 0);
    case Op::lfs: return memory(i, true, true, false, false, false, 0);
    case Op::stfs: return memory(i, false, true, false, false, false, 0);
    case Op::lfsx: return memory(i, true, true, false, true, false, 0);
    case Op::stfsx:
    case Op::stfiwx: return memory(i, false, true, false, true, false, 0);
    case Op::lfsu:
    case Op::lfdu:
    case Op::psq_lu: return memory(i, true, true, true, false, false, 0);
    case Op::stfsu:
    case Op::stfdu:
    case Op::psq_stu: return memory(i, false, true, true, false, false, 0);
    case Op::lfsux:
    case Op::lfdux:
    case Op::psq_lux: return memory(i, true, true, true, true, false, 0);
    case Op::stfsux:
    case Op::stfdux:
    case Op::psq_stux: return memory(i, false, true, true, true, false, 0);
    case Op::lmw:
    case Op::stmw: {
        Effect e = memory(i, decode(i) == Op::lmw, false, false, false, true, i.simm());
        e.value = (0xFFFFFFFFull << i.rd()) & 0xFFFFFFFFull;
        if (e.load) e.writes |= e.value;
        else e.reads |= e.value;
        return e;
    }

    case Op::fdivs:
    case Op::fsubs:
    case Op::fadds:
    case Op::fdiv:
    case Op::fsub:
    case Op::fadd:
    case Op::ps_div:
    case Op::ps_sub:
    case Op::ps_add:
    case Op::ps_merge00:
    case Op::ps_merge01:
    case Op::ps_merge10:
    case Op::ps_merge11: return {fa | fb, fd};
    case Op::fmuls:
    case Op::fmul:
    case Op::ps_mul:
    case Op::ps_muls0:
    case Op::ps_muls1: return {fa | fc, fd};
    case Op::fmsubs:
    case Op::fmadds:
    case Op::fnmsubs:
    case Op::fnmadds:
    case Op::fmsub:
    case Op::fmadd:
    case Op::fnmsub:
    case Op::fnmadd:
    case Op::fsel:
    case Op::ps_sum0:
    case Op::ps_sum1:
    case Op::ps_madds0:
    case Op::ps_madds1:
    case Op::ps_sel:
    case Op::ps_msub:
    case Op::ps_madd:
    case Op::ps_nmsub:
    case Op::ps_nmadd: return {fa | fb | fc, fd};
    case Op::fres:
    case Op::frsqrte:
    case Op::frsp:
    case Op::fctiw:
    case Op::fctiwz:
    case Op::fneg:
    case Op::fmr:
    case Op::fnabs:
    case Op::fabs:
    case Op::ps_res:
    case Op::ps_rsqrte:
    case Op::ps_neg:
    case Op::ps_mr:
    case Op::ps_nabs:
    case Op::ps_abs: return {fb, fd};
    case Op::fcmpu:
    case Op::fcmpo:
    case Op::ps_cmpu0:
    case Op::ps_cmpo0:
    case Op::ps_cmpu1:
    case Op::ps_cmpo1: return {fa | fb, 0};
    case Op::mffs: return {0, fd};
    case Op::mtfsf: return {fb, 0};
    default: return {};
    }
}

bool always(Insn i) { return (i.bo() & 0x14) == 0x14; }

// The compiler's shared code that saves or restores registers from some number up, relative to r11.
struct Helper {
    Mask saves = 0, restores = 0;
    explicit operator bool() const { return saves | restores; }
};

struct Flow {
    Mask set = 0;     // written on some path
    Mask changed = 0; // written on every path, and not restored since
    Mask saved = 0;   // stored to the stack on every path, before any write
    Mask stack = r(1);
    bool reached = false;
};

struct Summary {
    Mask reads = 0;   // the caller's values
    Mask returns = 0; // left changed for the caller
};

struct Call {
    std::size_t callee;
    Mask set;
};

// Calls of the compiler's shared code. What it restores reaches the caller only if it writes back everything too,
// which a module can't ask of the DOL's.
struct SharedCalls {
    std::set<std::uint32_t> restores;
    bool outside = false;
};

class RegisterFlow {
public:
    RegisterFlow(const Image& image, const std::vector<Function>& functions) : image_(image), functions_(functions) {
        for (std::size_t n = 0; n < functions.size(); ++n) by_start_[functions[n].start] = n;
    }

    std::vector<std::uint32_t> run() {
        const std::size_t count = functions_.size();
        summaries_.resize(count);
        calls_.resize(count);
        shared_.resize(count);
        callers_.resize(count);
        queued_.assign(count, 0);
        for (std::size_t n = 0; n < count; ++n)
            if (analyzed(n)) walk(n);
        for (std::size_t n = 0; n < count; ++n)
            for (const Call& call : calls_[n]) callers_[call.callee].push_back(n);
        for (std::size_t n = 0; n < count; ++n) changed(n);
        while (!work_.empty()) {
            const std::size_t n = work_.back();
            work_.pop_back();
            queued_[n] = 0;
            const Summary before = summaries_[n];
            walk(n);
            if (summaries_[n].reads != before.reads || summaries_[n].returns != before.returns) changed(n);
        }
        std::set<std::uint32_t> out;
        for (std::size_t n = 0; n < count; ++n) {
            bool passes = summaries_[n].returns != 0;
            for (const Call& call : calls_[n])
                passes |= (summaries_[call.callee].reads & call.set) || summaries_[call.callee].returns;
            if (!functions_[n].exact && (!passes || shared_[n].outside)) continue;
            out.insert(functions_[n].start);
            out.insert(shared_[n].restores.begin(), shared_[n].restores.end());
        }
        return {out.begin(), out.end()};
    }

private:
    bool analyzed(std::size_t n) {
        const Function& function = functions_[n];
        return function.hle.empty() && function.entry.empty() && !helper(function.start);
    }
    void changed(std::size_t n) {
        if (!summaries_[n].reads && !summaries_[n].returns) return;
        for (std::size_t caller : callers_[n])
            if (!queued_[caller]) {
                queued_[caller] = 1;
                work_.push_back(caller);
            }
    }

    Helper helper(std::uint32_t start) {
        auto [at, added] = helpers_.try_emplace(start);
        if (!added) return at->second;
        Helper found;
        for (std::uint32_t pc = start; pc < start + 4 * kMaxHelper && image_.in_text(pc); pc += 4) {
            const Insn i{image_.read32(pc)};
            const Effect e = effect(i);
            if (decode(i) == Op::bclr && always(i) && !i.lk()) {
                if (!found.saves || !found.restores) at->second = found;
                break;
            }
            if (decode(i) == Op::addi && !i.ra() && !i.rd()) continue;
            if (e.base != kHelperBase || (e.value & ~kPreserved)) break;
            (e.store ? found.saves : found.restores) |= e.value;
        }
        return at->second;
    }

    void walk(std::size_t n);

    const Image& image_;
    const std::vector<Function>& functions_;
    std::unordered_map<std::uint32_t, std::size_t> by_start_;
    std::unordered_map<std::uint32_t, Helper> helpers_;
    std::vector<Summary> summaries_;
    std::vector<std::vector<Call>> calls_;
    std::vector<SharedCalls> shared_;
    std::vector<std::vector<std::size_t>> callers_;
    std::vector<std::size_t> work_;
    std::vector<char> queued_;
};

void RegisterFlow::walk(std::size_t n) {
    const Function& function = functions_[n];
    const std::size_t size = (function.end - function.start) / 4;
    std::vector<Flow> flow(size);
    std::set<std::pair<Mask, int>> slots; // where the caller's registers were stored
    bool again = true;
    const auto reach = [&](std::size_t at, const Flow& from, std::size_t now) {
        if (at >= size) return;
        Flow& to = flow[at];
        const Flow merged = to.reached ? Flow{to.set | from.set, to.changed & from.changed, to.saved & from.saved,
                                              to.stack & from.stack, true}
                                       : Flow{from.set, from.changed, from.saved, from.stack, true};
        const bool same = to.reached && merged.set == to.set && merged.changed == to.changed &&
                          merged.saved == to.saved && merged.stack == to.stack;
        to = merged;
        if (!same && at <= now) again = true;
    };
    Summary summary;
    std::vector<Call> calls;
    SharedCalls shared_calls;
    const auto leave = [&](const Flow& at, bool& returned) {
        summary.returns = returned ? summary.returns & at.changed : at.changed;
        returned = true;
    };
    if (size) flow[0].reached = true;
    while (again) {
        again = false;
        bool returned = false;
        summary = {};
        calls.clear();
        shared_calls = {};
        for (std::size_t k = 0; k < size; ++k) {
            if (!flow[k].reached) continue;
            Flow at = flow[k];
            const std::uint32_t pc = function.start + 4 * static_cast<std::uint32_t>(k);
            const Insn i{image_.read32(pc)};
            const Op op = decode(i);
            const Effect e = effect(i);
            const bool on_stack = e.value && (at.stack & r(e.base)) && e.base;
            Mask stored = 0, restored = 0;
            if (on_stack && e.store) {
                stored = e.value & ~at.set;
                if (stored) slots.insert({e.value, e.offset});
            }
            if (on_stack && e.load && slots.count({e.value, e.offset})) restored = e.value;
            summary.reads |= e.reads & ~stored & ~at.set;
            at.saved |= stored;
            at.set |= e.writes & ~restored;
            at.changed = (at.changed | e.writes) & ~restored;
            const bool copies_stack = (op == Op::addi && i.ra() && (at.stack & r(i.ra()))) ||
                                      (op == Op::or_ && i.rs() == i.rb() && (at.stack & r(i.rs()))) ||
                                      (op == Op::lwz && i.ra() && !i.simm() && (at.stack & r(i.ra())));
            at.stack = ((at.stack & ~e.writes) | (copies_stack ? e.writes : 0)) | r(1);

            const auto call = [&](std::uint32_t target) {
                if (const Helper shared = helper(target)) {
                    at.saved |= shared.saves & ~at.set;
                    at.changed &= ~shared.restores;
                    if (shared.restores) shared_calls.restores.insert(target);
                    return;
                }
                if (!image_.in_text(target)) {
                    at.changed = 0;
                    shared_calls.outside |= (at.stack & r(kHelperBase)) != 0;
                }
                const auto found = by_start_.find(target);
                if (found == by_start_.end() || !analyzed(found->second)) return;
                const Summary& callee = summaries_[found->second];
                calls.push_back({found->second, at.set});
                summary.reads |= callee.reads & ~at.set & ~at.saved;
                at.set |= callee.returns;
                at.changed |= callee.returns;
            };
            switch (op) {
            case Op::b:
            case Op::bc: {
                const std::uint32_t target =
                    (i.aa() ? 0 : pc) + static_cast<std::uint32_t>(op == Op::b ? i.li() : i.bd());
                const bool taken = op == Op::b || always(i), inside = target >= function.start && target < function.end;
                const Flow before = at;
                if (inside && !i.lk()) {
                    reach((target - function.start) / 4, at, k);
                } else {
                    call(target);
                    if (!i.lk()) leave(at, returned);
                }
                if (i.lk()) reach(k + 1, at, k);
                else if (!taken) reach(k + 1, before, k);
                break;
            }
            case Op::bclr:
                if (!i.lk()) leave(at, returned);
                if (i.lk() || !always(i)) reach(k + 1, at, k);
                break;
            case Op::bcctr:
                // A jump table's cases start after code that doesn't continue.
                if (!i.lk())
                    for (std::size_t next = k + 1; next < size; ++next) {
                        const Insn last{image_.read32(function.start + 4 * static_cast<std::uint32_t>(next) - 4)};
                        const Op end = decode(last);
                        if ((end == Op::b || ((end == Op::bclr || end == Op::bcctr) && always(last))) && !last.lk())
                            reach(next, at, k);
                    }
                if (i.lk() || !always(i)) reach(k + 1, at, k);
                break;
            case Op::rfi: break;
            default: reach(k + 1, at, k);
            }
        }
    }
    summary.reads &= kPreserved;
    summary.returns &= kPreserved;
    summaries_[n] = summary;
    calls_[n] = std::move(calls);
    shared_[n] = std::move(shared_calls);
}

} // namespace

std::vector<std::uint32_t> register_passing_functions(const Image& image, const std::vector<Function>& functions) {
    return RegisterFlow(image, functions).run();
}

} // namespace gcr
