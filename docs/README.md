# How SynthSlate works

## System architecture

SynthSlate combines touchscreen editing with an FPGA audio engine. The ARM
processor reads input, draws the interface and prepares waveform samples.
The FPGA repeatedly reads those samples at the pitch of each active note.

The processing system communicates with the FPGA through two memory-mapped
AXI GPIO peripherals. One carries note and MIDI-control events. The other
transfers waveform samples and parameters, with a second channel returning
command confirmations and engine status.

```mermaid
flowchart TD
  subgraph PS\["ARM processing system"]
    GUI\["Touch input + graphical interface"]
    MIDI\["MIDI reception + parsing"]
    PREP\["WAV files + waveform processing"]
    GUI --> PREP
    MIDI -->|Modulation wheel| GUI
  end
  subgraph PL\["FPGA audio engine"]
    ALLOC\["Assign notes to voices"]
    TABLES\["Waveform memory + interpolation"]
    VOICES\["Oscillators + envelopes + mixing"]
    ALLOC --> VOICES
    VOICES -->|Phase, pitch and voice index| TABLES
    TABLES -->|Waveform sample and voice index| VOICES
  end
  MIDI -->|Note and pitch events| ALLOC
  GUI -->|PLAY and velocity controls| ALLOC
  GUI -->|Morph and ADSR parameters| TABLES
  PREP -->|Waveform samples| TABLES
  TABLES -->|Confirmation and status| GUI
  VOICES --> I2S\["I2S output"]
  I2S --> DAC\["DAC + analog line output"]
```

SPI connects the processor to the ILI9488 display and XPT2046 touch controller.
Separate chip selects and clock rates allow both devices to share the bus.
The display driver services queued MIDI between SPI batches. Waveform previews
are rendered in RAM and transferred as changed row spans between input checks.
The SD controller provides access to boot and preset files.

## Drawing a waveform

The touch controller measures raw X/Y coordinates. Calibration maps them into
screen pixels. The first successful calibration is saved as `touch.cal` on the
preset partition and loaded at later startups. Median filtering removes isolated
coordinate spikes, and a large movement requires confirmation from another nearby
reading. A short release debounce lets drawing continue through brief contact gaps.

