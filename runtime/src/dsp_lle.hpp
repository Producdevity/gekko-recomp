// Dolphin's DSP LLE interpreter running the game's own microcode, in builds with GC_DSP_LLE. The CPU thread steps it to
// the guest time of each DSP register access and every 250 us.
// GCRT_DSP_LLE=DIR               the directory with dsp_rom.bin and dsp_coef.bin
// GCRT_DSP_COMPARE=FILE          also runs the host model on the same input, and writes a line per render command
// GCRT_DSP_PROBE=PC,...          with the comparison: compares data memory at these PCs, in step with the model's
//                                checkpoints, and copies the LLE's into the model so a difference shows where it starts
// GCRT_DSP_PROBE_VOICE=PC        the per-voice one
// GCRT_DSP_PROBE_LINES=N         caps the report (500)
// GCRT_DSP_LLE_WATCH=PC,...      logs when the DSP reaches these PCs
// GCRT_DSP_LLE_TRACE=1           logs mails and interrupts; 2 adds DMA
// GCRT_DSP_LLE_DUMP=DIR          saves each uploaded microcode
#pragma once

#include <cstdint>
#include <functional>
#include <memory>

namespace gcrt {

class DspLle {
public:
    virtual ~DspLle() = default;
    // Up to the current guest time.
    virtual void advance() = 0;
    virtual void write_mail_high(std::uint16_t) = 0;
    virtual void write_mail_low(std::uint16_t) = 0;
    // With the valid bit.
    virtual std::uint32_t cpu_mailbox() = 0;
    // Reading the low half takes the mail.
    virtual std::uint16_t read_mail_high() = 0;
    virtual std::uint16_t read_mail_low() = 0;
    // Reset, external interrupt, halt and init.
    virtual std::uint16_t write_control(std::uint16_t) = 0;
    virtual std::uint16_t read_control() = 0;

    // The model's outputs for the comparison.
    virtual bool comparing() const = 0;
    virtual void model_mail(std::uint32_t mail, bool interrupt) = 0;
    virtual void model_interrupt() = 0;
    virtual void model_dma(std::uint32_t address, const std::uint16_t* words, std::uint32_t count) = 0;
    virtual void model_checkpoint(std::uint16_t* dram) = 0;
    virtual void finish() = 0;
};

// Bits of the CPU's DSP control register that belong to the DSP.
constexpr std::uint16_t kDspLleControlMask = 0x0C07;

// nullptr when the ROM is missing.
std::unique_ptr<DspLle> create_dsp_lle(const char* rom_dir, const char* compare_path, std::function<void()> interrupt);

} // namespace gcrt
