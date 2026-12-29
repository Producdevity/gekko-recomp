#include "gcrt/frontend.hpp"

#include "gcrt/bytes.hpp"
#include "gcrt/devices.hpp"
#include "gcrt/gcrt.hpp"
#include "gcrt/gx_starlet.hpp"
#include "gcrt/input.hpp"
#include "gcrt/runtime.hpp"
#include "gcrt/sampler.hpp"

#include <SDL.h>
#include <GLES3/gl31.h>
#include <starlet/disc/image.hpp>
#include <starlet/gx/gles/renderer.hpp>
#include <starlet/host/audio_output.hpp>
#include <starlet/host/controllers.hpp>
#include <starlet/host/pad.hpp>
#include <starlet/host/quit.hpp>
#ifdef PORT_HAS_OVERLAY
#include <spo.h>
#endif
#ifdef GCRT_WITH_GCBE
#include "../../tools/nav.hpp"
#include "a64_translate.hpp"
#include "gcbe/blob.h"
#include "gcbe/loader.h"
#include "gcbe/modules.hpp"
#include "module_entries.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <csignal>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <functional>
#include <ctime>
#include <memory>
#include <mutex>
#include <optional>
#include <pthread.h>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace gcrt {
namespace {

namespace sg = starlet::gx;

std::uint64_t thread_cpu_ns() {
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return std::uint64_t(t.tv_sec) * 1000000000ull + std::uint64_t(t.tv_nsec);
}
// Starlet's GL submission thread, known once it binds the context.
std::atomic<bool> gl_known{false};
pthread_t gl_pthread;
clockid_t gl_clock;
std::uint64_t gl_cpu_ns() {
    if (!gl_known) return 0;
    timespec t;
    clock_gettime(gl_clock, &t);
    return std::uint64_t(t.tv_sec) * 1000000000ull + std::uint64_t(t.tv_nsec);
}
std::uint64_t process_cpu_ns() {
    timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return std::uint64_t(t.tv_sec) * 1000000000ull + std::uint64_t(t.tv_nsec);
}

std::atomic<std::uint64_t> gx_cpu_ns{0};

#ifdef GCRT_PROFILE_GENERATE
extern "C" int __llvm_profile_write_file(void);
#endif

// The frontend ends a port with SIGTERM, and gptokeyb's exit chord sends SIGKILL 3 s later. The guest thread exits at its
// next retrace, or Starlet's quit thread does after 500 ms; either saves the memory cards first.
void handle_quit() {
    namespace host = starlet::host;
    host::install_quit_signals();
    host::on_quit([] {
        const int signal = host::quit_signal();
        const std::uint64_t start = now_ns();
        memory_cards_flush();
        log("quit: %s; memory cards saved in %.1f ms\n",
            signal == SIGTERM        ? "SIGTERM"
            : signal == SIGINT       ? "SIGINT"
            : host::quit_requested() ? "quit requested"
                                     : "exit",
            (now_ns() - start) / 1e6);
    });
#ifdef GCRT_PROFILE_GENERATE
    // _Exit skips the profile runtime's exit handler.
    host::on_quit([] { __llvm_profile_write_file(); });
#endif
    host::exit_after_quit(std::chrono::milliseconds(500));
}

std::string exe_dir() {
    char path[4096];
    const ssize_t size = readlink("/proc/self/exe", path, sizeof path - 1);
    if (size <= 0) return "./";
    const std::string exe(path, static_cast<std::size_t>(size));
    return exe.substr(0, exe.rfind('/') + 1);
}

#ifdef PORT_HAS_OVERLAY
// Events arrive on the thread that pumps SDL, frames on Starlet's GL thread; the mutex serializes them.
namespace overlay {

std::timed_mutex mutex;
std::atomic<bool> ready{false};
std::atomic<bool> save_pending{false};
std::atomic<bool> shutdown_requested{false};
std::mutex done_mutex;
std::condition_variable done_cv;
bool done = false;
// Runs before the library sees SDL's device-add event.
std::function<void()> open_controllers;

void* resolve(const char* name, void*) { return SDL_GL_GetProcAddress(name); }

void paused(std::uint32_t visible, void*) {
    if (!visible) save_pending = true;
}

// GL thread, context current.
void init(const char* title, void (*on_ready)()) {
    static bool attempted = false;
    if (attempted) return;
    attempted = true;
    static const std::string dir = exe_dir();
    static const std::string conf = dir + "conf";
    static const std::string path = conf + "/overlay.ini";
    static std::string version = "unknown";
    if (FILE* f = std::fopen((dir + "VERSION").c_str(), "r")) {
        char line[81] = {};
        if (std::fgets(line, sizeof line, f)) {
            version = line;
            while (!version.empty() && (version.back() == '\n' || version.back() == '\r')) version.pop_back();
        }
        std::fclose(f);
    }
    mkdir(conf.c_str(), 0755);
    spo_config config = {};
    config.struct_size = sizeof config;
    config.abi_version = SPO_ABI_VERSION;
    config.get_proc_address = resolve;
    config.config_path = path.c_str();
    config.port_name = title;
    config.port_version = version.c_str();
    config.port_author = "Producdevity";
    config.on_pause = paused;
    std::lock_guard<std::timed_mutex> lock(mutex);
    const spo_result result = spo_init(&config);
    if (result != SPO_OK) {
        log("Overlay: unavailable (error %d)\n", int(result));
        return;
    }
    // Luigi's Mansion and Super Mario Sunshine present a new frame every 2 retraces.
    spo_target_fps_set(30);
    ready = true;
    if (on_ready) on_ready();
    log("Overlay: sbc-port-overlay %s, settings in %s\n", spo_version(), path.c_str());
    starlet::host::on_quit([] {
        if (!ready) return;
        shutdown_requested = true;
        std::unique_lock<std::mutex> wait(done_mutex);
        if (done_cv.wait_for(wait, std::chrono::milliseconds(300), [] { return done; })) return;
        std::unique_lock<std::timed_mutex> lock(mutex, std::chrono::milliseconds(100));
        if (lock.owns_lock() && ready && spo_config_dirty()) spo_config_save();
    });
}

bool captured() {
    if (!ready) return false;
    std::lock_guard<std::timed_mutex> lock(mutex);
    return ready && spo_input_captured();
}

void event(const SDL_Event& e) {
    if (!ready) return;
    if (e.type == SDL_CONTROLLERDEVICEADDED && open_controllers) open_controllers();
    std::lock_guard<std::timed_mutex> lock(mutex);
    if (ready) spo_handle_sdl_event(&e);
}

// GL thread, right before the buffer swap.
void frame(SDL_Window* window) {
    if (!ready) return;
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    static bool failed = false;
    {
        std::lock_guard<std::timed_mutex> lock(mutex);
        if (!ready) return;
        if (shutdown_requested) {
            if (spo_config_dirty()) spo_config_save();
            spo_shutdown();
            ready = false;
            log("Overlay: shut down\n");
            {
                std::lock_guard<std::mutex> signal(done_mutex);
                done = true;
            }
            done_cv.notify_all();
            return;
        }
        const spo_result result = spo_frame(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h));
        if (result != SPO_OK && !failed) {
            failed = true;
            log("Overlay: frame failed (error %d)\n", int(result));
        }
    }
    if (save_pending.exchange(false)) {
        std::lock_guard<std::timed_mutex> lock(mutex);
        if (ready && spo_config_dirty() && spo_config_save() != SPO_OK)
            log("Overlay: cannot save settings (error %d)\n", int(spo_last_error()));
    }
}

} // namespace overlay
#endif

