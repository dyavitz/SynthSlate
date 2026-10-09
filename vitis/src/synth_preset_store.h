#ifndef SYNTHSLATE_SYNTH_PRESET_STORE_H
#define SYNTHSLATE_SYNTH_PRESET_STORE_H

#include <stdint.h>

#include "synth_waveform.h"

namespace synthslate {

// Mounts FatFs logical drive 1, mapped by synth_fatfs_partitions.cpp to the
// Cora microSD card's second physical partition. The GUI and audio remain
// usable when mounting fails; only preset load/save is disabled.
bool synthPresetStoreInitialize();
bool synthPresetStoreReady();

bool synthPresetExists(uint8_t slot, void *context);
bool synthPresetLoad(
    uint8_t slot,
    WavetableData *wavetable,
    void *context);
bool synthPresetSave(
    uint8_t slot,
    const WavetableData *wavetable,
    void *context);

// Human-readable detail for the most recent SD operation, intended for UART.
const char *synthPresetStoreMessage();

} // namespace synthslate

#endif // SYNTHSLATE_SYNTH_PRESET_STORE_H
