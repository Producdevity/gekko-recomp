#pragma once

#include "gcrt/devices.hpp"
#include "gcrt/gx.hpp"

#include <starlet/gx/decoder.hpp>
#include <starlet/gx/display_copy.hpp>
#include <starlet/gx/texture_copy.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace gcrt {

class GxRenderer {
public:
    virtual ~GxRenderer() = default;
    virtual void draw(const starlet::gx::State&, const starlet::gx::Draw&, starlet::gx::MemoryReader&) = 0;
    virtual void display_copy(const starlet::gx::DisplayCopy&, std::uint32_t xfb) = 0;
    virtual void texture_copy(const starlet::gx::TextureCopy&, std::uint32_t address) = 0;
    virtual std::uint32_t peek(bool depth, int x, int y) {
        (void)depth;
        (void)x;
        (void)y;
        return 0;
    }
    virtual int snapshot_efb() { return -1; }
    virtual int snapshot_efb(int x, int y, int width, int height) {
        (void)x;
        (void)y;
        (void)width;
        (void)height;
        return snapshot_efb();
    }
    virtual void release_snapshot(int) {}
    virtual bool snapshot_ready(int) const { return false; }
    virtual bool peek_snapshot(int, bool, int, int, std::uint32_t&) const { return false; }
    virtual std::uint32_t peek_snapshot_wait(int, bool depth, int x, int y) { return peek(depth, x, y); }
    virtual void wait_snapshot(int index) { (void)peek_snapshot_wait(index, true, 0, 0); }
    virtual bool resident_in(std::uint32_t physical, std::uint32_t size) const {
        (void)physical;
        (void)size;
        return false;
    }
    virtual void before_dma(std::uint32_t physical, std::uint32_t size, bool write) {
        (void)physical;
        (void)size;
        (void)write;
    }
};

struct GxStats {
    // A frame copied in parts counts as one display copy.
    std::uint64_t bytes = 0, draws = 0, display_copies = 0, texture_copies = 0, draw_dones = 0, tokens = 0;
    std::uint64_t drawn_frames = 0;
};

struct StarletOptions {
    int efb_height = 480;
    bool merge_primitives = false;
    bool skip_draws = false;
    // Most frames drawn per second, never two in a row. Skipped frames make no copies, so texture copies and EFB peeks
    // are one frame old.
    unsigned draw_rate = 0;
};

GxBackend* starlet_backend(GxRenderer*, StarletOptions);
const GxStats& gx_stats();
// Guest thread. With a draw rate, the answer also decides whether the frame up to the next display copy draws.
bool begin_draw_pass();
// Guest thread: the next draw pass runs whatever the draw rate, for a copy the game makes only once.
void request_draw_pass();
struct XfbView {
    std::uint32_t address = 0;
    int width = 0, height = 0;
    std::size_t stride = 0;
};
// GX thread. The part of a copied frame that the display shows; with a draw rate, of the last drawn frame.
std::optional<XfbView> shown_frame(const ViPicture&);

} // namespace gcrt
