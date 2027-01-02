// CPU writes gather into 32-byte bursts that land in main memory at the CPU FIFO write pointer; display lists are
// recorded the same way. While the command processor reads that FIFO, the bursts also go to the backend: at once, or
// queued to the GX thread (gx_init's threaded). The guest then waits only where a console's CPU observes the GP (CP
// status reads, EFB access, a full queue), and draw-done, token and breakpoint events reach it as interrupts.
#include "gcrt/gx.hpp"
#include "gcrt/io.hpp"
#include "gcrt/runtime.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace gcrt {
namespace {

enum : std::uint32_t {
    CP_CONTROL = 0x02,
    CP_FIFO_BASE = 0x20,
    CP_FIFO_END = 0x24,
    CP_HIGH_WATERMARK = 0x28,
    CP_LOW_WATERMARK = 0x2C,
    CP_FIFO_DISTANCE = 0x30,
    CP_FIFO_WRITE = 0x34,
    CP_FIFO_READ = 0x38,
    CP_BREAKPOINT = 0x3C,
};
constexpr std::uint16_t kReadEnable = 0x1, kBreakEnable = 0x2, kOverflowInterrupt = 0x4, kUnderflowInterrupt = 0x8,
                        kGpLink = 0x10, kBreakInterrupt = 0x20;
constexpr std::uint16_t kOverflow = 0x1, kUnderflow = 0x2, kReadIdle = 0x4, kCommandIdle = 0x8, kAtBreakpoint = 0x10;
enum : std::uint16_t { PE_TOKEN_ENABLE = 0x1, PE_FINISH_ENABLE = 0x2, PE_TOKEN = 0x4, PE_FINISH = 0x8 };

GxBackend* backend = nullptr;
GxSyncStats sync_stats;
// Tokens whose interrupt handler has read the EFB. Set on the guest thread, read on the GX thread.
std::atomic<std::uint64_t> peek_tokens[1024];
bool reads_efb(std::uint16_t token) {
    return peek_tokens[token >> 6].load(std::memory_order_relaxed) >> (token & 63) & 1;
}
// Per token, the EFB rectangle its handler read in its latest interrupt: bit 56 valid, then y1, x1, y0, x0 (10 bits
// each, inclusive) above the token. Snapshots read back that rectangle widened by kRegionMargin; reads outside it
// wait for the GX thread. GCRT_SNAPSHOT_FULL=1 reads back the whole EFB.
constexpr int kRegionMargin = 32;
std::atomic<std::uint64_t> peek_bounds[4096];
void learn_bounds(std::uint16_t token, int x0, int y0, int x1, int y1) {
    peek_bounds[token & 4095].store(1ull << 56 | std::uint64_t(y1) << 46 | std::uint64_t(x1) << 36 |
                                        std::uint64_t(y0) << 26 | std::uint64_t(x0) << 16 | token,
                                    std::memory_order_relaxed);
}
int token_snapshot(std::uint16_t token) {
    static const bool full = std::getenv("GCRT_SNAPSHOT_FULL") != nullptr;
    const std::uint64_t b = peek_bounds[token & 4095].load(std::memory_order_relaxed);
    if (full || !(b >> 56) || (b & 0xFFFF) != token) return backend->snapshot();
    const int x0 = int(b >> 16 & 0x3FF), y0 = int(b >> 26 & 0x3FF), x1 = int(b >> 36 & 0x3FF),
              y1 = int(b >> 46 & 0x3FF);
    return backend->snapshot(x0 - kRegionMargin, y0 - kRegionMargin, x1 - x0 + 1 + 2 * kRegionMargin,
                             y1 - y0 + 1 + 2 * kRegionMargin);
}
std::vector<std::uint8_t> pending;
// Small, so that the backend has nearly caught up when the guest waits for draw done (NSMBW World 1-1 on an H700:
// 32 KB 39.5 ticks/s, 4 KB 44.9).
constexpr std::size_t kFeedThreshold = 4 * 1024;
// The FIFO address after the last byte the backend consumed.
std::atomic<std::uint32_t> gp_read{0};
std::atomic<unsigned> gp_epoch{0};
std::uint32_t pending_end = 0;

// GXDrawDone's wait ends at any finish interrupt. A console's GP raises the one before long before the game asks for the
// next; the GX thread may not, so a finish waits while a later draw done is queued.
std::uint64_t draw_dones = 0; // handed over (guest thread)
unsigned held_finishes = 0;   // guest thread
unsigned finishes_read = 0;   // GX thread, in the current item
void finish_read(unsigned count, std::uint64_t draw_done);
void on_guest(std::function<void()> change);

bool has_draw_done(const std::uint8_t* bytes, std::size_t size) {
    constexpr std::uint8_t command[] = {0x61, 0x45, 0x00, 0x00, 0x02};
    const std::uint8_t* const end = bytes + size;
    for (const std::uint8_t* at = bytes + 1; end - at >= 4; ++at) {
        at = static_cast<const std::uint8_t*>(std::memchr(at, command[1], end - at - 3));
        if (!at) return false;
        if (!std::memcmp(at - 1, command, sizeof command)) return true;
    }
    return false;
}

struct Worker {
    struct Item {
        std::vector<std::uint8_t> bytes;
        std::function<void()> task;
        std::uint32_t fifo_end = 0;
        unsigned epoch = 0;
        std::uint64_t draw_dones = 0;
    };
    std::mutex mutex;
    std::condition_variable work, progress;
    std::deque<Item> items;
    std::size_t queued = 0;
    bool busy = false;
    std::thread thread;
    std::thread::id id;

