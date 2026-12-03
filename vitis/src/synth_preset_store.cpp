/*
 * Reads and writes waveform presets and touch calibration on the SD card.
 *
 * FatFS provides file access. WAV parsing converts imported samples into the
 * 2048-sample frame format, and export writes the frames as mono PCM16 data
 * with wavetable frame metadata. A checked calibration record restores the
 * touch mapping at startup.
 */

#include "synth_preset_store.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "synth_board_config.h"

namespace synthslate {
namespace {

static FATFS gFatFs;
static bool gMounted = false;
static char gMessage[112] = "SD store not initialized";

static const uint16_t kWavePcm = 0x0001U;
static const uint16_t kWaveFloat = 0x0003U;
static const uint16_t kWaveExtensible = 0xFFFEU;
static const uint32_t kExportSampleRate = 44100U;
static const uint8_t kCalibrationVersion = 1U;
static const uint16_t kCalibrationWidth = 480U;
static const uint16_t kCalibrationHeight = 320U;
static const UINT kCalibrationRecordSize = 24U;

/*
 * Combines two little-endian bytes into a 16-bit WAV field.
 */
static uint16_t readLe16(const uint8_t *bytes) {
    return static_cast<uint16_t>(
        static_cast<uint16_t>(bytes[0]) |
        (static_cast<uint16_t>(bytes[1]) << 8));
}

/*
 * Combines four little-endian bytes into a 32-bit RIFF field.
 */
static uint32_t readLe32(const uint8_t *bytes) {
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8) |
           (static_cast<uint32_t>(bytes[2]) << 16) |
           (static_cast<uint32_t>(bytes[3]) << 24);
}

/*
 * Writes a 16-bit field or PCM sample in little-endian byte order.
 */
static void writeLe16(uint8_t *bytes, uint16_t value) {
    bytes[0] = static_cast<uint8_t>(value & 0xFFU);
    bytes[1] = static_cast<uint8_t>((value >> 8) & 0xFFU);
}

/*
 * Writes a 32-bit RIFF size or format field in little-endian byte order.
 */
static void writeLe32(uint8_t *bytes, uint32_t value) {
    bytes[0] = static_cast<uint8_t>(value & 0xFFU);
    bytes[1] = static_cast<uint8_t>((value >> 8) & 0xFFU);
    bytes[2] = static_cast<uint8_t>((value >> 16) & 0xFFU);
    bytes[3] = static_cast<uint8_t>((value >> 24) & 0xFFU);
}

/*
 * Computes the calibration record's CRC32 over its first twenty bytes.
 */
static uint32_t calibrationChecksum(const uint8_t *bytes) {
    uint32_t crc = 0xFFFFFFFFU;
    for (uint8_t i = 0U; i < 20U; ++i) {
        crc ^= bytes[i];
        for (uint8_t bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320U : 0U);
        }
    }
    return crc ^ 0xFFFFFFFFU;
}

/*
 * Checks that both calibration axes describe ordered 12-bit ADC ranges.
 */
static bool validCalibration(const TouchCalibration *calibration) {
    return calibration != 0 &&
        calibration->rawXMin < calibration->rawXMax &&
        calibration->rawYMin < calibration->rawYMax &&
        calibration->rawXMax <= 4095U && calibration->rawYMax <= 4095U;
}

/*
 * Formats the configured volume and zero-based slot as preset1.wav
 * through preset5.wav.
 */
static void presetPath(uint8_t slot, char path[24]) {
    snprintf(path, 24U, SYNTH_PRESET_VOLUME "/preset%u.wav", slot + 1U);
}

/*
 * Reads the requested byte count and returns true when FatFS reports
 * success and supplies the full buffer.
 */
static bool readExact(FIL *file, void *destination, UINT byteCount) {
    UINT received = 0U;
    return (f_read(file, destination, byteCount, &received) == FR_OK) &&
           (received == byteCount);
}

/*
 * Writes the requested byte count and returns true when FatFS reports
 * success and accepts every byte.
 */
