#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""patches.py - Felis's panel-written programs: the positions of the faders and knobs (0..1 of their travel, a switch
'#k' counting from its bottom position), as one would set them on the instrument. Prints them as C++ program entries
for src/Felis.cpp (between the "panel programs" markers), the times and frequencies worked out with the plugin's own
curves.

    python3 tools/patches.py --write      (rewrites the block in src/Felis.cpp)
"""
import math
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def env_time(x):        # = envTime() in Felis.cpp
    px = [0.0, 0.10, 0.17, 0.32, 0.40, 0.60, 1.0]
    pt = [0.0015, 0.004, 0.010, 0.15, 0.20, 2.2, 20.0]
    x = max(0.0, min(1.0, x))
    i = 0
    while i < 5 and x > px[i + 1]:
        i += 1
    u = (x - px[i]) / (px[i + 1] - px[i])
    return pt[i] * (pt[i + 1] / pt[i]) ** u

def ar_time(x):         # = arTime()
    return 0.002 + 3.3 * max(0.0, min(1.0, x)) ** 1.76

def coarse(hz):         # VCO1 COARSE's travel for a frequency (0.2 Hz .. 2 kHz)
    return math.log(hz / 0.2) / math.log(10000.0)

UNISON, FIFTH, OCT_UP, OCT_DOWN = coarse(261.6256), coarse(392.0), coarse(523.25), coarse(130.81)
ST = lambda s: 0.5 + s / 14.0        # VCO2 FINE TUNE's travel for s semitones

ENUM = {'Volume': 'kVolume', 'Pitch Bend': 'kBend', 'Octave Shift': 'kOctave', 'Glide': 'kGlide', 'LFO Freq': 'kLfoFreq',
        'VCO1 Fine': 'kV1Fine', 'VCO1 Coarse': 'kV1Coarse', 'Kbd Control': 'kKbdCtrl', 'VCO1 Mod 1': 'kV1Mod1Src',
        'VCO1 Depth 1': 'kV1Mod1', 'VCO1 Mod 2': 'kV1Mod2Src', 'VCO1 Depth 2': 'kV1Mod2', 'PW Source': 'kPwSrc',
        'Pulse Width': 'kPw', 'VCO1 Sub': 'kV1Sub', 'VCO1 Saw': 'kV1Saw', 'VCO1 Triangle': 'kV1Tri', 'VCO1 Pulse': 'kV1Pulse',
        'VCO2 Fine': 'kV2Fine', 'Sync': 'kSync', 'VCO2 Mod 1': 'kV2Mod1Src', 'VCO2 Depth 1': 'kV2Mod1', 'VCO2 Mod 2': 'kV2Mod2Src',
        'VCO2 Depth 2': 'kV2Mod2', 'VCO2 Sub': 'kV2Sub', 'VCO2 Square': 'kV2Square', 'VCO2 Saw': 'kV2Saw', 'VCO1 Audio': 'kV1Audio',
        'VCF Kbd': 'kVcfKbd', 'VCF Mod 1': 'kF1Src', 'VCF Depth 1': 'kF1', 'VCF Mod 2': 'kF2Src', 'VCF Depth 2': 'kF2',
        'Cutoff': 'kFc', 'Resonance': 'kQ', 'Attack': 'kAttack', 'Decay': 'kDecay', 'Sustain': 'kSustain', 'Release': 'kRelease',
        'AR Attack': 'kArAttack', 'AR Release': 'kArRelease', 'ADSR Repeat': 'kRepeat', 'S+H Source': 'kSH',
        'LFO Delay': 'kLfoDelay', 'VCA Mode': 'kVca', 'Noise Level': 'kNoise'}

def plain(name, v):
    if isinstance(v, str):
        return int(v[1:])                      # a switch's position
    if name in ('Attack', 'Decay', 'Release'):
        return env_time(v)                     # (the program table gives times in seconds)
    if name in ('AR Attack', 'AR Release'):
        return ar_time(v)
    if name == 'VCO1 Coarse':
        return 0.2 * 10000.0 ** v
    if name == 'LFO Freq':
        return 0.03 * 1000.0 ** v
    if name == 'VCO2 Fine':
        return (v - 0.5) * 14.0
    if name == 'VCO1 Fine':
        return (v - 0.5) * 200.0
    if name == 'Pitch Bend':
        return (v - 0.5) * 24.0
    if name == 'LFO Delay':
        return v * 5.0
    return v * 100.0

# every panel program starts from these positions
BASE = {'Volume': 0.8, 'Pitch Bend': 0.5, 'Octave Shift': '#1', 'Glide': 0.0, 'LFO Freq': 0.45,
        'VCO1 Fine': 0.5, 'VCO1 Coarse': UNISON, 'Kbd Control': '#0', 'VCO1 Mod 1': '#2', 'VCO1 Depth 1': 0.0,
        'VCO1 Mod 2': '#2', 'VCO1 Depth 2': 0.0, 'PW Source': '#0', 'Pulse Width': 0.0,
        'VCO1 Sub': 0.0, 'VCO1 Saw': 0.8, 'VCO1 Triangle': 0.0, 'VCO1 Pulse': 0.0,
        'VCO2 Fine': 0.5, 'Sync': '#1', 'VCO2 Mod 1': '#2', 'VCO2 Depth 1': 0.0, 'VCO2 Mod 2': '#2', 'VCO2 Depth 2': 0.0,
        'VCO2 Sub': 0.0, 'VCO2 Square': 0.0, 'VCO2 Saw': 0.0, 'VCO1 Audio': '#1',
        'VCF Kbd': 0.3, 'VCF Mod 1': '#2', 'VCF Depth 1': 0.0, 'VCF Mod 2': '#2', 'VCF Depth 2': 0.65, 'Cutoff': 0.3, 'Resonance': 0.15,
        'Attack': 0.12, 'Decay': 0.4, 'Sustain': 0.5, 'Release': 0.38, 'AR Attack': 0.1, 'AR Release': 0.3,
        'ADSR Repeat': '#1', 'S+H Source': '#0', 'LFO Delay': 0.0, 'VCA Mode': '#2', 'Noise Level': 0.0}
POLY, MONO, KOFF = '#2', '#0', '#1'
SINE, SQUARE, SH = '#2', '#1', '#0'
ADSR, AR, VCO = '#2', '#1', '#0'
VIB = lambda d, rate=0.62, delay=0.0: {'VCO1 Mod 1': SINE, 'VCO1 Depth 1': d, 'VCO2 Mod 1': SINE, 'VCO2 Depth 1': d,
                                       'LFO Freq': rate, 'LFO Delay': delay}

PROGRAMS = [
    # ---- the four patches heard on the instrument (a demo video's panel and sound, 2026-11-29)
    ('DUO RIFF', {'Kbd Control': POLY, 'VCO1 Saw': 0.85, 'VCO1 Triangle': 0.7, 'VCF Kbd': 0.2, 'VCF Depth 1': 0.45, 'LFO Freq': 0.6,
                  'VCF Depth 2': 0.78, 'Cutoff': 0.19, 'Resonance': 0.10, 'Attack': 0.17, 'Decay': 0.39, 'Sustain': 0.35, 'Release': 0.44}),
    ('VALLEY PAD', {'Kbd Control': POLY, 'VCO1 Saw': 0.9, 'VCO1 Triangle': 0.8, 'VCO1 Pulse': 0.15, 'PW Source': '#1', 'Pulse Width': 0.65,
                    'VCO2 Sub': 0.6, 'VCO2 Square': 0.7, 'VCO2 Saw': 0.7, 'VCF Kbd': 0.2, 'VCF Depth 1': 0.05, 'VCF Depth 2': 0.6,
                    'Cutoff': 0.39, 'Resonance': 0.19, 'Attack': 0.46, 'Decay': 0.04, 'Sustain': 0.54, 'Release': 0.35,
                    'LFO Freq': 0.25, 'Noise Level': 0.1, 'Volume': 0.9, 'Glide': 0.08}),
    ('CANADA PAD', {'Kbd Control': MONO, 'VCO1 Coarse': FIFTH, 'VCO1 Sub': 0.53, 'VCO1 Saw': 0.6, 'VCO1 Triangle': 0.7, 'VCO1 Pulse': 0.27,
                    'PW Source': '#2', 'Pulse Width': 0.65, 'VCO1 Mod 2': AR, 'VCO2 Sub': 0.14, 'VCO2 Square': 0.44, 'VCO2 Saw': 0.64,
                    'VCO2 Mod 2': AR, 'VCF Kbd': 0.5, 'VCF Depth 2': 0.6, 'Cutoff': 0.21, 'Resonance': 0.26,
                    'Attack': 0.6, 'Decay': 0.75, 'Sustain': 0.43, 'Release': 0.37, 'AR Attack': 0.3, 'AR Release': 0.77, 'VCA Mode': AR,
                    'Noise Level': 0.43, 'LFO Freq': 0.33, 'LFO Delay': 0.5, 'Glide': 0.47, 'Volume': 0.9}),
    ('SMOOTH LEAD', {'Kbd Control': MONO, 'Glide': 0.26, 'LFO Freq': 0.4, 'VCO1 Sub': 0.75, 'VCO1 Saw': 0.21, 'VCO1 Triangle': 0.21,
                     'VCO1 Pulse': 0.91, 'PW Source': '#1', 'Pulse Width': 0.35, 'VCO2 Fine': 0.49, 'VCO2 Sub': 0.74, 'VCO2 Square': 0.53,
                     'VCO2 Saw': 0.67, 'VCF Kbd': 0.2, 'VCF Depth 2': 0.6, 'Cutoff': 0.31, 'Resonance': 0.13, 'Attack': 0.1, 'Decay': 0.32,
                     'Sustain': 0.27, 'Release': 0.45, 'AR Attack': 0.11, 'AR Release': 0.25, 'VCA Mode': AR, 'Noise Level': 0.48,
                     'S+H Source': '#1', 'Volume': 0.9}),
    # ---- leads
    ('SILK LEAD', dict({'VCO1 Saw': 0.7, 'VCO1 Sub': 0.3, 'VCO2 Saw': 0.6, 'VCO2 Fine': ST(0.1), 'Cutoff': 0.36, 'Resonance': 0.25,
                        'VCF Depth 2': 0.62, 'Attack': 0.14, 'Decay': 0.42, 'Sustain': 0.6, 'Release': 0.4, 'Glide': 0.2}, **VIB(0.22, 0.62, 0.25))),
    ('SQUARE SOLO', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.9, 'VCO2 Square': 0.6, 'VCO2 Sub': 0.4, 'Cutoff': 0.4, 'Resonance': 0.2,
                     'VCF Depth 2': 0.6, 'Sustain': 0.7, 'Glide': 0.25}),
    ('BRASSY LEAD', {'VCO1 Saw': 0.9, 'VCO2 Saw': 0.8, 'VCO2 Fine': ST(0.12), 'Cutoff': 0.26, 'VCF Depth 2': 0.72,
                     'Attack': 0.3, 'Decay': 0.45, 'Sustain': 0.55, 'Release': 0.38}),
    ('WHISTLER', dict({'VCO1 Saw': 0, 'VCO1 Triangle': 0.9, 'Cutoff': 0.55, 'Resonance': 0.05, 'VCF Depth 2': 0.3}, **VIB(0.2, 0.62, 0.3))),
    ('SYNC SCREAM', {'Sync': '#2', 'VCO1 Coarse': coarse(392.0), 'VCO1 Mod 2': ADSR, 'VCO1 Depth 2': 0.45, 'VCO1 Saw': 1.0,
                     'Cutoff': 0.45, 'Resonance': 0.3, 'VCF Depth 2': 0.5, 'Sustain': 0.4}),
    ('HOLLOW LEAD', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.8, 'PW Source': '#2', 'Pulse Width': 0.55, 'LFO Freq': 0.55, 'VCO2 Square': 0.5,
                     'Cutoff': 0.38, 'Resonance': 0.3}),
    ('PORTA FIFTHS', {'VCO1 Coarse': FIFTH, 'VCO1 Saw': 0.8, 'VCO2 Saw': 0.8, 'Glide': 0.5, 'Cutoff': 0.34, 'VCF Depth 2': 0.6}),
    ('NASAL SOLO', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.9, 'Pulse Width': 0.8, 'Cutoff': 0.3, 'Resonance': 0.5, 'VCF Depth 2': 0.55,
                    'VCF Kbd': 0.5}),
    ('RESO LEAD', {'VCO1 Saw': 0.9, 'Resonance': 0.62, 'Cutoff': 0.28, 'VCF Depth 2': 0.7, 'Decay': 0.45, 'Sustain': 0.45}),
    ('DUO HARMONY', dict({'Kbd Control': POLY, 'VCO1 Saw': 0.8, 'VCO2 Saw': 0.7, 'Cutoff': 0.35, 'VCF Depth 2': 0.6}, **VIB(0.15))),
    # ---- basses
    ('SUB THUMP', {'VCO1 Saw': 0, 'VCO1 Sub': 0.65, 'VCO1 Triangle': 0.5, 'VCO2 Sub': 0.45, 'Cutoff': 0.15, 'Resonance': 0.1,
                   'VCF Depth 2': 0.6, 'Attack': 0.05, 'Decay': 0.36, 'Sustain': 0.2, 'Release': 0.25}),
    ('RUBBER DUCK', {'VCO1 Saw': 0.85, 'Resonance': 0.45, 'Cutoff': 0.25, 'VCF Depth 2': 0.76, 'Decay': 0.37, 'Sustain': 0.25, 'Glide': 0.3}),
    ('DEEP PULSE', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.9, 'PW Source': '#1', 'Pulse Width': 0.3, 'VCO1 Sub': 0.7, 'Cutoff': 0.18,
                    'VCF Depth 2': 0.7, 'Decay': 0.4, 'Sustain': 0.3}),
    ('OCTAVE GROWL', {'VCO1 Coarse': OCT_DOWN, 'VCO1 Saw': 0.85, 'VCO2 Saw': 0.8, 'VCO2 Fine': ST(0.1), 'Cutoff': 0.2,
                      'Resonance': 0.35, 'VCF Depth 2': 0.72}),
    ('FM BASS', {'VCO1 Mod 2': VCO, 'VCO1 Depth 2': 0.3, 'VCO1 Saw': 0.8, 'Cutoff': 0.2, 'VCF Depth 2': 0.7, 'Resonance': 0.3}),
    ('SQUELCH', {'VCO1 Saw': 1.0, 'VCO1 Sub': 0.5, 'Resonance': 0.6, 'Cutoff': 0.3, 'VCF Depth 2': 0.8, 'Decay': 0.36, 'Sustain': 0.1, 'Glide': 0.2}),
    ('WOOD BASS', {'VCO1 Saw': 0, 'VCO1 Triangle': 0.9, 'VCO1 Sub': 0.5, 'Cutoff': 0.22, 'VCF Depth 2': 0.55,
                   'Attack': 0.06, 'Decay': 0.38, 'Sustain': 0.1, 'Release': 0.3}),
    ('DIRTY SQUARE', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.95, 'VCO2 Square': 0.9, 'VCO1 Sub': 0.6, 'VCO2 Sub': 0.6, 'Cutoff': 0.25,
                      'Resonance': 0.25, 'VCF Depth 2': 0.6}),
    ('SYNC BASS 2', {'Sync': '#2', 'VCO1 Coarse': OCT_UP, 'VCO1 Mod 2': ADSR, 'VCO1 Depth 2': 0.5, 'Cutoff': 0.3,
                     'VCF Depth 2': 0.55, 'Decay': 0.38, 'Sustain': 0.25}),
    ('DUO BASSLINE', {'Kbd Control': POLY, 'VCO1 Saw': 0.85, 'VCO2 Square': 0.8, 'Cutoff': 0.18, 'VCF Depth 2': 0.7,
                      'Decay': 0.37, 'Sustain': 0.2}),
    # ---- pads
    ('MISTY PAD', {'VCO1 Saw': 0.7, 'VCO1 Sub': 0.3, 'VCO2 Saw': 0.7, 'VCO2 Fine': ST(0.12), 'Cutoff': 0.3, 'Resonance': 0.2,
                   'VCF Depth 2': 0.55, 'VCF Depth 1': 0.25, 'LFO Freq': 0.3, 'Attack': 0.55, 'Decay': 0.62, 'Sustain': 0.7,
                   'Release': 0.5, 'VCA Mode': AR, 'AR Attack': 0.35, 'AR Release': 0.7}),
    ('SLOW VALLEY', {'Kbd Control': POLY, 'VCO1 Saw': 0.85, 'VCO1 Triangle': 0.7, 'VCO2 Sub': 0.5, 'VCO2 Square': 0.6, 'VCO2 Saw': 0.6,
                     'Cutoff': 0.36, 'VCF Depth 2': 0.6, 'Attack': 0.5, 'Decay': 0.1, 'Sustain': 0.5, 'Release': 0.45,
                     'Noise Level': 0.1, 'VCF Kbd': 0.2}),
    ('GLACIER', {'VCO1 Saw': 0, 'VCO1 Triangle': 0.8, 'VCO1 Pulse': 0.4, 'PW Source': '#2', 'Pulse Width': 0.6, 'VCO2 Saw': 0.5,
                 'Cutoff': 0.28, 'VCF Depth 2': 0.6, 'Attack': 0.6, 'Decay': 0.7, 'Sustain': 0.6, 'Release': 0.55,
                 'VCA Mode': AR, 'AR Attack': 0.4, 'AR Release': 0.8, 'LFO Freq': 0.3}),
    ('WARM STRINGS', dict({'Kbd Control': POLY, 'VCO1 Saw': 0.8, 'VCO2 Saw': 0.8, 'VCO2 Fine': ST(0.15), 'Cutoff': 0.38, 'Resonance': 0.1,
                           'VCF Depth 2': 0.45, 'Attack': 0.45, 'Decay': 0.5, 'Sustain': 0.8, 'Release': 0.5}, **VIB(0.12, 0.55))),
    ('PWM CHOIR', {'VCO1 Saw': 0, 'VCO1 Pulse': 0.9, 'PW Source': '#2', 'Pulse Width': 0.7, 'LFO Freq': 0.35, 'VCO2 Square': 0.5,
                   'Cutoff': 0.34, 'VCF Depth 2': 0.4, 'Attack': 0.5, 'Release': 0.5, 'VCA Mode': AR, 'AR Attack': 0.35, 'AR Release': 0.6}),
    ('DARK DRONE PAD', {'VCO1 Sub': 0.55, 'VCO1 Saw': 0.4, 'VCO2 Sub': 0.5, 'VCO2 Saw': 0.4, 'VCO2 Fine': ST(-0.12), 'Cutoff': 0.2,
                        'Resonance': 0.4, 'VCF Depth 1': 0.35, 'LFO Freq': 0.2, 'VCF Depth 2': 0.5, 'Attack': 0.55, 'Release': 0.55,
                        'Sustain': 0.7}),
    ('SUNRISE', {'Cutoff': 0.15, 'VCF Depth 2': 0.78, 'Attack': 0.62, 'Decay': 0.75, 'Sustain': 0.7, 'Release': 0.5,
                 'VCO1 Saw': 0.8, 'VCO2 Saw': 0.7, 'VCO2 Fine': ST(0.08)}),
    ('NOISE BREATH', {'VCO1 Saw': 0, 'VCO1 Triangle': 0.6, 'VCO2 Square': 0.4, 'Noise Level': 0.7, 'Cutoff': 0.5, 'Resonance': 0.35,
                      'VCF Depth 2': 0.5, 'Attack': 0.45, 'Release': 0.5, 'VCA Mode': AR, 'AR Attack': 0.35, 'AR Release': 0.6}),
    ('FIFTH PAD', {'VCO1 Coarse': FIFTH, 'VCO1 Saw': 0.6, 'VCO1 Triangle': 0.6, 'VCO2 Saw': 0.7, 'VCO2 Sub': 0.3, 'Cutoff': 0.25,
                   'VCF Depth 2': 0.62, 'VCF Kbd': 0.5, 'Attack': 0.58, 'Decay': 0.75, 'Sustain': 0.45, 'Release': 0.4,
                   'VCA Mode': AR, 'AR Attack': 0.3, 'AR Release': 0.75, 'Noise Level': 0.3, 'Glide': 0.3}),
    ('WIDE DUO PAD', {'Kbd Control': POLY, 'VCO1 Saw': 0.75, 'VCO2 Saw': 0.75, 'VCO2 Mod 1': SINE, 'VCO2 Depth 1': 0.1, 'LFO Freq': 0.25,
                      'Cutoff': 0.32, 'VCF Depth 2': 0.5, 'Attack': 0.5, 'Release': 0.55, 'VCA Mode': AR, 'AR Attack': 0.4,
                      'AR Release': 0.7}),
    # ---- two notes at once
    ('DUO PLUCKS', {'Kbd Control': POLY, 'VCO1 Saw': 0.8, 'VCO1 Triangle': 0.5, 'VCO2 Square': 0.6, 'Cutoff': 0.2, 'VCF Depth 2': 0.78,
                    'Attack': 0.15, 'Decay': 0.36, 'Sustain': 0.2, 'Release': 0.35}),
    ('RIFF MACHINE', {'Kbd Control': POLY, 'VCO1 Saw': 0.85, 'VCO1 Triangle': 0.7, 'Cutoff': 0.19, 'VCF Depth 2': 0.78, 'VCF Kbd': 0.2,
                      'VCF Depth 1': 0.35, 'LFO Freq': 0.6, 'Attack': 0.17, 'Decay': 0.39, 'Sustain': 0.35, 'Release': 0.44}),
    ('STAB', {'Kbd Control': POLY, 'VCO1 Saw': 0.9, 'VCO2 Saw': 0.9, 'Cutoff': 0.22, 'Resonance': 0.3, 'VCF Depth 2': 0.74,
              'Attack': 0.1, 'Decay': 0.37, 'Sustain': 0.0, 'Release': 0.3}),
    ('CLAVINET', {'Kbd Control': POLY, 'VCO1 Saw': 0, 'VCO1 Pulse': 0.9, 'Pulse Width': 0.85, 'Cutoff': 0.3, 'Resonance': 0.35,
                  'VCF Depth 2': 0.6, 'Decay': 0.36, 'Sustain': 0.0, 'Release': 0.28}),
    ('BELL DUO', {'Kbd Control': POLY, 'VCO1 Mod 2': VCO, 'VCO1 Depth 2': 0.35, 'VCO1 Saw': 0, 'VCO1 Triangle': 0.9, 'VCO2 Fine': ST(5),
                  'Cutoff': 0.6, 'VCF Depth 2': 0.3, 'Attack': 0.05, 'Decay': 0.5, 'Sustain': 0.0, 'Release': 0.5}),
    ('ORGAN DUO', {'Kbd Control': POLY, 'VCO1 Saw': 0, 'VCO1 Sub': 0.6, 'VCO1 Triangle': 0.8, 'VCO1 Pulse': 0.3, 'VCO2 Square': 0.7,
                   'VCO2 Sub': 0.5, 'Cutoff': 0.45, 'VCF Depth 2': 0.0, 'Attack': 0.05, 'Sustain': 1.0, 'Release': 0.2}),
    ('FUNK DUO', {'Kbd Control': POLY, 'VCO1 Saw': 0, 'VCO1 Pulse': 0.8, 'Pulse Width': 0.4, 'VCO2 Saw': 0.6, 'Cutoff': 0.2,
                  'Resonance': 0.45, 'VCF Depth 2': 0.75, 'Decay': 0.36, 'Sustain': 0.15, 'Release': 0.3}),
    ('HARP DUO', {'Kbd Control': POLY, 'VCO1 Saw': 0.3, 'VCO1 Triangle': 0.8, 'VCO2 Square': 0.4, 'Cutoff': 0.32, 'VCF Depth 2': 0.55,
                  'Attack': 0.08, 'Decay': 0.5, 'Sustain': 0.0, 'Release': 0.5}),
    # ---- movement
    ('S+H BUBBLES', {'VCF Mod 1': SH, 'VCF Depth 1': 0.55, 'LFO Freq': 0.62, 'Resonance': 0.5, 'Cutoff': 0.56, 'VCF Depth 2': 0.3,
                     'VCO1 Saw': 0.6, 'VCO1 Triangle': 0.6, 'VCO2 Saw': 0.5, 'Sustain': 0.9}),
    ('S+H VCO RAND', {'S+H Source': '#1', 'Kbd Control': KOFF, 'VCO1 Coarse': coarse(7.0), 'VCO1 Audio': '#0', 'VCO1 Saw': 0.8,
                      'VCO2 Mod 1': SH, 'VCO2 Depth 1': 0.3, 'LFO Freq': 0.6, 'VCO2 Square': 0.7, 'Cutoff': 0.4, 'VCF Depth 2': 0.5,
                      'Sustain': 0.8}),
    ('GATED PULSE', {'ADSR Repeat': '#2', 'LFO Freq': 0.55, 'VCO1 Saw': 0, 'VCO1 Pulse': 0.8, 'VCO2 Square': 0.5, 'VCF Depth 2': 0.7,
                     'Decay': 0.34, 'Sustain': 0.0, 'Cutoff': 0.2, 'Resonance': 0.4}),
    ('TRANCE GATE', {'ADSR Repeat': '#2', 'LFO Freq': 0.62, 'VCO1 Saw': 0.8, 'VCO2 Saw': 0.8, 'VCO2 Fine': ST(0.12), 'Cutoff': 0.25,
                     'VCF Depth 2': 0.6, 'Attack': 0.1, 'Decay': 0.35, 'Sustain': 0.1}),
    ('WOBBLE BASS', {'Kbd Control': KOFF, 'VCO1 Coarse': coarse(2.5), 'VCO1 Audio': '#0', 'VCO1 Saw': 0, 'VCO1 Triangle': 0.8,
                     'VCF Mod 2': VCO, 'VCF Depth 2': 0.6, 'VCO2 Saw': 0.9, 'VCO2 Sub': 0.7, 'Cutoff': 0.2, 'Resonance': 0.5, 'Sustain': 0.9}),
    ('SIREN SWEEP', {'VCO1 Mod 1': SINE, 'VCO1 Depth 1': 0.55, 'VCO2 Mod 1': SINE, 'VCO2 Depth 1': 0.55, 'LFO Freq': 0.3,
                     'VCO1 Saw': 0, 'VCO1 Triangle': 0.7, 'VCO2 Square': 0.4, 'Cutoff': 0.5, 'Sustain': 0.9}),
    # ---- effects and percussion
    ('LASER ZAP', {'VCO1 Mod 2': ADSR, 'VCO1 Depth 2': 0.75, 'VCO2 Mod 2': ADSR, 'VCO2 Depth 2': 0.75, 'VCO1 Saw': 0, 'VCO1 Pulse': 0.8,
                   'Attack': 0.05, 'Decay': 0.38, 'Sustain': 0.0, 'Release': 0.3, 'Cutoff': 0.45, 'Resonance': 0.45}),
    ('OCEAN', {'VCO1 Saw': 0, 'Noise Level': 0.9, 'Cutoff': 0.35, 'Resonance': 0.55, 'VCF Depth 1': 0.5, 'LFO Freq': 0.18,
               'VCF Depth 2': 0.0, 'Attack': 0.6, 'Release': 0.6, 'VCA Mode': AR, 'AR Attack': 0.5, 'AR Release': 0.85}),
    ('ROBOT TALK', {'VCF Mod 1': SH, 'VCF Depth 1': 0.45, 'LFO Freq': 0.65, 'Resonance': 0.75, 'Cutoff': 0.38, 'VCO2 Square': 0.7,
                    'VCO1 Saw': 0, 'VCO1 Pulse': 0.7, 'Pulse Width': 0.6, 'VCF Depth 2': 0.0, 'Sustain': 0.9}),
    ('KICK DRUM', {'VCO1 Saw': 0, 'VCO1 Triangle': 1.0, 'VCO1 Mod 2': ADSR, 'VCO1 Depth 2': 0.55, 'Attack': 0.02, 'Decay': 0.36,
                   'Sustain': 0.0, 'Release': 0.3, 'Cutoff': 0.5, 'VCF Depth 2': 0.0}),
    ('SNARE NOISE', {'VCO1 Saw': 0, 'VCO1 Triangle': 0.5, 'Noise Level': 0.8, 'VCO1 Mod 2': ADSR, 'VCO1 Depth 2': 0.4, 'Cutoff': 0.7,
                     'Resonance': 0.2, 'VCF Depth 2': 0.4, 'Attack': 0.02, 'Decay': 0.39, 'Sustain': 0.0, 'Release': 0.3}),
    ('THUNDERCLAP', {'VCO1 Saw': 0, 'Noise Level': 1.0, 'Cutoff': 0.25, 'Resonance': 0.5, 'VCF Depth 2': 0.7, 'Attack': 0.05,
                     'Decay': 0.62, 'Sustain': 0.0, 'Release': 0.62}),
]


def cpp_lines():
    out = []
    for name, over in PROGRAMS:
        p = dict(BASE)
        p.update(over)
        sets = ', '.join('{%s, %sf}' % (ENUM[k], ('%.4f' % plain(k, v)).rstrip('0').rstrip('.') if not isinstance(v, str)
                                          else str(plain(k, v)))
                         for k, v in p.items())
        sets = re.sub(r'\{(k\w+), (-?\d+)f\}', r'{\1, \2.0f}', sets)
        out.append('        {"%s", {%s}},' % (name, sets))
    return out


def main():
    lines = cpp_lines()
    if len(PROGRAMS) != 54:
        sys.exit('patches.py: %d programs, not 54' % len(PROGRAMS))
    names = [n for n, _ in PROGRAMS]
    if len(set(names)) != len(names) or any(len(n) > 20 for n in names):
        sys.exit('patches.py: a name repeated or longer than 20 characters')
    if '--write' not in sys.argv:
        print('\n'.join(lines))
        return
    path = os.path.join(ROOT, 'src', 'Felis.cpp')
    src = open(path).read()
    begin, end = '        // ---- panel programs (tools/patches.py)\n', '        // ---- end of the panel programs\n'
    block = begin + '\n'.join(lines) + '\n' + end
    if begin in src:
        i, j = src.index(begin), src.index(end) + len(end)
        src = src[:i] + block + src[j:]
    else:
        k = src.index('        {"INIT", ')
        src = src[:k] + block + src[k:]
    open(path, 'w').write(src)
    print('src/Felis.cpp: %d panel programs written' % len(lines))


if __name__ == '__main__':
    main()