// Call on the thread that owns SDL's events.
void poll_quit() {
#ifdef PORT_HAS_OVERLAY
    starlet::host::poll_events([](const SDL_Event& e) { overlay::event(e); });
#else
    starlet::host::poll_events();
#endif
    if (starlet::host::quit_requested()) starlet::host::exit_now(0);
}

void write_ppm(const std::string& path, const std::vector<std::uint8_t>& rgba, int width, int height);

class StarletRenderer final : public GxRenderer {
public:
    explicit StarletRenderer(sg::GlesRenderer& r, int efb_height) : r_(r), efb_height_(efb_height) {}
    // GCRT_EFB_DUMP=DIR writes the EFB before every 120th display copy.
    std::string efb_dump;
    unsigned copies = 0;
    void draw(const sg::State& state, const sg::Draw& d, sg::MemoryReader& memory) override {
        try {
            r_.draw_direct(state, d, memory, sg::TextureCmprModel::gx_candidate_v1);
        } catch (const std::exception& e) {
            // A draw Starlet rejects is skipped, and the first of each kind logged with its state. A failed GL context ends
            // the run.
            static const bool strict = std::getenv("GCRT_GX_STRICT") != nullptr;
            const bool fatal_error = r_.failed();
            if (rejected_[e.what()]++ && !strict && !fatal_error) return;
            log("draw failed: %s\n", e.what());
            log("  xf channels %u: %08x %08x %08x %08x, texgens %u, normal mode %u, matrix %u\n", state.xf(0x1009),
                state.xf(0x100e), state.xf(0x100f), state.xf(0x1010), state.xf(0x1011), state.xf(0x103f),
                unsigned(d.layout.normal.mode), state.matrix_index(0));
            for (unsigned l = 0; l < 8; ++l)
                log("  light %u: color %08x pos %08x %08x %08x\n", l,
                    state.xf(static_cast<std::uint16_t>(0x603 + l * 16)),
                    state.xf(static_cast<std::uint16_t>(0x60a + l * 16)),
                    state.xf(static_cast<std::uint16_t>(0x60b + l * 16)),
                    state.xf(static_cast<std::uint16_t>(0x60c + l * 16)));
            for (unsigned map = 0; map < 8; ++map) {
                unsigned base = (map < 4 ? 0x80 : 0xa0) + map % 4;
                log("  map %u: mode0 %06x mode1 %06x image0 %06x even %06x odd %06x image3 %06x tlut %06x\n", map,
                    state.bp(static_cast<std::uint8_t>(base)), state.bp(static_cast<std::uint8_t>(base + 4)),
                    state.bp(static_cast<std::uint8_t>(base + 8)), state.bp(static_cast<std::uint8_t>(base + 12)),
                    state.bp(static_cast<std::uint8_t>(base + 16)), state.bp(static_cast<std::uint8_t>(base + 20)),
                    state.bp(static_cast<std::uint8_t>(base + 24)));
            }
            if (strict || fatal_error) throw;
        }
    }
    void display_copy(const sg::DisplayCopy& plan, std::uint32_t xfb) override {
        if (!efb_dump.empty() && ++copies % 120 == 0) {
            char name[64];
            std::snprintf(name, sizeof name, "/efb-%05u.ppm", copies);
            write_ppm(efb_dump + name, r_.readback(), 640, efb_height_);
            log("efb dump: copy %d,%d %dx%d stride %zu\n", plan.x, plan.y, plan.width, plan.height, plan.stride);
        }
        r_.copy_display(plan, phys(xfb), kRamSize - (xfb & 0x01FFFFFF));
    }
    void texture_copy(const sg::TextureCopy& plan, std::uint32_t address) override {
        static const bool sync = std::getenv("GCRT_COPY_SYNC") != nullptr;
        if (sync) r_.copy_texture(plan, phys(address), kRamSize - (address & 0x01FFFFFF));
        else r_.copy_texture_resident(plan, phys(address), kRamSize - (address & 0x01FFFFFF), address);
    }
    std::uint32_t peek(bool depth, int x, int y) override { return depth ? r_.peek_depth(x, y) : r_.peek_color(x, y); }
    int snapshot_efb() override { return r_.snapshot_efb(); }
    int snapshot_efb(int x, int y, int width, int height) override {
        return r_.snapshot_efb(starlet::gx::EfbRegion{x, y, width, height});
    }
    void release_snapshot(int index) override { r_.release_snapshot(index); }
    bool snapshot_ready(int index) const override { return r_.snapshot_ready(index); }
    bool peek_snapshot(int index, bool depth, int x, int y, std::uint32_t& value) const override {
        return depth ? r_.peek_depth_snapshot(index, x, y, value) : r_.peek_color_snapshot(index, x, y, value);
    }
    std::uint32_t peek_snapshot_wait(int index, bool depth, int x, int y) override {
        r_.select_snapshot(index);
        try {
            const std::uint32_t value = peek(depth, x, y);
            r_.select_snapshot(-1);
            return value;
        } catch (...) {
            r_.select_snapshot(-1);
            throw;
        }
    }
    void wait_snapshot(int index) override { r_.wait_snapshot(index); }
    bool resident_in(std::uint32_t physical, std::uint32_t size) const override {
        return r_.resident_in(phys(physical), size);
    }
    void before_dma(std::uint32_t physical, std::uint32_t size, bool write) override {
        if (write) r_.before_dma_write(phys(physical), size);
        else r_.before_dma_read(phys(physical), size);
    }

private:
    sg::GlesRenderer& r_;
    int efb_height_;
    std::map<std::string, unsigned> rejected_;
};

