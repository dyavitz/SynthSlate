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

- **Waveform drawing:** FREE produces smoothed curves, and STEP produces horizontal
  and vertical segments. FIT stretches a stroke across a full cycle, while ABS
  preserves its horizontal position.
- **Wavetable morphing:** The FPGA blends waveform A and B continuously. The screen
  slider and MIDI modulation wheel share control of the blend.
- **32-voice synthesis:** Independent oscillators and amplitude envelopes use shared
  waveform memory and a scheduled calculation pipeline.
- **ADSR controls:** Attack, decay, sustain and release are adjustable from the screen.
- **MIDI expression:** Velocity sensitivity can be toggled, and pitch bend covers
  two semitones in either direction.
- **WAV presets:** Five SD-card slots support saving, recalling and exchanging
  waveform files. Exported files have been tested in Serum.
- **Standalone operation:** The system boots from SD, and the PLAY button produces
  a test note for drawing and listening without a keyboard.

## Hardware

| Component | Purpose |
| --- | --- |
| Cora Z7-07S | Zynq-7000 ARM processor and FPGA |
| ILI9488 display | 480x320 graphical interface in landscape orientation |
| XPT2046 controller | Resistive-touch coordinate measurement |
| Pmod I2S2 on JA | Digital-to-analog conversion for line output |
| TRS Type-A MIDI input | Keyboard connection through an H11L1 optoisolator |
| Daughterboard | Display, touch, MIDI and power connections |
| microSD card | Boot image and waveform files |
| Regulated 5 V supply | External system power |

The output sends the synthesized mix to both audio channels.

## Build

The project uses **Vivado 2024.2**, **Vitis Unified 2024.2** and **KiCad 8.0**.
The AMD installation requires Zynq-7000 support for `xc7z007sclg400-1`.

From the repository root in a Vivado 2024.2 terminal:

```powershell
vivado -mode batch -source fpga/scripts/create_proj.tcl
```

Open `fpga/SynthSlate_v1_1/SynthSlate_v1_1.xpr` and generate the bitstream. Export
the hardware, including that bitstream, to `vitis/hw/SynthSlate_v1_1.xsa` using
the command printed by the script.

From a Vitis 2024.2 terminal at the repository root:

```powershell
vitis -s vitis/scripts/create_vitis_ws.py
```

This builds `SynthSlate_Platform_v1_1` and `SynthSlate_App_v1_1` in
`vitis/workspace/`. The [FPGA build guide](fpga/README.md) and
[Vitis build guide](vitis/README.md) give the complete steps, including SD boot.

Open `kicad/SynthSlate_Cora_Carrier.kicad_pro` in KiCad 8.0 to work with the
daughterboard. [Hardware notes](docs/README.md#hardware-and-kicad) describe its
connections and fabrication outputs.

## Repository guide

| Location | Contents |
| --- | --- |
| [fpga/](fpga/README.md) | Audio RTL, pin constraints and Vivado creation scripts |
| [vitis/](vitis/README.md) | Standalone application and platform/workspace creation script |
| kicad/ | Daughterboard schematic, PCB and fabrication files |
| [docs/](docs/README.md) | Signal flow and design decisions |
| [THIRD_PARTY.md](THIRD_PARTY.md) | Library sources and project adaptations |

## License

SynthSlate is available under the [MIT license](LICENSE). The bundled display,
graphics and AMD support files include their respective license notices.