static bool writeExact(FIL *file, const void *source, UINT byteCount) {
    UINT written = 0U;
    return (f_write(file, source, byteCount, &written) == FR_OK) &&
           (written == byteCount);
}

/*
 * Moves the file position to the supplied absolute byte offset.
 */
static bool seekTo(FIL *file, uint32_t offset) {
    return f_lseek(file, static_cast<FSIZE_t>(offset)) == FR_OK;
}

/*
 * Reads the decimal frame length following the <!> marker in a clm
 * chunk. Missing or out-of-range values return zero.
 */
static uint16_t parseClmFrameLength(const char *text) {
    if (text == 0) {
        return 0U;
    }
    const char *marker = strstr(text, "<!>");
    if (marker == 0) {
        return 0U;
    }
    marker += 3;
    uint32_t value = 0U;
    bool foundDigit = false;
    while ((*marker >= '0') && (*marker <= '9')) {
        foundDigit = true;
        value = (value * 10U) + static_cast<uint32_t>(*marker - '0');
        if (value > 65535U) {
            return 0U;
        }
        ++marker;
    }
    return foundDigit ? static_cast<uint16_t>(value) : 0U;
}

/*
 * Converts supported PCM encodings to signed 16-bit samples.
 * Eight-bit WAV data is centered around 128. Wider signed formats
 * retain their upper 16 bits.
 */
static int16_t decodeIntegerSample(const uint8_t *bytes, uint16_t bits) {
    if (bits == 8U) {
        return static_cast<int16_t>(
            (static_cast<int32_t>(bytes[0]) - 128) * 256);
    }
    if (bits == 16U) {
        return static_cast<int16_t>(readLe16(bytes));
    }
    if (bits == 24U) {
        int32_t value = static_cast<int32_t>(bytes[0]) |
            (static_cast<int32_t>(bytes[1]) << 8) |
            (static_cast<int32_t>(bytes[2]) << 16);
        if ((value & 0x00800000L) != 0) {
            value -= 0x01000000L;
        }
        return static_cast<int16_t>(value >> 8);
    }

    const uint32_t packed = readLe32(bytes);
    return static_cast<int16_t>(static_cast<int32_t>(packed) >> 16);
}

/*
 * Converts a float32 sample to signed 16-bit amplitude after limiting
 * it to +/-1. Non-finite inputs produce zero.
 */
static int16_t decodeFloatSample(const uint8_t *bytes) {
    const uint32_t packed = readLe32(bytes);
    if ((packed & 0x7F800000U) == 0x7F800000U) {
        return 0;
    }

    float value = 0.0F;
    memcpy(&value, &packed, sizeof(value));
    if (value > 1.0F) {
        value = 1.0F;
    } else if (value < -1.0F) {
        value = -1.0F;
    }
    return static_cast<int16_t>(value * 32767.0F);
}

/*
 * Reads the RIFF chunks to locate the format, frame metadata and
 * sample data. Validates the layout, converts and averages channels,
 * then stores complete 2048-sample frames in the output table.
 */