// on_attach runs on the GX thread before anything else.
class TimedBackend final : public GxBackend {
public:
    explicit TimedBackend(GxBackend* inner) : inner_(inner) {}
    std::function<void()> on_attach;
    void attach() override {
        if (on_attach) on_attach();
    }
    void feed(const std::uint8_t* bytes, std::size_t size) override {
        std::uint64_t t = thread_cpu_ns();
        inner_->feed(bytes, size);
        gx_cpu_ns += thread_cpu_ns() - t;
    }
    std::uint32_t peek(bool depth, int x, int y) override { return inner_->peek(depth, x, y); }
    void poke(bool depth, int x, int y, std::uint32_t v) override { inner_->poke(depth, x, y, v); }
    int snapshot() override { return inner_->snapshot(); }
    int snapshot(int x, int y, int width, int height) override { return inner_->snapshot(x, y, width, height); }
    void release_snapshot(int index) override { inner_->release_snapshot(index); }
    bool snapshot_ready(int index) const override { return inner_->snapshot_ready(index); }
    bool peek_snapshot(int index, bool depth, int x, int y, std::uint32_t& value) const override {
        return inner_->peek_snapshot(index, depth, x, y, value);
    }
    std::uint32_t peek_snapshot_wait(int index, bool depth, int x, int y) override {
        return inner_->peek_snapshot_wait(index, depth, x, y);
    }
    void wait_snapshot(int index) override { inner_->wait_snapshot(index); }
    bool resident_in(std::uint32_t physical, std::uint32_t size) const override {
        return inner_->resident_in(physical, size);
    }
    void before_dma(std::uint32_t physical, std::uint32_t size, bool write) override {
        inner_->before_dma(physical, size, write);
    }

private:
    GxBackend* inner_;
};

// The libEGL that SDL loaded, and the display of the context current at construction. Empty without EGL.
struct Egl {
    void* display = nullptr;
    void* (*current_context)() = nullptr;
    unsigned (*make_current)(void* display, void* draw, void* read, void* context) = nullptr;
    Egl() {
        void* library = nullptr;
        for (const char* name : {"libEGL.so.1", "libEGL.so"})
            if ((library = dlopen(name, RTLD_NOW | RTLD_NOLOAD)) != nullptr) break;
        if (!library) return;
        const auto current_display = reinterpret_cast<void* (*)()>(dlsym(library, "eglGetCurrentDisplay"));
        current_context = reinterpret_cast<decltype(current_context)>(dlsym(library, "eglGetCurrentContext"));
        make_current = reinterpret_cast<decltype(make_current)>(dlsym(library, "eglMakeCurrent"));
        if (current_display && current_context && make_current) display = current_display();
    }
};

struct Display {
    SDL_Window* window = nullptr;
    SDL_GLContext gl = nullptr;
    std::optional<Egl> egl;
    Display(const char* title, bool windowed) {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0)
            fatal("SDL_Init: %s", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        Uint32 flags = SDL_WINDOW_OPENGL | (windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
        window = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, windowed ? 640 : 0,
                                  windowed ? 480 : 0, flags);
        if (window) gl = SDL_GL_CreateContext(window);
        if (!gl) fatal("cannot create an OpenGL ES 3.1 context: %s", SDL_GetError());
        if (SDL_GL_SetSwapInterval(1) != 0) log("Display: no vsync (%s)\n", SDL_GetError());
    }
    // A second context, for a presentation thread; the renderer's own then runs without the window.
    SDL_GLContext presenter() {
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
        SDL_GLContext shared = SDL_GL_CreateContext(window);
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        if (shared) SDL_GL_SetSwapInterval(1);
        egl.emplace();
        if (shared && bind_without_window()) return shared;
        log("Display: no presentation thread (%s)\n", SDL_GetError());
        SDL_GL_MakeCurrent(window, gl);
        if (shared) SDL_GL_DeleteContext(shared);
        return nullptr;
    }
    // For the renderer's context, once presenter() made one for the window.
    bool bind_without_window() const {
        if (SDL_GL_MakeCurrent(nullptr, gl) != 0) return false;
        // SDL's Wayland backend binds no context without a window and still reports success.
        if (!egl->display || egl->current_context()) return true;
        return egl->make_current(egl->display, nullptr, nullptr, gl) != 0;
    }
};

// A write that does not fit Starlet's 120 ms ring is dropped, which bounds the latency when the game runs ahead.
struct Audio {
    starlet::host::AudioOutput output;
    bool reported = false;
    std::uint64_t opened = 0, last_push = 0, last_cpu = 0, short_frames = 0;
    struct Silence {
        std::uint64_t first = 0, last = 0, frames = 0, late_ns = 0, away_ns = 0, cpu_ns = 0;
        Stall stall;
    } silence;
    static constexpr unsigned kSilenceLines = 10;
    static constexpr std::uint64_t kSilenceOver = 250000000, kWindow = 30000000000;
    struct Window {
        std::uint64_t start = 0, level_sum = 0, pushes = 0;
        std::uint64_t late_requests_before = 0, late_us_before = 0;
        unsigned silences = 0;
        int level_low = INT_MAX;
    } window;

