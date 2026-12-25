#pragma once

namespace gcrt {

// Writes what the recorder or the comparison still holds.
void dsp_finish();
// The DSP renders on the guest thread at each mail.
bool dsp_renders_inline();
// Waits for ReverbHiExp loops still running on the reverb worker.
void reverb_join();

} // namespace gcrt