    void start() {
        thread = std::thread([this] {
            id = std::this_thread::get_id();
            backend->attach();
            std::uint64_t draw_dones_read = 0;
            for (;;) {
                Item item;
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    work.wait(lock, [this] { return !items.empty(); });
                    item = std::move(items.front());
                    items.pop_front();
                    busy = true;
                }
                if (item.task) item.task();
                else backend->feed(item.bytes.data(), item.bytes.size());
                if (item.fifo_end && item.epoch == gp_epoch.load(std::memory_order_relaxed))
                    gp_read.store(item.fifo_end, std::memory_order_release);
                if (finishes_read || item.draw_dones != draw_dones_read) {
                    draw_dones_read = item.draw_dones;
                    on_guest([count = std::exchange(finishes_read, 0), draw_dones_read] {
                        finish_read(count, draw_dones_read);
                    });
                }
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    queued -= item.bytes.size();
                    busy = false;
                }
                progress.notify_all();
            }
        });
        thread.detach();
    }
    template <class Ready> void wait(std::unique_lock<std::mutex>& lock, const char* what, Ready ready) {
        if (ready()) return;
        const std::uint64_t since = now_ns();
        progress.wait(lock, ready);
        note_stall(what, now_ns() - since);
    }
    void post(Item item, std::size_t limit) {
        std::unique_lock<std::mutex> lock(mutex);
        wait(lock, "full graphics queue", [&] { return !queued || queued + item.bytes.size() <= limit; });
        queued += item.bytes.size();
        items.push_back(std::move(item));
        work.notify_one();
    }
    void drain() {
        std::unique_lock<std::mutex> lock(mutex);
        wait(lock, "graphics", [this] { return items.empty() && !busy; });
    }
    bool on_worker() const { return std::this_thread::get_id() == id; }
};
Worker* worker = nullptr;

void read_fifo();

