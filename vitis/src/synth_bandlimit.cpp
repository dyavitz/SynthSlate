/*
 * Creates pitch-dependent waveform versions with reduced harmonic content.
 *
 * The processor transforms a waveform into frequency components, removes
 * selected upper harmonics and reconstructs nine periodic cycles. Their samples
 * are arranged in the layout expected by the FPGA waveform memory.
 */

#include "synth_bandlimit.h"
#include "synth_waveform.h"

#include <stddef.h>
#include <string.h>

namespace synthslate {
namespace {

struct Complex {
    float re;
    float im;
};

Complex gSpectrum[kPlTableSampleCount];
Complex gWork[4096];
float gBandSamples[kBandSampleCount];

constexpr Complex kRoots[] = {
    {-1.0000000000000000f, 0.0000000000000000f},
    { 0.0000000000000000f, 1.0000000000000000f},
    { 0.7071067811865476f, 0.7071067811865475f},
    { 0.9238795325112867f, 0.3826834323650898f},
    { 0.9807852804032304f, 0.1950903220161283f},
    { 0.9951847266721969f, 0.0980171403295606f},
    { 0.9987954562051724f, 0.0490676743274180f},
    { 0.9996988186962042f, 0.0245412285229123f},
    { 0.9999247018391445f, 0.0122715382857199f},
    { 0.9999811752826011f, 0.0061358846491545f},
    { 0.9999952938095762f, 0.0030679567629660f},
    { 0.9999988234517019f, 0.0015339801862848f}
};

/*
 * Performs an in-place radix-2 complex FFT or inverse FFT. The caller
 * supplies a supported power-of-two length and scales the result. The
 * service function is called periodically during the calculation.
 */
void fft(Complex *values, unsigned n, bool inverse, BandWorkHook service) {
    for (unsigned i = 1, j = 0; i < n; ++i) {
        unsigned bit = n >> 1;
        while ((j & bit) != 0U) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            const Complex tmp = values[i];
            values[i] = values[j];
            values[j] = tmp;
        }
        if (service && (i & 255U) == 0U) {
            service();
        }
    }

    for (unsigned span = 2, stage = 0; span <= n; span <<= 1, ++stage) {
        const unsigned half = span >> 1;
        const Complex step = {kRoots[stage].re,
                              inverse ? kRoots[stage].im : -kRoots[stage].im};
        Complex twiddle = {1.0f, 0.0f};
        unsigned sinceService = 0;
        for (unsigned j = 0; j < half; ++j) {
            for (unsigned i = j; i < n; i += span) {
                const Complex a = values[i];
                const Complex b = values[i + half];
                const float re = b.re * twiddle.re - b.im * twiddle.im;
                const float im = b.re * twiddle.im + b.im * twiddle.re;
                values[i] = {a.re + re, a.im + im};
                values[i + half] = {a.re - re, a.im - im};
                if (++sinceService == 256U) {
                    sinceService = 0;
                    if (service) {
                        service();
                    }
                }
            }
            twiddle = {twiddle.re * step.re - twiddle.im * step.im,
                       twiddle.re * step.im + twiddle.im * step.re};
        }
    }
}

/*
 * Applies a smooth reduction to harmonics in the upper quarter of
 * a band. The lowest harmonics and very small bands retain unity gain.
 */
float taper(unsigned harmonic, unsigned cap) {

    const unsigned start = (cap * 3U) / 4U;
    if (cap < 7U || harmonic <= start) {
        return 1.0f;
    }
    const float x = static_cast<float>(cap + 1U - harmonic) /
                    static_cast<float>(cap + 1U - start);
    return x * x * (3.0f - 2.0f * x);
}

}

/*
 * Copies the source spectrum into each band with its harmonic limit.
 * Matching negative-frequency bins produce a real-valued inverse result.
 * One peak-adjustment factor is applied across all nine cycles to preserve
 * relative level when the FPGA changes bands.
 */
void synthBuildBandlimited(const int16_t *source, int16_t *packed,
                          BandWorkHook service) {
    for (unsigned i = 0; i < kPlTableSampleCount; ++i) {
        gSpectrum[i] = {static_cast<float>(source[i]), 0.0f};
    }
    fft(gSpectrum, kPlTableSampleCount, false, service);

    unsigned offset = 0;
    float peak = 0.0f;
    for (const BandSpec &band : kBands) {
        memset(gWork, 0, band.size * sizeof(Complex));
        for (unsigned h = 1; h <= band.harmonics; ++h) {
            const float gain = taper(h, band.harmonics);
            const Complex bin = {gSpectrum[h].re * gain, gSpectrum[h].im * gain};
            gWork[h] = bin;
            gWork[band.size - h] = {bin.re, -bin.im};
        }
        fft(gWork, band.size, true, service);
        for (unsigned i = 0; i < band.size; ++i) {
            const float sample = gWork[i].re / kPlTableSampleCount;
            gBandSamples[offset++] = sample;
            const float magnitude = sample < 0.0f ? -sample : sample;
            if (magnitude > peak) {
                peak = magnitude;
            }
            if (service && (i & 255U) == 255U) {
                service();
            }
        }
    }

    constexpr float kPeakLimit = 24576.0f;
    const float scale = peak > kPeakLimit ? kPeakLimit / peak : 1.0f;
    for (unsigned i = 0; i < kBandSampleCount; ++i) {
        const float sample = gBandSamples[i] * scale;
        packed[i] = static_cast<int16_t>(sample + (sample >= 0.0f ? 0.5f : -0.5f));
        if (service && (i & 255U) == 255U) {
            service();
        }
    }
}

}
