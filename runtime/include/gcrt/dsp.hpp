#pragma once

namespace gcrt {

// Writes what the recorder or the comparison still holds; for a quick exit.
void dsp_finish();
// The DSP renders on the guest thread at each mail: virtual time, recording, LLE.
bool dsp_renders_inline();
// Waits for ReverbHiExp loops still running on the reverb worker.
void reverb_join();

} // namespace gcrt
