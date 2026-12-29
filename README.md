# Felis

A duophonic analogue-style synthesizer for the Akai MPC (Gen1 and Gen2), laid out like the 1970s two-oscillator
"cat": the CAT SRM and its 2020 reissue. Every control of that front panel is here, where it is on the instrument,
with the same switches and the same routing. Each modulation is a three-way switch and a depth knob, and VCO 1 can
go down to 0.2 Hz to become a modulator. The filter is a four-pole low-pass made like the SSM2040.

The sound is original code. Felis uses no part of the original instrument, its name or its maker's logo.

![The panel](preview/01_panel.png)

## The pages

| Key | Page | |
|---|---|---|
| F1 | PANEL, PATCH | the whole front panel (touch any control); press F1 again for the patch bay |
| F2 | VCO 1, VCO 2 | press F2 again for VCO 2 |
| F3 | VCF | |
| F4 | ENV | the transient generators |
| F5 | KYBD . VCA | the keyboard section, the VCA and the noise |

On the zoomed pages, each row of controls is a bank of the four Q-Links, top row first. On PANEL the banks are:
- VCO 1: COARSE, FINE, depth 1, PULSE WIDTH
- VCO 2: FINE TUNE, its two depths, sawtooth
- VCF: Fc, Q, depth 2, KEYBOARD CONTROL
- the ADSR

A switch has one touch spot per position: touch a position to move the lever there. Turned by a Q-Link, a switch's
positions take equal parts of the knob's turn.

![Patch](preview/02_patch.png)
![VCO 1](preview/03_vco1.png)
![VCF](preview/05_vcf.png)
![Envelopes](preview/06_env.png)
![Keyboard and VCA](preview/07_kybd_vca.png)

## How it plays

**Two notes at once.** The lowest key held always plays VCO 2. VCO 1 follows KEYBOARD CONTROL:

| KEYBOARD CONTROL | VCO 1 plays |
|---|---|
| MONO | the lowest key too: both oscillators on one note |
| POLY | the highest key: two notes at once, each on its own oscillator |
| OFF | no key: VCO 1 stays at its COARSE frequency, a drone or a modulator |

There is one filter and one VCA for both, and a new key starts the envelopes again.

**KEYBOARD**
- PITCH BEND: an octave each way. The MIDI pitch wheel adds two semitones each way.
- OCTAVE SHIFT: two octaves down, none, or two up.
- GLIDE: an RC slide between notes, from none to about 1.6 s.
- LFO FREQ: 0.03 Hz to 30 Hz. The red lamp next to it stands for the LFO.

**VCO 1**
- FREQUENCY COARSE: 0.2 Hz to 2 kHz. While VCO 1 follows the keys, its value reads as the interval to VCO 2 ("+7.02 st"); with KEYBOARD CONTROL OFF it reads in Hz.
- FINE: ±100 cents.
- Sub octave (a square an octave down), sawtooth, triangle and pulse, all at once, each with its own fader.
- Two pitch modulations, each a switch and a depth knob:
  - sine, square or S+H;
  - ADSR, AR or VCO 2 (audio-rate cross-modulation).
- PULSE WIDTH runs from a square to a narrow pulse. Its source switch picks what moves it:
  - DC: the knob alone sets the width;
  - ADSR or sine: the knob sets how far they move it.

**VCO 2**
- FINE TUNE: ±7 semitones.
- Sub octave, square and sawtooth.
- Two modulations:
  - sine, square or S+H;
  - ADSR, AR or VCO 1.
