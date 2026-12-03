/*
 * Declares the waveform plot's pixel buffers and incremental display updates.
 * Drawing builds an image in RAM. Transfers compare it with the pixels already
 * sent to the LCD, preserving the grid while replacing the waveform trace.
 */

#ifndef SYNTHSLATE_SYNTH_PLOT_H
#define SYNTHSLATE_SYNTH_PLOT_H

#include <stdint.h>

#include "ILI9488_Xil.h"

namespace synthslate {

class WaveformPlot : public Adafruit_GFX {
public:
    static const uint16_t kWidth = 294U;
    static const uint16_t kHeight = 150U;

    /*
     * Creates the fixed-size RGB565 plot buffers in application memory.
     */
    WaveformPlot();

    /*
     * Writes one pixel to the next plot image. Adafruit drawing primitives
     * use this method when rendering the grid and waveform in RAM.
     */
    void drawPixel(int16_t x, int16_t y, uint16_t color) override;

    /*
     * Fills the next image with one color before drawing the grid and trace.
     */
    void fillScreen(uint16_t color) override;

    /*
     * Discards a pending transfer and invalidates the displayed-pixel cache
     * after direct LCD drawing overlaps the plot.
     */
    void invalidate();

    /*
     * Starts comparing the completed image with the displayed pixels.
     * Call again after replacing an unfinished image to restart comparison
     * against the pixels already sent to the LCD.
     */
    void beginUpdate();

    /*
     * Sends one changed row span, containing at most 192 pixels, at the
     * supplied LCD origin. Returns true when a span was transferred.
     */
    bool transferNext(ILI9488 &display, int16_t x, int16_t y);

    /*
     * Reports whether the current image still needs to be checked or sent.
     */
    bool pending() const { return pending_; }

private:
    uint16_t image_[kWidth * kHeight];
    uint16_t displayed_[kWidth * kHeight];
    uint32_t cursor_;
    bool known_;
    bool pending_;
};

}

#endif
