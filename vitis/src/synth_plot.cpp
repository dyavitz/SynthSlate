/*
 * Compares waveform images and transfers changed spans to the LCD.
 * Each service call sends a short section so input processing can continue
 * between transfers. Unchanged pixels need no SPI traffic.
 */

#include "synth_plot.h"

#include <string.h>

namespace synthslate {

WaveformPlot::WaveformPlot()
    : Adafruit_GFX(kWidth, kHeight), cursor_(0U), known_(false), pending_(false) {
    memset(image_, 0, sizeof(image_));
    memset(displayed_, 0, sizeof(displayed_));
}

void WaveformPlot::drawPixel(int16_t x, int16_t y, uint16_t color) {
    if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
        image_[static_cast<uint32_t>(y) * kWidth + x] = color;
    }
}

void WaveformPlot::fillScreen(uint16_t color) {
    for (uint32_t i = 0U; i < kWidth * kHeight; ++i) {
        image_[i] = color;
    }
}

void WaveformPlot::invalidate() {
    known_ = false;
    pending_ = false;
}

void WaveformPlot::beginUpdate() {
    cursor_ = 0U;
    pending_ = true;
}

/*
 * Nearby changed pixels share an address window. Eight unchanged pixels
 * end a span so widely separated pieces of the curve are sent separately.
 */
bool WaveformPlot::transferNext(ILI9488 &display, int16_t x, int16_t y) {
    if (!pending_) {
        return false;
    }
    const uint32_t count = kWidth * kHeight;
    while (cursor_ < count && known_ && image_[cursor_] == displayed_[cursor_]) {
        ++cursor_;
    }
    if (cursor_ == count) {
        pending_ = false;
        known_ = true;
        return false;
    }

    const uint32_t first = cursor_;
    const uint16_t row = static_cast<uint16_t>(first / kWidth);
    const uint16_t column = static_cast<uint16_t>(first % kWidth);
    const uint32_t rowEnd = static_cast<uint32_t>(row + 1U) * kWidth;
    const uint32_t limit = (first + 192U < rowEnd) ? first + 192U : rowEnd;
    uint32_t end = first + 1U;
    uint8_t gap = 0U;
    for (uint32_t i = first + 1U; i < limit; ++i) {
        if (!known_ || image_[i] != displayed_[i]) {
            end = i + 1U;
            gap = 0U;
        } else if (++gap == 8U) {
            break;
        }
    }

    const uint16_t length = static_cast<uint16_t>(end - first);
    if (!display.drawRgb565Row(x + column, y + row, &image_[first], length)) {
        return false;
    }
    memcpy(&displayed_[first], &image_[first], length * sizeof(uint16_t));
    cursor_ = end;
    if (cursor_ == count) {
        pending_ = false;
        known_ = true;
    }
    return true;
}

}