- SYNC: VCO 1 follows VCO 2.
  - MODE A: hard sync; VCO 1 restarts with every cycle of VCO 2.
  - MODE B: soft sync; VCO 1 restarts only if it is in the second half of its own cycle.
  - (The manual does not say what the two modes are; these are Felis's.)

**VCF**
- A four-pole low-pass made like the SSM2040 of the CAT SRM: four transconductance stages with the output fed back to the input.
  - Q: the feedback. It has no gain make-up, so more Q thins the bass, as on the original.
  - The input stage saturates softly.
  - At the top of Q the filter sings by itself.
- Fc: 100 Hz to 19 kHz.
- KEYBOARD CONTROL: key tracking from OFF to MAX (an octave per octave). It counts up from the bottom C (C1), as the instrument's 0–8 V keyboard CV does, and follows the lowest key.
- Two modulations:
  - sine, square or S+H: up to two octaves each way, evenly over the knob's turn;
  - ADSR, AR or VCO 1, at audio rate. This knob acts like an audio-taper pot, as measured on the instrument: little in its first half, most of the sweep in its last third.
- VCO 1 AUDIO OFF takes VCO 1 out of the sound, while it still modulates.

**TRANSIENT GENERATORS**
- ADSR: attack, decay and release from 1.5 ms to 20 s, on the instrument's curve as measured from recordings: 4 ms at 10 %, 10 ms at 17 %, 0.15 s at 32 %, 0.2 s at 40 %, 2.2 s at 60 % and 20 s at the top.
- AR: attack and release, from 2 ms to 3.3 s on a gentler curve (about 0.4 s at 30 %, 2 s at 77 %). While a key is held it stays at the top.
- ADSR REPEAT: the ADSR starts again at the LFO's rate.
  - GATED: only while a key is held.
  - AUTO: all the time.
- SAMPLE + HOLD: at each LFO cycle, it samples the noise or VCO 1's mix.
- LFO DELAY: the sine fades in over up to 5 s after the first key. The square starts at once.

**VCA**
- ADSR, AR or BYPASS (always open: a drone).
- VOLUME.
- NOISE LEVEL: white noise into the filter.

**PATCH: the input sockets.** The MPC has no control voltages, so the panel's input sockets are patched inside
Felis.
- **Sockets:** VCO1 CV (both VCOs, as on the instrument), VCO2 CV, VCF Fc, VCF Q, VCA CV and GATE.
- **Sources:** each socket takes one: the keyboard's CV, the gate, ADSR, AR, the LFO's sine, square or S+H, VCO 1, VCO 2, MIDI velocity or the MIDI mod wheel.
- **Amount:** each socket has an attenuator from -100 % to +100 %.
  - On VCO1 CV, VCO2 CV and VCF Fc, the keyboard's CV at 100 % is an octave per octave; any other source moves them up to 2 octaves (VCF Fc: 5).
  - On VCF Q and VCA CV, 100 % adds the source's full value.
- **GATE:** a source above a quarter opens the envelopes as a key does, so an LFO square there plays notes with no key held.
- **On the panel:** touch an input socket on PANEL to pick its source. A plug shows in it, with the source's name under it.
- **PATCH page:** press F1 again. Each row is two sockets, a source and an amount each, on the four Q-Links.

The output sockets (KB CV, GATE, ADSR, AR) are the sources; EXT AUDIO, PHONES and MAIN OUT are only drawn.

The two oscillators are band-limited, sync included. Everything runs at twice the host's rate.

## MIDI controllers

Felis answers MIDI CC messages (on any channel the MPC sends to it): the control moves on screen and in the sound, and
the MPC's own parameter display follows. A switch takes its position from an equal part of 0 to 127. Where the MIDI
specification has a standard number for the job, Felis uses it; the other controls sit on numbers it leaves undefined or
general purpose.

| CC | Control | | CC | Control |
|---|---|---|---|---|
| 1 | MOD WHEEL (a patch-bay source) | | 71 | VCF Q (resonance) |
| 3 | VCO 1 FINE | | 72 | ADSR RELEASE |
| 5 | GLIDE (portamento time) | | 73 | ADSR ATTACK |
| 7 | VOLUME | | 74 | VCF Fc (cutoff) |
| 9 | VCO 1 COARSE | | 75 | ADSR DECAY |
| 14 | VCO 1 depth 2 | | 76 | LFO FREQ (vibrato rate) |
| 15 | PULSE WIDTH | | 77 | VCO 1 depth 1 (vibrato depth) |
| 16 | VCO 1 sub octave | | 78 | LFO DELAY (vibrato delay) |
| 17 | VCO 1 sawtooth | | 80–83 | patch bay amounts: VCO 1, VCO 2, VCF Fc, VCF Q |
| 18 | VCO 1 triangle | | 85, 86 | patch bay amounts: VCA, GATE |
| 19 | VCO 1 pulse | | 87 | OCTAVE SHIFT (switch) |
| 20 | VCO 2 depth 1 | | 89 | KEYBOARD CONTROL (switch) |
| 21 | VCO 2 depth 2 | | 90 | VCO 1 depth 1 source (switch) |
| 22 | VCO 2 sub octave | | 94 | VCO 2 FINE TUNE (detune) |
| 23 | VCO 2 square | | 102 | VCO 1 depth 2 source (switch) |
| 24 | VCO 2 sawtooth | | 103 | PULSE WIDTH source (switch) |
| 25 | VCF KEYBOARD | | 104 | VCO 2 depth 1 source (switch) |
| 26 | VCF depth 1 | | 105 | VCO 2 depth 2 source (switch) |
| 27 | VCF depth 2 | | 106 | SYNC (switch) |
| 28 | ADSR SUSTAIN | | 107 | VCO 1 AUDIO (switch) |
| 29 | AR ATTACK | | 108 | VCF depth 1 source (switch) |
| 30 | AR RELEASE | | 109 | VCF depth 2 source (switch) |
| 31 | NOISE | | 110 | ADSR REPEAT (switch) |
| | | | 111 | S+H SOURCE (switch) |
| | | | 112 | VCA MODE (switch) |
| | | | 113–118 | patch bay sources: VCO 1, VCO 2, VCF Fc, VCF Q, VCA, GATE |

Also: pitch bend, program change (0 to 117), and CC 120 / 123 (all notes off). Velocity and the mod wheel are
patch-bay sources, so they act only where a socket takes them.

## Random patches

The RANDOM key next to the program display writes a new patch onto the whole panel: every fader, knob and switch takes
a new position. The box under it is the kind of patch. Touch it to choose ANY, BASS, LEAD, PAD, DUO (two notes at once,
KEYBOARD CONTROL on POLY) or FX.

Each kind keeps to the ranges where it sounds right:
- one to three waves on VCO 1, and VCO 2 mostly on and slightly detuned;
- a filter that opens with the ADSR, with envelopes shaped for the kind;
- now and then vibrato, sync with a sweep, cross modulation, sample and hold, gated repeat or noise. FX goes furthest.

The patch bay and VOLUME stay as they are, so random patches are not levelled: they can differ in loudness by up to
about 20 dB. To keep a patch, save it as an MPC preset.

## Programs

118 programs, all at about the same loudness (`tests/plugin_test --levels` sets each one's VOLUME). A MIDI program
change 0 to 117 selects one.

- **1–63, the first set:** basses, leads, two-note sounds, modulation, noise and instruments.
- **64–67, heard on the instrument:** DUO RIFF, VALLEY PAD, CANADA PAD and SMOOTH LEAD. Each was set up from a demo video's panel, with the same faders and knobs, and checked against its sound.
- **68–117, in the same vein:** written as panel positions in `tools/patches.py`, as they would be set on the instrument:
  - 68–77: leads;
  - 78–87: basses;
  - 88–97: pads, several with the AR on the VCA and a slow ADSR on the filter;
  - 98–105: two-note riffs;
  - 106–111: movement (sample and hold, gated repeat, wobble);
  - 112–117: effects and percussion.
- **118:** INIT.

| | | | |
|---|---|---|---|
| 1 FELIS BASS | 31 DUO SYNC | 61 FM BELL | 91 WARM STRINGS |
| 2 SUB BASS | 32 SAMPLE HOLD | 62 RESO SWEEP | 92 PWM CHOIR |
| 3 ACID FELIS | 33 S+H OF VCO 1 | 63 SUB OCTAVES | 93 DARK DRONE PAD |
| 4 PLUCK BASS | 34 RANDOM NOTES | 64 DUO RIFF | 94 SUNRISE |
| 5 OCTAVE BASS | 35 BUBBLES | 65 VALLEY PAD | 95 NOISE BREATH |
| 6 SYNC BASS | 36 GATED REPEAT | 66 CANADA PAD | 96 FIFTH PAD |
| 7 FM GROWL | 37 AUTO REPEAT | 67 SMOOTH LEAD | 97 WIDE DUO PAD |
| 8 RUBBER BASS | 38 SIREN | 68 SILK LEAD | 98 DUO PLUCKS |
| 9 DUO BASS | 39 LASER | 69 SQUARE SOLO | 99 RIFF MACHINE |
| 10 RESO BASS | 40 VCO1 HITS VCF | 70 BRASSY LEAD | 100 STAB |
| 11 FAT SQUARE BS | 41 WOBBLE | 71 WHISTLER | 101 CLAVINET |
| 12 WOW BASS | 42 TRILL | 72 SYNC SCREAM | 102 BELL DUO |
| 13 FELIS LEAD | 43 CROSS MOD | 73 HOLLOW LEAD | 103 ORGAN DUO |
| 14 SYNC LEAD | 44 SYNC SWEEP | 74 PORTA FIFTHS | 104 FUNK DUO |
| 15 SQUARE LEAD | 45 SOFT SYNC | 75 NASAL SOLO | 105 HARP DUO |
| 16 PWM LEAD | 46 UFO | 76 RESO LEAD | 106 S+H BUBBLES |
| 17 FIFTH LEAD | 47 DELAYED VIB | 77 DUO HARMONY | 107 S+H VCO RAND |
| 18 WHISTLE | 48 WIND | 78 SUB THUMP | 108 GATED PULSE |
| 19 SCREAMER | 49 SURF | 79 RUBBER DUCK | 109 TRANCE GATE |
| 20 DUO LEAD | 50 THUNDER | 80 DEEP PULSE | 110 WOBBLE BASS |
| 21 PORTA LEAD | 51 HI HAT | 81 OCTAVE GROWL | 111 SIREN SWEEP |
| 22 NASAL LEAD | 52 SNARE | 82 FM BASS | 112 LASER ZAP |
| 23 FM LEAD | 53 TOM | 83 SQUELCH | 113 OCEAN |
| 24 DUO STRINGS | 54 ZAP | 84 WOOD BASS | 114 ROBOT TALK |
| 25 DUO BRASS | 55 NOISE SWEEP | 85 DIRTY SQUARE | 115 KICK DRUM |
| 26 DUO ORGAN | 56 FLUTE | 86 SYNC BASS 2 | 116 SNARE NOISE |
| 27 DUO PLUCK | 57 OBOE | 87 DUO BASSLINE | 117 THUNDERCLAP |
| 28 DUO CLAV | 58 CLARINET | 88 MISTY PAD | 118 INIT |
| 29 DUO PAD | 59 BRASS | 89 SLOW VALLEY |  |
| 30 DUO PWM | 60 HARPSICHORD | 90 GLACIER |  |

Notes on some programs:
- The DUO programs and most of 98–105 use KEYBOARD CONTROL POLY: hold two keys.
- WOBBLE, TRILL, WOBBLE BASS and S+H VCO RAND take VCO 1 off the keys and out of the sound, as a second LFO.
- AUTO REPEAT keeps playing while no key is held, as AUTO does.

## Building

With the [MPC Plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk) next to this folder (`../mpc-plugin-builder-sdk`, or set `$SDK`), Python 3 with Pillow and a C++17 compiler:

```
python3 tools/build.py      # native build, parameter check, skin, arm32 + arm64, validator
sh tests/run.sh             # the tests
```

`tools/make_skin.py` draws the pages. `tests/params.lock` keeps the parameters' numbers: new parameters go at the end.

## Changes

**1.1.0**
- MIDI CC control: 57 controllers move the panel's faders, knobs and switches, with the standard numbers where the MIDI
  specification has one (74 cutoff, 71 resonance, 73 attack, 72 release, 75 decay, 5 glide, 7 volume, 76 and 78 LFO
  rate and delay, 77 vibrato depth, 94 detune). The screen and the MPC's parameter display follow. See "MIDI controllers".
- A CC that arrives in the middle of an audio buffer takes effect at once, not at the next buffer.
- The parameters are unchanged (62, same numbers): projects saved with 1.0.0 load as they were.

**1.0.0**: the first release.

## Licence

GPL-3.0-only. Copyright (C) 2026 Stephane Schmitz.
