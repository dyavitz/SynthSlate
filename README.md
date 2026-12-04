# SynthSlate v1.1

SynthSlate is a touchscreen wavetable synthesizer built around the Cora Z7-07S.
The user draws two waveform cycles and blends between them while playing a MIDI
keyboard. Each drawing becomes an array of amplitude samples that the oscillator
reads repeatedly to produce a musical note.

The Zynq processing system (PS) runs the interface, reads MIDI messages and prepares
waveform data. The programmable logic (PL) generates audio for up to 32 simultaneous
notes. Each note has its own pitch and amplitude envelope, and all notes use the
selected pair of waveforms.

## Features

* **Waveform drawing:** FREE follows the stylus with radial smoothing, and STEP
produces horizontal and vertical segments. FREE/FIT fills a cycle between the
first and last zero crossings and requires at least three crossings. STEP/FIT
fits the full stroke, and ABS preserves its horizontal position.
* **Wavetable morphing:** The FPGA blends waveform A and B continuously. The screen
slider and MIDI modulation wheel share control of the blend.
* **32-voice synthesis:** Independent oscillators and amplitude envelopes use shared
waveform memory and a scheduled calculation pipeline.
* **ADSR controls:** Attack, decay, sustain and release are adjustable from the screen.
* **MIDI expression:** Velocity sensitivity can be toggled, and pitch bend covers
two semitones in either direction.
* **WAV presets:** Five SD-card slots support saving, recalling and exchanging
waveform files. Exported files have been tested in Serum.
* **Standalone operation:** The system boots from SD, and the PLAY button produces
a test note for drawing and listening without a keyboard.
* **Saved touch calibration:** The first calibration is stored on SD and restored
at startup.

## Hardware

|Component|Purpose|
|-|-|
|Cora Z7-07S|Zynq-7000 ARM processor and FPGA|
|ILI9488 display|480x320 graphical interface in landscape orientation|
|XPT2046 controller|Touchscreen coordinate measurement|
|Pmod I2S2|Digital-to-analog conversion for line output|
|TRS Type-A MIDI input|Keyboard connection through an H11L1 optoisolator|
|Daughterboard|Display, touch, MIDI and power connections|
|microSD card|Boot image and waveform files|



## Build

The project uses **Vivado 2024.2**, **Vitis Unified 2024.2** and **KiCad 8.0**.
From the repository root in a Vivado 2024.2 terminal:

```powershell
vivado -mode batch -source fpga/scripts/create\_proj.tcl
```

Open `fpga/SynthSlate\_v1\_1/SynthSlate\_v1\_1.xpr` and generate the bitstream. Export
the hardware, including that bitstream, to `vitis/hw/SynthSlate\_v1\_1.xsa` using
the command printed by the script.

From a Vitis 2024.2 terminal at the repository root:

```powershell
vitis -s vitis/scripts/create\_vitis\_ws.py
```

This builds `SynthSlate\_Platform\_v1\_1` and `SynthSlate\_App\_v1\_1` in
`vitis/workspace/`. The [FPGA build guide](fpga/README.md) and
[Vitis build guide](vitis/README.md) give the complete steps, including SD boot.

Open `kicad/SynthSlate\_Cora\_Carrier.kicad\_pro` in KiCad 8.0 to work with the
daughterboard. [Hardware notes](docs/README.md#hardware-and-kicad) describe its
connections and fabrication outputs.

## Repository guide

|Location|Contents|
|-|-|
|[fpga/](fpga/README.md)|Audio RTL, pin constraints and Vivado creation scripts|
|[vitis/](vitis/README.md)|Standalone application and platform/workspace creation script|
|kicad/|Daughterboard schematic, PCB and fabrication files|
|[docs/](docs/README.md)|Signal flow and design decisions|



