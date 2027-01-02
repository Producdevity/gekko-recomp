#pragma once

#include "starlet/card/card.hpp"
#include "starlet/ios/ios.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace gcrt {

// What the display reads of the XFB, at its physical address. Without a size the game hasn't set one yet.
struct ViPicture {
    std::uint32_t address = 0;
    int width = 0, height = 0;
};
// Guest thread.
ViPicture vi_picture();
// Any thread: vi_picture's height.
int vi_lines();
// Runs on the guest thread at each display interrupt: vi_picture's address and a running field count.
using RetraceHook = std::function<void(std::uint32_t framebuffer, std::uint64_t field)>;
void vi_init(RetraceHook, std::uint32_t retrace_wait = 0, bool pal = false);
void vi_guest_idle(); // delivers a held retrace if the guest has come to wait for it

struct PadState {
    bool connected = false;
    std::uint16_t buttons = 0; // PadButton bits (input.hpp)
    std::uint8_t stick_x = 128, stick_y = 128, cstick_x = 128, cstick_y = 128;
    std::uint8_t trigger_l = 0, trigger_r = 0;
};
using PadSource = std::function<PadState(int port)>;
using PadMotor = std::function<void(int port, bool on)>; // on changes, from the guest thread
void si_init(PadSource, PadMotor = {});

// A Wii Remote without an extension.
namespace remote = starlet::ios::remote;
using RemoteState = starlet::ios::Remote;
using RemoteSource = std::function<RemoteState(int remote)>;
// A pad standing in for a remote; sideways has its d-pad on the left.
enum class RemoteHold { upright, sideways };
RemoteState remote_from_pad(const PadState&, RemoteHold);

bool di_open(const std::string& image_path, std::string& error);
void di_init();
bool disc_read(std::uint64_t offset, void* destination, std::size_t size);
bool disc_is_wii();
std::uint64_t disc_size();
// Wii: the decrypted DATA partition; offset 0 is its boot.bin.
bool partition_read(std::uint64_t offset, void* destination, std::size_t size);
// Null before di_open; the volume is null on a GameCube disc.
starlet::disc::DiscImage* disc_image();
starlet::disc::GameVolume* disc_volume();

// Seconds since 2000-01-01, local time.
std::uint32_t battery_clock();
// Memory card A is a Dolphin GCI folder under saves (empty: no card). A memcard-a.raw found there
// is imported once and renamed memcard-a.raw.imported.
void exi_init(const std::string& saves, starlet::card::Region region);
// Stores unsaved card changes now instead of shortly after the last one.
void memory_cards_flush();

// Returns the frames queued before these, or -1 when nothing plays them.
using AudioSink = std::function<int(const std::int16_t* stereo, std::size_t frames, unsigned rate)>;
void dsp_init(AudioSink);
struct AudioClock {
    std::uint64_t block_late_ns;
    int correction_ppm;
};
AudioClock audio_clock();

} // namespace gcrt