struct CommandProcessor final : Device {
    // With a breakpoint set, the backend gets the commands before it from the FIFO in memory, and the rest waits there.
    bool breaks = false;  // a breakpoint is set, or commands still wait
    bool arrived = false; // the GX thread is at the breakpoint
    unsigned stop = 0;    // tells a breakpoint from an older one
    std::uint32_t stop_address = 0;
    // The GX thread reads ahead of a console's GP, which wouldn't have reached a breakpoint that the game sets just
    // behind its writes. For commands already read, that means stopping at once.
    // This rule is from ReCube by Robert-Crabtree (GPL-3.0).
    void set_stop() {
        const std::uint32_t size = fifo_size(), read = pair(CP_FIFO_READ), write = pair(CP_FIFO_WRITE);
        const auto behind = [&](std::uint32_t at) { return write >= at ? write - at : write + size - at; };
        const std::uint32_t at = pair(CP_BREAKPOINT) & ~31u;
        stop_address = behind(at) > behind(read) && behind(at) <= size / 2 ? read : at;
    }
    bool stopped() const { return (regs[CP_CONTROL / 2] & kBreakEnable) && pair(CP_FIFO_READ) == stop_address; }
    bool waiting() const { return breaks && pair(CP_FIFO_READ) != pair(CP_FIFO_WRITE); }
    bool overflow() const { return pair(CP_FIFO_DISTANCE) > pair(CP_HIGH_WATERMARK); }
    bool underflow() const { return pair(CP_FIFO_DISTANCE) < pair(CP_LOW_WATERMARK); }
    std::uint32_t status() const {
        return kCommandIdle | (waiting() ? 0 : kReadIdle) | (stopped() ? kAtBreakpoint : 0) |
               (overflow() ? kOverflow : 0) | (underflow() ? kUnderflow : 0);
    }
    std::uint16_t regs[0x40] = {};
    const char* name() const override { return "CP"; }
    std::uint32_t pair(unsigned lo) const { return (std::uint32_t(regs[lo / 2 + 1]) << 16) | regs[lo / 2]; }
    void set_pair(unsigned lo, std::uint32_t v) {
        regs[lo / 2] = static_cast<std::uint16_t>(v);
        regs[lo / 2 + 1] = static_cast<std::uint16_t>(v >> 16);
    }
    bool linked() const { return (regs[CP_CONTROL / 2] & (kReadEnable | kGpLink)) == (kReadEnable | kGpLink); }
    // The end register ignores the low five bits; the SDK sets some.
    std::uint32_t fifo_size() const { return (pair(CP_FIFO_END) & ~31u) + 32 - pair(CP_FIFO_BASE); }
    // How far the guest may run ahead: about a frame of commands, and never past the FIFO's size, where a console's
    // CPU waits for the GP.
    std::size_t queue_limit() const {
        const std::size_t size = fifo_size();
        return std::min<std::size_t>(512 * 1024, size - std::min(size, kFeedThreshold));
    }
    // For the linked FIFO, as far as the GX thread got, without waiting for it.
    std::uint32_t progress(unsigned lo) {
        gx_flush();
        const std::uint32_t read = gp_read.load(std::memory_order_acquire);
        if (lo == CP_FIFO_READ) return read;
        const std::uint32_t write = pair(CP_FIFO_WRITE);
        return write >= read ? write - read : write + fifo_size() - read;
    }
    // A high half read latches the value for the low half read after it (GXGetFifoPtrs).
    std::uint32_t latch = 0;
    unsigned latched = 0;
    std::uint32_t read16(std::uint32_t o) override {
        if (worker && linked() && (o & ~0xAu) == 0x30) {
            const unsigned lo = o & ~2u;
            const bool high = o & 2;
            const std::uint32_t value = high || latched != lo ? progress(lo) : latch;
            latch = value;
            latched = high ? lo : 0;
            return high ? value >> 16 : value & 0xFFFF;
        }
        gx_drain();
        if (o == 0x00) return status();
        return o < 0x80 ? regs[o / 2] : 0;
    }
    void write16(std::uint32_t o, std::uint32_t v) override {
        if (o >= 0x80) return;
        const bool enables = o == CP_CONTROL && (v & ~regs[CP_CONTROL / 2] & kBreakEnable);
        regs[o / 2] = static_cast<std::uint16_t>(v);
        // GXSetGPFifo: bytes still queued no longer move the read pointer.
        if (o == CP_FIFO_READ || o == CP_FIFO_READ + 2) {
            gp_epoch.fetch_add(1, std::memory_order_relaxed);
            gp_read.store(pair(CP_FIFO_READ), std::memory_order_release);
        }
        if (enables || o == CP_BREAKPOINT || o == CP_BREAKPOINT + 2) set_stop();
        if (enables) breaks = true;
        if (breaks && (o == CP_CONTROL || o == CP_BREAKPOINT || o == CP_BREAKPOINT + 2)) {
            read_fifo();
            interrupts_changed();
        }
    }
    std::uint32_t irq() override {
        const std::uint16_t control = regs[CP_CONTROL / 2];
        if (!(control & kReadEnable)) return 0;
        return (arrived && (control & kBreakInterrupt)) || ((control & kOverflowInterrupt) && overflow()) ||
                       ((control & kUnderflowInterrupt) && underflow())
                   ? PI_CP
                   : 0;
    }
};

