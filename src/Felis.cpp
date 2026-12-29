// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Stephane Schmitz
//
// Felis - a duophonic analogue-style synthesizer for the MPC, laid out like the 1970s two-oscillator "cat"
// (engine.h has the sound). Every control of that front panel is a parameter here, with the same switches and
// the same routing: each modulation is a three-way switch and a depth knob.
//
// Host patterns (as Rack-95 and MultiTones): a choice is an equal part of a Q-Link's turn (zone()); the plugin's
// answers to the host (a program's values) are told from process(); never a display update.

#include "mpc_plugin.h"

#include "engine.h"
#include "program_levels.h"
#include "trace.h"

#include <array>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

using namespace felis;

// ------------------------------------------------------------------------------------- parameters
// The order is permanent (projects keep parameter numbers): new parameters go at the end.
enum P
{
    kVolume = 0, kBend, kOctave, kGlide, kLfoFreq,
    kV1Fine, kV1Coarse, kKbdCtrl, kV1Mod1Src, kV1Mod1, kV1Mod2Src, kV1Mod2, kPwSrc, kPw,
    kV1Sub, kV1Saw, kV1Tri, kV1Pulse,
    kV2Fine, kSync, kV2Mod1Src, kV2Mod1, kV2Mod2Src, kV2Mod2, kV2Sub, kV2Square, kV2Saw,
    kV1Audio, kVcfKbd, kF1Src, kF1, kF2Src, kF2, kFc, kQ,
    kAttack, kDecay, kSustain, kRelease, kArAttack, kArRelease, kRepeat, kSH, kLfoDelay,
    kVca, kNoise, kProgram, kProgramView,
    // the patch bay (1.0.0): each input socket's source and attenuator
    kV1CvSrc, kV1CvAmt, kV2CvSrc, kV2CvAmt, kFcCvSrc, kFcCvAmt, kQCvSrc, kQCvAmt, kVcaCvSrc, kVcaCvAmt, kGateSrc, kGateAmt,
    // the random patch generator: its button and its kind
    kRandom, kRandomKind,
    kNumParams
};

constexpr float kUnison = 261.6256f;       // VCO 1's COARSE in tune with VCO 2 (middle C)
constexpr float kFifth = kUnison * 1.4983071f, kOctUp = kUnison * 2.0f, kOctDown = kUnison * 0.5f;

// The envelope faders, as measured on the instrument (four recordings, 2026-11-29; each point read from a fader in a
// video frame, so a few % of travel either way):
//   ADSR: through the measured times, exponential between them: 4 ms at 10 %, 10 ms at 17 %, 0.15 s at 32 %, 0.2 s at
//         40 %, 2.2 s at 60 %, 20 s at the top
//   AR:   a gentle curve, about 0.4 s at 30 % and 2.1 s at 77 % (the instrument's simpler generator): 3.3 s x travel^1.76
inline float envTime(float x)
{
    static const float px[] = {0.0f, 0.10f, 0.17f, 0.32f, 0.40f, 0.60f, 1.0f};
    static const float pt[] = {0.0015f, 0.004f, 0.010f, 0.15f, 0.20f, 2.2f, 20.0f};
    x = std::max(0.0f, std::min(1.0f, x));
    int i = 0;
    while (i < 5 && x > px[i + 1]) ++i;
    const float u = (x - px[i]) / (px[i + 1] - px[i]);
    return pt[i] * std::pow(pt[i + 1] / pt[i], u);
}
inline float arTime(float x) { return 0.002f + 3.3f * std::pow(std::max(0.0f, std::min(1.0f, x)), 1.76f); }
inline float travelFor(float (*f)(float), float seconds)
{
    float lo = 0, hi = 1;
    for (int i = 0; i < 40; ++i) { const float m = 0.5f * (lo + hi); (f(m) < seconds ? lo : hi) = m; }
    return 0.5f * (lo + hi);
}
inline float envTravel(float seconds) { return travelFor(envTime, seconds); }
inline float arTravel(float seconds) { return travelFor(arTime, seconds); }

// ------------------------------------------------------------------------------------- factory programs
// Choice values count from each switch's bottom position: Octave -2/0/+2; Kbd Mono/Off/Poly; the upper mod
// switches S+H/Square/Sine; the lower ones VCO/AR/ADSR; PW DC/ADSR/Sine; Sync B/Off/A; Repeat Auto/Off/Gated;
// S+H Noise/VCO1; VCA Bypass/AR/ADSR; VCO1 Audio Off/On. Times in seconds.
struct Set { int p; float v; };
struct ProgramDef { const char* name; std::vector<Set> sets; };

// a few shapes many programs share
#define SAWS {kV1Saw, 85}, {kV2Saw, 75}, {kV2Fine, 0.07f}
#define VIB(d, del) {kV1Mod1Src, 2}, {kV1Mod1, d}, {kV2Mod1Src, 2}, {kV2Mod1, d}, {kLfoFreq, 5.5f}, {kLfoDelay, del}
#define ENV(a, d, s, r) {kAttack, a}, {kDecay, d}, {kSustain, s}, {kRelease, r}
#define POLY {kKbdCtrl, 2}