static bool loadWaveFile(const char *path, WavetableData *wavetable) {
    FIL file;
    FRESULT result = f_open(&file, path, FA_READ);
    if (result != FR_OK) {
        snprintf(gMessage, sizeof(gMessage), "%s: open failed (%d)",
                 path, static_cast<int>(result));
        return false;
    }

    uint8_t riff[12];
    if (!readExact(&file, riff, sizeof(riff)) ||
        (memcmp(riff, "RIFF", 4U) != 0) ||
        (memcmp(riff + 8, "WAVE", 4U) != 0)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: not RIFF/WAVE", path);
        return false;
    }

    uint16_t formatTag = 0U;
    uint16_t channels = 0U;
    uint16_t blockAlign = 0U;
    uint16_t bitsPerSample = 0U;
    uint16_t clmFrameLength = 0U;
    uint32_t dataOffset = 0U;
    uint32_t dataBytes = 0U;
    bool foundFormat = false;
    bool foundData = false;
    uint32_t cursor = 12U;

    for (uint16_t chunkIndex = 0U; chunkIndex < 128U; ++chunkIndex) {
        uint8_t chunkHeader[8];
        UINT received = 0U;
        result = f_read(&file, chunkHeader, sizeof(chunkHeader), &received);
        if ((result != FR_OK) || (received == 0U)) {
            break;
        }
        if (received != sizeof(chunkHeader)) {
            f_close(&file);
            snprintf(gMessage, sizeof(gMessage), "%s: truncated chunk", path);
            return false;
        }

        const uint32_t chunkBytes = readLe32(chunkHeader + 4);
        const uint32_t payloadOffset = cursor + 8U;
        if ((chunkBytes > 0x7FFFFFF0U) ||
            (payloadOffset > (0xFFFFFFFFU - chunkBytes - 1U))) {
            f_close(&file);
            snprintf(gMessage, sizeof(gMessage), "%s: invalid chunk size", path);
            return false;
        }

        if ((memcmp(chunkHeader, "fmt ", 4U) == 0) &&
            (chunkBytes >= 16U)) {
            uint8_t format[40] = {0U};
            const UINT toRead = static_cast<UINT>(
                (chunkBytes < sizeof(format)) ? chunkBytes : sizeof(format));
            if (!readExact(&file, format, toRead)) {
                f_close(&file);
                snprintf(gMessage, sizeof(gMessage), "%s: truncated fmt", path);
                return false;
            }
            formatTag = readLe16(format);
            channels = readLe16(format + 2);
            blockAlign = readLe16(format + 12);
            bitsPerSample = readLe16(format + 14);
            if ((formatTag == kWaveExtensible) && (chunkBytes >= 40U)) {
                formatTag = readLe16(format + 24);
            }
            foundFormat = true;
        } else if (memcmp(chunkHeader, "clm ", 4U) == 0) {
            char metadata[64] = {0};
            const UINT toRead = static_cast<UINT>(
                (chunkBytes < (sizeof(metadata) - 1U)) ?
                chunkBytes : (sizeof(metadata) - 1U));
            if ((toRead > 0U) && !readExact(&file, metadata, toRead)) {
                f_close(&file);
                snprintf(gMessage, sizeof(gMessage), "%s: truncated clm", path);
                return false;
            }
            clmFrameLength = parseClmFrameLength(metadata);
        } else if ((memcmp(chunkHeader, "data", 4U) == 0) && !foundData) {
            dataOffset = payloadOffset;
            dataBytes = chunkBytes;
            foundData = true;
        }

        const uint32_t paddedBytes = chunkBytes + (chunkBytes & 1U);
        cursor = payloadOffset + paddedBytes;
        if (!seekTo(&file, cursor)) {
            f_close(&file);
            snprintf(gMessage, sizeof(gMessage), "%s: seek failed", path);
            return false;
        }
    }

    if (!foundFormat || !foundData) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: missing fmt/data", path);
        return false;
    }
    if ((formatTag != kWavePcm) && (formatTag != kWaveFloat)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: WAV encoding %u unsupported",
                 path, formatTag);
        return false;
    }
    if ((channels == 0U) || (channels > 8U) ||
        (blockAlign == 0U) || (blockAlign > 64U)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: channel layout unsupported",
                 path);
        return false;
    }
    const bool validPcmBits = (bitsPerSample == 8U) ||
        (bitsPerSample == 16U) || (bitsPerSample == 24U) ||
        (bitsPerSample == 32U);
    if (((formatTag == kWavePcm) && !validPcmBits) ||
        ((formatTag == kWaveFloat) && (bitsPerSample != 32U))) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: %u-bit WAV unsupported",
                 path, bitsPerSample);
        return false;
    }
    const uint16_t bytesPerChannel =
        static_cast<uint16_t>((bitsPerSample + 7U) / 8U);
    if (blockAlign < static_cast<uint16_t>(channels * bytesPerChannel)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: invalid block alignment", path);
        return false;
    }

    const uint16_t frameLength =
        (clmFrameLength != 0U) ? clmFrameLength : kPlTableSampleCount;
    if (frameLength != kPlTableSampleCount) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage),
                 "%s: frame length %u; SynthSlate requires 2048",
                 path, frameLength);
        return false;
    }
    if ((dataBytes == 0U) || ((dataBytes % blockAlign) != 0U)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: malformed sample data", path);
        return false;
    }

    const uint32_t sampleCount = dataBytes / blockAlign;
    if ((sampleCount % kPlTableSampleCount) != 0U) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage),
                 "%s: samples are not whole 2048-point frames", path);
        return false;
    }
    const uint32_t frameCount = sampleCount / kPlTableSampleCount;
    if ((frameCount == 0U) || (frameCount > kMaxWavetableFrames)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage),
                 "%s: %lu frames; supported range is 1..256",
                 path, static_cast<unsigned long>(frameCount));
        return false;
    }
    if (!seekTo(&file, dataOffset)) {
        f_close(&file);
        snprintf(gMessage, sizeof(gMessage), "%s: data seek failed", path);
        return false;
    }

    uint8_t sampleBytes[64];
    wavetable->frameCount = 0U;
    for (uint16_t frame = 0U; frame < frameCount; ++frame) {
        for (uint16_t sample = 0U; sample < kPlTableSampleCount; ++sample) {
            if (!readExact(&file, sampleBytes, blockAlign)) {
                f_close(&file);
                snprintf(gMessage, sizeof(gMessage), "%s: sample data truncated",
                         path);
                return false;
            }

            int32_t sum = 0;
            for (uint16_t channel = 0U; channel < channels; ++channel) {
                const uint8_t *channelBytes =
                    sampleBytes + (channel * bytesPerChannel);
                sum += (formatTag == kWaveFloat) ?
                    decodeFloatSample(channelBytes) :
                    decodeIntegerSample(channelBytes, bitsPerSample);
            }
            wavetable->frames[frame][sample] =
                static_cast<int16_t>(sum / channels);
        }
        sanitizeImportedFrame(wavetable->frames[frame]);
    }
    wavetable->frameCount = static_cast<uint16_t>(frameCount);
    f_close(&file);
    snprintf(gMessage, sizeof(gMessage), "%s: loaded %u x 2048 frames",
             path, wavetable->frameCount);
    return true;
}