struct PixelEngine final : Device {
    std::uint16_t regs[0x40] = {};
    std::uint16_t token = 0;
    // For the delivered token, until its interrupt is acknowledged.
    int snapshot = -1;
    // What its handler has read so far (x0 > x1: nothing yet).
    int read_x0 = 1, read_y0 = 1, read_x1 = 0, read_y1 = 0;
    void note_read(int x, int y) {
        if (read_x0 > read_x1) {
            read_x0 = read_x1 = x;
            read_y0 = read_y1 = y;
        }
        read_x0 = std::min(read_x0, x);
        read_x1 = std::max(read_x1, x);
        read_y0 = std::min(read_y0, y);
        read_y1 = std::max(read_y1, y);
        learn_bounds(token, read_x0, read_y0, read_x1, read_y1);
    }
    void drop_snapshot() {
        const int s = snapshot;
        snapshot = -1;
        gx_post([s] { backend->release_snapshot(s); });
    }
    bool in_token_handler() const { return (regs[5] & (PE_TOKEN | PE_TOKEN_ENABLE)) == (PE_TOKEN | PE_TOKEN_ENABLE); }
    const char* name() const override { return "PE"; }
    std::uint32_t read16(std::uint32_t o) override {
        gx_flush();
        if (o == 0x0E) return token;
        return o < 0x80 ? regs[o / 2] : 0;
    }
    void write16(std::uint32_t o, std::uint32_t v) override {
        if (o >= 0x80) return;
        if (o == 0x0A) {
            std::uint16_t status = regs[5] & (PE_TOKEN | PE_FINISH);
            status &= ~(v & (PE_TOKEN | PE_FINISH));
            regs[5] = static_cast<std::uint16_t>(status | (v & (PE_TOKEN_ENABLE | PE_FINISH_ENABLE)));
            if ((v & PE_TOKEN) && snapshot >= 0) drop_snapshot();
            release();
            interrupts_changed();
            return;
        }
        regs[o / 2] = static_cast<std::uint16_t>(v);
    }
    // Events wait while an enabled PE interrupt is pending: the SDK handlers acknowledge theirs by writing back the
    // whole register, which would drop a second pending bit.
    std::deque<std::function<void()>> deferred;
    bool token_irq() const { return (regs[5] & PE_TOKEN) && (regs[5] & PE_TOKEN_ENABLE); }
    bool finish_irq() const { return (regs[5] & PE_FINISH) && (regs[5] & PE_FINISH_ENABLE); }
    bool blocked() const { return token_irq() || finish_irq(); }
    void raise(std::function<void()> e) {
        if (blocked() || !deferred.empty()) deferred.push_back(std::move(e));
        else e();
    }
    void release() {
        while (!blocked() && !deferred.empty()) {
            auto e = std::move(deferred.front());
            deferred.pop_front();
            e();
        }
    }
    std::uint32_t irq() override {
        std::uint32_t r = 0;
        if (token_irq()) r |= PI_PE_TOKEN;
        if (finish_irq()) r |= PI_PE_FINISH;
        return r;
    }
};

CommandProcessor cp;
PixelEngine pe;

// GCRT_GX_TRACE: recent gather bursts and CPU FIFO changes, printed when the backend rejects the stream.
struct TraceEntry {
    char kind;
    std::uint32_t a, b, c;
    std::uint8_t bytes[32];
};
TraceEntry trace_ring[64];
std::size_t trace_next = 0;
const bool tracing = std::getenv("GCRT_GX_TRACE") != nullptr;
void trace(char kind, std::uint32_t a, std::uint32_t b, std::uint32_t c, const std::uint8_t* bytes) {
    TraceEntry& e = trace_ring[trace_next++ % 64];
    e = {kind, a, b, c, {}};
    if (bytes) std::memcpy(e.bytes, bytes, 32);
}

struct Pipe final : GatherPipe {
    std::uint32_t base = 0, end = 0, wptr = 0, wrap = 0;
    // The last four bytes, then the next four: a command can cross bursts.
    std::uint8_t seam[8] = {};