const std::vector<ProgramDef>& factoryPrograms()
{
    static const std::vector<ProgramDef> progs = {
        // basses
        {"FELIS BASS", {{kV1Saw, 90}, {kV1Sub, 70}, {kV2Saw, 60}, {kV2Fine, 0.06f}, {kQ, 35}, ENV(0.002f, 0.35f, 20, 0.1f), {kFc, 0.0f}, {kVcfKbd, 8.4f}, {kF1, 0.0f}, {kF2, 62.6f}}},
        {"SUB BASS", {{kV1Saw, 0}, {kV1Sub, 100}, {kV1Tri, 80}, {kV2Sub, 60}, {kQ, 10}, ENV(0.003f, 0.5f, 60, 0.12f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 47.9f}}},
        {"ACID FELIS", {{kV1Saw, 100}, {kQ, 78}, {kGlide, 25}, ENV(0.002f, 0.25f, 0, 0.08f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 65.1f}}},
        {"PLUCK BASS", {{kV1Saw, 0}, {kV1Pulse, 90}, {kPw, 40}, {kV2Saw, 70}, {kQ, 40}, ENV(0.002f, 0.18f, 0, 0.1f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 69.7f}}},
        {"OCTAVE BASS", {{kV1Coarse, kOctDown}, {kV1Saw, 80}, {kV2Saw, 80}, {kQ, 30}, ENV(0.002f, 0.4f, 30, 0.1f), {kFc, 0.0f}, {kVcfKbd, 23.3f}, {kF1, 0.0f}, {kF2, 57.3f}}},
        {"SYNC BASS", {{kSync, 2}, {kV1Coarse, kOctUp}, {kV1Mod2Src, 2}, {kV1Mod2, 45}, {kV1Saw, 100}, {kQ, 20}, ENV(0.002f, 0.3f, 30, 0.1f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 47.9f}}},
        {"FM GROWL", {{kV1Mod2Src, 0}, {kV1Mod2, 35}, {kV1Saw, 90}, {kV2Fine, -5}, {kQ, 45}, ENV(0.002f, 0.4f, 40, 0.1f), {kFc, 0.0f}, {kVcfKbd, 33.3f}, {kF1, 0.0f}, {kF2, 54.3f}}},
        {"RUBBER BASS", {{kV1Saw, 0}, {kV1Tri, 100}, {kV1Sub, 60}, {kGlide, 30}, {kQ, 55}, ENV(0.002f, 0.3f, 40, 0.1f), {kFc, 2.2f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 51.1f}}},
        {"DUO BASS", {POLY, {kV1Saw, 85}, {kV2Square, 75}, {kQ, 30}, ENV(0.002f, 0.3f, 25, 0.1f), {kFc, 0.0f}, {kVcfKbd, 18.4f}, {kF1, 0.0f}, {kF2, 60.0f}}},
        {"RESO BASS", {{kV1Saw, 90}, {kV2Saw, 70}, {kV2Fine, -0.08f}, {kQ, 70}, ENV(0.002f, 0.5f, 10, 0.15f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 60.0f}}},
        {"FAT SQUARE BS", {{kV1Saw, 0}, {kV1Pulse, 90}, {kV1Sub, 80}, {kV2Square, 70}, {kV2Sub, 60}, {kQ, 20}, ENV(0.002f, 0.6f, 40, 0.12f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 54.3f}}},
        {"WOW BASS", {{kV1Saw, 90}, {kV2Saw, 80}, {kQ, 60}, ENV(0.12f, 0.5f, 30, 0.15f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 62.6f}}},
        // leads
        {"FELIS LEAD", {SAWS, {kQ, 30}, VIB(22, 0.6f), {kGlide, 15}, ENV(0.01f, 0.4f, 80, 0.25f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 47.9f}}},
        {"SYNC LEAD", {{kSync, 2}, {kV1Coarse, kFifth}, {kV1Mod2Src, 2}, {kV1Mod2, 40}, {kV1Saw, 100}, {kQ, 20}, VIB(18, 0.5f), ENV(0.01f, 0.6f, 50, 0.3f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"SQUARE LEAD", {{kV1Saw, 0}, {kV1Pulse, 90}, {kV2Square, 70}, {kV2Fine, 0.06f}, {kQ, 25}, VIB(20, 0.4f), ENV(0.01f, 0.4f, 80, 0.2f), {kFc, 31.0f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"PWM LEAD", {{kV1Saw, 0}, {kV1Pulse, 100}, {kPwSrc, 2}, {kPw, 70}, {kLfoFreq, 4}, {kQ, 20}, ENV(0.01f, 0.4f, 80, 0.25f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"FIFTH LEAD", {{kV1Coarse, kFifth}, {kV1Saw, 80}, {kV2Saw, 80}, {kQ, 35}, ENV(0.01f, 0.4f, 75, 0.25f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 47.9f}}},
        {"WHISTLE", {{kV1Saw, 0}, {kV1Tri, 100}, {kQ, 0}, VIB(20, 0.3f), ENV(0.04f, 0.4f, 90, 0.3f), {kFc, 54.6f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 0.0f}}},
        {"SCREAMER", {SAWS, {kQ, 85}, {kGlide, 20}, VIB(16, 0.8f), ENV(0.01f, 0.5f, 70, 0.3f), {kFc, 15.3f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 51.1f}}},
        {"DUO LEAD", {POLY, {kV1Saw, 80}, {kV2Square, 70}, {kQ, 30}, VIB(15, 0.5f), ENV(0.01f, 0.4f, 80, 0.25f), {kFc, 25.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"PORTA LEAD", {SAWS, {kGlide, 45}, {kQ, 40}, ENV(0.01f, 0.4f, 85, 0.25f), {kFc, 17.9f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"NASAL LEAD", {{kV1Saw, 0}, {kV1Pulse, 90}, {kPw, 75}, {kV2Saw, 50}, {kQ, 50}, ENV(0.01f, 0.3f, 85, 0.2f), {kFc, 15.3f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"FM LEAD", {{kV1Mod2Src, 0}, {kV1Mod2, 22}, {kV2Fine, 7}, {kV1Saw, 85}, {kQ, 20}, VIB(15, 0.5f), ENV(0.01f, 0.4f, 80, 0.25f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        // two notes at once
        {"DUO STRINGS", {POLY, SAWS, {kQ, 10}, VIB(10, 0.0f), ENV(0.3f, 0.5f, 90, 0.8f), {kFc, 15.3f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 29.3f}}},
        {"DUO BRASS", {POLY, SAWS, {kQ, 15}, ENV(0.06f, 0.5f, 70, 0.25f), {kFc, 0.0f}, {kVcfKbd, 48.3f}, {kF1, 0.0f}, {kF2, 57.3f}}},
        {"DUO ORGAN", {POLY, {kV1Saw, 0}, {kV1Sub, 60}, {kV1Tri, 80}, {kV2Square, 70}, {kV2Sub, 50}, {kQ, 0}, ENV(0.003f, 0.2f, 100, 0.05f), {kFc, 41.5f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 0.0f}}},
        {"DUO PLUCK", {POLY, {kV1Saw, 0}, {kV1Pulse, 80}, {kV2Square, 70}, {kQ, 25}, ENV(0.002f, 0.4f, 0, 0.3f), {kFc, 0.0f}, {kVcfKbd, 8.4f}, {kF1, 0.0f}, {kF2, 65.1f}}},
        {"DUO CLAV", {POLY, {kV1Saw, 0}, {kV1Pulse, 90}, {kPw, 85}, {kV2Saw, 60}, {kQ, 30}, ENV(0.002f, 0.2f, 0, 0.1f), {kFc, 2.2f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 60.0f}}},
        {"DUO PAD", {POLY, SAWS, {kQ, 35}, {kF1Src, 2}, {kLfoFreq, 0.3f}, ENV(0.8f, 1.0f, 85, 1.5f), {kFc, 4.8f}, {kVcfKbd, 50.0f}, {kF1, 13.5f}, {kF2, 34.8f}}},
        {"DUO PWM", {POLY, {kV1Saw, 0}, {kV1Pulse, 100}, {kPwSrc, 2}, {kPw, 60}, {kLfoFreq, 0.8f}, {kV2Saw, 60}, {kQ, 15}, ENV(0.15f, 0.6f, 85, 0.6f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 34.8f}}},
        {"DUO SYNC", {POLY, {kSync, 2}, {kV1Mod2Src, 2}, {kV1Mod2, 35}, {kV1Saw, 90}, {kV2Square, 50}, {kQ, 25}, ENV(0.01f, 0.5f, 60, 0.3f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        // the modulation's routing
        {"SAMPLE HOLD", {{kF1Src, 0}, {kLfoFreq, 8}, {kQ, 70}, {kV1Saw, 85}, ENV(0.005f, 0.3f, 100, 0.3f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 45.4f}, {kF2, 0.0f}}},
        {"S+H OF VCO 1", {{kSH, 1}, {kF1Src, 0}, {kLfoFreq, 7}, {kQ, 65}, {kV1Saw, 60}, {kV1Pulse, 60}, {kV2Saw, 60}, {kV1Coarse, 1037.0f}, ENV(0.005f, 0.3f, 100, 0.3f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 45.4f}, {kF2, 0.0f}}},
        {"RANDOM NOTES", {{kV1Mod1Src, 0}, {kV1Mod1, 50}, {kV2Mod1Src, 0}, {kV2Mod1, 50}, {kLfoFreq, 6}, {kV1Saw, 0}, {kV1Pulse, 80}, {kV2Saw, 60}, {kQ, 30}, ENV(0.005f, 0.3f, 90, 0.3f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"BUBBLES", {{kV1Saw, 0}, {kV1Tri, 90}, {kF1Src, 0}, {kLfoFreq, 12}, {kQ, 80}, ENV(0.005f, 0.3f, 100, 0.4f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 37.5f}, {kF2, 0.0f}}},
        {"GATED REPEAT", {{kRepeat, 2}, {kLfoFreq, 6}, SAWS, {kQ, 50}, ENV(0.002f, 0.12f, 0, 0.08f), {kFc, 0.0f}, {kVcfKbd, 8.4f}, {kF1, 0.0f}, {kF2, 62.6f}}},
        {"AUTO REPEAT", {{kRepeat, 0}, {kLfoFreq, 4}, {kV1Saw, 0}, {kV1Pulse, 80}, {kV2Square, 60}, {kVca, 1}, {kQ, 55}, ENV(0.002f, 0.15f, 0, 0.1f), {kArAttack, 0.01f}, {kArRelease, 0.4f}, {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 65.1f}}},
        {"SIREN", {{kV1Mod1Src, 2}, {kV1Mod1, 70}, {kV2Mod1Src, 2}, {kV2Mod1, 70}, {kLfoFreq, 0.4f}, {kV1Saw, 0}, {kV1Tri, 70}, {kV2Square, 50}, ENV(0.01f, 0.4f, 100, 0.5f), {kFc, 41.5f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 0.0f}}},
        {"LASER", {{kV1Mod2Src, 2}, {kV1Mod2, 80}, {kV2Mod2Src, 2}, {kV2Mod2, 80}, {kV1Saw, 0}, {kV1Pulse, 80}, {kV2Saw, 60}, {kQ, 40}, ENV(0.001f, 0.3f, 0, 0.3f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"VCO1 HITS VCF", {{kF2Src, 0}, {kV1Coarse, 700.0f}, {kV1Audio, 0}, {kV1Saw, 0}, {kV1Tri, 100}, {kV2Saw, 90}, {kQ, 50}, ENV(0.005f, 0.4f, 80, 0.3f), {kFc, 2.2f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 61.3f}}},
        {"WOBBLE", {{kKbdCtrl, 1}, {kV1Coarse, 3.0f}, {kV1Audio, 0}, {kV1Saw, 0}, {kV1Tri, 100}, {kF2Src, 0}, {kV2Saw, 90}, {kV2Sub, 60}, {kQ, 55}, ENV(0.005f, 0.4f, 90, 0.2f), {kFc, 0.0f}, {kVcfKbd, 8.4f}, {kF1, 0.0f}, {kF2, 64.0f}}},
        {"TRILL", {{kKbdCtrl, 1}, {kV1Coarse, 7.0f}, {kV1Audio, 0}, {kV1Saw, 0}, {kV1Pulse, 100}, {kV2Mod2Src, 0}, {kV2Mod2, 16}, {kV2Square, 80}, {kQ, 20}, ENV(0.005f, 0.3f, 90, 0.2f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 34.8f}}},
        {"CROSS MOD", {{kV1Mod2Src, 0}, {kV1Mod2, 30}, {kV2Mod2Src, 0}, {kV2Mod2, 30}, {kV2Fine, 3}, {kV1Saw, 70}, {kV2Saw, 70}, {kQ, 30}, ENV(0.005f, 0.5f, 70, 0.3f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"SYNC SWEEP", {{kSync, 2}, {kV1Mod1Src, 2}, {kV1Mod1, 45}, {kLfoFreq, 0.3f}, {kV1Saw, 100}, {kQ, 20}, ENV(0.01f, 0.4f, 90, 0.4f), {kFc, 28.4f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 34.8f}}},
        {"SOFT SYNC", {{kSync, 0}, {kV1Coarse, kFifth * 1.7f}, {kV1Mod2Src, 2}, {kV1Mod2, 35}, {kV1Saw, 90}, {kV2Saw, 40}, {kQ, 25}, ENV(0.01f, 0.6f, 60, 0.3f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 44.1f}}},
        {"UFO", {{kV1Mod1Src, 2}, {kV1Mod1, 60}, {kLfoFreq, 9}, {kV1Mod2Src, 0}, {kV1Mod2, 25}, {kV1Saw, 0}, {kV1Tri, 80}, {kV2Square, 50}, {kQ, 50}, ENV(0.3f, 0.5f, 100, 1.2f), {kFc, 34.9f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 0.0f}}},
        {"DELAYED VIB", {SAWS, {kQ, 25}, VIB(35, 2.0f), ENV(0.02f, 0.5f, 85, 0.4f), {kFc, 15.3f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        // noise
        {"WIND", {{kV1Saw, 0}, {kNoise, 100}, {kQ, 75}, {kF1Src, 2}, {kLfoFreq, 0.2f}, ENV(1.0f, 1.0f, 100, 2.0f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 30.4f}, {kF2, 0.0f}}},
        {"SURF", {{kV1Saw, 0}, {kNoise, 100}, {kQ, 30}, {kF2Src, 1}, {kArAttack, 1.2f}, {kArRelease, 2.5f}, {kVca, 1}, {kFc, 0.0f}, {kVcfKbd, 8.4f}, {kF1, 0.0f}, {kF2, 67.1f}}},
        {"THUNDER", {{kV1Saw, 0}, {kNoise, 100}, {kQ, 60}, ENV(0.01f, 3.0f, 0, 3.0f), {kFc, 12.7f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 54.3f}}},
        {"HI HAT", {{kV1Saw, 0}, {kNoise, 100}, {kQ, 45}, ENV(0.001f, 0.12f, 0, 0.1f), {kFc, 84.8f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 0.0f}}},
        {"SNARE", {{kV1Saw, 0}, {kV1Tri, 70}, {kNoise, 90}, {kQ, 10}, {kV1Mod2Src, 2}, {kV1Mod2, 25}, ENV(0.001f, 0.16f, 0, 0.12f), {kFc, 41.5f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"TOM", {{kV1Saw, 0}, {kV1Tri, 100}, {kV1Mod2Src, 2}, {kV1Mod2, 35}, {kQ, 10}, ENV(0.001f, 0.35f, 0, 0.3f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 29.3f}}},
        {"ZAP", {{kV1Saw, 0}, {kV1Pulse, 80}, {kV1Mod2Src, 2}, {kV1Mod2, 70}, {kQ, 60}, ENV(0.001f, 0.15f, 0, 0.1f), {kFc, 15.3f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 54.3f}}},
        {"NOISE SWEEP", {{kV1Saw, 0}, {kNoise, 100}, {kQ, 80}, ENV(1.5f, 2.5f, 0, 1.0f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 71.9f}}},
        // instruments
        {"FLUTE", {{kV1Saw, 0}, {kV1Tri, 100}, {kNoise, 18}, {kQ, 10}, {kF2Src, 1}, {kVca, 1}, {kArAttack, 0.08f}, {kArRelease, 0.15f}, VIB(15, 0.6f), {kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 47.2f}}},
        {"OBOE", {{kV1Saw, 0}, {kV1Pulse, 90}, {kPw, 70}, {kQ, 35}, VIB(12, 0.5f), ENV(0.04f, 0.3f, 85, 0.15f), {kFc, 12.7f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"CLARINET", {{kV1Saw, 0}, {kV1Pulse, 90}, {kV2Square, 50}, {kQ, 15}, ENV(0.03f, 0.3f, 90, 0.15f), {kFc, 4.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 39.8f}}},
        {"BRASS", {SAWS, {kQ, 15}, ENV(0.08f, 0.6f, 70, 0.25f), {kFc, 0.0f}, {kVcfKbd, 33.3f}, {kF1, 0.0f}, {kF2, 60.0f}}},
        {"HARPSICHORD", {POLY, {kV1Saw, 0}, {kV1Pulse, 90}, {kPw, 80}, {kV2Saw, 50}, {kQ, 10}, ENV(0.001f, 0.7f, 0, 0.5f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 60.0f}}},
        {"FM BELL", {{kV1Mod2Src, 0}, {kV1Mod2, 45}, {kV2Fine, 4}, {kV1Saw, 0}, {kV1Tri, 100}, {kQ, 0}, ENV(0.001f, 1.8f, 0, 1.5f), {kFc, 48.1f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 29.3f}}},
        {"RESO SWEEP", {SAWS, {kQ, 85}, ENV(1.0f, 2.0f, 0, 1.0f), {kFc, 0.0f}, {kVcfKbd, 0.0f}, {kF1, 0.0f}, {kF2, 69.7f}}},
        {"SUB OCTAVES", {{kV1Saw, 0}, {kV1Sub, 90}, {kV1Pulse, 60}, {kV2Sub, 90}, {kV2Square, 60}, {kQ, 20}, ENV(0.005f, 0.6f, 70, 0.25f), {kFc, 8.7f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 47.9f}}},
        // ---- panel programs (tools/patches.py)
        {"DUO RIFF", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.8929f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 70.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 20.0f}, {kF1Src, 2.0f}, {kF1, 45.0f}, {kF2Src, 2.0f}, {kF2, 78.0f}, {kFc, 19.0f}, {kQ, 10.0f}, {kAttack, 0.01f}, {kDecay, 0.1929f}, {kSustain, 35.0f}, {kRelease, 0.3231f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"VALLEY PAD", {{kVolume, 90.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 8.0f}, {kLfoFreq, 0.1687f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 1.0f}, {kPw, 65.0f}, {kV1Sub, 0.0f}, {kV1Saw, 90.0f}, {kV1Tri, 80.0f}, {kV1Pulse, 15.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 60.0f}, {kV2Square, 70.0f}, {kV2Saw, 70.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 20.0f}, {kF1Src, 2.0f}, {kF1, 5.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 39.0f}, {kQ, 19.0f}, {kAttack, 0.4106f}, {kDecay, 0.0022f}, {kSustain, 54.0f}, {kRelease, 0.1671f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 10.0f}}},
        {"CANADA PAD", {{kVolume, 90.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 47.0f}, {kLfoFreq, 0.2932f}, {kV1Fine, 0.0f}, {kV1Coarse, 392.0f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 1.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 2.0f}, {kPw, 65.0f}, {kV1Sub, 53.0f}, {kV1Saw, 60.0f}, {kV1Tri, 70.0f}, {kV1Pulse, 27.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 1.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 14.0f}, {kV2Square, 44.0f}, {kV2Saw, 64.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 50.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 21.0f}, {kQ, 26.0f}, {kAttack, 2.2f}, {kDecay, 5.0339f}, {kSustain, 43.0f}, {kRelease, 0.1795f}, {kArAttack, 0.3985f}, {kArRelease, 2.0852f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 2.5f}, {kVca, 1.0f}, {kNoise, 43.0f}}},
        {"SMOOTH LEAD", {{kVolume, 90.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 26.0f}, {kLfoFreq, 0.4755f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 1.0f}, {kPw, 35.0f}, {kV1Sub, 75.0f}, {kV1Saw, 21.0f}, {kV1Tri, 21.0f}, {kV1Pulse, 91.0f}, {kV2Fine, -0.14f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 74.0f}, {kV2Square, 53.0f}, {kV2Saw, 67.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 20.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 31.0f}, {kQ, 13.0f}, {kAttack, 0.004f}, {kDecay, 0.15f}, {kSustain, 27.0f}, {kRelease, 0.3642f}, {kArAttack, 0.0698f}, {kArRelease, 0.2897f}, {kRepeat, 1.0f}, {kSH, 1.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 48.0f}}},
        {"SILK LEAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 20.0f}, {kLfoFreq, 2.1733f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 22.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 30.0f}, {kV1Saw, 70.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.1f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 22.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 60.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 62.0f}, {kFc, 36.0f}, {kQ, 25.0f}, {kAttack, 0.0068f}, {kDecay, 0.2542f}, {kSustain, 60.0f}, {kRelease, 0.2f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 1.25f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SQUARE SOLO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 25.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 90.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 40.0f}, {kV2Square, 60.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 40.0f}, {kQ, 20.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 70.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"BRASSY LEAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 90.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.12f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 80.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 72.0f}, {kFc, 26.0f}, {kQ, 15.0f}, {kAttack, 0.1045f}, {kDecay, 0.3642f}, {kSustain, 55.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"WHISTLER", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 2.1733f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 20.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 90.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 20.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 30.0f}, {kFc, 55.0f}, {kQ, 5.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 1.5f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SYNC SCREAM", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 392.0f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 45.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 100.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 2.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 50.0f}, {kFc, 45.0f}, {kQ, 30.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 40.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"HOLLOW LEAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.3401f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 2.0f}, {kPw, 55.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 80.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 50.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 65.0f}, {kFc, 38.0f}, {kQ, 30.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"PORTA FIFTHS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 50.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 392.0f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 80.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 34.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"NASAL SOLO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 80.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 90.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 50.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 55.0f}, {kFc, 30.0f}, {kQ, 50.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"RESO LEAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 90.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 28.0f}, {kQ, 62.0f}, {kAttack, 0.0052f}, {kDecay, 0.3642f}, {kSustain, 45.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"DUO HARMONY", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 2.1733f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 15.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 15.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 70.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 35.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SUB THUMP", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 65.0f}, {kV1Saw, 0.0f}, {kV1Tri, 50.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 45.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 15.0f}, {kQ, 10.0f}, {kAttack, 0.0024f}, {kDecay, 0.1732f}, {kSustain, 20.0f}, {kRelease, 0.0424f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"RUBBER DUCK", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 30.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 76.0f}, {kFc, 25.0f}, {kQ, 45.0f}, {kAttack, 0.0052f}, {kDecay, 0.1795f}, {kSustain, 25.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"DEEP PULSE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 1.0f}, {kPw, 30.0f}, {kV1Sub, 70.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 90.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 18.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 30.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"OCTAVE GROWL", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 130.81f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.1f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 80.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 72.0f}, {kFc, 20.0f}, {kQ, 35.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"FM BASS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 0.0f}, {kV1Mod2, 30.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 20.0f}, {kQ, 30.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SQUELCH", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 20.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 50.0f}, {kV1Saw, 100.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 80.0f}, {kFc, 30.0f}, {kQ, 60.0f}, {kAttack, 0.0052f}, {kDecay, 0.1732f}, {kSustain, 10.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"WOOD BASS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 50.0f}, {kV1Saw, 0.0f}, {kV1Tri, 90.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 55.0f}, {kFc, 22.0f}, {kQ, 15.0f}, {kAttack, 0.0027f}, {kDecay, 0.1861f}, {kSustain, 10.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"DIRTY SQUARE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 60.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 95.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 60.0f}, {kV2Square, 90.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 25.0f}, {kQ, 25.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SYNC BASS 2", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 523.25f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 50.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 2.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 55.0f}, {kFc, 30.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.1861f}, {kSustain, 25.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"DUO BASSLINE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 80.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 18.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.1795f}, {kSustain, 20.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"MISTY PAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.2383f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 30.0f}, {kV1Saw, 70.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.12f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 70.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 25.0f}, {kF2Src, 2.0f}, {kF2, 55.0f}, {kFc, 30.0f}, {kQ, 20.0f}, {kAttack, 1.208f}, {kDecay, 2.4567f}, {kSustain, 70.0f}, {kRelease, 0.6633f}, {kArAttack, 0.5221f}, {kArRelease, 1.7635f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 0.0f}}},
        {"SLOW VALLEY", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 70.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 50.0f}, {kV2Square, 60.0f}, {kV2Saw, 60.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 20.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 36.0f}, {kQ, 15.0f}, {kAttack, 0.6633f}, {kDecay, 0.004f}, {kSustain, 50.0f}, {kRelease, 0.3642f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 10.0f}}},
        {"GLACIER", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.2383f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 2.0f}, {kPw, 60.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 80.0f}, {kV1Pulse, 40.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 50.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 28.0f}, {kQ, 15.0f}, {kAttack, 2.2f}, {kDecay, 3.8201f}, {kSustain, 60.0f}, {kRelease, 1.208f}, {kArAttack, 0.6599f}, {kArRelease, 2.2302f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 0.0f}}},
        {"WARM STRINGS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.3401f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 12.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.15f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 12.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 80.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 45.0f}, {kFc, 38.0f}, {kQ, 10.0f}, {kAttack, 0.3642f}, {kDecay, 0.6633f}, {kSustain, 80.0f}, {kRelease, 0.6633f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"PWM CHOIR", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.3366f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 2.0f}, {kPw, 70.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 90.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 50.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 40.0f}, {kFc, 34.0f}, {kQ, 15.0f}, {kAttack, 0.6633f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.6633f}, {kArAttack, 0.5221f}, {kArRelease, 1.345f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 0.0f}}},
        {"DARK DRONE PAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.1194f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 55.0f}, {kV1Saw, 40.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, -0.12f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 50.0f}, {kV2Square, 0.0f}, {kV2Saw, 40.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 35.0f}, {kF2Src, 2.0f}, {kF2, 50.0f}, {kFc, 20.0f}, {kQ, 40.0f}, {kAttack, 1.208f}, {kDecay, 0.2f}, {kSustain, 70.0f}, {kRelease, 1.208f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SUNRISE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.08f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 70.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 78.0f}, {kFc, 15.0f}, {kQ, 15.0f}, {kAttack, 2.4567f}, {kDecay, 5.0339f}, {kSustain, 70.0f}, {kRelease, 0.6633f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"NOISE BREATH", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 60.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 40.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 50.0f}, {kFc, 50.0f}, {kQ, 35.0f}, {kAttack, 0.3642f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 0.6633f}, {kArAttack, 0.5221f}, {kArRelease, 1.345f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 70.0f}}},
        {"FIFTH PAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 30.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 392.0f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 60.0f}, {kV1Tri, 60.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 30.0f}, {kV2Square, 0.0f}, {kV2Saw, 70.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 50.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 62.0f}, {kFc, 25.0f}, {kQ, 15.0f}, {kAttack, 1.7309f}, {kDecay, 5.0339f}, {kSustain, 45.0f}, {kRelease, 0.2f}, {kArAttack, 0.3985f}, {kArRelease, 1.9909f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 30.0f}}},
        {"WIDE DUO PAD", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.1687f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 75.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 10.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 75.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 50.0f}, {kFc, 32.0f}, {kQ, 15.0f}, {kAttack, 0.6633f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 1.208f}, {kArAttack, 0.6599f}, {kArRelease, 1.7635f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 0.0f}}},
        {"DUO PLUCKS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 50.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 60.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 78.0f}, {kFc, 20.0f}, {kQ, 15.0f}, {kAttack, 0.0077f}, {kDecay, 0.1732f}, {kSustain, 20.0f}, {kRelease, 0.1671f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"RIFF MACHINE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.8929f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 85.0f}, {kV1Tri, 70.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 20.0f}, {kF1Src, 2.0f}, {kF1, 35.0f}, {kF2Src, 2.0f}, {kF2, 78.0f}, {kFc, 19.0f}, {kQ, 15.0f}, {kAttack, 0.01f}, {kDecay, 0.1929f}, {kSustain, 35.0f}, {kRelease, 0.3231f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"STAB", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 90.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 90.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 74.0f}, {kFc, 22.0f}, {kQ, 30.0f}, {kAttack, 0.004f}, {kDecay, 0.1795f}, {kSustain, 0.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"CLAVINET", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 85.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 90.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 30.0f}, {kQ, 35.0f}, {kAttack, 0.0052f}, {kDecay, 0.1732f}, {kSustain, 0.0f}, {kRelease, 0.0729f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"BELL DUO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 0.0f}, {kV1Mod2, 35.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 90.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 5.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 30.0f}, {kFc, 60.0f}, {kQ, 15.0f}, {kAttack, 0.0024f}, {kDecay, 0.6633f}, {kSustain, 0.0f}, {kRelease, 0.6633f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"ORGAN DUO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 60.0f}, {kV1Saw, 0.0f}, {kV1Tri, 80.0f}, {kV1Pulse, 30.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 50.0f}, {kV2Square, 70.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 0.0f}, {kFc, 45.0f}, {kQ, 15.0f}, {kAttack, 0.0024f}, {kDecay, 0.2f}, {kSustain, 100.0f}, {kRelease, 0.0172f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"FUNK DUO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 40.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 80.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 60.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 75.0f}, {kFc, 20.0f}, {kQ, 45.0f}, {kAttack, 0.0052f}, {kDecay, 0.1732f}, {kSustain, 15.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"HARP DUO", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 2.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 30.0f}, {kV1Tri, 80.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 40.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 55.0f}, {kFc, 32.0f}, {kQ, 15.0f}, {kAttack, 0.0033f}, {kDecay, 0.6633f}, {kSustain, 0.0f}, {kRelease, 0.6633f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"S+H BUBBLES", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 2.1733f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 60.0f}, {kV1Tri, 60.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 50.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 0.0f}, {kF1, 55.0f}, {kF2Src, 2.0f}, {kF2, 30.0f}, {kFc, 56.0f}, {kQ, 50.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 90.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"S+H VCO RAND", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.8929f}, {kV1Fine, 0.0f}, {kV1Coarse, 7.0f}, {kKbdCtrl, 1.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 0.0f}, {kV2Mod1, 30.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 70.0f}, {kV2Saw, 0.0f}, {kV1Audio, 0.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 50.0f}, {kFc, 40.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 80.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 1.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"GATED PULSE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 1.3401f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 80.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 50.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 20.0f}, {kQ, 40.0f}, {kAttack, 0.0052f}, {kDecay, 0.1612f}, {kSustain, 0.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 2.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"TRANCE GATE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 2.1733f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 80.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.12f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 80.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 60.0f}, {kFc, 25.0f}, {kQ, 15.0f}, {kAttack, 0.004f}, {kDecay, 0.1671f}, {kSustain, 10.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 2.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"WOBBLE BASS", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 2.5f}, {kKbdCtrl, 1.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 80.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 70.0f}, {kV2Square, 0.0f}, {kV2Saw, 90.0f}, {kV1Audio, 0.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 0.0f}, {kF2, 60.0f}, {kFc, 20.0f}, {kQ, 50.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 90.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SIREN SWEEP", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.2383f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 55.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 70.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 55.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 40.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 65.0f}, {kFc, 50.0f}, {kQ, 15.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 90.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"LASER ZAP", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 75.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 80.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 75.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 65.0f}, {kFc, 45.0f}, {kQ, 45.0f}, {kAttack, 0.0024f}, {kDecay, 0.1861f}, {kSustain, 0.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"OCEAN", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.104f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 50.0f}, {kF2Src, 2.0f}, {kF2, 0.0f}, {kFc, 35.0f}, {kQ, 55.0f}, {kAttack, 2.2f}, {kDecay, 0.2f}, {kSustain, 50.0f}, {kRelease, 2.2f}, {kArAttack, 0.9763f}, {kArRelease, 2.4811f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 1.0f}, {kNoise, 90.0f}}},
        {"ROBOT TALK", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 2.6738f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 60.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 70.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 70.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 0.0f}, {kF1, 45.0f}, {kF2Src, 2.0f}, {kF2, 0.0f}, {kFc, 38.0f}, {kQ, 75.0f}, {kAttack, 0.0052f}, {kDecay, 0.2f}, {kSustain, 90.0f}, {kRelease, 0.1861f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"KICK DRUM", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 55.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 100.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 0.0f}, {kFc, 50.0f}, {kQ, 15.0f}, {kAttack, 0.0018f}, {kDecay, 0.1732f}, {kSustain, 0.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 0.0f}}},
        {"SNARE NOISE", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 40.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 50.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 40.0f}, {kFc, 70.0f}, {kQ, 20.0f}, {kAttack, 0.0018f}, {kDecay, 0.1929f}, {kSustain, 0.0f}, {kRelease, 0.1045f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 80.0f}}},
        {"THUNDERCLAP", {{kVolume, 80.0f}, {kBend, 0.0f}, {kOctave, 1.0f}, {kGlide, 0.0f}, {kLfoFreq, 0.6716f}, {kV1Fine, 0.0f}, {kV1Coarse, 261.6256f}, {kKbdCtrl, 0.0f}, {kV1Mod1Src, 2.0f}, {kV1Mod1, 0.0f}, {kV1Mod2Src, 2.0f}, {kV1Mod2, 0.0f}, {kPwSrc, 0.0f}, {kPw, 0.0f}, {kV1Sub, 0.0f}, {kV1Saw, 0.0f}, {kV1Tri, 0.0f}, {kV1Pulse, 0.0f}, {kV2Fine, 0.0f}, {kSync, 1.0f}, {kV2Mod1Src, 2.0f}, {kV2Mod1, 0.0f}, {kV2Mod2Src, 2.0f}, {kV2Mod2, 0.0f}, {kV2Sub, 0.0f}, {kV2Square, 0.0f}, {kV2Saw, 0.0f}, {kV1Audio, 1.0f}, {kVcfKbd, 30.0f}, {kF1Src, 2.0f}, {kF1, 0.0f}, {kF2Src, 2.0f}, {kF2, 70.0f}, {kFc, 25.0f}, {kQ, 50.0f}, {kAttack, 0.0024f}, {kDecay, 2.4567f}, {kSustain, 0.0f}, {kRelease, 2.4567f}, {kArAttack, 0.0593f}, {kArRelease, 0.3985f}, {kRepeat, 1.0f}, {kSH, 0.0f}, {kLfoDelay, 0.0f}, {kVca, 2.0f}, {kNoise, 100.0f}}},
        // ---- end of the panel programs
        {"INIT", {{kFc, 21.8f}, {kVcfKbd, 50.0f}, {kF1, 0.0f}, {kF2, 54.3f}}},
    };
    return progs;
}

constexpr int kNumPrograms = 118;

// ------------------------------------------------------------------------------------- the plugin
class Felis : public mpc::Plugin
{
public:
    Felis() : mpc::Plugin(makeInfo())
    {
        std::vector<std::string> programs;
        for (const ProgramDef& p : factoryPrograms()) programs.push_back(p.name);
        if ((int)programs.size() != kNumPrograms) std::fprintf(stderr, "Felis: %d programs, not %d\n", (int)programs.size(), kNumPrograms);

        auto add = [this](mpc::Param p, int expect) {
            units_[(size_t)expect] = p.unit;
            p.unit.clear();
            const int i = addParam(p);
            if (i != expect) std::fprintf(stderr, "Felis: parameter %s at %d, not %d\n", p.id.c_str(), i, expect);
        };
        auto pct = [&](const char* id, const char* name, float def, int expect) {
            add(mpc::floatParam(id, name, 0.0f, 100.0f, def, "%", 0), expect);
        };
        const std::vector<std::string> lfoSrc = {"S+H", "Square", "Sine"};

        pct("volume", "Volume", 70, kVolume);
        add(mpc::floatParam("bend", "Pitch Bend", -12.0f, 12.0f, 0.0f, "st", 1), kBend);
        add(mpc::choiceParam("octave", "Octave Shift", {"-2", "0", "+2"}, 1), kOctave);
        pct("glide", "Glide", 0, kGlide);
        add(mpc::logParam("lfo_freq", "LFO Freq", 0.03f, 30.0f, 5.0f, "Hz", 2), kLfoFreq);

        add(mpc::floatParam("vco1_fine", "VCO1 Fine", -100.0f, 100.0f, 0.0f, "ct", 0), kV1Fine);
        add(mpc::logParam("vco1_coarse", "VCO1 Coarse", 0.2f, 2000.0f, kUnison, "Hz", 2), kV1Coarse);
        add(mpc::choiceParam("kbd_ctrl", "Kbd Control", {"Mono", "Off", "Poly"}, 0), kKbdCtrl);
        add(mpc::choiceParam("vco1_mod1_src", "VCO1 Mod 1", lfoSrc, 2), kV1Mod1Src);
        pct("vco1_mod1", "VCO1 Depth 1", 0, kV1Mod1);
        add(mpc::choiceParam("vco1_mod2_src", "VCO1 Mod 2", {"VCO2", "AR", "ADSR"}, 2), kV1Mod2Src);
        pct("vco1_mod2", "VCO1 Depth 2", 0, kV1Mod2);
        add(mpc::choiceParam("pw_src", "PW Source", {"DC", "ADSR", "Sine"}, 0), kPwSrc);
        pct("pulse_width", "Pulse Width", 0, kPw);
        pct("vco1_sub", "VCO1 Sub", 0, kV1Sub);
        pct("vco1_saw", "VCO1 Saw", 80, kV1Saw);
        pct("vco1_tri", "VCO1 Triangle", 0, kV1Tri);
        pct("vco1_pulse", "VCO1 Pulse", 0, kV1Pulse);

        add(mpc::floatParam("vco2_fine", "VCO2 Fine", -7.0f, 7.0f, 0.0f, "st", 2), kV2Fine);
        add(mpc::choiceParam("sync", "Sync", {"Mode B", "Off", "Mode A"}, 1), kSync);
        add(mpc::choiceParam("vco2_mod1_src", "VCO2 Mod 1", lfoSrc, 2), kV2Mod1Src);
        pct("vco2_mod1", "VCO2 Depth 1", 0, kV2Mod1);
        add(mpc::choiceParam("vco2_mod2_src", "VCO2 Mod 2", {"VCO1", "AR", "ADSR"}, 2), kV2Mod2Src);
        pct("vco2_mod2", "VCO2 Depth 2", 0, kV2Mod2);
        pct("vco2_sub", "VCO2 Sub", 0, kV2Sub);
        pct("vco2_square", "VCO2 Square", 0, kV2Square);
        pct("vco2_saw", "VCO2 Saw", 0, kV2Saw);

        add(mpc::choiceParam("vco1_audio", "VCO1 Audio", {"Off", "On"}, 1), kV1Audio);
        pct("vcf_kbd", "VCF Kbd", 50, kVcfKbd);
        add(mpc::choiceParam("vcf_mod1_src", "VCF Mod 1", lfoSrc, 2), kF1Src);
        pct("vcf_mod1", "VCF Depth 1", 0, kF1);
        add(mpc::choiceParam("vcf_mod2_src", "VCF Mod 2", {"VCO1", "AR", "ADSR"}, 2), kF2Src);
        pct("vcf_mod2", "VCF Depth 2", 54.3, kF2);
        pct("cutoff", "Cutoff", 21.8, kFc);
        pct("resonance", "Resonance", 20, kQ);

        add(mpc::floatParam("attack", "Attack", 0.0f, 100.0f, 100.0f * envTravel(0.005f), "%", 1), kAttack);
        add(mpc::floatParam("decay", "Decay", 0.0f, 100.0f, 100.0f * envTravel(0.3f), "%", 1), kDecay);
        pct("sustain", "Sustain", 70, kSustain);
        add(mpc::floatParam("release", "Release", 0.0f, 100.0f, 100.0f * envTravel(0.3f), "%", 1), kRelease);
        add(mpc::floatParam("ar_attack", "AR Attack", 0.0f, 100.0f, 100.0f * arTravel(0.01f), "%", 1), kArAttack);
        add(mpc::floatParam("ar_release", "AR Release", 0.0f, 100.0f, 100.0f * arTravel(0.3f), "%", 1), kArRelease);
        add(mpc::choiceParam("adsr_repeat", "ADSR Repeat", {"Auto", "Off", "Gated"}, 1), kRepeat);
        add(mpc::choiceParam("sh_source", "S+H Source", {"Noise", "VCO1"}, 0), kSH);
        add(mpc::floatParam("lfo_delay", "LFO Delay", 0.0f, 5.0f, 0.0f, "s", 2), kLfoDelay);
        add(mpc::choiceParam("vca_mode", "VCA Mode", {"Bypass", "AR", "ADSR"}, 2), kVca);
        pct("noise", "Noise Level", 0, kNoise);
        add(mpc::choiceParam("program", "Program", programs, 0), kProgram);
        auto view = mpc::choiceParam("program_view", "Program View", programs, 0);
        view.automatable = false;
        add(view, kProgramView);
        const std::vector<std::string> sources = {"Off", "KB CV", "Gate", "ADSR", "AR", "LFO Sine", "LFO Square", "S+H",
                                                  "VCO 1", "VCO 2", "Velocity", "Mod Wheel"};
        const char* sockets[kPatchIns][3] = {{"vco1_cv", "VCO1 CV", "VCO1 CV Amt"}, {"vco2_cv", "VCO2 CV", "VCO2 CV Amt"},
                                             {"vcf_fc_cv", "VCF Fc CV", "VCF Fc Amt"}, {"vcf_q_cv", "VCF Q CV", "VCF Q Amt"},
                                             {"vca_cv", "VCA CV", "VCA CV Amt"}, {"gate_in", "Gate In", "Gate In Amt"}};
        for (int i = 0; i < kPatchIns; ++i)
        {
            const std::string src = std::string(sockets[i][0]) + "_src", amt = std::string(sockets[i][0]) + "_amt";
            add(mpc::choiceParam(src.c_str(), sockets[i][1], sources, 0), kV1CvSrc + 2 * i);
            add(mpc::floatParam(amt.c_str(), sockets[i][2], -100.0f, 100.0f, 50.0f, "%", 0), kV1CvAmt + 2 * i);
        }
        auto random = mpc::boolParam("random", "Random", false);
        random.automatable = false;
        add(random, kRandom);
        add(mpc::choiceParam("random_kind", "Random Kind", {"Any", "Bass", "Lead", "Pad", "Duo", "FX"}, 0), kRandomKind);
        rng_ = (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count() | 1u;

        for (int i = 0; i < kNumParams; ++i) defaults_[(size_t)i] = param(i).def;
        int k = 0;
        for (const ProgramDef& d : factoryPrograms())
        {
            std::array<float, kNumParams> v = defaults_;
            for (const Set& s : d.sets)
            {
                const bool time = s.p == kAttack || s.p == kDecay || s.p == kRelease, ar = s.p == kArAttack || s.p == kArRelease;
                v[(size_t)s.p] = time ? 100.0f * envTravel(s.v) : (ar ? 100.0f * arTravel(s.v) : s.v);   // (times in seconds)
            }
            if (k < (int)(sizeof(kProgramVolume) / sizeof(kProgramVolume[0]))) v[kVolume] = kProgramVolume[k];
            v[kProgram] = (float)k;
            programValues_.push_back(v);
            addProgram(d.name, {});
            ++k;
        }
        for (int i = 0; i < kNumParams; ++i)
            if (i != kProgramView) setNormalised(i, param(i).toNormalised(programValues_[0][(size_t)i]));
        built_ = true;
        trace_.start([this](int i) { return i >= 0 && i < numParams() ? param(i).name : std::string(); });
    }
    ~Felis() override { trace_.stop(); }

    void prepare(double sampleRate, int maxBlockSize) override
    {
        (void)maxBlockSize;
        engine_.prepare(sampleRate);
    }

    void reset() override { engine_.reset(); }

    void process(mpc::ProcessContext& ctx) override
    {
        inAudio_ = true;
        tellHost();
        const int n = ctx.numFrames;
        if (ctx.numOutputs < 1 || ctx.outputs[0] == nullptr) { inAudio_ = false; return; }
        Settings st = settings();
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        int pos = 0;
        for (int e = 0; e <= ctx.numMidiEvents; ++e)
        {
            const int at = e < ctx.numMidiEvents ? mpc::clamp(ctx.midi[e].sampleOffset, pos, n) : n;
            if (at > pos) engine_.render(st, outL + pos, at - pos);
            pos = at;
            if (e < ctx.numMidiEvents && midi(ctx.midi[e])) st = settings();   // (a CC moved a control)
        }
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(outL[i])) { engine_.reset(); std::memset(outL, 0, sizeof(float) * (size_t)n); break; }
        if (outR) std::memcpy(outR, outL, sizeof(float) * (size_t)n);
        tellHost();
        inAudio_ = false;
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        char b[32];
        auto hz = [&](float f) {
            if (f >= 1000.0f) std::snprintf(b, sizeof b, "%.2f kHz", f / 1000.0f);
            else if (f >= 100.0f) std::snprintf(b, sizeof b, "%.0f Hz", f);
            else if (f >= 10.0f) std::snprintf(b, sizeof b, "%.1f Hz", f);
            else std::snprintf(b, sizeof b, "%.2f Hz", f);
            out = b;
        };
        switch (index)
        {
            case kFc: hz(100.0f * std::pow(2.0f, 7.6f * plain * 0.01f)); return true;
            case kV1Coarse:
                if (getInt(kKbdCtrl) == KbdOff) { hz(plain); return true; }
                // following the keys: the interval to VCO 2
                std::snprintf(b, sizeof b, "%+.2f st", 12.0f * std::log2(plain / kUnison));
                out = b;
                return true;
            case kV1Fine: std::snprintf(b, sizeof b, "%+.0f ct", plain); out = b; return true;
            case kV2Fine: case kBend: std::snprintf(b, sizeof b, "%+.2f st", plain); out = b; return true;
            case kAttack: case kDecay: case kRelease: case kArAttack: case kArRelease: case kLfoDelay:
                if (index == kArAttack || index == kArRelease) plain = arTime(plain * 0.01f);
                else if (index != kLfoDelay) plain = envTime(plain * 0.01f);
                if (plain < 1.0f) std::snprintf(b, sizeof b, "%.0f ms", plain * 1000.0f);
                else std::snprintf(b, sizeof b, "%.2f s", plain);
                out = b;
                return true;
            case kLfoFreq: hz(plain); return true;
            default: break;
        }
        const mpc::Param& p = param(index);
        const std::string& u = units_[(size_t)index];
        if (u.empty() || p.kind == mpc::Param::Kind::Choice || p.kind == mpc::Param::Kind::Bool) return false;
        out = p.display(plain) + (u == "%" ? "%" : " " + u);
        return true;
    }

    // What the host changes, the plugin answers: a choice to its part of the knob's turn; a program loads.
    void parameterChanged(int index, float /*plain*/) override
    {
        if (!built_ || index < 0 || index >= kNumParams || index == kProgramView) return;
        const bool own = mirroring_.load(std::memory_order_relaxed) > 0;
        trace_.add(own ? mttrace::OwnSet : mttrace::HostSet, index, getNormalised(index), inAudio_);
        if (own) return;
        mirroring_.fetch_add(1, std::memory_order_relaxed);
        const int steps = stepsOf(index);
        int k = -1;
        if (steps >= 2)
        {
            k = zone(getNormalised(index), steps);
            mirror(index, (float)k / (float)(steps - 1), false);
        }
        if (index == kProgram) applyProgram(k);
        if (index == kKbdCtrl) notify(kV1Coarse);           // COARSE shows Hz or an interval
        if (index == kRandom && getNormalised(kRandom) > 0.5f)
        {
            randomize(getInt(kRandomKind));
            mirror(kRandom, 0.0f, true);                      // the button springs back
        }
        mirroring_.fetch_sub(1, std::memory_order_relaxed);
    }

    // ------------------------------------------------------------------ used by the dispatcher below
    void selectProgram(int i)
    {
        if (i < 0 || i >= kNumPrograms) return;
        const bool skip = skipSameProgram_ && i == programIndex();
        skipSameProgram_ = false;
        if (skip) return;
        mirroring_.fetch_add(1, std::memory_order_relaxed);
        mirror(kProgram, (float)i / (float)(kNumPrograms - 1), true);
        applyProgram(i);
        mirroring_.fetch_sub(1, std::memory_order_relaxed);
        trace_.add(mttrace::Program, -1, (float)i, inAudio_);
    }
    int programIndex() const { return mpc::clamp(getInt(kProgram), 0, kNumPrograms - 1); }
    const char* programNameOf(int i) const
    {
        const auto& p = factoryPrograms();
        return (i >= 0 && i < (int)p.size()) ? p[(size_t)i].name : "";
    }
    void beginLoad() { mirroring_.fetch_add(1, std::memory_order_relaxed); }
    void endLoad()
    {
        // (the program's display comes back as it was saved: on the MPC it always follows the program)
        mirroring_.fetch_sub(1, std::memory_order_relaxed);
        skipSameProgram_ = true;
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "Felis";
        info.vendor = "Stephane Schmitz";                  // = plugin.json "manufacturer"
        info.uniqueId = MPC_FOURCC('S', 'k', 'F', 'L');    // = plugin.json "uid"
        info.version = 1000;
        info.isInstrument = true;
        info.numInputs = 0;
        info.numOutputs = 2;
        info.tailSamples = 44100 * 9;                      // the longest release
        return info;
    }

    static int zone(float v, int n) { return mpc::clamp((int)(v * (float)n), 0, n - 1); }

    int stepsOf(int t) const
    {
        const mpc::Param& p = param(t);
        if (p.kind == mpc::Param::Kind::Choice) return (int)p.choices.size();
        if (p.kind == mpc::Param::Kind::Bool) return 2;
        return 0;
    }

    Settings settings() const
    {
        Settings s;
        auto pc = [this](int i) { return get(i) * 0.01f; };
        s.volume = pc(kVolume);
        s.bend = get(kBend);
        s.octave = getInt(kOctave);
        s.glide = pc(kGlide);
        s.lfoHz = get(kLfoFreq);
        s.v1Fine = get(kV1Fine);
        s.v1Coarse = get(kV1Coarse);
        s.kbd = getInt(kKbdCtrl);
        s.v1Mod1Src = getInt(kV1Mod1Src); s.v1Mod1 = pc(kV1Mod1);
        s.v1Mod2Src = getInt(kV1Mod2Src); s.v1Mod2 = pc(kV1Mod2);
        s.pwSrc = getInt(kPwSrc); s.pw = pc(kPw);
        s.v1Sub = pc(kV1Sub); s.v1Saw = pc(kV1Saw); s.v1Tri = pc(kV1Tri); s.v1Pulse = pc(kV1Pulse);
        s.v2Fine = get(kV2Fine);
        s.sync = getInt(kSync);
        s.v2Mod1Src = getInt(kV2Mod1Src); s.v2Mod1 = pc(kV2Mod1);
        s.v2Mod2Src = getInt(kV2Mod2Src); s.v2Mod2 = pc(kV2Mod2);
        s.v2Sub = pc(kV2Sub); s.v2Square = pc(kV2Square); s.v2Saw = pc(kV2Saw);
        s.v1Audio = getInt(kV1Audio) == 1;
        s.vcfKbd = pc(kVcfKbd);
        s.f1Src = getInt(kF1Src); s.f1 = pc(kF1);
        s.f2Src = getInt(kF2Src); s.f2 = pc(kF2);
        s.fc = pc(kFc); s.q = pc(kQ);
        s.att = envTime(pc(kAttack)); s.dec = envTime(pc(kDecay)); s.sus = pc(kSustain); s.rel = envTime(pc(kRelease));
        s.arAtt = arTime(pc(kArAttack)); s.arRel = arTime(pc(kArRelease));
        s.repeat = getInt(kRepeat);
        s.sh = getInt(kSH);
        s.lfoDelay = get(kLfoDelay);
        s.vca = getInt(kVca);
        s.noise = pc(kNoise);
        for (int i = 0; i < kPatchIns; ++i)
        {
            s.patchSrc[i] = getInt(kV1CvSrc + 2 * i);
            s.patchAmt[i] = pc(kV1CvAmt + 2 * i);
        }
        return s;
    }

    // MIDI CC -> control. The standard "sound controller" numbers where one fits (5 portamento time, 7 volume,
    // 71 resonance, 72 release, 73 attack, 74 cutoff, 75 decay, 76 vibrato rate, 77 vibrato depth, 78 vibrato delay,
    // 94 detune); the rest sit on numbers the MIDI spec leaves undefined or general purpose. (CC 1, the mod wheel, is
    // a patch-bay source and CC 120/123 silence the voices: see midi().) Keep README.md's table in step.
    struct CcMap { int cc; int param; };
    static const CcMap* ccMap(int& n)
    {
        static const CcMap map[] = {
            {3, kV1Fine}, {5, kGlide}, {7, kVolume}, {9, kV1Coarse}, {14, kV1Mod2}, {15, kPw},
            {16, kV1Sub}, {17, kV1Saw}, {18, kV1Tri}, {19, kV1Pulse},
            {20, kV2Mod1}, {21, kV2Mod2}, {22, kV2Sub}, {23, kV2Square}, {24, kV2Saw},
            {25, kVcfKbd}, {26, kF1}, {27, kF2}, {28, kSustain}, {29, kArAttack}, {30, kArRelease}, {31, kNoise},
            {71, kQ}, {72, kRelease}, {73, kAttack}, {74, kFc}, {75, kDecay}, {76, kLfoFreq}, {77, kV1Mod1}, {78, kLfoDelay},
            {80, kV1CvAmt}, {81, kV2CvAmt}, {82, kFcCvAmt}, {83, kQCvAmt}, {85, kVcaCvAmt}, {86, kGateAmt},
            {87, kOctave}, {89, kKbdCtrl}, {90, kV1Mod1Src}, {94, kV2Fine},
            {102, kV1Mod2Src}, {103, kPwSrc}, {104, kV2Mod1Src}, {105, kV2Mod2Src}, {106, kSync}, {107, kV1Audio},
            {108, kF1Src}, {109, kF2Src}, {110, kRepeat}, {111, kSH}, {112, kVca},
            {113, kV1CvSrc}, {114, kV2CvSrc}, {115, kFcCvSrc}, {116, kQCvSrc}, {117, kVcaCvSrc}, {118, kGateSrc},
        };
        n = (int)(sizeof(map) / sizeof(map[0]));
        return map;
    }

    // A controller moves its control (and the host's screen with it); a switch takes its position from an equal
    // part of 0..127. True if one moved.
    bool controlChange(int cc, int value)
    {
        int n = 0;
        const CcMap* map = ccMap(n);
        for (int k = 0; k < n; ++k)
        {
            if (map[k].cc != cc) continue;
            const int i = map[k].param, steps = stepsOf(i);
            const float x = (float)mpc::clamp(value, 0, 127) / 127.0f;
            mirroring_.fetch_add(1, std::memory_order_relaxed);
            mirror(i, steps >= 2 ? (float)zone(x, steps) / (float)(steps - 1) : x, true);
            if (i == kKbdCtrl) notify(kV1Coarse);
            mirroring_.fetch_sub(1, std::memory_order_relaxed);
            return true;
        }
        return false;
    }

    bool midi(const mpc::MidiEvent& m)
    {
        if (m.isNoteOn()) engine_.noteOn(m.note(), (float)m.velocity() / 127.0f);
        else if (m.isController() && m.controller() == 1) engine_.setModWheel((float)m.controllerValue() / 127.0f);
        else if (m.isController() && controlChange(m.controller(), m.controllerValue())) return true;
        else if (m.isNoteOff()) engine_.noteOff(m.note());
        else if (m.isPitchBend()) engine_.setWheel(2.0f * (float)m.pitchBend() / 8192.0f);
        else if (m.isAllNotesOff()) engine_.allOff();
        else if (m.isProgramChange()) selectProgram(m.data[1]);
        return false;
    }

    // ------------------------------------------------------------------ the random patch generator
    enum { RandAny = 0, RandBass, RandLead, RandPad, RandDuo, RandFX };
    float rnd()
    {
        rng_ ^= rng_ << 13; rng_ ^= rng_ >> 7; rng_ ^= rng_ << 17;
        return (float)((rng_ >> 40) & 0xFFFFFF) / 16777216.0f;
    }
    float r(float a, float b) { return a + (b - a) * rnd(); }
    bool chance(float p) { return rnd() < p; }

    // A random patch of a kind, set as one would on the panel (each control's travel, 0..1; a switch's position),
    // within the ranges where the kind sounds right. The patch bay, VOLUME's knob and the kind itself stay.
    void randomize(int kind)
    {
        if (kind < RandBass || kind > RandFX) kind = RandBass + (int)(rnd() * 5.0f) % 5;
        std::vector<std::pair<int, float>> set;                    // (parameter, plain value)
        auto travel = [&](int p, float t) { set.push_back({p, 100.0f * std::max(0.0f, std::min(1.0f, t))}); };
        auto choice = [&](int p, int k) { set.push_back({p, (float)k}); };
        const bool bass = kind == RandBass, lead = kind == RandLead, pad = kind == RandPad, duo = kind == RandDuo, fx = kind == RandFX;

        // the keyboard
        set.push_back({kBend, 0.0f});
        choice(kOctave, 1);
        choice(kKbdCtrl, duo || (pad && chance(0.4f)) ? KbdPoly : KbdMono);
        travel(kGlide, (bass || lead) && chance(0.4f) ? r(0.1f, 0.4f) : (fx && chance(0.3f) ? r(0.2f, 0.6f) : 0.0f));
        set.push_back({kLfoFreq, 0.03f * std::pow(1000.0f, r(0.3f, 0.7f))});
        set.push_back({kLfoDelay, (lead || pad) && chance(0.5f) ? r(0.0f, 2.0f) : 0.0f});

        // VCO 1: one to three of its waves; COARSE mostly in tune with VCO 2
        float lv[4] = {0, 0, 0, 0};                                  // sub, saw, triangle, pulse
        const int n1 = 1 + (int)(rnd() * 3.0f);
        for (int i = 0; i < n1; ++i) lv[(int)(rnd() * 4.0f) % 4] = r(0.5f, 0.95f);
        if (bass && chance(0.6f)) lv[0] = r(0.5f, 0.9f);
        travel(kV1Sub, lv[0]); travel(kV1Saw, lv[1]); travel(kV1Tri, lv[2]); travel(kV1Pulse, lv[3]);
        choice(kPwSrc, chance(0.6f) ? PwDC : (chance(0.5f) ? PwADSR : PwSine));
        travel(kPw, lv[3] > 0 ? r(0.0f, 0.8f) : 0.0f);
        const float c = rnd();
        float coarse = kUnison;
        if (c > 0.7f) coarse = c > 0.9f ? kOctUp : (c > 0.8f ? (bass ? kOctDown : kFifth) : kOctDown);
        set.push_back({kV1Fine, 0.0f});

        // VCO 2: on in most patches, slightly detuned or at an interval
        const float on2 = bass ? 0.7f : (pad ? 0.85f : (duo ? 0.9f : (fx ? 0.5f : 0.7f)));
        float lv2[3] = {0, 0, 0};                                    // sub, square, saw
        if (chance(on2))
        {
            const int n2 = 1 + (int)(rnd() * 2.0f);
            for (int i = 0; i < n2; ++i) lv2[(int)(rnd() * 3.0f) % 3] = r(0.5f, 0.9f);
        }
        float fine2 = r(-0.15f, 0.15f);
        if (chance(0.1f)) fine2 = chance(0.5f) ? 7.0f : (chance(0.5f) ? 5.0f : -5.0f);
        set.push_back({kV2Fine, fine2});

        // VCO 1 as a modulator only (now and then, in FX)
        const bool v1Off = fx && chance(0.15f);
        choice(kV1Audio, v1Off ? 0 : 1);
        if (v1Off && lv2[0] + lv2[1] + lv2[2] == 0.0f) lv2[2] = r(0.6f, 0.9f);
        travel(kV2Sub, lv2[0]); travel(kV2Square, lv2[1]); travel(kV2Saw, lv2[2]);

        // pitch modulation: vibrato in leads and pads, sync, cross modulation, wilder in FX
        int m1s = SrcSine, m2s = SrcADSR;
        float m1 = 0, m2 = 0, n1d = 0;
        if ((lead || pad) && chance(0.5f)) { m1 = n1d = r(0.1f, 0.22f); set.push_back({kLfoFreq, 0.03f * std::pow(1000.0f, r(0.55f, 0.65f))}); }
        int sync = SyncOff;
        if ((lead && chance(0.2f)) || (fx && chance(0.3f)) || (bass && chance(0.1f)))
        {
            sync = chance(0.7f) ? SyncA : SyncB;
            coarse = kUnison * std::pow(2.0f, r(0.3f, 1.6f));
            m2s = SrcADSR;
            m2 = r(0.3f, 0.6f);
        }
        else if ((bass || fx) && chance(0.2f)) { m2s = SrcOsc; m2 = r(0.2f, 0.4f); }
        if (fx)
        {
            if (chance(0.5f)) { m1s = (int)(rnd() * 3.0f) % 3; m1 = r(0.2f, 0.7f); }
            if (chance(0.4f)) { m2s = chance(0.5f) ? SrcADSR : SrcAR; m2 = r(0.3f, 0.8f); }
            if (chance(0.3f)) n1d = r(0.2f, 0.6f);
        }
        set.push_back({kV1Coarse, coarse});
        choice(kSync, sync);
        choice(kV1Mod1Src, m1s); travel(kV1Mod1, m1);
        choice(kV1Mod2Src, m2s); travel(kV1Mod2, m2);
        choice(kV2Mod1Src, m1s); travel(kV2Mod1, n1d);
        choice(kV2Mod2Src, SrcADSR); travel(kV2Mod2, fx && chance(0.3f) ? r(0.3f, 0.7f) : 0.0f);

        // the filter
        const float fc = bass ? r(0.1f, 0.3f) : lead ? r(0.25f, 0.45f) : pad ? r(0.2f, 0.4f) : duo ? r(0.15f, 0.3f) : r(0.1f, 0.6f);
        const float q = (bass || fx) && chance(0.35f) ? r(0.45f, 0.75f) : r(0.0f, 0.45f);
        travel(kFc, fc);
        travel(kQ, q);
        travel(kVcfKbd, r(0.1f, 0.5f));
        choice(kF2Src, pad && chance(0.3f) ? SrcAR : SrcADSR);
        travel(kF2, r(0.5f, 0.85f));
        int f1s = SrcSine;
        float f1 = 0;
        if ((pad || fx) && chance(0.4f)) { f1s = fx && chance(0.5f) ? SrcSH : SrcSine; f1 = r(0.1f, 0.45f); }
        choice(kF1Src, f1s);
        travel(kF1, f1);

        // the envelopes (as fader travel) and the VCA
        float a, d, sus, rel;
        int vca = VcaADSR;
        if (bass) { a = r(0.0f, 0.12f); d = r(0.32f, 0.42f); sus = r(0.0f, 0.45f); rel = r(0.2f, 0.38f); }
        else if (lead) { a = r(0.05f, 0.25f); d = r(0.35f, 0.5f); sus = r(0.4f, 0.8f); rel = r(0.3f, 0.45f); }
        else if (pad) { a = r(0.4f, 0.62f); d = r(0.45f, 0.75f); sus = r(0.4f, 0.8f); rel = r(0.42f, 0.6f); if (chance(0.5f)) vca = VcaAR; }
        else if (duo) { a = r(0.05f, 0.2f); d = r(0.35f, 0.45f); sus = r(0.0f, 0.4f); rel = r(0.3f, 0.45f); }
        else { a = r(0.0f, 0.5f); d = r(0.3f, 0.7f); sus = r(0.0f, 0.8f); rel = r(0.3f, 0.6f); }
        travel(kAttack, a); travel(kDecay, d); travel(kSustain, sus); travel(kRelease, rel);
        travel(kArAttack, vca == VcaAR ? r(0.25f, 0.45f) : 0.1f);
        travel(kArRelease, vca == VcaAR ? r(0.55f, 0.85f) : 0.3f);
        choice(kVca, vca);
        choice(kRepeat, fx && chance(0.25f) ? RepGated : RepOff);
        choice(kSH, chance(0.5f) ? ShNoise : ShVco1);
        travel(kNoise, fx && chance(0.5f) ? r(0.3f, 1.0f) : (pad && chance(0.25f) ? r(0.1f, 0.4f) : (chance(0.1f) ? r(0.05f, 0.3f) : 0.0f)));

        for (const auto& pv : set) mirror(pv.first, param(pv.first).toNormalised(pv.second), true);
    }

    // program k's values to every parameter but the program itself, told to the host
    void applyProgram(int k)
    {
        if (k < 0 || k >= (int)programValues_.size()) return;
        const auto& v = programValues_[(size_t)k];
        for (int i = 0; i < kNumParams; ++i)
        {
            if (i == kProgram || i == kProgramView || i == kRandom || i == kRandomKind) continue;
            mirror(i, param(i).toNormalised(v[(size_t)i]), true);
        }
        mirror(kProgramView, (float)k / (float)(kNumPrograms - 1), true);
    }

    void notify(int i) { notify_[(size_t)(i >> 5)].fetch_or(1u << (i & 31), std::memory_order_relaxed); }
    void mirror(int i, float n, bool tell)
    {
        if (std::fabs(getNormalised(i) - n) < 1e-6f) return;
        setNormalised(i, n);
        if (tell) notify(i);
    }
    void tellHost()
    {
        for (int w = 0; w < (int)notify_.size(); ++w)
            for (uint32_t bits = notify_[(size_t)w].exchange(0, std::memory_order_relaxed); bits != 0; bits &= bits - 1)
            {
                const int i = w * 32 + __builtin_ctz(bits);
                trace_.add(mttrace::Automate, i, getNormalised(i), true);
                notifyHostParameterChanged(i);
            }
    }

    Engine engine_;
    std::array<float, kNumParams> defaults_{};
    std::array<std::string, kNumParams> units_{};
    std::vector<std::array<float, kNumParams>> programValues_;
    bool built_ = false, skipSameProgram_ = false, inAudio_ = false;
    std::atomic<int> mirroring_{0};
    std::array<std::atomic<uint32_t>, (kNumParams + 31) / 32> notify_{};
    mttrace::Trace trace_;
    uint64_t rng_ = 0x9E3779B97F4A7C15ull;
};

}  // namespace

// ---------------------------------------------------------------------------------------------
// Entry point. The framework's dispatcher does everything but: a program is a factory program of the PROGRAM
// parameter (the values it sets are told to the host), and a project's state loads with nothing following until
// it is all in.
// ---------------------------------------------------------------------------------------------
static VstIntPtr felisDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    Felis* p = static_cast<Felis*>(static_cast<mpc::Plugin*>(e->object));
    if (p != nullptr)
    {
        switch (opcode)
        {
            case effSetProgram:
                p->selectProgram((int)value);
                return 0;
            case effGetProgram:
                return p->programIndex();
            case effGetProgramName:
                mpc::copyString(static_cast<char*>(ptr), kVstMaxProgNameLen + 1, p->programNameOf(p->programIndex()));
                return 0;
            case effSetChunk:
            {
                p->beginLoad();
                const VstIntPtr r = mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
                p->endLoad();
                return r;
            }
            default:
                break;
        }
    }
    return mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
}

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    if (host != nullptr && host(nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0) return nullptr;
    AEffect* e = mpc::detail::createEffect(new Felis(), host);
    if (e != nullptr) e->dispatcher = &felisDispatcher;
    return e;
}
