#include "bytes.hpp"
#include "gcbe/modules.hpp"

#include <algorithm>

namespace gcbe {

using gcr::be32;

namespace {

void put32(std::uint8_t* p, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) *p++ = std::uint8_t(v >> shift);
}

void put16(std::uint8_t* p, std::uint32_t v) {
    p[0] = std::uint8_t(v >> 8);
    p[1] = std::uint8_t(v);
}

} // namespace

const std::uint8_t* ModuleLinker::bytes(std::uint32_t address, std::uint32_t size) const {
    const auto within = [&](std::uint32_t base, const std::vector<std::uint8_t>& data) {
        return address >= base && address - base <= data.size() && size <= data.size() - (address - base);
    };
    for (const auto& m : modules_) {
        if (within(m.address, m.rel)) return m.rel.data() + (address - m.address);
        if (within(m.bss, m.zeros)) return m.zeros.data() + (address - m.bss);
    }
    return nullptr;
}

std::uint32_t ModuleLinker::section(const Placed& m, unsigned index) const {
    const std::uint32_t table = be32(&m.rel[0x10]) - m.address;
    return index < be32(&m.rel[0x0C]) ? be32(&m.rel[table + 8 * index]) & ~1u : 0;
}

bool ModuleLinker::link(std::vector<std::uint8_t> rel, std::uint32_t address, std::uint32_t bss, std::string& error) {
    const auto bad = [&](const char* what) {
        error = what;
        return false;
    };
    if (rel.size() < 0x40) return bad("not a REL");
    const std::uint32_t size = std::uint32_t(rel.size()), count = be32(&rel[0x0C]), table = be32(&rel[0x10]);
    const std::uint32_t imports = be32(&rel[0x28]), import_size = be32(&rel[0x2C]);
    if (!count || count > 256 || table > size || count * 8 > size - table || imports > size || import_size % 8 ||
        import_size > size - imports)
        return bad("not a REL");
    Placed m{std::move(rel), {}, address, bss};
    put32(&m.rel[0x10], table + address);
    put32(&m.rel[0x28], imports + address);
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint8_t* s = &m.rel[table + 8 * i];
        if (be32(s)) {
            put32(s, be32(s) + address);
        } else if (be32(s + 4)) {
            m.rel[0x33] = std::uint8_t(i);
            m.zeros.assign(be32(s + 4), 0);
            put32(s, bss);
        }
    }
    for (std::uint32_t i = 0; i < import_size; i += 8) {
        std::uint8_t* list = &m.rel[imports + i + 4];
        put32(list, be32(list) + address);
    }
    for (unsigned n = 0; n < 3; ++n) // prolog, epilog, unresolved
        if (const unsigned index = m.rel[0x30 + n])
            put32(&m.rel[0x34 + 4 * n], be32(&m.rel[0x34 + 4 * n]) + section(m, index));
    if (!relocate(nullptr, m) || !relocate(&m, m)) return bad("bad relocation");
    for (auto& other : modules_)
        if (!relocate(&other, m) || !relocate(&m, other)) return bad("bad relocation");
    // OSLinkFixed frees the relocations it has applied: the bss and the next module may start inside the file.
    if (bss > address && bss - address < m.rel.size()) m.rel.resize(bss - address);
    modules_.push_back(std::move(m));
    return true;
}

// Applies to's relocations against from, or against the main program.
bool ModuleLinker::relocate(const Placed* from, Placed& to) {
    const std::uint32_t id = from ? be32(from->rel.data()) : 0;
    const std::uint32_t imports = be32(&to.rel[0x28]) - to.address, import_size = be32(&to.rel[0x2C]);
    if (imports > to.rel.size() || import_size > to.rel.size() - imports) return false;
    for (std::uint32_t i = 0; i < import_size; i += 8) {
        if (be32(&to.rel[imports + i]) != id) continue;
        std::uint32_t at = 0;
        for (std::size_t r = be32(&to.rel[imports + i + 4]) - to.address;; r += 8) {
            if (r + 8 > to.rel.size()) return false;
            const unsigned type = to.rel[r + 2], index = to.rel[r + 3];
            if (type == kRelocEnd) break;
            if (type == kRelocSection) {
                at = section(to, index);
                continue;
            }
            at += std::uint32_t(to.rel[r]) << 8 | to.rel[r + 1];
            if (type == 0 || type == kRelocNop) continue;
            if (at < to.address || at - to.address + 4 > to.rel.size()) return false;
            std::uint8_t* p = &to.rel[at - to.address];
            const std::uint32_t x = (from ? section(*from, index) : 0) + be32(&to.rel[r + 4]);
            const auto patch = [&](std::uint32_t mask, std::uint32_t v) { put32(p, (be32(p) & ~mask) | (v & mask)); };
            switch (type) {
            case 1: put32(p, x); break;           // ADDR32
            case 2: patch(0x03FFFFFCu, x); break; // ADDR24
            case 3:
            case 4: put16(p, x); break;                   // ADDR16, ADDR16_LO
            case 5: put16(p, x >> 16); break;             // ADDR16_HI
            case 6: put16(p, (x + 0x8000u) >> 16); break; // ADDR16_HA
            case 7:
            case 8:
            case 9: patch(0xFFFCu, x); break;           // ADDR14
            case 10: patch(0x03FFFFFCu, x - at); break; // REL24
            case 11:
            case 12:
            case 13: patch(0xFFFCu, x - at); break; // REL14
            default: return false;
            }
        }
    }
    return true;
}

} // namespace gcbe
