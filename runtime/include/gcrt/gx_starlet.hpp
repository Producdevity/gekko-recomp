// Decodes the GP command stream with Starlet. Without a renderer, interrupts and display copies still work.
#pragma once

#include "gcrt/gx.hpp"

#include <starlet/gx/decoder.hpp>
#include <starlet/gx/display_copy.hpp>
#include <starlet/gx/texture_copy.hpp>

#include <cstdint>
#include <string>

namespace gcrt {

class GxRenderer {
public:
    virtual ~GxRenderer() = default;
    virtual void draw(const starlet::gx::State&, const starlet::gx::Draw&, starlet::gx::MemoryReader&) = 0;
    virtual void display_copy(const starlet::gx::DisplayCopy&, std::uint32_t xfb) = 0;
    virtual void texture_copy(const starlet::gx::TextureCopy&, std::uint32_t address) = 0;
    virtual std::uint32_t peek(bool depth, int x, int y) { (void)depth; (void)x; (void)y; return 0; }
    virtual int snapshot_efb() { return -1; }
    virtual int snapshot_efb(int x, int y, int width, int height) { (void)x; (void)y; (void)width; (void)height; return snapshot_efb(); }
    virtual void release_snapshot(int) {}
    virtual bool snapshot_ready(int) const { return false; }
    virtual bool peek_snapshot(int, bool, int, int, std::uint32_t&) const { return false; }
    virtual std::uint32_t peek_snapshot_wait(int, bool depth, int x, int y) { return peek(depth, x, y); }
    virtual void wait_snapshot(int index) { (void)peek_snapshot_wait(index, true, 0, 0); }
    virtual bool resident_in(std::uint32_t physical, std::uint32_t size) const { (void)physical; (void)size; return false; }
    virtual void before_dma(std::uint32_t physical, std::uint32_t size, bool write) { (void)physical; (void)size; (void)write; }
};

struct GxStats {
    std::uint64_t bytes = 0, draws = 0, display_copies = 0, texture_copies = 0, draw_dones = 0, tokens = 0;
    std::uint64_t drawn_frames = 0;
};

struct StarletOptions {
    int efb_height = 480;
    bool merge_primitives = false;
    // Decodes without drawing, to measure the cost of the draws; copies and presentation still run.
    bool skip_draws = false;
    // Most frames drawn per second, never two in a row; 0 draws all, for a game that runs at this rate itself. Skipped
    // frames make no copies, so texture copies and EFB peeks are one frame old.
    unsigned draw_rate = 0;
};

// The renderer may be null.
GxBackend* starlet_backend(GxRenderer*, StarletOptions);
const GxStats& gx_stats();
// Guest thread, where the game's draw pass begins: whether to run it. With a draw rate, the answer also decides whether
// the frame up to the next display copy draws.
bool begin_draw_pass();
// Guest thread: the next draw pass runs whatever the draw rate, for a copy the game makes only once.
void request_draw_pass();
// The XFB a display copy last wrote at this physical address, or false.
bool xfb_info(std::uint32_t address, int& width, int& height, std::size_t& stride);
// GX thread: the XFB to show for the one being scanned out; with a draw rate, the last drawn.
std::uint32_t shown_xfb(std::uint32_t address);

} // namespace gcrt
