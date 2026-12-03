/*
 * Declares SD waveform-preset and touch-calibration storage.
 *
 * Slots 0 through 4 correspond to preset1.wav through preset5.wav on the
 * configured FatFS volume. Each file contains one or more waveform cycles.
 * A separate calibration file stores the display's touch-coordinate mapping.
 */

#ifndef SYNTHSLATE_SYNTH_PRESET_STORE_H
#define SYNTHSLATE_SYNTH_PRESET_STORE_H

#include <stdint.h>

#include "synth_waveform.h"
#include "synth_touch_port.h"

namespace synthslate {

/*
 * Mounts the configured FatFS volume and returns the mount result.
 * Logical drive 2 selects the second partition of SD0 in the 2024.2 platform.
 */
bool synthPresetStoreInitialize();

/*
 * Returns the stored mount result. File operations report their own
 * read/write errors if card availability changes.
 */
bool synthPresetStoreReady();

/*
 * Checks for the WAV file assigned to slot 0..4. Returns true when the
 * volume is mounted, the slot is valid and the file is present.
 */
bool synthPresetExists(uint8_t slot, void *context);

/*
 * Reads a slot into the caller's WavetableData. Supported WAV samples
 * are converted to signed mono values and grouped into 2048-sample frames.
 * Returns true after all frames load. A failed load can leave partial data
 * in the destination, so the GUI supplies a temporary buffer.
 */
bool synthPresetLoad(
    uint8_t slot,
    WavetableData *wavetable,
    void *context);

/*
 * Overwrites the selected slot with the supplied frames as mono
 * PCM16 WAV data and frame-length metadata. Returns true after writing,
 * synchronizing and closing the file.
 */
bool synthPresetSave(
    uint8_t slot,
    const WavetableData *wavetable,
    void *context);

/*
 * Loads the calibration file from the mounted preset volume. Checks its
 * version, display orientation, dimensions, ADC bounds and checksum before
 * updating the destination. Returns false for a missing or invalid file.
 */
bool synthTouchCalibrationLoad(TouchCalibration *calibration);

/*
 * Saves valid ADC bounds and axis flags to the calibration file, synchronizes
 * the SD write and closes the file. Returns true after all operations succeed.
 */
bool synthTouchCalibrationSave(const TouchCalibration *calibration);

/*
 * Returns the status text from the latest SD operation. The text is
 * stored in a shared buffer and changes when another operation completes.
 */
const char *synthPresetStoreMessage();

}

#endif