    int push(const std::int16_t* samples, std::size_t frames, unsigned rate) {
        if (!output.is_open() || output.sample_rate() != rate) {
            output.close();
            output.open_push(rate);
            if (const std::string error = output.device_error(); !error.empty() && !reported) {
                log("Audio: %s\n", error.c_str());
                reported = true;
            }
            opened = last_push = now_ns();
            last_cpu = thread_cpu_ns();
            short_frames = 0;
            window = {};
            window.start = opened;
            silence = {};
            take_longest_stall();
        }
        const int queued = static_cast<int>(output.queued());
        output.write(samples, frames);
        account(queued, frames, rate);
        return queued;
    }
    void account(int queued, std::size_t frames, unsigned rate) {
        const std::uint64_t now = now_ns(), cpu = thread_cpu_ns();
        const AudioClock clock = audio_clock();
        const Stall stall = take_longest_stall();
        const auto stats = output.stats();
        const auto ms = [rate](double count) { return count * 1000 / rate; };
        if (stats.underrun_frames != short_frames) {
            if (!silence.frames) silence.first = now;
            silence.last = now;
            silence.frames += stats.underrun_frames - short_frames;
            short_frames = stats.underrun_frames;
        }
        if (silence.frames) {
            if (clock.block_late_ns > silence.late_ns) {
                silence.late_ns = clock.block_late_ns;
                silence.away_ns = now - last_push;
                silence.cpu_ns = cpu - last_cpu;
            }
            if (stall.ns > silence.stall.ns) silence.stall = stall;
            if (now - silence.last > kSilenceOver) {
                if (++window.silences <= kSilenceLines) {
                    log("audio: %.1f ms of silence at %.1f s: block %.1f ms late (%.1f ms after the last, %.1f ms of them running), longest wait %.1f ms (%s)\n",
                        ms(silence.frames), (silence.first - opened) / 1e9, silence.late_ns / 1e6,
                        silence.away_ns / 1e6, silence.cpu_ns / 1e6, silence.stall.ns / 1e6,
                        silence.stall.what ? silence.stall.what : "none");
                }
                silence = {};
            }
        }
        last_push = now;
        last_cpu = cpu;
        window.level_low = std::min(window.level_low, queued);
        window.level_sum += static_cast<std::uint64_t>(queued) + frames;
        ++window.pushes;
        if (now - window.start < kWindow) return;
        log("audio: queue %.1f ms, lowest %.1f ms, clock %+d ppm, %u silences, device late %llu times (%.1f ms), %llu blocks refused in all\n",
            ms(double(window.level_sum) / window.pushes), ms(window.level_low), clock.correction_ppm, window.silences,
            static_cast<unsigned long long>(stats.late_requests - window.late_requests_before),
            (stats.late_request_us - window.late_us_before) / 1e3,
            static_cast<unsigned long long>(stats.dropped_writes));
        window = {};
        window.start = now;
        window.late_requests_before = stats.late_requests;
        window.late_us_before = stats.late_request_us;
    }
};

struct Pads {
    InputScript script;
    gcnav::Controller nav;
    bool navigating = false;
    void (*adjust)(PadState&) = nullptr;
    std::uint64_t start = now_ns();

    // GameCube positions: A south, B west, X east, Y north.
    static starlet::host::GameCubeMapping mapping() {
        using starlet::host::bit;
        using starlet::host::Input;
        starlet::host::GameCubeMapping m;
        m.a = bit(Input::south);
        m.b = bit(Input::west);
        m.x = bit(Input::east);
        m.y = bit(Input::north);
        m.start = bit(Input::start);
        m.z = bit(Input::right_shoulder);
        m.up = bit(Input::dpad_up);
        m.down = bit(Input::dpad_down);
        m.left = bit(Input::dpad_left);
        m.right = bit(Input::dpad_right);
        m.l = bit(Input::left_shoulder) | bit(Input::left_trigger);
        m.r = bit(Input::right_trigger);
        m.trigger_threshold = 24000;
        m.trigger_left = {true, true};
        m.trigger_right = {true, false};
        m.main_stick = {starlet::host::StickResponse::Shape::axial, 3932, false, 32768.f, false, 100};
        m.c_stick = m.main_stick;
        return m;
    }
    std::unique_ptr<starlet::host::Controllers> controllers;
    // SDL's controller state changes only when events are pumped, once per field, so it is not sampled at every SI poll.
    PadState sampled;
    bool have_sample = false;
    void update() {
        sampled = sample();
        have_sample = true;
    }
    PadState read(int port) {
        PadState p;
        p.connected = port == 0;
        if (port != 0) return p;
        if (!have_sample) update();
        p = sampled;
        if (navigating) nav.apply((now_ns() - start) / 1e9, p);
        else if (script.active()) script.apply((now_ns() - start) / 1e9, p);
        if (adjust) adjust(p);
        return p;
    }
    // After SDL_Init, on the thread that pumps SDL's events.
    void open_controllers() {
        if (!controllers)
            controllers = std::make_unique<starlet::host::Controllers>(1, [](const char* line) { log("%s\n", line); });
        controllers->update();
    }
    PadState sample() {
        PadState p;
        p.connected = true;
        open_controllers();
#ifdef PORT_HAS_OVERLAY
        if (overlay::captured()) return p;
#endif
        static const starlet::host::GameCubeMapping layout = mapping();
        const auto pad = starlet::host::to_gamecube(controllers->state(0), layout);
        std::uint16_t b = pad.buttons;
        p.stick_x = static_cast<std::uint8_t>(128 + pad.stick_x);
        p.stick_y = static_cast<std::uint8_t>(128 + pad.stick_y);
        p.cstick_x = static_cast<std::uint8_t>(128 + pad.substick_x);
        p.cstick_y = static_cast<std::uint8_t>(128 + pad.substick_y);
        p.trigger_l = pad.trigger_left;
        p.trigger_r = pad.trigger_right;
        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        if (keys[SDL_SCANCODE_RETURN]) b |= PAD_START;
        if (keys[SDL_SCANCODE_Z]) b |= PAD_A;
        if (keys[SDL_SCANCODE_X]) b |= PAD_B;
        if (keys[SDL_SCANCODE_C]) b |= PAD_X;
        if (keys[SDL_SCANCODE_V]) b |= PAD_Y;
        if (keys[SDL_SCANCODE_D]) b |= PAD_Z;
        if (keys[SDL_SCANCODE_LEFT]) p.stick_x = 28;
        if (keys[SDL_SCANCODE_RIGHT]) p.stick_x = 228;
        if (keys[SDL_SCANCODE_UP]) p.stick_y = 228;
        if (keys[SDL_SCANCODE_DOWN]) p.stick_y = 28;
        p.buttons = b;
        return p;
    }
};

void write_ppm(const std::string& path, const std::vector<std::uint8_t>& rgba, int width, int height) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", width, height);
    std::vector<std::uint8_t> row(static_cast<std::size_t>(width) * 3);
    for (int y = height - 1; y >= 0; --y) { // readback rows run bottom to top
        const std::uint8_t* src = rgba.data() + static_cast<std::size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x) {
            row[x * 3] = src[x * 4];
            row[x * 3 + 1] = src[x * 4 + 1];
            row[x * 3 + 2] = src[x * 4 + 2];
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
}