/*
 * Writes the WAV header, clm frame marker and PCM16 sample data,
 * then synchronizes and closes the file. The header uses a 44100 Hz
 * interchange rate.
 */
static bool saveWaveFile(const char *path, const WavetableData &wavetable) {
    if ((wavetable.frameCount == 0U) ||
        (wavetable.frameCount > kMaxWavetableFrames)) {
        snprintf(gMessage, sizeof(gMessage), "%s: invalid frame count", path);
        return false;
    }

    FIL file;
    FRESULT result = f_open(&file, path, FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        snprintf(gMessage, sizeof(gMessage), "%s: create failed (%d)",
                 path, static_cast<int>(result));
        return false;
    }

    static const char kClmMetadata[] = "<!>2048 00000000";
    static const uint32_t kClmBytes = sizeof(kClmMetadata);
    const uint32_t dataBytes =
        static_cast<uint32_t>(wavetable.frameCount) *
        kPlTableSampleCount * 2U;
    const uint32_t paddedClmBytes = kClmBytes + (kClmBytes & 1U);
    const uint32_t riffBytes = 4U + (8U + 16U) +
        (8U + paddedClmBytes) + (8U + dataBytes);

    uint8_t header[36] = {0U};
    memcpy(header, "RIFF", 4U);
    writeLe32(header + 4, riffBytes);
    memcpy(header + 8, "WAVEfmt ", 8U);
    writeLe32(header + 16, 16U);
    writeLe16(header + 20, kWavePcm);
    writeLe16(header + 22, 1U);
    writeLe32(header + 24, kExportSampleRate);
    writeLe32(header + 28, kExportSampleRate * 2U);
    writeLe16(header + 32, 2U);
    writeLe16(header + 34, 16U);

    uint8_t chunkHeader[8];
    bool ok = writeExact(&file, header, sizeof(header));
    memcpy(chunkHeader, "clm ", 4U);
    writeLe32(chunkHeader + 4, kClmBytes);
    ok = ok && writeExact(&file, chunkHeader, sizeof(chunkHeader));
    ok = ok && writeExact(&file, kClmMetadata, kClmBytes);
    if ((kClmBytes & 1U) != 0U) {
        const uint8_t padding = 0U;
        ok = ok && writeExact(&file, &padding, 1U);
    }

    memcpy(chunkHeader, "data", 4U);
    writeLe32(chunkHeader + 4, dataBytes);
    ok = ok && writeExact(&file, chunkHeader, sizeof(chunkHeader));

    uint8_t buffer[512];
    for (uint16_t frame = 0U; (frame < wavetable.frameCount) && ok; ++frame) {
        for (uint16_t offset = 0U; offset < kPlTableSampleCount;
             offset = static_cast<uint16_t>(offset + 256U)) {
            for (uint16_t i = 0U; i < 256U; ++i) {
                writeLe16(buffer + (2U * i),
                          static_cast<uint16_t>(
                              wavetable.frames[frame][offset + i]));
            }
            ok = writeExact(&file, buffer, sizeof(buffer));
            if (!ok) {
                break;
            }
        }
    }

    if (ok) {
        ok = f_sync(&file) == FR_OK;
    }
    const FRESULT closeResult = f_close(&file);
    ok = ok && (closeResult == FR_OK);
    if (!ok) {
        snprintf(gMessage, sizeof(gMessage), "%s: write failed/card removed",
                 path);
        return false;
    }

    snprintf(gMessage, sizeof(gMessage), "%s: saved %u x 2048 PCM16 frames",
             path, wavetable.frameCount);
    return true;
}

}

