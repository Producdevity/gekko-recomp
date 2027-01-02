// With a retrace wait site (BootOptions::retrace_wait, or GCRT_VI_WAIT=hex) a retrace that falls due while no guest
// thread sleeps there is held until one does, at most kHoldFields longer, and the next frames make up the delay. A late
// frame then costs its overrun instead of a whole field. GCRT_VI=lock and virtual time turn this off.
#include "gcrt/devices.hpp"
#include "gcrt/os_thread.hpp"
#include "gcrt/runtime.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>

namespace gcrt {
namespace {

constexpr std::uint32_t kVerticalTiming = 0x00, kTopField = 0x1C, kBottomField = 0x24, kPictureConfiguration = 0x48,
                        kComponentCableStatus = 0x6E;
constexpr std::uint16_t kPalInterlaced = 0x0101, kPalHalfLine = 432, kPalLines = 625, kRetraceOn = 0x1000;

std::atomic<int> lines_shown{0};

struct VideoInterface final : Device {
    std::uint16_t regs[0x80] = {};
    std::uint64_t epoch = 0;
    EventId next = 0;
    std::uint32_t last_line = 0;
    std::uint64_t checked = 0;
    std::uint64_t due_at = 0;
    std::uint64_t fields = 0;
    RetraceHook hook;
    std::uint32_t wait_site = 0;
    bool held = false;
    // When a due retrace last found the guest at wait_site. Retraces are held only within two frames of it, so a screen
    // that waits elsewhere stays on the clock.
    std::uint64_t seen_waiting = 0;
    static constexpr std::uint64_t kPollNs = 1000000;
    // One is too few: a drawn tick can take over two fields.
    static constexpr unsigned kHoldFields = 2;
    static constexpr std::uint64_t kCatchUp = 14000000; // below a field, so the next one is still to come
    static constexpr std::uint64_t kOwed = 20000000;
    std::uint64_t behind = 0;
    std::uint64_t owed = 0;

    const char* name() const override { return "VI"; }
    bool pal() const { return ((regs[1] >> 8) & 3) == 1; }
    std::uint32_t lines() const { return pal() ? kPalLines : 525; }
    std::uint64_t frame_ns() const { return pal() ? 40000000ull : 33366700ull; }
    std::uint64_t line_ns() const { return frame_ns() / lines(); }

    std::uint32_t current_line(std::uint64_t now) const {
        return static_cast<std::uint32_t>(((now - epoch) % frame_ns()) / line_ns()) + 1;
    }

    std::uint32_t read16(std::uint32_t o) override {
        if (o >= 0x100) return 0;
        switch (o) {
        case 0x2C: note_time_poll(); return current_line(now_ns());
        case 0x2E: {
            note_time_poll();
            std::uint64_t t = (now_ns() - epoch) % line_ns();
            std::uint32_t hlw = regs[3] & 0x1FF;
            return static_cast<std::uint32_t>(t * (hlw ? hlw * 2 : 858) / line_ns()) + 1;
        }
        case kComponentCableStatus: return 0;
        default: return regs[o / 2];
        }
    }
    void write16(std::uint32_t o, std::uint32_t v) override {
        if (o >= 0x100) return;
        regs[o / 2] = static_cast<std::uint16_t>(v);
        if (o == kVerticalTiming || o == kPictureConfiguration) lines_shown = picture().height;
        if (o >= 0x30 && o < 0x40) {
            interrupts_changed();
            arm();
        }
    }
    std::uint32_t irq() override {
        for (int n = 0; n < 4; ++n) {
            std::uint16_t hi = regs[0x18 + n * 2];
            if ((hi & 0x8000) && (hi & 0x1000)) return PI_VI;
        }
        return 0;
    }

    void arm() {
        if (next) cancel(next);
        next = 0;
        if (held) {
            next = schedule_in(kPollNs, [this] { fire(); });
            return;
        }
        std::uint64_t now = checked, best = ~0ull;
        for (int n = 0; n < 4; ++n) {
            std::uint16_t hi = regs[0x18 + n * 2];
            if (!(hi & 0x1000)) continue;
            std::uint32_t vct = hi & 0x3FF;
            if (!vct || vct > lines()) continue;
            std::uint64_t frame_start = now - (now - epoch) % frame_ns();
            std::uint64_t t = frame_start + (vct - 1) * line_ns();
            if (t <= now) t += frame_ns();
            best = std::min(best, t);
        }
        if (best == ~0ull) best = now + frame_ns() / 2;
        due_at = best;
        next = schedule_at(best, [this] { fire(); });
    }

    // wait_site is two frames up from the thread's saved stack pointer: OSSleepThread's caller's caller.
    bool engine_waiting() const {
        bool found = false;
        os_thread::each_waiting(
            [&](std::uint32_t t) { found = found || os_thread::return_address(t, 2) == wait_site; });
        return found;
    }

