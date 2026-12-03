# FPGA design

The FPGA implements note allocation, wavetable oscillators, amplitude envelopes
and digital audio output. It supports 32 simultaneous voices using shared waveform
memory. The design targets the Cora Z7-07S and is built with Vivado 2024.2.

## Create the Vivado project

Open a Vivado 2024.2 terminal and run this command from the repository root:

```powershell
vivado -mode batch -source fpga/scripts/create_proj.tcl
```

The script adds the RTL and constraints, creates `design_1`, and generates its
VHDL wrapper. The resulting project is:

```text
fpga/SynthSlate_v1_1/SynthSlate_v1_1.xpr
```

Project creation uses a new output directory. A separate project name can be
selected when creating an additional build:

```powershell
vivado -mode batch -source fpga/scripts/create_proj.tcl -tclargs --project_name SynthSlate_v1_1_local
```

The same creation script can be run from the Vivado Tcl Console with no project open:

```tcl
source {C:/SynthSlate/fpga/scripts/create_proj.tcl}
```

## Generate the bitstream and XSA

1. Open the generated `.xpr` in Vivado.
2. Select **Generate Bitstream**. Vivado runs synthesis and implementation first.
3. Export the hardware and bitstream from the Tcl Console:

```tcl
write_hw_platform -fixed -include_bit -force {C:/SynthSlate/vitis/hw/SynthSlate_v1_1.xsa}
```

Replace the example checkout path with the repository location. The creation
script prints the export command for that location.

| Output | Path |
| --- | --- |
| Vivado project | `fpga/SynthSlate_v1_1/SynthSlate_v1_1.xpr` |
| Bitstream | `fpga/SynthSlate_v1_1/SynthSlate_v1_1.runs/impl_1/design_1_wrapper.bit` |
| Hardware handoff | `vitis/hw/SynthSlate_v1_1.xsa` |

The exported XSA is the input to the [Vitis platform build](../vitis/README.md).

## Processor interface

Two AXI GPIO peripherals expose 32-bit registers to the processor. Software
writes MIDI events to `0x41200000` and waveform/control commands to `0x41210000`.
The waveform peripheral's second channel returns command confirmations and status.

The synth core receives note events from the allocator and requests waveform
values using each voice's phase and pitch. It multiplies those values by the
voice's envelope and velocity gain, then sums the voices for I2S output.

## Clocks and reset

| Clock or enable | Frequency | Function |
| --- | --- | --- |
| PS FCLK0 | 100 MHz | AXI peripherals and waveform command processing |
| Board clock | 125 MHz | Audio Clocking Wizard input |
| Audio clock | 12.288 MHz | Voice calculations, waveform reads and I2S timing |
| `sample_tick` | 48 kHz | Starts each audio frame within the audio-clock domain |

The I2S bit clock is 3.072 MHz. Each channel carries 24 sample bits in a 32-bit
slot, and both channels receive the same mix.

The audio reset circuit holds the engine in reset while the PS reset is active
or the clock wizard is acquiring lock. It releases reset after three audio-clock
edges. Waveform-bank changes also issue a phase-reset pulse to restart oscillator
positions at the transition.

The PS SPI reference is 200 MHz from IO PLL. Software selects /8 for
25 MHz LCD transfers and /128 for 1.5625 MHz touch conversions.
The audio and AXI clocks are unchanged.

## File guide

| File | Function |
| --- | --- |
| `synth_audio_core.vhd` | Connects the allocator, waveform memory and voice engine to the block design |
| `ps_midi_note_rx.vhd` | Captures processor events and assigns notes, channels and control values to voices |
| `note_to_phase_inc.vhd` | Looks up the 24-bit phase increment for a MIDI note at 48 kHz |
| `oscillator_voice_bank.vhd` | Calculates phases and ADSR envelopes, applies gains and mixes 32 voices |
| `wavetable_morph_shared.vhd` | Stores A/B waveforms and interpolates their pitch-dependent samples |
| `i2s_audio_out.vhd` | Latches the mix for each frame and provides it to both I2S channels |
| `i2s_transceiver.vhd` | Generates I2S clocks and serializes sample data |
| `audio_reset_sync.vhd` | Synchronizes audio reset release to the audio clock |
| `synth_poly_pkg.vhd` | Defines voice counts, waveform-bank layout and interpolation calculations |
| `synth_adsr_pkg.vhd` | Defines envelope rate/level formats and defaults |
| `synth_midi_pkg.vhd` | Defines velocity gains, bend ratios and note-source identifiers |
| `scripts/create_proj.tcl` | Creates the project and adds its sources and constraints |
| `scripts/create_bd.tcl` | Creates the PS, AXI peripherals, clock/reset circuits and audio connections |
| `constraints/SynthSlate.xdc` | Assigns external signals to package pins and I/O standards |
| `constraints/SynthSlate_CDC.tcl` | Limits signal delay between the control/audio clocks and defines reset timing exceptions |

The [design notes](../docs/README.md) explain the shared-memory arrangement and
the sequence of calculations used to produce an audio sample.