    void set_cpu_fifo(std::uint32_t b, std::uint32_t e, std::uint32_t w) override {
        if (verbosity > 3 && b != base)
            log("gx: CPU FIFO base %08x end %08x write %08x (gather %zu)\n", b, e, w, gathered());
        if (tracing) trace('F', b, e, w, nullptr);
        base = b;
        end = e;
        wptr = w & 0x03FFFFE0u;
        wrap = w & 0x04000000u;
    }
    std::uint32_t write_pointer() override { return wptr | wrap; }

    void write_bursts(const std::uint8_t* bytes, std::size_t count, bool linked) {
        for (std::size_t k = 0; k < count; ++k) {
            const std::uint8_t* b = bytes + 32 * k;
            if (wptr < 0x3100) {
                static int reported = 0;
                if (reported++ < 3) log("gx: gather burst to low memory %08x (fifo %08x-%08x)\n", wptr, base, end);
            }
            if (phys_ok(wptr, 32)) std::memcpy(phys(wptr), b, 32);
            if (tracing) trace(linked ? 'B' : 'b', wptr, 0, 0, b);
            wptr += 32;
            // The end register holds the address of the FIFO's last burst.
            if (end && wptr > end) {
                wptr = base;
                wrap ^= 0x04000000u;
            }
        }
    }

    void burst(const std::uint8_t* bytes, std::size_t count) override {
        const bool linked = cp.linked();
        const std::uint32_t size = static_cast<std::uint32_t>(32 * count);
        if (!tracing && wptr >= 0x3100 && phys_ok(wptr, size) && (!end || wptr + size <= end)) {
            std::memcpy(phys(wptr), bytes, size);
            wptr += size;
        } else {
            write_bursts(bytes, count, linked);
        }
        set_cpu_fifo_write(wptr | wrap);
        if (linked) {
            cp.set_pair(CP_FIFO_WRITE, wptr);
            if (cp.breaks) {
                read_fifo();
                if (cp.overflow()) interrupts_changed();
                return;
            }
            cp.set_pair(CP_FIFO_READ, wptr);
            cp.set_pair(CP_FIFO_DISTANCE, 0);
            hand_over(bytes, size, wptr);
        }
    }

    void hand_over(const std::uint8_t* bytes, std::uint32_t size, std::uint32_t fifo_end) {
        pending.insert(pending.end(), bytes, bytes + size);
        pending_end = fifo_end;
        static const std::size_t threshold = std::getenv("GCRT_GX_EAGER") ? 32 : kFeedThreshold;
        std::memcpy(seam + 4, bytes, 4);
        const bool draw_done = has_draw_done(seam, sizeof seam) || has_draw_done(bytes, size);
        std::memcpy(seam, bytes + size - 4, 4);
        if (draw_done) ++draw_dones;
        if (draw_done || pending.size() >= threshold) gx_flush();
    }
};

Pipe pipe;

// Hands over the waiting commands up to the breakpoint.
void read_fifo() {
    const bool enabled = cp.regs[CP_CONTROL / 2] & kBreakEnable;
    if (cp.linked()) {
        const std::uint32_t base = cp.pair(CP_FIFO_BASE), size = cp.fifo_size(), write = cp.pair(CP_FIFO_WRITE);
        std::uint32_t read = cp.pair(CP_FIFO_READ);
        for (std::uint32_t left = size / 32; left && read != write && !cp.stopped(); --left) {
            const std::uint8_t* const burst = phys(read);
            read = read + 32 - base >= size ? base : read + 32;
            cp.set_pair(CP_FIFO_READ, read);
            pipe.hand_over(burst, 32, read);
        }
        cp.set_pair(CP_FIFO_DISTANCE, write >= read ? write - read : write + size - read);
        cp.breaks = enabled || read != write;
    }
    if (!cp.stopped()) {
        cp.arrived = false;
        ++cp.stop;
    } else if (cp.linked() && !cp.arrived) {
        gx_post([stop = ++cp.stop] {
            on_guest([stop] {
                if (stop != cp.stop) return;
                cp.arrived = true;
                interrupts_changed();
            });
        });
    }
}