    bool passed(std::uint32_t vct, std::uint32_t line) const {
        return vct == line || (last_line <= line ? vct > last_line && vct < line : vct > last_line || vct < line);
    }

    bool due(std::uint32_t line) const {
        for (int n = 0; n < 4; ++n) {
            std::uint16_t hi = regs[0x18 + n * 2];
            if (!(hi & 0x1000)) continue;
            if (passed(hi & 0x3FF, line)) return true;
        }
        return false;
    }

    void slip(std::uint64_t late) {
        behind = std::min(late + owed, kCatchUp);
        owed = std::min(late + owed - behind, kOwed);
        epoch += late;
        epoch -= behind;
    }

    void fire() {
        next = 0;
        const std::uint64_t now = now_ns();
        if (held) {
            const bool waiting = engine_waiting();
            if (!waiting && now - due_at < frame_ns() / 2 * kHoldFields + behind) {
                next = schedule_at(now + kPollNs, [this] { fire(); });
                return;
            }
            held = false;
            if (waiting) {
                slip(now - due_at);
                seen_waiting = now;
            } else {
                epoch += now - due_at;
                behind = owed = 0;
            }
        } else if (wait_site && due(current_line(now))) {
            if (engine_waiting()) {
                seen_waiting = now;
                slip(now - due_at);
            } else if (now - seen_waiting < 2 * frame_ns()) {
                held = true;
                next = schedule_at(now + kPollNs, [this] { fire(); });
                return;
            }
        }
        std::uint32_t line = current_line(now);
        bool any = false;
        for (int n = 0; n < 4; ++n) {
            std::uint16_t& hi = regs[0x18 + n * 2];
            if (!(hi & 0x1000)) continue;
            if (passed(hi & 0x3FF, line)) {
                hi |= 0x8000;
                any = true;
            }
        }
        last_line = line;
        checked = now;
        if (any) {
            ++fields;
            interrupts_changed();
            if (hook) hook(picture().address, fields);
        }
        arm();
    }

    // VIInit sets the encoder up for NTSC unless the IPL left it on.
    void start_pal() {
        regs[0x02 / 2] = kPalInterlaced;
        regs[0x06 / 2] = kPalHalfLine;
        regs[0x30 / 2] = kRetraceOn | (kPalLines / 2 + 1);
        regs[0x32 / 2] = kPalHalfLine + 1;
        regs[0x34 / 2] = kRetraceOn | 1;
        regs[0x36 / 2] = 1;
    }

    ViPicture picture() const {
        const auto read = [this](std::uint32_t at) { return std::uint32_t(regs[at / 2]) << 16 | regs[at / 2 + 1]; };
        // The top field's shift and first pixel apply to both fields.
        const std::uint32_t top = read(kTopField), shift = top & 0x10000000 ? 5 : 0;
        const std::uint32_t configuration = regs[kPictureConfiguration / 2], line = (configuration & 0xFF) * 16;
        const int tiles = configuration >> 8 & 0x7F, skipped = static_cast<int>(top >> 24 & 15);
        ViPicture p;
        p.address = (top & 0xFFFFFF) << shift;
        p.width = std::max(0, tiles * 16 - skipped) & ~1;
        p.height = regs[kVerticalTiming / 2] >> 4 & 0x3FF;
        const std::uint32_t bottom = (read(kBottomField) & 0xFFFFFF) << shift;
        // Interlaced, each field reads every second line of the frame, and either field can have the first one.
        if (tiles && line >= static_cast<std::uint32_t>(tiles) * 32) {
            if (p.address == bottom + line) p.address = bottom;
            p.height *= 2;
        }
        p.address += static_cast<std::uint32_t>(skipped & ~1) * 2;
        return p;
    }
};

VideoInterface vi;

} // namespace

void vi_init(RetraceHook hook, std::uint32_t retrace_wait, bool pal) {
    const char* mode = std::getenv("GCRT_VI");
    const char* site = std::getenv("GCRT_VI_WAIT");
    if (site) retrace_wait = static_cast<std::uint32_t>(std::strtoul(site, nullptr, 16));
    if (retrace_wait && !virtual_time && !(mode && !std::strcmp(mode, "lock"))) {
        vi.wait_site = retrace_wait;
        log("gcrt: VI retrace slips until the guest waits at %08x (GCRT_VI=lock keeps it on the clock)\n",
            retrace_wait);
    }
    vi.epoch = vi.checked = now_ns();
    vi.hook = std::move(hook);
    if (pal) vi.start_pal();
    register_device(0x2000, 0x1000, &vi);
    vi.arm();
}

ViPicture vi_picture() { return vi.picture(); }
int vi_lines() { return lines_shown.load(std::memory_order_relaxed); }

void vi_guest_idle() {
    if (!vi.held || !vi.engine_waiting()) return;
    cancel(vi.next);
    vi.fire();
}

} // namespace gcrt