#ifdef GCRT_WITH_GCBE
void draw_progress(SDL_Window* window, double fraction) {
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.02f, 0.02f, 0.05f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    const int bw = w * 3 / 5, bh = std::max(8, h / 40), x = (w - bw) / 2, y = (h - bh) / 2;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, bw, bh);
    glClearColor(0.15f, 0.15f, 0.2f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor(x, y, static_cast<int>(bw * std::clamp(fraction, 0.0, 1.0)), bh);
    glClearColor(0.3f, 0.75f, 0.35f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    SDL_GL_SwapWindow(window);
}

std::string shipped_file(const char* name) {
    const std::string list = exe_dir() + name;
    return access(list.c_str(), R_OK) == 0 ? list : std::string();
}

// While the card still writes a new cache, the game's disc reads wait for it and the sound stops.
void finish_cache_writes(const std::string& cache) {
    const int folder = open(cache.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (folder < 0) return;
    const std::uint64_t start = now_ns();
    if (syncfs(folder) == 0) log("Cache written in %.0f ms\n", (now_ns() - start) / 1e6);
    close(folder);
}

// Builds the listed programs the cache lacks behind a progress bar. Beside the running game a Mali link stalls the GL
// thread, and draws whose program isn't built are skipped. Unlisted programs then build in the background.
// Returns whether it built any.
bool prepare_programs(sg::GlesRenderer& renderer, SDL_Window* window) {
    auto s = renderer.program_builder();
    while (s.running && !s.planned) {
        SDL_Delay(10);
        s = renderer.program_builder();
    }
    const bool build = s.running && s.to_build;
    if (build) {
        const std::uint64_t start = now_ns();
        log("Preparing %zu shaders\n", s.to_build);
        for (; s.running && !s.lists_done; s = renderer.program_builder()) {
            poll_quit();
            draw_progress(window, double(s.finished) / double(s.to_build));
            SDL_Delay(30);
        }
        log("Prepared %zu shaders in %.1f s (%zu failed)\n", s.built + s.internal_built, (now_ns() - start) / 1e9,
            s.failed);
    }
    renderer.build_programs_in_background();
    return build;
}

// Empty when one is missing or unreadable: the game's thread then translates each module when it links it.
std::vector<gcbe::PlacedModule> read_placed_modules(starlet::disc::GameVolume& volume,
                                                    const std::vector<gcr::ModuleFile>& files, const GameInfo& game) {
    std::vector<gcbe::PlacedModule> modules;
    for (const ModulePlace& place : game.modules) {
        const auto file =
            std::find_if(files.begin(), files.end(), [&](const gcr::ModuleFile& f) { return f.path == place.file; });
        std::string error = "not on the disc";
        gcbe::PlacedModule module{{}, place.address, place.bss};
        if (file == files.end() || !gcr::read_module(volume, *file, module.rel, error)) {
            log("%s: modules not prepared: %s: %s\n", game.title, place.file, error.c_str());
            return {};
        }
        modules.push_back(std::move(module));
    }
    return modules;
}

// Uses cache/<ID>.gcbe if this translator made it from this disc's executable; otherwise translates now.
bool translated_program(SDL_Window* window, const GameInfo& game, const std::string& disc_path,
                        const std::string& cache, Program& program, bool& translated, std::string& error) {
    const std::uint64_t opened = now_ns();
    std::array<std::uint8_t, 0x440> header;
    std::vector<std::uint8_t> dol;
    std::vector<gcr::ModuleFile> module_files;
    try {
        auto image = starlet::disc::open_disc_image(disc_path);
        starlet::disc::GameVolume volume(*image);
        header = volume.boot();
        dol = volume.main_dol();
        if (!game.symbols) module_files = gcr::module_files(volume);
    } catch (const starlet::disc::DiscError& e) {
        error = e.what();
        return false;
    }
    std::uint8_t sha1[20];
    gcbe::Request request;
    request.module_key = gcr::module_key(module_files);
    if (game.symbols) request.symbols = game.symbols;
    if (game.config) request.config = game.config;
    request.layout = shipped_file("layout.list");
    gcbe::source_sha1(dol, request, sha1);
    const std::string path = cache + "/" + std::string(reinterpret_cast<const char*>(header.data()), 6) + ".gcbe";
    const bool cached = gcbe_cache_valid(path.c_str(), sha1, game.symbols ? 0 : GCBE_FLAG_DISCOVERED);
    log("%s: translation cache %s in %.0f ms\n", game.title, cached ? "valid" : "stale", (now_ns() - opened) / 1e6);
    gcbe::enable_module_translation(path + ".modules");
    if (!cached) {
        std::vector<gcbe::PlacedModule> modules;
        if (!module_files.empty()) {
            try {
                auto image = starlet::disc::open_disc_image(disc_path);
                starlet::disc::GameVolume volume(*image);
                request.module_entries = gcr::module_entries(volume, module_files);
                modules = read_placed_modules(volume, module_files, game);
            } catch (const starlet::disc::DiscError& e) {
                error = e.what();
                return false;
            }
        }
        std::size_t module_bytes = 0;
        for (const auto& module : modules) module_bytes += module.rel.size();
        const double dol_share = double(dol.size()) / double(dol.size() + module_bytes);
        request.dol_bytes = std::move(dol);
        request.out = path;
        request.bad_layout = [&](const std::string& why) { log("%s: no code layout: %s\n", game.title, why.c_str()); };
        request.options.zero_mem = memory_zero_based();
        std::atomic<double> progress{0};
        std::atomic<bool> finished{false};
        bool ok = false;
        std::string failure;
        gcbe::Stats stats;
        const std::uint64_t start = now_ns();
        std::thread worker([&] {
            ok = gcbe::translate_files(
                request, stats,
                [&](std::size_t done, std::size_t total) {
                    progress = dol_share * double(done) / double(std::max<std::size_t>(1, total));
                },
                failure);
            std::string problem;
            if (ok &&
                !gcbe::prepare_modules(modules, [&](double f) { progress = dol_share + (1 - dol_share) * f; }, problem))
                log("%s: modules not prepared: %s\n", game.title, problem.c_str());
            finished = true;
        });
        while (!finished) {
            poll_quit();
            draw_progress(window, progress);
            SDL_Delay(16);
        }
        worker.join();
        if (!ok) {
            error = "cannot translate the game's code: " + failure;
            return false;
        }
        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
        translated = true;
        log("%s: translated %zu functions (%zu KiB of code) in %.1f s, peak RSS %ld MiB\n", game.title, stats.functions,
            stats.code_bytes / 1024, (now_ns() - start) / 1e9, usage.ru_maxrss / 1024);
    }
    char message[256];
    gcbe_program* loaded = gcbe_load(path.c_str(), message, sizeof message);
    if (!loaded) {
        error = message;
        return false;
    }
    if (std::getenv("GCBE_PERFMAP")) gcbe_write_perf_map(loaded);
    program = {gcbe_functions(loaded), gcbe_function_count(loaded), gcbe_dol_hash(loaded)};
    sampler_add_functions(program.functions, program.count);
    sampler_add_functions(gcbe_parts(loaded), gcbe_part_count(loaded));
    return true;
}
#endif

// The guest thread limits the speed: in NSMBW on an H700 it waited for a core 3-4% of the time, and 2.5% with this. New
// threads inherit the priority, so call it once the others exist.
void raise_guest_priority() { setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), -5); }

} // namespace

