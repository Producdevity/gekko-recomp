#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace gcrt {

// Consumes the GP command stream: big-endian GX bytes in submission order.
class GxBackend {
public:
    virtual ~GxBackend() = default;
    virtual void feed(const std::uint8_t* bytes, std::size_t size) = 0;
    // The first call on the GX thread, when there is one.
    virtual void attach() {}
    // Called before the CPU observes GP results (EFB reads, retraces).
    virtual void sync() {}
    // x and y are EFB pixels.
    virtual std::uint32_t peek(bool depth, int x, int y) { (void)depth; (void)x; (void)y; return 0; }
    virtual void poke(bool depth, int x, int y, std::uint32_t value) { (void)depth; (void)x; (void)y; (void)value; }
    // EFB snapshots as of a draw-sync token (gx_token), or -1 when none is available.
    // On the backend's thread unless noted.
    virtual int snapshot() { return -1; }
    // Only the rectangle is read back ahead; reads elsewhere wait for the backend.
    virtual int snapshot(int x, int y, int width, int height) { (void)x; (void)y; (void)width; (void)height; return snapshot(); }
    virtual void release_snapshot(int) {}
    // Any thread.
    virtual bool snapshot_ready(int) const { return false; }
    virtual bool peek_snapshot(int, bool, int, int, std::uint32_t&) const { return false; }
    // Waits for the snapshot's readback.
    virtual std::uint32_t peek_snapshot_wait(int, bool depth, int x, int y) { return peek(depth, x, y); }
    // Waits for the readback without reading a pixel.
    virtual void wait_snapshot(int index) { (void)peek_snapshot_wait(index, true, 0, 0); }
    // Any thread: whether the backend may hold results for this range off RAM (resident texture copies).
    virtual bool resident_in(std::uint32_t physical, std::uint32_t size) const { (void)physical; (void)size; return false; }
    // Before host DMA touches the range: a read writes those results back to RAM, a write drops them.
    virtual void before_dma(std::uint32_t physical, std::uint32_t size, bool write) { (void)physical; (void)size; (void)write; }
};

// Tokens with a snapshot are delivered once it is read back. forced: the GX thread waited for the
// readback; late: delivered after 100 ms without it.
struct GxSyncStats {
    std::uint64_t snapshot_tokens = 0, snapshot_peeks = 0, waited_peeks = 0, late_tokens = 0, forced_tokens = 0;
};
const GxSyncStats& gx_sync_stats();

// threaded: the backend runs on its own thread instead of the guest's.
void gx_init(GxBackend*, bool threaded = false);
// Pixel-engine events found in the stream.
void gx_draw_done();
void gx_token(std::uint16_t token, bool interrupt);
// Passes buffered FIFO bytes to the backend or its thread.
void gx_flush();
// gx_flush, then waits until the backend has consumed everything.
void gx_drain();
bool gx_busy();
// Runs a task on the backend's thread after the commands so far, without waiting for it.
void gx_post(std::function<void()> task);
// gx_post, then waits for the task.
void gx_call(const std::function<void()>& task);
// Call before host DMA (disc, ARAM, audio, EXI) reads or writes guest RAM: waits until the backend
// has settled results it keeps there off RAM.
void gx_before_dma(std::uint32_t physical, std::uint32_t size, bool write);
// Prints the GCRT_GX_TRACE history.
void gx_trace_dump();

} // namespace gcrt