/*
 * Mounts the configured logical volume and records the result.
 * The XilFFS partition table maps that volume to the SD partition.
 */
bool synthPresetStoreInitialize() {
    const FRESULT result = f_mount(&gFatFs, SYNTH_PRESET_VOLUME "/", 1U);
    gMounted = result == FR_OK;
    if (gMounted) {
        snprintf(gMessage, sizeof(gMessage),
                 "SD mounted; scanning preset1.wav through preset5.wav");
    } else {
        snprintf(gMessage, sizeof(gMessage), "SD mount failed (%d)",
                 static_cast<int>(result));
    }
    return gMounted;
}

/*
 * Returns the stored mount state.
 */
bool synthPresetStoreReady() {
    return gMounted;
}

/*
 * Checks the slot range and mount state, then queries the file with f_stat.
 */
bool synthPresetExists(uint8_t slot, void *context) {
    (void)context;
    if (!gMounted || (slot >= 5U)) {
        return false;
    }
    char path[24];
    presetPath(slot, path);
    FILINFO info;
    return f_stat(path, &info) == FR_OK;
}

/*
 * Constructs the slot filename and passes the destination to the WAV reader.
 */
bool synthPresetLoad(
    uint8_t slot,
    WavetableData *wavetable,
    void *context) {
    (void)context;
    if (!gMounted || (slot >= 5U) || (wavetable == 0)) {
        snprintf(gMessage, sizeof(gMessage), "SD load unavailable");
        return false;
    }
    char path[24];
    presetPath(slot, path);
    return loadWaveFile(path, wavetable);
}

/*
 * Constructs the slot filename and passes its waveform frames to the WAV writer.
 */