int run_frontend(const GameInfo& game, int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr,
                     "usage: %s DISC SAVES SHADER_CACHE [--seconds S] [--capture DIR] [--capture-every N] "
                     "[--windowed] [--input SCRIPT] [--nav PLAN [--nav-record FILE]] [--profile]\n",
                     argv[0]);
        return 2;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    handle_quit();
    std::string disc = argv[1], saves = argv[2], cache = argv[3], capture;
    double seconds = 0;
    unsigned capture_every = 60;
    bool windowed = false, profile = false;
    double profile_from = 0; // seconds before sampling starts
    bool profile_gx = false; // sample the GX thread instead of the guest
    bool profile_gl = false; // sample Starlet's GL submission thread
    bool no_draw = false;
    unsigned draw_rate = game.draw_rate;
    Pads pads;
    pads.adjust = game.pad;
    for (int n = 4; n < argc; ++n) {
        std::string a = argv[n];
        auto value = [&]() -> std::string { return n + 1 < argc ? argv[++n] : ""; };
        if (a == "--seconds") seconds = std::atof(value().c_str());
        else if (a == "--capture") capture = value();
        else if (a == "--capture-every") capture_every = static_cast<unsigned>(std::atoi(value().c_str()));
        else if (a == "--windowed") windowed = true;
        else if (a == "--profile") profile = true;
        else if (a == "--profile-from") {
            profile = true;
            profile_from = std::atof(value().c_str());
        } else if (a == "--profile-gx") {
            profile = true;
            profile_gx = true;
        } else if (a == "--profile-gl") {
            profile = true;
            profile_gl = true;
        } else if (a == "--input") {
            std::string error;
            if (!pads.script.parse(value(), error)) fatal("%s", error.c_str());
        } else if (a == "--env") {
            const std::string kv = value();
            const auto eq = kv.find('=');
            if (eq == std::string::npos) fatal("--env needs NAME=VALUE");
            setenv(kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str(), 1);
        } else if (a == "--no-draw") {
            no_draw = true;
        } else if (a == "--draw-rate") {
            draw_rate = static_cast<unsigned>(std::atoi(value().c_str()));
        } else if (a == "--nav") {
            std::string error;
            if (!pads.nav.load(value(), error)) fatal("%s", error.c_str());
            pads.navigating = true;
        } else if (a == "--nav-record") {
            const std::string path = value();
            if (!pads.nav.record(path)) fatal("cannot write %s", path.c_str());
        } else fatal("unknown option %s", a.c_str());
    }
    if (const char* v = std::getenv("GCRT_VERBOSE")) verbosity = std::atoi(v);
    if (pads.navigating)
        pads.nav.on_exit([profile, capture](int status) {
            log("nav: plan ended with status %d\n", status);
            if (profile) {
                sampler_report(40);
                if (!capture.empty()) sampler_dump(capture + "/samples.txt");
            }
            starlet::host::exit_now(status);
        });
    mkdir(saves.c_str(), 0755);
    mkdir(cache.c_str(), 0755);
#ifdef PORT_HAS_OVERLAY
    overlay::open_controllers = [&pads] { pads.open_controllers(); };
#endif

    Display display(game.title, windowed);
    log("%s: GL renderer %s, %s\n", game.title, glGetString(GL_RENDERER), glGetString(GL_VERSION));
    int width = 0, height = 0;
    SDL_GL_GetDrawableSize(display.window, &width, &height);
    log("Display: %dx%d\n", width, height);
    // Before the renderer takes the GL context to its submission thread.
    Program program = game.program;
    bool translated = false;
#ifdef GCRT_WITH_GCBE
    if (!program.functions) {
        std::string error;
        if (!translated_program(display.window, game, disc, cache, program, translated, error)) {
            log("%s: %s\n", game.title, error.c_str());
            return 1;
        }
    }
