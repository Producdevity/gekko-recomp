#include "discover.hpp"
#include "dol_writer.hpp"
#include "module_entries.hpp"
#include "natives.hpp"
#include "ppc_tests.hpp"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace ppct;
using dolw::put32;

namespace {

constexpr W kText = 0x80003100u;

struct Asm {
    std::vector<W> code;
    std::map<std::string, W> labels;
    struct Fixup {
        std::size_t at;
        std::string to;
        W lk;
        bool conditional;
    };
    std::vector<Fixup> fixups;

    W here() const { return kText + static_cast<W>(code.size() * 4); }
    void label(const std::string& name) { labels[name] = here(); }
    void op(W w) { code.push_back(w); }
    void b(const std::string& to, W lk = 0) {
        fixups.push_back({code.size(), to, lk, false});
        code.push_back(0);
    }
    void bc(W bo, W bi, const std::string& to) {
        fixups.push_back({code.size(), to, bo << 21 | bi << 16, true});
        code.push_back(0);
    }
    W at(const std::string& name) const { return labels.at(name); }
    void resolve() {
        for (const auto& f : fixups) {
            auto offset = static_cast<std::int32_t>(at(f.to) - (kText + static_cast<W>(f.at * 4)));
            code[f.at] = f.conditional ? (16u << 26) | f.lk | (W(offset) & 0xFFFC) : ppct::b(offset, f.lk);
        }
    }
};

bool check_found(const Asm& a, const std::vector<gcr::Discovered>& found,
                 const std::vector<std::pair<std::string, std::string>>& expected, const char* what) {
    bool ok = found.size() == expected.size();
    for (std::size_t n = 0; ok && n < expected.size(); ++n)
        ok = found[n].start == a.at(expected[n].first) && found[n].end == a.at(expected[n].second);
    if (ok) return true;
    std::printf("FAIL %s: expected", what);
    for (const auto& [s, e] : expected) std::printf(" %08X-%08X", a.at(s), a.at(e));
    std::printf("\n             found   ");
    for (const auto& f : found) std::printf(" %08X-%08X(%s)", f.start, f.end, gcr::found_name(f.found));
    std::printf("\n");
    return false;
}

bool check_lz() {
    const std::vector<std::uint8_t> lz11 = {0x11, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x50, 0x02};
    const std::vector<std::uint8_t> lz10 = {0x10, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x30, 0x02};
    const std::vector<std::uint8_t> lz11_long = {0x11, 0x21, 0, 0, 0x40, 'A', 0x00, 0xF0, 0x00};
    const std::vector<std::uint8_t> bad = {0x11, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x50, 0x09};
    std::vector<std::uint8_t> out;
    if (!gcr::lz_decompress(lz11.data(), lz11.size(), out) || std::string(out.begin(), out.end()) != "ABCABCABC") {
        std::printf("FAIL lz11 short reference\n");
        return false;
    }
    if (!gcr::lz_decompress(lz10.data(), lz10.size(), out) || std::string(out.begin(), out.end()) != "ABCABCABC") {
        std::printf("FAIL lz10\n");
        return false;
    }
    if (!gcr::lz_decompress(lz11_long.data(), lz11_long.size(), out) || out != std::vector<std::uint8_t>(0x21, 'A')) {
        std::printf("FAIL lz11 long reference\n");
        return false;
    }
    if (gcr::lz_decompress(bad.data(), bad.size(), out)) {
        std::printf("FAIL lz11 reference before the start\n");
        return false;
    }
    std::vector<std::uint8_t> huge = {0x11, 0, 0, 0, 0x01, 0x00, 0x00, 0x02, 0x00, 'A'}; // 32 MiB + 1
    huge.resize(0x1000);
    const std::vector<std::uint8_t> ratio = {0x11, 0, 0, 0, 0x00, 0x10, 0x00, 0x01, 0x00, 'A'}; // 16 MiB from 10 bytes
    std::vector<std::uint8_t> truncated = lz11_long;
    truncated.pop_back();
    if (gcr::lz_decompress(huge.data(), huge.size(), out) || gcr::lz_decompress(ratio.data(), ratio.size(), out)) {
        std::printf("FAIL lz size beyond the limits accepted\n");
        return false;
    }
    if (gcr::lz_decompress(truncated.data(), truncated.size(), out) || gcr::lz_decompress(lz11.data(), 3, out)) {
        std::printf("FAIL truncated lz accepted\n");
        return false;
    }
    return true;
}

enum Reloc : std::uint8_t {
    R_PPC_ADDR32 = 1,
    R_PPC_ADDR16_HA = 6,
    R_PPC_REL24 = 10,
    R_PPC_REL14 = 11,
    R_DOLPHIN_SECTION = 202,
    R_DOLPHIN_END = 203,
};

bool check_rel() {
    std::vector<std::uint8_t> rel(0xB0, 0);
    put32(rel, 0x00, 2);
    put32(rel, 0x0C, 1);
    put32(rel, 0x1C, 3);
    put32(rel, 0x28, 0x40);
    put32(rel, 0x2C, 16);
    put32(rel, 0x40, 2); // against itself, so ignored
    put32(rel, 0x44, 0x50);
    put32(rel, 0x48, 0); // against the DOL
    put32(rel, 0x4C, 0x60);
    auto reloc = [&](std::size_t at, std::uint8_t type, W addend) {
        rel[at + 2] = type;
        put32(rel, at + 4, addend);
    };
    reloc(0x50, R_PPC_REL24, 0x80009000);
    reloc(0x58, R_DOLPHIN_END, 0);
    reloc(0x60, R_DOLPHIN_SECTION, 0);
    reloc(0x68, R_PPC_REL24, 0x80001000);
    reloc(0x70, R_PPC_ADDR32, 0x80002000);
    reloc(0x78, R_PPC_ADDR16_HA, 0x80003000);
    reloc(0x80, R_PPC_REL14, 0x80004000); // not used between modules, so ignored
    reloc(0x88, R_DOLPHIN_END, 0);
    reloc(0x90, R_PPC_REL24, 0x80005000); // after the end
    std::vector<gcr::ModuleEntry> out;
    const bool read = gcr::rel_module_entries(rel.data(), rel.size(), out);
    const std::vector<std::pair<W, bool>> expected = {{0x80001000, true}, {0x80002000, false}, {0x80003000, false}};
    bool ok = read && out.size() == expected.size();
    for (std::size_t n = 0; ok && n < out.size(); ++n)
        ok = out[n].address == expected[n].first && out[n].call == expected[n].second;
    if (!ok) {
        std::printf("FAIL rel relocations against the DOL:");
        for (const auto& e : out) std::printf(" %08X%s", e.address, e.call ? "(call)" : "");
        std::printf("\n");
        return false;
    }
    put32(rel, 0x1C, 0);
    if (gcr::rel_module_entries(rel.data(), rel.size(), out)) {
        std::printf("FAIL rel version 0 accepted\n");
        return false;
    }
    // 100000 imports sharing one list, the last two starting inside it: each relocation must be read once.
    constexpr std::size_t kImports = 100000, kList = 0x40 + 8 * kImports;
    std::vector<std::uint8_t> shared(kList + 0x20, 0);
    put32(shared, 0x0C, 1);
    put32(shared, 0x1C, 3);
    put32(shared, 0x28, 0x40);
    put32(shared, 0x2C, 8 * kImports);
    for (std::size_t i = 0; i < kImports; ++i) put32(shared, 0x44 + 8 * i, i + 2 < kImports ? kList : kList + 8);
    shared[kList + 2] = R_PPC_REL24;
    put32(shared, kList + 4, 0x80001000);
    shared[kList + 10] = R_PPC_ADDR32;
    put32(shared, kList + 12, 0x80002000);
    shared[kList + 18] = R_DOLPHIN_END;
    out.clear();
    if (!gcr::rel_module_entries(shared.data(), shared.size(), out) || out.size() != 2) {
        std::printf("FAIL rel shared relocation list: %zu entries\n", out.size());
        return false;
    }
    return true;
}

// A replaced function matches with a nop after its last instruction, but not with more code.
bool check_natives() {
    constexpr W rfi = 0x4C000064u, nop = gcr::kNop;
    const W clear = rlwinm(3, 3, 0, 2, 31);
    const std::vector<W> code = {clear, rfi, clear, rfi, nop, clear, rfi, nop, 0, clear, rfi, blr, clear, blr};
    const std::vector<std::uint8_t> dol = dolw::image(kText, code, kData, dolw::Bytes(4));
    gcr::Image image;
    std::string error;
    if (!image.load_dol_bytes(dol, error)) return false;
    const std::vector<gcr::Native> table = {{"Known", 2, gcr::code_hash(image, kText, 2)}};
    const struct {
        W first, last;
        bool matches;
    } cases[] = {{0, 2, true}, {2, 5, true}, {5, 9, true}, {9, 12, false}, {12, 14, false}, {0, 1, false}};
    for (const auto& c : cases)
        if ((gcr::native_for(image, kText + 4 * c.first, kText + 4 * c.last, table) != nullptr) != c.matches) {
            std::printf("FAIL natives: words %u to %u %s\n", c.first, c.last,
                        c.matches ? "not recognised" : "taken for another function");
            return false;
        }
    return true;
}

} // namespace

