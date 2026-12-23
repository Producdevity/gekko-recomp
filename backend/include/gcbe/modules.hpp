// Reads linked REL modules from guest memory and translates them. Layout: the SDK's OSModule.h.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gcbe {

// Guest address to host pointer, or null outside guest memory.
using GuestBytes = std::function<const std::uint8_t*(std::uint32_t address, std::uint32_t size)>;

struct ModuleSection {
    std::uint32_t address = 0, size = 0;
    bool exec = false, bss = false;
};

// An instruction that OSLink patches when another module links, and restores when it unlinks.
struct RelocSite {
    std::uint32_t address = 0;
    bool branch = false;   // R_PPC_REL24 or R_PPC_ADDR24; otherwise its low half (ADDR16 forms)
};

struct Module {
    std::uint32_t info = 0;   // guest address of its OSModuleInfo
    std::uint32_t id = 0, version = 0;
    std::vector<ModuleSection> sections;   // nonempty sections, in section order
    std::uint32_t prolog = 0, epilog = 0, unresolved = 0;
    // By address, in executable sections, for relocations against modules other than the DOL and
    // itself. Relocation types that are not sites change the code key.
    std::vector<RelocSite> sites;
};

// __OSModuleInfoList: head, then tail.
constexpr std::uint32_t kModuleList = 0x800030C8u;

// Modules in list order. Stops at a link outside memory or after 4096 entries.
std::vector<std::uint32_t> module_list(const GuestBytes&);

// The module must be linked: OSLink turns section offsets into addresses and assigns the bss buffer.
bool read_linked_module(const GuestBytes&, std::uint32_t info, Module&, std::string& error);

// The word translated in place of the site's, so that relinking does not change the code: a branch
// to address 0, or a zero immediate.
std::uint32_t site_word(const RelocSite&, std::uint32_t word);

// Keeps module.sites sorted by address, without repeats.
void merge_sites(Module& module, const std::vector<RelocSite>& extra);

// The module as a DOL image at its linked addresses. The prolog is the entry; sites hold site_word.
bool module_dol(const GuestBytes&, const Module&, std::vector<std::uint8_t>& dol, std::string& error);

// Hash of the id, section layout, sites and executable bytes, with each site as site_word. Changes
// only when a link or unlink patches code outside the sites.
std::uint64_t module_code_key(const GuestBytes&, const Module&);

// From here on, translates modules into dir as the game links them and makes their functions
// callable. Code of unlinked modules stays mapped: a guest stack may still return into it.
void enable_module_translation(const std::string& dir);

} // namespace gcbe