#endif
    if (!program.functions) {
        log("%s: no game code\n", game.title);
        return 1;
    }

    sg::GlesLimits limits;
    limits.efb.height = game.efb_height;
    if (game.queued_tasks) limits.queued_tasks = game.queued_tasks;
    limits.direct.shading = std::getenv("GCRT_SHADING_EXACT") ? sg::DirectShading::exact : sg::DirectShading::fast;
    // Recompiled code writes guest RAM without telling the renderer.
    limits.direct.stamp_resident_copies = true;
    // Token handlers test single pixels (Sunshine: Mario's visibility marker, the sun's depth).
    limits.direct.snapshot_scale = 1;
    limits.direct.program_cache = cache;
    limits.direct.program_lists = {cache + "/programs.list"};
    if (const std::string shipped = shipped_file("programs.list"); !shipped.empty())
        limits.direct.program_lists.push_back(shipped);
    static sg::GlesRenderer renderer(limits);
    // Read back on the GL thread, before the image is swapped out.
    static std::mutex capture_mutex;
    static std::string capture_path;
    renderer.set_swap([&display, &game] {
#ifdef PORT_HAS_OVERLAY
        overlay::init(game.title,
                      game.overlay_ready); // for GCRT_GL_INLINE, where no submission thread bound the context
        overlay::frame(display.window);
#endif
        std::string path;
        {
            std::lock_guard<std::mutex> lock(capture_mutex);
            path.swap(capture_path);
        }
        if (!path.empty()) {
            int w = 0, h = 0;
            SDL_GL_GetDrawableSize(display.window, &w, &h);
            std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glPixelStorei(GL_PACK_ROW_LENGTH, 0);
            glPixelStorei(GL_PACK_SKIP_ROWS, 0);
            glPixelStorei(GL_PACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
            write_ppm(path, rgba, w, h);
        }
        SDL_GL_SwapWindow(display.window);
    });
    const bool built = prepare_programs(renderer, display.window);
    if (translated || built) finish_cache_writes(cache);
    static StarletRenderer adapter(renderer, game.efb_height);
    if (const char* d = std::getenv("GCRT_EFB_DUMP")) adapter.efb_dump = d;
    StarletOptions gx;
    gx.efb_height = game.efb_height;
    gx.merge_primitives = true;
    gx.skip_draws = no_draw;
    gx.draw_rate = draw_rate;
    if (draw_rate) log("GX: at most %u frames drawn per second\n", draw_rate);
    static TimedBackend backend(starlet_backend(&adapter, gx));
    // GCRT_GX_INLINE=1 decodes on the guest thread, GCRT_GL_INLINE=1 makes the GL calls there or on the GX thread.
    const bool gx_thread = !std::getenv("GCRT_GX_INLINE");
    const bool present_thread =
        game.present_thread && !std::getenv("GCRT_GL_INLINE") && !std::getenv("GCRT_PRESENT_INLINE");
    const SDL_GLContext presenter = present_thread ? display.presenter() : nullptr;
    auto submission = [&display, &game, presenter] {
        if (std::getenv("GCRT_GL_INLINE")) return;
        if (presenter)
            renderer.start_presentation([&display, presenter] { SDL_GL_MakeCurrent(display.window, presenter); },
                                        [&display] { SDL_GL_MakeCurrent(display.window, nullptr); });
        renderer.start_submission([] {},
                                  [&display, &game, presenter] {
                                      if (presenter) display.bind_without_window();
                                      else SDL_GL_MakeCurrent(display.window, display.gl);
#ifdef PORT_HAS_OVERLAY
                                      if (!presenter) overlay::init(game.title, game.overlay_ready);
#endif
                                      if (!gl_known) {
                                          gl_pthread = pthread_self();
                                          pthread_getcpuclockid(gl_pthread, &gl_clock);
                                          gl_known = true;
                                      }
                                  },
                                  [&display] { SDL_GL_MakeCurrent(display.window, nullptr); });
    };
    if (gx_thread) {
        SDL_GL_MakeCurrent(display.window, nullptr);
        backend.on_attach = [submission, &display] {
            if (std::getenv("GCRT_GL_INLINE")) SDL_GL_MakeCurrent(display.window, display.gl);
            renderer.adopt_thread();
            submission();
        };
    } else {
        if (!std::getenv("GCRT_GL_INLINE")) SDL_GL_MakeCurrent(display.window, nullptr);
        submission();
    }

    static Audio audio;
    BootOptions options;
    options.disc = disc;
    options.program = program;
    options.saves = saves;
    options.retrace_wait = game.retrace_wait;
    options.gx = &backend;
    options.gx_thread = gx_thread;
    options.audio = [](const std::int16_t* s, std::size_t frames, unsigned rate) {
        return audio.push(s, frames, rate);
    };
    options.pads = [&pads](int port) { return pads.read(port); };
    options.motor = [&pads](int port, bool on) {
        if (pads.controllers) pads.controllers->motor(static_cast<unsigned>(port), on);
    };

    struct Stats {
        std::uint64_t wall = now_ns(), cpu = thread_cpu_ns(), gx = 0, copies = 0, drawn = 0, fields = 0,
                      process = process_cpu_ns();
        IdleTime idle = idle_time();
        std::uint64_t gl = gl_cpu_ns();
        sg::GlesStats gles;
        std::uint64_t faults = 0;
        std::uint64_t start = now_ns();
        unsigned captures = 0;
    };
    static Stats stats;
    static bool sampling = false;
    options.retrace = [&, seconds, capture, capture_every, profile, profile_from, profile_gx,
                       profile_gl](std::uint32_t xfb, std::uint64_t field) {
        if (profile && !sampling && now_ns() - stats.start >= static_cast<std::uint64_t>(profile_from * 1e9)) {
            // The sampler follows the thread that starts it.
            if (profile_gl && gl_known) sampler_start_thread(gl_pthread, 1000);
            else if (profile_gx && gx_thread) gx_post([] { sampler_start(1000); });
            else sampler_start(1000);
            sampling = true;
        }
        if (static bool raised = false; !raised) {
            raised = true;
            raise_guest_priority();
        }
        poll_quit();
        pads.update();
        if (game.retrace) game.retrace(field);
        gx_flush();
        if (!capture.empty() && field % capture_every == 0) {
            char name[64];
            std::snprintf(name, sizeof name, "/frame-%05llu.ppm", static_cast<unsigned long long>(field));
            std::lock_guard<std::mutex> lock(capture_mutex);
            capture_path = capture + name;
            ++stats.captures;
        }
        int dw = 0, dh = 0;
        SDL_GL_GetDrawableSize(display.window, &dw, &dh);
        // On the renderer's thread, after the commands queued so far.
        gx_post([vi_xfb = xfb, dw, dh] {
            std::uint64_t t = thread_cpu_ns();
            const std::uint32_t xfb = shown_xfb(vi_xfb);
            int w = 0, h = 0;
            std::size_t stride = 0;
            if (xfb_info(xfb, w, h, stride)) {
                sg::FramebufferView view{
                    {phys(xfb), (static_cast<std::size_t>(h) - 1) * stride + static_cast<std::size_t>(w) * 2},
                    static_cast<unsigned>(w),
                    static_cast<unsigned>(h),
                    stride};
                renderer.present_framebuffer(view, dw, dh);
            } else {
                renderer.present_framebuffer({}, dw, dh, true);
            }
            gx_cpu_ns += thread_cpu_ns() - t;
        });
        // Fields between new display copies, as the screen shows them.
        static std::uint64_t paced_copies = 0, paced_field = 0;
        static unsigned slowest = 0, late = 0, paced = 0;
        if (const std::uint64_t copies = gx_stats().display_copies; copies != paced_copies) {
            if (paced_field) {
                const unsigned span = static_cast<unsigned>(field - paced_field);
                slowest = std::max(slowest, span);
                late += span > 2;
                ++paced;
            }
            paced_copies = copies;
            paced_field = field;
        }
        std::uint64_t now = now_ns();
        if (now - stats.wall >= 5000000000ull) {
            if (paced)
                log("pacing: slowest frame %u fields (%.1f fps), %u of %u frames over 2 fields\n", slowest,
                    60.0 / std::max(1u, slowest), late, paced);
            slowest = late = paced = 0;
            const auto& s = gx_stats();
            std::uint64_t cpu = thread_cpu_ns();
            double secs = (now - stats.wall) / 1e9;
            double frames = static_cast<double>(s.display_copies - stats.copies);
            const std::uint64_t gx_now = gx_cpu_ns;
            double gx_ms = (gx_now - stats.gx) / 1e6;
            double guest_ms = (cpu - stats.cpu) / 1e6 - (gx_thread ? 0.0 : gx_ms);
            const std::uint64_t process = process_cpu_ns();
            const double process_ms = (process - stats.process) / 1e6;
            const IdleTime idle = idle_time();
            const double idle_ms = (idle.total_ns - stats.idle.total_ns) / 1e6,
                         idle_gx_ms = (idle.gx_busy_ns - stats.idle.gx_busy_ns) / 1e6;
            const std::uint64_t gl = gl_cpu_ns();
            const sg::GlesStats r = renderer.stats();
            const double f = frames ? frames : 1.0;
            log("perf: %.1f fps (%.1f drawn), %.1f fields/s; per frame: guest thread %.2f ms, GX %.2f ms (%s), GL thread %.2f ms, guest idle "
                "%.2f ms (%.2f while GX busy); process %.2f ms; draws %llu\n",
                frames / secs, (s.drawn_frames - stats.drawn) / secs, (field - stats.fields) / secs,
                frames ? guest_ms / frames : 0.0, frames ? gx_ms / frames : 0.0,
                gx_thread ? "own thread" : "guest thread", (gl - stats.gl) / 1e6 / f, frames ? idle_ms / frames : 0.0,
                frames ? idle_gx_ms / frames : 0.0, frames ? process_ms / frames : 0.0,
                static_cast<unsigned long long>(s.draws));
            const auto& d = r.direct;
            const auto& o = stats.gles.direct;
            log("gl: per frame %.0f draws (%.0f batched, %.0f culled) in %.0f GL draw calls, %.1f segments, %.0f KB vertices, %.0f uniform blocks, "
                "%.1f texture uploads, %.1f texture copies (%.1f invalidations), %.1f EFB peeks "
                "(%.1f live, %.1f waited), %.1f shader compiles, %.1f format conversions; geometry %.0f hits, %.0f misses, %.0f KB compared; "
                "%.1f RAM write faults\n",
                (d.draws - o.draws) / f, (d.batched_draws - o.batched_draws) / f, (d.culled_draws - o.culled_draws) / f,
                (d.submissions - o.submissions) / f, (d.segments - o.segments) / f,
                (d.vertex_bytes - o.vertex_bytes) / 1024.0 / f, (d.uniform_blocks - o.uniform_blocks) / f,
                (d.texture_uploads - o.texture_uploads) / f, (r.texture_copies - stats.gles.texture_copies) / f,
                (r.invalidations - stats.gles.invalidations) / f, (r.peeks - stats.gles.peeks) / f,
                (r.live_peeks - stats.gles.live_peeks) / f, (r.peek_waits - stats.gles.peek_waits) / f,
                (r.shader_compiles - stats.gles.shader_compiles) / f,
                (r.format_conversions - stats.gles.format_conversions) / f,
                (r.direct.geometry_hits - stats.gles.direct.geometry_hits) / f,
                (r.direct.geometry_misses - stats.gles.direct.geometry_misses) / f,
                (r.direct.geometry_validated_bytes - stats.gles.direct.geometry_validated_bytes) / 1024.0 / f,
                (ram_tracking_faults() - stats.faults) / f);
            if (const auto misses = r.region_misses - stats.gles.region_misses)
                log("snapshots: %.2f reads per frame outside the read-back region\n", misses / f);
            if (const auto unready = r.direct.unready_draws - stats.gles.direct.unready_draws)
                log("unready: %llu draws skipped while their program built\n",
                    static_cast<unsigned long long>(unready));
            if (const auto links = r.direct.fallback_links - stats.gles.direct.fallback_links)
                log("programs: %llu linked on the GL thread after their draws waited (longest link %llu ms)\n",
                    static_cast<unsigned long long>(links),
                    static_cast<unsigned long long>(r.direct.fallback_link_max_ms));
            static GxSyncStats last_sync;
            const GxSyncStats sync = gx_sync_stats();
            if (sync.snapshot_tokens != last_sync.snapshot_tokens)
                log("sync: per frame %.1f snapshot tokens (%.1f forced, %.1f late), %.1f snapshot peeks (%.1f waited)\n",
                    (sync.snapshot_tokens - last_sync.snapshot_tokens) / f,
                    (sync.forced_tokens - last_sync.forced_tokens) / f, (sync.late_tokens - last_sync.late_tokens) / f,
                    (sync.snapshot_peeks - last_sync.snapshot_peeks) / f,
                    (sync.waited_peeks - last_sync.waited_peeks) / f);
            last_sync = sync;
            stats = {now,  cpu, gx_now, s.display_copies,      s.drawn_frames, field,         process,
                     idle, gl,  r,      ram_tracking_faults(), stats.start,    stats.captures};
        }
        if (seconds > 0 && now - stats.start >= static_cast<std::uint64_t>(seconds * 1e9)) {
            if (profile) {
                sampler_report(40);
                if (!capture.empty()) sampler_dump(capture + "/samples.txt");
            }
            log("%s: stopping after %.0f s\n", game.title, seconds);
            starlet::host::exit_now(0);
        }
    };
    std::string error;
    pads.start = now_ns();
    boot(options, error);
    log("%s: %s\n", game.title, error.c_str());
    return 1;
}

} // namespace gcrt