int main() {
    Asm a;
    const W stwu = d(37, 1, 1, -16), pop = addi(1, 1, 16);
    a.label("E");
    a.op(stwu);
    a.op(mflr(0));
    a.op(stw(0, 1, 20));
    a.b("A", 1);
    a.b("S2", 1);
    a.b("F", 1);
    a.op(0);
    a.op(0); // lis/addi of C, patched below
    a.op(lwz(0, 1, 20));
    a.op(mtlr(0));
    a.op(pop);
    a.b("T");
    a.label("A"); // switch on r3 through a table in data
    a.op(cmplwi(0, 3, 2));
    a.bc(12, 1, "A_default");
    a.op(addis(4, 0, kData >> 16));
    a.op(rlwinm(0, 3, 2, 0, 29));
    a.op(addi(4, 4, kData & 0xFFFF));
    a.op(x(0, 4, 0, 23));
    a.op(mtctr(0));
    a.op(bctr);
    a.label("A_default");
    a.op(li(3, -1));
    a.op(blr);
    for (int n = 0; n < 3; ++n) {
        a.label("A_" + std::to_string(n));
        a.op(li(3, 10 + n));
        a.op(blr);
    }
    a.label("S"); // reached only at S2, which code runs into
    a.op(stw(3, 4, 0));
    a.label("S2");
    a.op(li(3, 1));
    a.op(blr);
    a.label("T");
    a.op(li(3, 0));
    a.op(blr);
    a.label("C");
    a.op(blr);
    a.label("F"); // a data word points at F_dead, which a branch from inside the frame jumps over
    a.op(stwu);
    a.op(cmpwi(0, 3, 0));
    a.bc(12, 2, "F_live");
    a.b("F_out");
    a.label("F_dead");
    a.op(li(3, 5));
    a.label("F_live");
    a.op(li(3, 6));
    a.label("F_out");
    a.op(pop);
    a.op(blr);
    a.label("G"); // referenced by nothing; MWCC's dead branch and blr after the loop
    a.op(stwu);
    a.label("G_loop");
    a.op(addi(3, 3, 1));
    a.op(cmpwi(0, 3, 10));
    a.bc(12, 0, "G_loop");
    a.op(pop);
    a.op(blr);
    a.b("G_loop");
    a.op(blr);
    a.label("H"); // _savegpr_29: entered at every store
    a.op(stw(29, 11, -12));
    a.op(stw(30, 11, -8));
    a.op(stw(31, 11, -4));
    a.op(blr);
    a.label("L"); // the same shape off r4 is a context load, not a helper
    a.op(d(50, 30, 4, -16));
    a.op(d(50, 31, 4, -8));
    a.op(blr);
    a.label("M"); // ends by jumping into N's tail, past N, which only a module calls
    a.op(cmpwi(0, 3, 0));
    a.bc(12, 2, "M_out");
    a.b("N_tail");
    a.label("M_out");
    a.op(blr);
    a.label("N");
    a.op(cmpwi(0, 3, 0));
    a.bc(12, 2, "N_tail");
    a.op(li(4, 0));
    a.op(blr);
    a.label("N_tail");
    a.op(stw(4, 3, 0));
    a.op(blr);
    a.label("P"); // referenced only by data, and stops at an invalid word
    a.op(stwu);
    a.op(cmpwi(0, 3, 0));
    a.bc(12, 2, "P_out");
    a.op(0);
    a.label("P_out");
    a.op(pop);
    a.op(blr);
    a.label("Q"); // data
    a.op(lwz(0, 3, 0));
    a.op(0);
    a.label("end");
    a.resolve();
    const W c = a.at("C");
    a.code[6] = addis(3, 0, c >> 16);
    a.code[7] = addi(3, 3, c & 0xFFFF);

    dolw::Bytes data(7 * 4);
    std::size_t at = 0;
    for (const char* label : {"A_0", "A_1", "A_2", "S", "F_dead", "P", "Q"}) put32(data, at++ * 4, a.at(label));
    const dolw::Bytes dol = dolw::image(kText, a.code, kData, data);

    gcr::Image image;
    std::string error;
    if (!image.load_dol_bytes(dol, error)) {
        std::printf("FAIL load: %s\n", error.c_str());
        return 1;
    }
    const auto found = gcr::discover_functions(image);
    if (!check_found(a, found,
                     {{"E", "A"},
                      {"A", "S"},
                      {"S", "T"},
                      {"T", "C"},
                      {"C", "F"},
                      {"F", "G"},
                      {"G", "H"},
                      {"H", "L"},
                      {"L", "M"},
                      {"M", "P"},
                      {"P", "Q"}},
                     "discover"))
        return 1;
    const auto with_modules = gcr::discover_functions(image, nullptr, {{a.at("N"), true}});
    if (!check_found(a, with_modules,
                     {{"E", "A"},
                      {"A", "S"},
                      {"S", "T"},
                      {"T", "C"},
                      {"C", "F"},
                      {"F", "G"},
                      {"G", "H"},
                      {"H", "L"},
                      {"L", "M"},
                      {"M", "N"},
                      {"N", "N_tail"},
                      {"N_tail", "P"},
                      {"P", "Q"}},
                     "discover with a module call"))
        return 1;
    if (!check_lz() || !check_rel() || !check_natives()) return 1;
    const auto entries = gcr::register_save_entries(image);
    const W h = a.at("H");
    bool ok = entries.size() == 3;
    for (std::size_t n = 0; ok && n < entries.size(); ++n)
        ok = entries[n].address == h + 4 * static_cast<W>(n) && entries[n].end == a.at("L");
    if (!ok) {
        std::printf("FAIL register save entries: expected %08X-%08X at each store, found", h, a.at("L"));
        for (const auto& e : entries) std::printf(" %08X-%08X", e.address, e.end);
        std::printf("\n");
        return 1;
    }
    std::printf("discover: %zu functions, %zu register save entries\n", found.size(), entries.size());
    return 0;
}