In FREE mode, a radial follower smooths the mapped coordinates before the GUI
records or draws them. The inner radius holds small movements, the response time
controls how quickly the trace follows the stylus, and the outer radius limits
the following distance. A soft knee blends into the outer limit. This approach
was ported to the embedded C++ touch path from AbstractQbit's
[Radial Follow Smoothing](https://github.com/AbstractQbit/AbstractOTDPlugins/blob/master/RadialFollow/README.md).
The radii, response time and knee are configured in `synth\_board\_config.h`.

After release, the selected tool and span setting produce a 256-point waveform:

|Setting|Effect|
|-|-|
|FREE tool|Follows the stylus with radial smoothing and smooths the completed curve|
|STEP tool (in progress)|Converts sustained horizontal/vertical motion into levels and corners|
|FREE/FIT|Fits the interval between the first and last zero crossings across the cycle|
|STEP/FIT|Stretches the full drawn horizontal extent across the cycle|
|ABS span|Preserves horizontal placement and fills untouched positions with zero|

FREE/FIT requires at least three confirmed centerline crossings. Small
fluctuations near zero are grouped when counting them. A rejected stroke restores
the previous plot and retains the waveform already playing. An accepted stroke
replaces the selected endpoint. Editing an imported multi-frame table reduces it
to the first and last frames after the new stroke is accepted.

The waveform is resampled into 2048 samples. Subtracting its mean removes DC
offset, and normalization gives drawings a consistent peak level. FREE also
smooths a large jump where the end of the cycle joins its beginning. STEP uses
held levels to preserve sharp transitions. The display is then redrawn from
the processed samples.

Imported frames receive DC and boundary processing with peak attenuation.
This preserves the relative level of quiet imported waveforms.

## Morphing between endpoints

Waveforms A and B are aligned by circularly shifting one cycle to improve
their correlation. This reduces cancellation caused by a phase difference.

For each phase position, the FPGA calculates:

```text
output = (1 - m) \* A + m \* B
```

The coefficient m ranges from 0 for A to 1 for B. The processor sends a new
target when the slider or modulation wheel moves. The FPGA approaches that
target gradually at the audio sample rate. The interface displays a blend
of the processed reference cycles at the selected target.

The most recently moved control sets the morph target. Repeated, unchanged
wheel messages are filtered so the touchscreen can continue controlling it.

## Oscillators and polyphony

A voice is one sounding note with an independent phase and amplitude envelope.
Its 24-bit phase accumulator records the current position in the repeating
waveform. Adding a phase increment every audio sample advances that position.
The increment sets frequency according to:

```text
frequency = phase\_increment \* 48000 / 2^24
```

A lookup table supplies the base increment for each MIDI note. Pitch bend
scales it by the channel's frequency ratio. The phase selects a sample position,
and interpolation estimates values between stored samples.

The engine calculates 32 voices using shared waveform memory and arithmetic.
At 12.288 MHz, it has 256 clock cycles to produce each 48 kHz audio frame.
Waveform requests and results carry voice indices so the returned samples
receive the correct envelope and velocity gain.

## Harmonic limits and waveform memory

High notes need fewer harmonics because upper harmonics can exceed half the
sample rate and fold into the audible range as aliasing. When a waveform is
loaded or drawn, the processor uses an FFT to create nine versions with
progressively fewer harmonics. These cycles occupy 8192 signed 16-bit values
in one playback bank.

The FPGA selects suitable versions from the pitch increment and blends across
band boundaries. The selection includes pitch bend. Band transitions keep
the retained harmonics below a 7/16-sample-rate boundary.

Each endpoint has a playing bank and an upload bank, giving four banks shared
by all voices. Uploading fills the inactive bank. After all samples arrive,
the engine fades the mix down, selects the new bank, restarts oscillator phase
and fades up. Preset files remain on SD, and imported frames are stored in
processor DDR memory.

## Envelopes and MIDI expression

Each voice applies an ADSR amplitude envelope:

|Stage|Amplitude behavior|
|-|-|
|Attack|Rises to full level after a note starts|
|Decay|Falls from full level to the sustain setting|
|Sustain|Holds its level while the key is pressed|
|Release|Falls from the current level to zero after note-off|

The processor sends time and level parameters. The FPGA advances each voice's
envelope independently using linear ramps. The time sliders provide finer
control of short durations through a nonlinear position mapping:

|Slider position|Attack, decay or release time|
|-|-|
|25%|10 ms|
|50%|100 ms|
|75%|2 s|
|100%|10 s|

Velocity adds an amplitude gain derived from the incoming MIDI value. The
screen button enables or bypasses this response. Pitch bend changes frequency
over +/-2 semitones on the note's MIDI channel. Gain and bend changes are
applied gradually to reduce abrupt transitions. The local PLAY note uses
fixed pitch and velocity-independent gain.

The UART receives MIDI at 31250 baud with 8 data bits and one stop bit. Its
interrupt handler queues bytes for the parser. Running status allows messages
to reuse a preceding status byte. The allocator prefers idle slots, then
released slots. A full set of held slots rejects additional notes.

The voice samples are multiplied by their envelope and velocity gains, summed
in a wider accumulator, scaled and limited to the signed 24-bit range. I2S
transmits the resulting mix to both DAC channels at 48 kHz.

## Hardware and KiCad

The daughterboard connects the Cora headers to the display, touch controller
and optically isolated TRS MIDI input. The Pmod I2S2 connects to JA. The assembly
uses external 5 V power and 3.3 V logic signals.

|KiCad file|Purpose|
|-|-|
|`SynthSlate\_Cora\_Carrier.kicad\_pro`|Project settings|
|`SynthSlate\_Cora\_Carrier.kicad\_sch`|Circuit schematic|
|`SynthSlate\_Cora\_Carrier.kicad\_pcb`|Two-layer board layout|
|`fab.zip`|Fabrication outputs|

Open the project in KiCad 8.0. Standard symbol and footprint libraries provide
the electrical components. The logo footprint is embedded in the PCB, and the
standard 3D models use `KICAD8\_3DMODEL\_DIR`.

### Signal connections

The PS routes peripheral signals into the FPGA through its EMIO interface.
The GPIO driver addresses EMIO bits 0, 1 and 2 as indices 54, 55 and 56.
Their signals are LCD reset, LCD data/command and touch interrupt, respectively.
The physical package-pin assignments are defined in `SynthSlate.xdc`:

|Signal|Package pin(s)|Connection|
|-|-|-|
|`clk`|H16|Board 125 MHz clock|
|`midi\_uart\_rxd`|R18|Isolator output to PS UART1|
|`midi\_uart\_txd`|R14|PS UART1 transmit|
|`ck\_io37\_SCK`|L17|Shared SPI clock|
|`ck\_io38\_MOSI`|H17|Display/touch input data|
|`ck\_io39\_DC`|H18|LCD data/command|
|`ck\_io40\_RST`|G18|LCD reset|
|`ck\_io41\_CS`|L20|LCD select, SPI0 SS0|
|`ck\_io34\_TOUCH\_IRQ`|P18|Touch contact indication|
|`ck\_io35\_TOUCH\_MISO`|N17|Touch ADC output data|
|`ck\_io36\_TOUCH\_CS`|M17|Touch select, SPI0 SS1|
|`mclk\[0]`, `mclk\[1]`|U18, Y18|Audio master clocks|
|`sclk\[0]`, `sclk\[1]`|W18, Y16|Audio bit clocks|
|`ws\[0]`, `ws\[1]`|U19, Y19|Audio word selects|
|`sd\_tx`|Y17|DAC sample data|

The [Cora master XDC](https://github.com/Digilent/digilent-xdc/blob/master/Cora-Z7-07S-Master.xdc)
provides the board's connector-to-package-pin mapping.