struct Efb final : EfbAccess {
    std::uint32_t read32(std::uint32_t a) override {
        static const bool zero = std::getenv("GCRT_EFB_ZERO") != nullptr;
        static unsigned reads = 0;
        if (verbosity > 1 && reads++ % 1000 == 0) log("gx: EFB read %08x (%u reads)\n", a, reads);
        if (!backend || zero) return 0;
        const bool depth = a & 0x00400000u;
        const int x = (a >> 2) & 0x3FF, y = (a >> 12) & 0x3FF;
        std::uint32_t value = 0;
        if (pe.in_token_handler()) {
            pe.note_read(x, y);
            if (const int s = pe.snapshot; s >= 0) {
                ++sync_stats.snapshot_peeks;
                if (backend->peek_snapshot(s, depth, x, y, value)) return value;
                ++sync_stats.waited_peeks;
                gx_call([&] { value = backend->peek_snapshot_wait(s, depth, x, y); });
                return value;
            }
            peek_tokens[pe.token >> 6].fetch_or(1ull << (pe.token & 63), std::memory_order_relaxed);
        }
        gx_call([&] { value = backend->peek(depth, x, y); });
        return value;
    }
    void write32(std::uint32_t a, std::uint32_t v) override {
        if (backend) gx_call([&] { backend->poke(a & 0x00400000u, (a >> 2) & 0x3FF, (a >> 12) & 0x3FF, v); });
    }
    void write16(std::uint32_t a, std::uint32_t v) override { write32(a & ~3u, v); }
};
Efb efb;

} // namespace

void gx_init(GxBackend* b, bool threaded) {
    backend = b;
    if (threaded && backend) {
        worker = new Worker;
        worker->start();
    }
    register_device(0x0000, 0x1000, &cp);
    register_device(0x1000, 0x1000, &pe);
    set_gather_pipe(&pipe);
    set_efb_access(&efb);
}

void gx_trace_dump() {
    if (!tracing) return;
    for (std::size_t i = trace_next > 64 ? trace_next - 64 : 0; i < trace_next; ++i) {
        const TraceEntry& e = trace_ring[i % 64];
        if (e.kind == 'F') {
            log("gx trace: fifo base %08x end %08x write %08x\n", e.a, e.b, e.c);
            continue;
        }
        char hex[65];
        for (int j = 0; j < 32; ++j) std::snprintf(hex + j * 2, 3, "%02x", e.bytes[j]);
        log("gx trace: %c %08x %s\n", e.kind, e.a, hex);
    }
}

void gx_flush() {
    if (gc_gp.fill >= 32) gc_gather_burst();
    if (pending.empty()) return;
    // GCRT_GX_COST_NS: guest time charged per GX byte, to reproduce slow hosts.
    static const std::uint64_t cost =
        std::getenv("GCRT_GX_COST_NS") ? std::strtoull(std::getenv("GCRT_GX_COST_NS"), nullptr, 10) : 0;
    if (cost) {
        std::uint64_t ns = cost * pending.size();
        if (virtual_time) advance_virtual_time(now_ns() + ns);
        else
            for (std::uint64_t until = now_ns() + ns; now_ns() < until;) {
            }
    }
    if (worker) {
        Worker::Item item;
        item.bytes.swap(pending);
        item.fifo_end = pending_end;
        item.epoch = gp_epoch.load(std::memory_order_relaxed);
        item.draw_dones = draw_dones;
        pending.reserve(kFeedThreshold + GC_GATHER_BATCH);
        worker->post(std::move(item), cp.queue_limit());
    } else if (backend) {
        std::vector<std::uint8_t> bytes;
        bytes.swap(pending);
        backend->feed(bytes.data(), bytes.size());
        if (pending.empty()) {
            bytes.clear();
            pending.swap(bytes);
        }
    } else {
        pending.clear();
    }
}

bool gx_busy() {
    if (!worker) return false;
    std::lock_guard<std::mutex> lock(worker->mutex);
    return !worker->items.empty() || worker->busy;
}

void gx_drain() {
    gx_flush();
    if (worker && !worker->on_worker()) worker->drain();
}

void gx_post(std::function<void()> task) {
    if (!worker) {
        task();
        return;
    }
    gx_flush();
    Worker::Item item;
    item.task = std::move(task);
    item.draw_dones = draw_dones;
    worker->post(std::move(item), cp.queue_limit());
}

