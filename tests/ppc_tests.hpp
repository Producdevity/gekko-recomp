// Small Gekko routines. The expected results are worked out from the PowerPC 750CL user's manual, not from the
// recompiler's output.
#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace ppct {

using W = std::uint32_t;

inline W d(W op, W rt, W ra, std::int32_t imm) { return (op << 26) | (rt << 21) | (ra << 16) | (W(imm) & 0xFFFF); }
inline W x(W rs, W ra, W rb, W xo, W rc = 0) {
    return (31u << 26) | (rs << 21) | (ra << 16) | (rb << 11) | (xo << 1) | rc;
}
inline W xo(W rt, W ra, W rb, W xo, W oe = 0, W rc = 0) {
    return (31u << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (oe << 10) | (xo << 1) | rc;
}
inline W rlwinm(W ra, W rs, W sh, W mb, W me, W rc = 0) {
    return (21u << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (mb << 6) | (me << 1) | rc;
}
inline W rlwimi(W ra, W rs, W sh, W mb, W me) {
    return (20u << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (mb << 6) | (me << 1);
}
inline W li(W rt, std::int32_t v) { return d(14, rt, 0, v); }
inline W addi(W rt, W ra, std::int32_t v) { return d(14, rt, ra, v); }
inline W addis(W rt, W ra, std::int32_t v) { return d(15, rt, ra, v); }
inline W addic(W rt, W ra, std::int32_t v) { return d(12, rt, ra, v); }
inline W subfic(W rt, W ra, std::int32_t v) { return d(8, rt, ra, v); }
inline W ori(W ra, W rs, W v) { return d(24, rs, ra, std::int32_t(v)); }
inline W cmpwi(W crf, W ra, std::int32_t v) { return d(11, crf << 2, ra, v); }
inline W cmplwi(W crf, W ra, W v) { return d(10, crf << 2, ra, std::int32_t(v)); }
inline W cmpw(W crf, W ra, W rb) { return x(crf << 2, ra, rb, 0); }
inline W cmplw(W crf, W ra, W rb) { return x(crf << 2, ra, rb, 32); }
inline W lwz(W rt, W ra, std::int32_t o) { return d(32, rt, ra, o); }
inline W stw(W rs, W ra, std::int32_t o) { return d(36, rs, ra, o); }
inline W lha(W rt, W ra, std::int32_t o) { return d(42, rt, ra, o); }
inline W lmw(W rt, W ra, std::int32_t o) { return d(46, rt, ra, o); }
inline W stmw(W rs, W ra, std::int32_t o) { return d(47, rs, ra, o); }
inline W lfs(W ft, W ra, std::int32_t o) { return d(48, ft, ra, o); }
inline W lfd(W ft, W ra, std::int32_t o) { return d(50, ft, ra, o); }
inline W stfs(W fs, W ra, std::int32_t o) { return d(52, fs, ra, o); }
inline W stfd(W fs, W ra, std::int32_t o) { return d(54, fs, ra, o); }
inline W mtspr(W spr, W rs) { return x(rs, spr & 31, spr >> 5, 467); }
inline W mfspr(W rt, W spr) { return x(rt, spr & 31, spr >> 5, 339); }
inline W mtctr(W rs) { return mtspr(9, rs); }
inline W mflr(W rt) { return mfspr(rt, 8); }
inline W mtlr(W rs) { return mtspr(8, rs); }
inline W bc(W bo, W bi, std::int32_t offset, W lk = 0) {
    return (16u << 26) | (bo << 21) | (bi << 16) | (W(offset) & 0xFFFC) | lk;
}
inline W b(std::int32_t offset, W lk = 0) { return (18u << 26) | (W(offset) & 0x03FFFFFC) | lk; }
inline W bdnz(std::int32_t offset) { return bc(16, 0, offset); }
constexpr W blr = 0x4E800020u, bctr = 0x4E800420u, bctrl = 0x4E800421u;
inline W fa(W op, W frd, W fra, W frb, W frc, W xo, W rc = 0) {
    return (op << 26) | (frd << 21) | (fra << 16) | (frb << 11) | (frc << 6) | (xo << 1) | rc;
}
inline W fx(W frd, W fra, W frb, W xo) { return (63u << 26) | (frd << 21) | (fra << 16) | (frb << 11) | (xo << 1); }
inline W ps(W frd, W fra, W frb, W frc, W xo5) {
    return (4u << 26) | (frd << 21) | (fra << 16) | (frb << 11) | (frc << 6) | (xo5 << 1);
}
inline W psx(W frd, W fra, W frb, W xo10) { return (4u << 26) | (frd << 21) | (fra << 16) | (frb << 11) | (xo10 << 1); }
inline W psq_l(W frd, W ra, W w, W i, std::int32_t o) {
    return (56u << 26) | (frd << 21) | (ra << 16) | (w << 15) | (i << 12) | (W(o) & 0xFFF);
}
inline W psq_st(W frs, W ra, W w, W i, std::int32_t o) {
    return (60u << 26) | (frs << 21) | (ra << 16) | (w << 15) | (i << 12) | (W(o) & 0xFFF);
}

// A CR field's value is LT GT EQ SO as 4 bits. The tests are translated in exact mode, where returns write back every
// register. Those named preserved_registers also run without it.
struct Check {
    enum Kind { gpr, cr, ca, fpr, ps1, mem32 } kind;
    unsigned index;
    std::uint64_t value;
};
struct Test {
    std::string name;
    std::vector<W> code;
    std::vector<std::pair<unsigned, W>> gpr_in;
    std::vector<std::pair<unsigned, double>> fpr_in;
    std::vector<std::pair<unsigned, W>> gqr_in;
    std::vector<Check> checks;
};

constexpr W kData = 0x80100000u;
constexpr W kDevice = 0xCC002000u;
constexpr W kVirtual = 0x7E010000u;

// 1.5f at +0x40, quantized bytes at +0x50, jump table at +0x80.
inline std::vector<std::uint8_t> data_image(W case0, W case1) {
    std::vector<std::uint8_t> d(0x100, 0);
    auto put = [&](unsigned at, W v) {
        d[at] = v >> 24;
        d[at + 1] = v >> 16;
        d[at + 2] = v >> 8;
        d[at + 3] = v;
    };
    put(0x40, 0x3FC00000);
    put(0x44, 0x3F800001);
    put(0x48, 0xA4000000);
    put(0x4C, 0x80000000);
    d[0x50] = 0x20;
    d[0x51] = 0xF0;
    put(0x80, case0);
    put(0x84, case1);
    return d;
}

inline std::uint64_t bits(double v) {
    std::uint64_t u;
    __builtin_memcpy(&u, &v, 8);
    return u;
}

inline std::vector<Test> tests() {
    std::vector<Test> t;
    // (r3:r4) + (r5:r6).
    t.push_back({"add64",
                 {xo(8, 4, 6, 10), xo(7, 3, 5, 138), blr},
                 {{3, 0x00000001}, {4, 0xFFFFFFFF}, {5, 0x00000002}, {6, 0x00000001}},
                 {},
                 {},
                 {{Check::gpr, 7, 0x00000004}, {Check::gpr, 8, 0x00000000}, {Check::ca, 0, 0}}});
    // (r3:r4) - (r5:r6) = (1:0) - (0:1).
    t.push_back({"sub64",
                 {xo(8, 6, 4, 8), xo(7, 5, 3, 136), blr},
                 {{3, 1}, {4, 0}, {5, 0}, {6, 1}},
                 {},
                 {},
                 {{Check::gpr, 7, 0}, {Check::gpr, 8, 0xFFFFFFFF}, {Check::ca, 0, 1}}});
    t.push_back({"addic_subfic",
                 {addic(4, 3, 1), subfic(5, 3, 0), blr},
                 {{3, 0xFFFFFFFF}},
                 {},
                 {},
                 {{Check::gpr, 4, 0}, {Check::gpr, 5, 1}, {Check::ca, 0, 0}}});
    // -5 / 2 = -2.
    t.push_back({"srawi_addze",
                 {x(3, 4, 1, 824), xo(5, 4, 0, 202), blr},
                 {{3, 0xFFFFFFFB}},
                 {},
                 {},
                 {{Check::gpr, 4, 0xFFFFFFFD}, {Check::gpr, 5, 0xFFFFFFFE}, {Check::ca, 0, 0}}});
    // sraw by 40 sign-fills; srw by 32 clears; slw by 31.
    t.push_back({"shifts",
                 {x(3, 4, 5, 792), x(3, 6, 7, 536), x(8, 9, 11, 24), blr},
                 {{3, 0x80000001}, {5, 40}, {7, 32}, {8, 3}, {11, 31}},
                 {},
                 {},
                 {{Check::gpr, 4, 0xFFFFFFFF}, {Check::ca, 0, 1}, {Check::gpr, 6, 0}, {Check::gpr, 9, 0x80000000}}});
    t.push_back({"rotate",
                 {rlwinm(4, 3, 8, 24, 31), rlwinm(5, 3, 0, 28, 3), rlwimi(6, 3, 16, 0, 15), blr},
                 {{3, 0x12345678}, {6, 0xAAAABBBB}},
                 {},
                 {},
                 {{Check::gpr, 4, 0x12}, {Check::gpr, 5, 0x10000008}, {Check::gpr, 6, 0x5678BBBB}}});
    // cntlzw, extsb, extsh.
    t.push_back({"count_extend",
                 {x(3, 4, 0, 26), x(5, 6, 0, 26), x(7, 8, 0, 954), x(7, 9, 0, 922), blr},
                 {{3, 0x00010000}, {5, 0}, {7, 0x000000F0}},
                 {},
                 {},
                 {{Check::gpr, 4, 15}, {Check::gpr, 6, 32}, {Check::gpr, 8, 0xFFFFFFF0}, {Check::gpr, 9, 0x000000F0}}});
    // mulhwu, mulhw, divw, divwu, mullw.
    t.push_back({"mul_div",
                 {xo(5, 3, 4, 11), xo(6, 3, 4, 75), xo(7, 8, 9, 491), xo(10, 11, 9, 459), xo(12, 3, 4, 235), blr},
                 {{3, 0x80000000}, {4, 2}, {8, 0xFFFFFFF9}, {9, 2}, {11, 7}},
                 {},
                 {},
                 {{Check::gpr, 5, 1},
                  {Check::gpr, 6, 0xFFFFFFFF},
                  {Check::gpr, 7, 0xFFFFFFFD},
                  {Check::gpr, 10, 3},
                  {Check::gpr, 12, 0}}});
    t.push_back({"compare",
                 {cmpwi(1, 3, 0), cmplwi(5, 3, 0), cmpw(6, 3, 3), xo(5, 3, 4, 266, 0, 1), blr},
                 {{3, 0xFFFFFFFF}, {4, 0}},
                 {},
                 {},
                 {{Check::cr, 1, 0x8}, {Check::cr, 5, 0x4}, {Check::cr, 6, 0x2}, {Check::cr, 0, 0x8}}});
    t.push_back(
        {"ctr_loop", {li(3, 0), li(4, 10), mtctr(4), addi(3, 3, 3), bdnz(-4), blr}, {}, {}, {}, {{Check::gpr, 3, 30}}});
    // r4 = r3 > 5 ? 1 : 2.
    t.push_back({"branch",
                 {cmpwi(0, 3, 5), bc(12, 1, 12), li(4, 2), blr, li(4, 1), blr},
                 {{3, 9}},
                 {},
                 {},
                 {{Check::gpr, 4, 1}}});
    t.push_back({"memory",
                 {stmw(29, 10, 0), li(29, 0), li(30, 0), lmw(29, 10, 0), li(5, -2), d(44, 5, 10, 16), lha(6, 10, 16),
                  x(7, 10, 0, 662), lwz(8, 10, 0), blr},
                 {{10, kData}, {29, 0x11112222}, {30, 0x33334444}, {31, 0x55556666}, {7, 0x11223344}},
                 {},
                 {},
                 {{Check::gpr, 29, 0x11112222},
                  {Check::gpr, 30, 0x33334444},
                  {Check::gpr, 6, 0xFFFFFFFE},
                  {Check::mem32, 0, 0x44332211},
                  {Check::gpr, 8, 0x44332211}}});
    t.push_back({"cr_logic",
                 {(31u << 26) | (3u << 21) | (0xFFu << 12) | (144u << 1),           // mtcrf 0xFF,r3
                  (19u << 26) | (5u << 21) | (0u << 16) | (1u << 11) | (449u << 1), // cror 5,0,1
                  (19u << 26) | (6u << 21) | (6u << 16) | (6u << 11) | (193u << 1), // crclr 6
                  x(4, 0, 0, 19), blr},
                 {{3, 0x80000000 | 0x00000002}},
                 {},
                 {},
                 {{Check::gpr, 4, 0x84000002}}});
    t.push_back({"call",
                 {mflr(0), stw(0, 1, 4), d(37, 1, 1, -16), mtctr(3), bctrl, lwz(0, 1, 20), addi(1, 1, 16), mtlr(0),
                  addi(4, 4, 1), blr},
                 {{4, 41}},
                 {},
                 {},
                 {{Check::gpr, 4, 43}}});
    t.push_back({"callee", {addi(4, 4, 1), blr}, {}, {}, {}, {}});
    t.push_back({"float",
                 {fa(59, 3, 1, 2, 0, 21), fa(63, 4, 1, 2, 0, 21), fa(63, 5, 1, 1, 2, 29), fx(6, 0, 7, 15),
                  fx(8, 0, 9, 15), fa(63, 10, 7, 2, 1, 23), blr},
                 {},
                 {{1, 1.0}, {2, 9.313225746154785e-10}, {7, -2.7}, {9, 3e9}},
                 {},
                 {{Check::fpr, 3, bits(1.0)},
                  {Check::fpr, 4, bits(1.0 + 9.313225746154785e-10)},
                  {Check::fpr, 5, bits(1.0 + 9.313225746154785e-10)},
                  {Check::fpr, 6, 0xFFF80000FFFFFFFEull},
                  {Check::fpr, 8, 0xFFF800007FFFFFFFull},
                  {Check::fpr, 10, bits(9.313225746154785e-10)}}});
    t.push_back(
        {"fcmpu_nan", {fx(1u << 2, 1, 2, 0), blr}, {}, {{1, __builtin_nan("")}, {2, 1.0}}, {}, {{Check::cr, 1, 0x1}}});
    // A single load fills both halves.
    t.push_back({"paired",
                 {lfs(1, 10, 0), ps(2, 1, 1, 0, 21), psx(3, 2, 1, 592), ps(4, 3, 1, 1, 14), blr},
                 {{10, kData + 0x40}},
                 {},
                 {},
                 {{Check::fpr, 1, bits(1.5)},
                  {Check::ps1, 1, bits(1.5)},
                  {Check::fpr, 2, bits(3.0)},
                  {Check::ps1, 2, bits(3.0)},
                  {Check::fpr, 3, bits(3.0)},
                  {Check::ps1, 3, bits(1.5)},
                  {Check::fpr, 4, bits(3.0 * 1.5 + 1.5)},
                  {Check::ps1, 4, bits(1.5 * 1.5 + 1.5)}}});
    // Load as u8 with scale 4 (value / 16), store as s16 with scale 2 (value * 4, saturating).
    t.push_back({"quantized",
                 {psq_l(1, 10, 0, 2, 0x10), psq_st(1, 10, 0, 3, 0x20), lwz(5, 10, 0x20), blr},
                 {{10, kData + 0x40}},
                 {},
                 {{2, 0x04040000}, {3, 0x00000207}},
                 {{Check::fpr, 1, bits(2.0)}, {Check::ps1, 1, bits(15.0)}, {Check::gpr, 5, 0x0008003C}}});
    // CodeWarrior's int-to-float conversion. A store into the slot, or a change to a stored register after its store,
    // must be seen; the fmr keeps the last lfd from moving above the change.
    t.push_back({"int_to_float",
                 {addis(0, 0, 0x4330),  stw(0, 1, 8),  d(27, 3, 4, 0x8000), stw(4, 1, 12), lfd(1, 1, 8),
                  addis(5, 0, -0x8000), stw(0, 1, 16), stw(5, 1, 20),       lfd(2, 1, 16), fa(63, 3, 1, 2, 0, 20),
                  stw(0, 1, 24),        stw(4, 1, 28), d(38, 6, 1, 31),     lfd(4, 1, 24), stw(0, 1, 32),
                  stw(4, 1, 36),        addi(4, 4, 1), fx(5, 0, 1, 72),     lfd(5, 1, 32), blr},
                 {{3, 0xFFFFFFFB}, {6, 0x66}},
                 {},
                 {},
                 {{Check::fpr, 1, 0x433000007FFFFFFBull},
                  {Check::fpr, 2, 0x4330000080000000ull},
                  {Check::fpr, 3, bits(-5.0)},
                  {Check::fpr, 4, 0x433000007FFFFF66ull},
                  {Check::fpr, 5, 0x433000007FFFFFFBull},
                  {Check::gpr, 4, 0x7FFFFFFC}}});
    t.push_back(
        {"hardware",
         {li(0, 2),
          mtctr(0),
          li(4, 0),
          li(6, 48),
          cmpw(1, 6, 3),
          stw(3, 10, 0),
          d(44, 3, 10, 4),
          stfs(1, 10, 8),
          stfd(1, 10, 16),
          psq_st(1, 10, 0, 0, 24),
          x(3, 10, 6, 151),
          x(3, 10, 6, 662),
          addi(12, 10, 64),
          d(37, 3, 12, -4),
          d(33, 7, 12, -60),
          xo(4, 4, 7, 266),
          lwz(5, 10, 60),
          xo(4, 4, 5, 266),
          d(40, 5, 10, 4),
          xo(4, 4, 5, 266),
          lha(5, 10, 4),
          xo(4, 4, 5, 266),
          d(34, 5, 10, 1),
          xo(4, 4, 5, 266),
          x(5, 10, 6, 23),
          xo(4, 4, 5, 266),
          x(5, 10, 6, 534),
          xo(4, 4, 5, 266),
          lwz(5, 10, 8),
          xo(4, 4, 5, 266),
          lwz(5, 10, 20),
          xo(4, 4, 5, 266),
          lwz(5, 10, 28),
          xo(4, 4, 5, 266),
          lfs(2, 10, 8),
          lfd(3, 10, 16),
          psq_l(4, 10, 0, 0, 24),
          x(11, 10, 11, 444),
          bdnz(-34 * 4),
          blr},
         {{3, 0x12348765}, {10, kDevice}, {11, kData}},
         {{1, 1.5}},
         {},
         {{Check::gpr, 4, 2u * (0x12348765u * 3u + 0x8765u + 0xFFFF8765u + 0x34u + 0x65873412u + 2u * 0x3FC00000u)},
          {Check::gpr, 10, kData},
          {Check::gpr, 12, kData},
          {Check::cr, 1, 0x8},
          {Check::fpr, 2, bits(1.5)},
          {Check::ps1, 2, bits(1.5)},
          {Check::fpr, 3, bits(1.5)},
          {Check::fpr, 4, bits(1.5)},
          {Check::ps1, 4, bits(1.5)}}});
    t.push_back({"virtual_memory",
                 {d(15, 11, 0, 0x7E01), stw(3, 11, 0), lwz(4, 10, 0), stfd(1, 10, 8), lwz(5, 11, 8), d(38, 3, 11, 0x10),
                  d(44, 3, 11, 0x12), lwz(6, 10, 0x10), d(34, 8, 11, 0x13), d(40, 9, 11, 0x12), stw(3, 10, 0x24),
                  x(0, 0, 12, 1014), lwz(7, 10, 0x24), blr},
                 {{3, 0x12348765}, {7, 1}, {10, kVirtual}, {12, kVirtual + 0x20}},
                 {{1, 1.5}},
                 {},
                 {{Check::gpr, 4, 0x12348765},
                  {Check::gpr, 5, 0x3FF80000},
                  {Check::gpr, 6, 0x65008765},
                  {Check::gpr, 7, 0},
                  {Check::gpr, 8, 0x65},
                  {Check::gpr, 9, 0x8765}}});
    t.push_back(
        {"virtual_memory_after_hardware",
         {li(9, 2), mtctr(9), stw(3, 10, 8), lwz(4, 10, 8), xo(5, 5, 4, 266), x(11, 10, 11, 444), bdnz(-16), blr},
         {{3, 0x12348765}, {5, 0}, {10, kDevice}, {11, kVirtual + 0x100}},
         {},
         {},
         {{Check::gpr, 5, 0x24690ECA}, {Check::gpr, 10, kVirtual + 0x100}}});
    t.push_back({"preserved_registers",
                 {d(37, 1, 1, -32), mflr(0), stw(0, 1, 36), stw(20, 1, 24), stw(21, 1, 28), li(20, 7), b(9 * 4, 1),
                  addi(3, 21, 0), lwz(20, 1, 24), lwz(21, 1, 28), lwz(0, 1, 36), mtlr(0), addi(1, 1, 32), blr, 0},
                 {{3, 0}},
                 {},
                 {},
                 {{Check::gpr, 3, 8}}});
    t.push_back({"preserved_registers_callee", {addi(21, 20, 1), blr}, {}, {}, {}, {}});
    t.push_back(
        {"preserved_registers_restored",
         {d(37, 1, 1, -64), mflr(0), stw(0, 1, 68), addi(11, 1, 64), b(11 * 4, 1), li(20, 7), li(31, 9), b(-9 * 4, 1),
          addi(3, 21, 0), addi(11, 1, 64), b(18 * 4, 1), lwz(0, 1, 68), mtlr(0), addi(1, 1, 64), blr},
         {{3, 0}, {20, 0x1234}, {31, 0x5678}},
         {},
         {},
         {{Check::gpr, 3, 8}, {Check::gpr, 20, 0x1234}, {Check::gpr, 31, 0x5678}}});
    std::vector<W> save, restore;
    for (W n = 20; n < 32; ++n) {
        save.push_back(stw(n, 11, -4 * static_cast<std::int32_t>(32 - n)));
        restore.push_back(lwz(n, 11, -4 * static_cast<std::int32_t>(32 - n)));
    }
    save.push_back(blr);
    restore.push_back(blr);
    t.push_back({"preserved_registers_save", save, {}, {}, {}, {}});
    t.push_back({"preserved_registers_restore", restore, {}, {}, {}, {}});
    t.push_back({"hardware_order",
                 {xo(4, 3, 5, 491), stw(4, 10, 0x60), stw(3, 10, 0x68), stw(5, 10, 0x64), stw(3, 10, 0x6C),
                  d(40, 6, 10, 0x70), blr},
                 {{3, 100}, {5, 7}, {10, kDevice}},
                 {},
                 {},
                 {{Check::gpr, 4, 14}, {Check::gpr, 6, 0x0213}}});
    t.push_back({"outside", {lwz(4, 3, 0x40), lwz(5, 3, -0x40), blr}, {}, {}, {}, {}});
    t.push_back({"switch",
                 {rlwinm(0, 3, 2, 0, 29), x(4, 10, 0, 23), mtctr(4), bctr, li(5, 100), blr, li(5, 200), blr},
                 {{3, 1}, {10, kData + 0x80}},
                 {},
                 {},
                 {{Check::gpr, 5, 200}}});
    t.push_back({"single_regs",
                 {lfs(1, 10, 0x40), lfs(2, 10, 0x44), lfs(3, 10, 0x48), fa(59, 4, 1, 3, 2, 29), fa(59, 5, 1, 1, 0, 21),
                  fa(59, 6, 5, 1, 0, 18), fa(59, 7, 0, 6, 0, 24), lfs(8, 10, 0x4C), fa(63, 9, 8, 6, 5, 23),
                  fx(10, 0, 9, 40), fx(11, 0, 10, 15), fx(2u << 2, 10, 5, 0), stfs(10, 10, 0x90), blr},
                 {{10, kData}},
                 {},
                 {},
                 {{Check::fpr, 4, 0x3FF8000020000000ull},
                  {Check::ps1, 4, 0x3FF8000020000000ull},
                  {Check::fpr, 6, bits(2.0)},
                  {Check::fpr, 7, bits(0.5)},
                  {Check::fpr, 9, bits(3.0)},
                  {Check::fpr, 10, bits(-3.0)},
                  {Check::fpr, 11, 0xFFF80000FFFFFFFDull},
                  {Check::cr, 2, 0x8},
                  {Check::mem32, 0x90, 0xC0400000u}}});
    // Just below the midpoint of two singles, which a double sum rounds onto it. f5 * f6 + f7 is denormal.
    constexpr double kUlp = 0x1p-23, kTiny = 0x1p-55, kDenormal = 0x1p-127 + 0x1p-149;
    constexpr std::uint64_t kOnce = 0x3FF8000020000000ull, kNegative = 0x8000000000000000ull;
    t.push_back(
        {"rounded_once",
         {fa(59, 8, 1, 3, 2, 29), fa(59, 9, 1, 4, 2, 28), fa(59, 10, 1, 3, 2, 31), fa(59, 11, 1, 4, 2, 30),
          fa(59, 12, 5, 7, 6, 29), fa(59, 13, 1, 0, 1, 29), ps(14, 1, 3, 2, 29), ps(15, 1, 4, 2, 28),
          ps(16, 1, 3, 2, 31), ps(17, 1, 4, 2, 30), ps(18, 1, 3, 2, 14), ps(2, 1, 3, 2, 15), ps(5, 5, 7, 6, 29), blr},
         {},
         {{0, 0.0},
          {1, 1.5},
          {2, 1.0 + kUlp},
          {3, -kTiny},
          {4, kTiny},
          {5, 0x1p-75 * (1.0 + kUlp)},
          {6, 0x1p-75 * (1.0 - kUlp)},
          {7, kDenormal}},
         {},
         {{Check::fpr, 8, kOnce},
          {Check::ps1, 8, kOnce},
          {Check::fpr, 9, kOnce},
          {Check::fpr, 10, kOnce | kNegative},
          {Check::fpr, 11, kOnce | kNegative},
          {Check::fpr, 12, bits(kDenormal)},
          {Check::fpr, 13, bits(2.25)},
          {Check::fpr, 14, kOnce},
          {Check::ps1, 14, kOnce},
          {Check::fpr, 15, kOnce},
          {Check::ps1, 15, kOnce},
          {Check::ps1, 16, kOnce | kNegative},
          {Check::ps1, 17, kOnce | kNegative},
          {Check::ps1, 18, kOnce},
          {Check::fpr, 2, kOnce},
          {Check::ps1, 2, kOnce},
          {Check::fpr, 5, bits(kDenormal)},
          {Check::ps1, 5, bits(kDenormal)}}});
    // An exact zero becomes -0 in double, single and paired form.
    t.push_back({"negated_zero",
                 {fa(63, 4, 1, 3, 2, 31), fa(63, 5, 1, 6, 2, 30), fa(59, 7, 1, 3, 2, 31), fa(59, 8, 1, 6, 2, 30),
                  ps(9, 1, 3, 2, 31), ps(10, 1, 6, 2, 30), blr},
                 {},
                 {{1, 0.0}, {2, 1.5}, {3, -0.0}, {6, 0.0}},
                 {},
                 {{Check::fpr, 4, bits(-0.0)},
                  {Check::fpr, 5, bits(-0.0)},
                  {Check::fpr, 7, bits(-0.0)},
                  {Check::ps1, 7, bits(-0.0)},
                  {Check::fpr, 8, bits(-0.0)},
                  {Check::fpr, 9, bits(-0.0)},
                  {Check::fpr, 10, bits(-0.0)}}});
    // fmsub and fmadd to +0, then fneg and ps_neg.
    t.push_back(
        {"zero_then_fneg",
         {fa(63, 4, 1, 3, 2, 28), fx(5, 0, 4, 40), fa(63, 6, 1, 7, 2, 29), fx(8, 0, 6, 40), psx(9, 0, 6, 40), blr},
         {},
         {{1, 1.0}, {2, 1.5}, {3, 1.5}, {7, -1.5}},
         {},
         {{Check::fpr, 4, bits(0.0)},
          {Check::fpr, 5, bits(-0.0)},
          {Check::fpr, 6, bits(0.0)},
          {Check::fpr, 8, bits(-0.0)},
          {Check::fpr, 9, bits(-0.0)}}});
    t.push_back(
        {"addressing",
         {stw(3, 10, 0x5010),
          stw(4, 10, -0x40),
          stw(5, 10, -0x5000),
          stw(3, 10, -0x4FFC),
          stw(4, 10, -0x101),
          stw(5, 10, -0x4E21),
          stw(3, 10, 0x4001),
          stw(4, 10, 0x4FFF),
          stw(5, 10, -4),
          stw(3, 10, 0x10),
          stw(4, 10, 0),
          lwz(14, 10, 0x5010),
          lwz(15, 10, -0x40),
          lwz(16, 10, -0x5000),
          lwz(17, 10, -0x4FFC),
          lwz(18, 10, -0x101),
          lwz(19, 10, -0x4E21),
          lwz(20, 10, 0x4001),
          lwz(21, 10, 0x4FFF),
          x(22, 10, 6, 23),
          x(23, 7, 10, 23),
          x(24, 0, 10, 23),
          blr},
         {{10, kData + 0x8000}, {3, 0x11223344}, {4, 0x55667788}, {5, 0x99AABBCC}, {6, 0xFFFFFFFC}, {7, 0x00000010}},
         {},
         {},
         {{Check::gpr, 14, 0x11223344},
          {Check::gpr, 15, 0x55667788},
          {Check::gpr, 16, 0x99AABBCC},
          {Check::gpr, 17, 0x11223344},
          {Check::gpr, 18, 0x55667788},
          {Check::gpr, 19, 0x99AABBCC},
          {Check::gpr, 20, 0x11223344},
          {Check::gpr, 21, 0x55667788},
          {Check::gpr, 22, 0x99AABBCC},
          {Check::gpr, 23, 0x11223344},
          {Check::gpr, 24, 0x55667788}}});
    return t;
}

} // namespace ppct