bool synthPresetSave(
    uint8_t slot,
    const WavetableData *wavetable,
    void *context) {
    (void)context;
    if (!gMounted || (slot >= 5U) || (wavetable == 0)) {
        snprintf(gMessage, sizeof(gMessage), "SD save unavailable");
        return false;
    }
    char path[24];
    presetPath(slot, path);
    return saveWaveFile(path, *wavetable);
}

bool synthTouchCalibrationLoad(TouchCalibration *calibration) {
    if (!gMounted || calibration == 0) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration load unavailable");
        return false;
    }
    FIL file;
    const FRESULT opened = f_open(&file, SYNTH_TOUCH_CALIBRATION_FILE, FA_READ);
    if (opened != FR_OK) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration file unavailable (%d)",
                 static_cast<int>(opened));
        return false;
    }
    uint8_t record[kCalibrationRecordSize];
    const bool read = f_size(&file) == kCalibrationRecordSize &&
        readExact(&file, record, sizeof(record));
    const FRESULT closed = f_close(&file);
    if (!read || closed != FR_OK) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration read failed");
        return false;
    }

    // The byte layout avoids compiler-dependent structure padding.
    const bool headerValid = memcmp(record, "SSTC", 4U) == 0 &&
        record[4] == kCalibrationVersion &&
        record[5] == SYNTH_DISPLAY_ROTATION &&
        (record[6] & 0xF8U) == 0U && record[7] == 0U &&
        readLe16(record + 16U) == kCalibrationWidth &&
        readLe16(record + 18U) == kCalibrationHeight &&
        readLe32(record + 20U) == calibrationChecksum(record);
    const TouchCalibration loaded = {
        readLe16(record + 8U), readLe16(record + 10U),
        readLe16(record + 12U), readLe16(record + 14U),
        (record[6] & 1U) != 0U, (record[6] & 2U) != 0U,
        (record[6] & 4U) != 0U
    };
    if (!headerValid || !validCalibration(&loaded)) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration file is invalid");
        return false;
    }
    *calibration = loaded;
    snprintf(gMessage, sizeof(gMessage), "Touch calibration loaded");
    return true;
}

bool synthTouchCalibrationSave(const TouchCalibration *calibration) {
    if (!gMounted || !validCalibration(calibration)) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration save unavailable");
        return false;
    }
    uint8_t record[kCalibrationRecordSize] = {};
    memcpy(record, "SSTC", 4U);
    record[4] = kCalibrationVersion;
    record[5] = SYNTH_DISPLAY_ROTATION;
    record[6] = static_cast<uint8_t>(
        (calibration->swapAxes ? 1U : 0U) |
        (calibration->invertX ? 2U : 0U) |
        (calibration->invertY ? 4U : 0U));
    writeLe16(record + 8U, calibration->rawXMin);
    writeLe16(record + 10U, calibration->rawXMax);
    writeLe16(record + 12U, calibration->rawYMin);
    writeLe16(record + 14U, calibration->rawYMax);
    writeLe16(record + 16U, kCalibrationWidth);
    writeLe16(record + 18U, kCalibrationHeight);
    writeLe32(record + 20U, calibrationChecksum(record));

    FIL file;
    const FRESULT opened = f_open(&file, SYNTH_TOUCH_CALIBRATION_FILE,
                                 FA_CREATE_ALWAYS | FA_WRITE);
    if (opened != FR_OK) {
        snprintf(gMessage, sizeof(gMessage), "Touch calibration open failed (%d)",
                 static_cast<int>(opened));
        return false;
    }
    bool saved = writeExact(&file, record, sizeof(record));
    if (saved) {
        saved = f_sync(&file) == FR_OK;
    }
    const FRESULT closed = f_close(&file);
    saved = saved && closed == FR_OK;
    snprintf(gMessage, sizeof(gMessage), saved ? "Touch calibration saved" :
             "Touch calibration write failed");
    return saved;
}

/*
 * Returns the shared buffer containing the latest SD status text.
 */
const char *synthPresetStoreMessage() {
    return gMessage;
}

}