void gx_call(const std::function<void()>& task) {
    if (!worker || worker->on_worker()) {
        gx_flush();
        task();
        return;
    }
    gx_post(task);
    worker->drain();
}

void gx_before_dma(std::uint32_t physical, std::uint32_t size, bool write) {
    if (!backend || !size || !backend->resident_in(physical, size)) return;
    gx_call([physical, size, write] { backend->before_dma(physical, size, write); });
}

namespace {
// From the GX thread, at the guest's next safepoint.
void on_guest(std::function<void()> change) {
    if (worker && worker->on_worker()) {
        schedule_at(now_ns(), std::move(change));
        wake_guest();
    } else {
        change();
    }
}

// PE events in stream order (guest thread). One with a snapshot waits for its readback, and later events wait behind
// it. After kSnapshotWait it is delivered anyway, and its handler's EFB reads wait for the readback.
constexpr std::uint64_t kSnapshotWait = 100000000;
struct Ordered {
    int snapshot;
    std::uint64_t deadline;
    std::function<void()> event;
    bool forced = false;
};
std::deque<Ordered> ordered;
bool pump_scheduled = false;

void pump() {
    while (!ordered.empty()) {
        Ordered& o = ordered.front();
        if (o.snapshot >= 0 && !backend->snapshot_ready(o.snapshot)) {
            if (now_ns() < o.deadline) {
                // Readbacks land as later GPU work is submitted. None follows when the GX thread is idle because the
                // guest waits for this token.
                if (!o.forced && !gx_busy()) {
                    o.forced = true;
                    ++sync_stats.forced_tokens;
                    const int s = o.snapshot;
                    gx_post([s] { backend->wait_snapshot(s); });
                }
                if (!pump_scheduled) {
                    pump_scheduled = true;
                    schedule_in(500000, [] {
                        pump_scheduled = false;
                        pump();
                    });
                }
                return;
            }
            ++sync_stats.late_tokens;
        }
        std::function<void()> event = std::move(o.event);
        ordered.pop_front();
        pe.raise(std::move(event));
    }
}

void deliver(int snapshot, std::function<void()> event) {
    if (ordered.empty() && snapshot < 0) {
        pe.raise(std::move(event));
        return;
    }
    ordered.push_back({snapshot, now_ns() + kSnapshotWait, std::move(event)});
    pump();
}

void finish_read(unsigned count, std::uint64_t draw_done) {
    // A later draw done may still be in the gather pipe.
    if (worker && gc_gp.fill >= 32) gc_gather_burst();
    held_finishes += count;
    if (draw_done != draw_dones) return;
    for (; held_finishes; --held_finishes)
        deliver(-1, [] {
            pe.regs[5] |= PE_FINISH;
            interrupts_changed();
        });
}
} // namespace

void gx_draw_done() {
    if (worker && worker->on_worker()) ++finishes_read;
    else finish_read(1, draw_dones);
}

// A token whose handler reads the EFB gets a snapshot, and its interrupt runs once the GPU has reached the token, as on
// the console. The guest would otherwise wait at its first read for everything queued since.
// GCRT_SYNC_LIVE=1 keeps the live reads, for A/B checks.
void gx_token(std::uint16_t token, bool interrupt) {
    static const bool live = std::getenv("GCRT_SYNC_LIVE") != nullptr;
    int snapshot = -1;
    if (interrupt && !live && worker && worker->on_worker() && !virtual_time && reads_efb(token))
        snapshot = token_snapshot(token);
    on_guest([token, interrupt, snapshot] {
        deliver(snapshot, [token, interrupt, snapshot] {
            if (pe.snapshot >= 0) pe.drop_snapshot();
            pe.token = token;
            pe.snapshot = snapshot;
            pe.read_x0 = 1;
            pe.read_x1 = 0;
            if (snapshot >= 0) ++sync_stats.snapshot_tokens;
            if (interrupt) {
                pe.regs[5] |= PE_TOKEN;
                interrupts_changed();
            }
        });
    });
}

const GxSyncStats& gx_sync_stats() { return sync_stats; }

} // namespace gcrt
