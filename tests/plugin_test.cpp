// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Stephane Schmitz
//
// Felis through the VST2 interface the MPC uses:
//   plugin_test build/native/felis.so [--wav-dir DIR]   the checks
//   plugin_test build/native/felis.so --levels          prints src/program_levels.h (each program's VOLUME)
// every program (finite, sounds, no clipping, about as loud as the others), the keyboard (pitch, octave shift,
// VCO 1 off the keys, two notes in POLY, glide), sync, the filter (self-oscillation, Q thins the bass, keyboard
// tracking), ADSR repeat, VCA bypass, the switches over a knob's turn, programs and what the host is told, a
// project's state with a program's echo, 48 kHz, the cost.
#include "mpc_vst2_abi.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>

typedef AEffect* (*Entry)(audioMasterCallback);
static Entry entry;
static int fails = 0;
static double hostRate = 44100;
static int displayUpdates = 0;
static std::vector<int> automated;

static VstIntPtr host(AEffect*, VstInt32 op, VstInt32 index, VstIntPtr, void*, float)
{
    static VstTimeInfo ti;
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterUpdateDisplay) displayUpdates++;
    if (op == audioMasterAutomate) automated.push_back(index);
    if (op == audioMasterGetTime)
    {
        std::memset(&ti, 0, sizeof ti);
        ti.sampleRate = hostRate;
        ti.tempo = 120;
        ti.flags = kVstTempoValid;
        return (VstIntPtr)&ti;
    }
    return 0;
}
static void check(bool ok, const std::string& what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) fails++;
}
static std::string fmt(const char* f, double a, double b = 0, double c = 0)
{
    char s[256];
    std::snprintf(s, sizeof s, f, a, b, c);
    return s;
}

struct Note { double at; int status, d1, d2; };

struct Plug
{
    AEffect* e = nullptr;
    double rate;
    explicit Plug(double r = 44100) : rate(r)
    {
        hostRate = r;
        e = entry(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, (float)r);
        e->dispatcher(e, effSetBlockSize, 0, 256, nullptr, 0);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
    }
    ~Plug()
    {
        e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0);
        e->dispatcher(e, effClose, 0, 0, nullptr, 0);
    }
    std::string name(int i) const { char b[128] = {0}; e->dispatcher(e, effGetParamName, i, 0, b, 0); return b; }
    std::string disp(int i) const { char b[128] = {0}; e->dispatcher(e, effGetParamDisplay, i, 0, b, 0); return b; }
    int find(const char* n) const
    {
        for (int i = 0; i < e->numParams; i++) if (name(i) == n) return i;
        std::printf("FAIL  no parameter %s\n", n);
        fails++;
        return 0;
    }
    float get(int i) const { return e->getParameter(e, i); }
    void set(int i, float v) { e->setParameter(e, i, v); }
    void set(const char* n, float v) { set(find(n), v); }
    void pick(const char* n, int k, int of) { set(n, ((float)k + 0.5f) / (float)of); }   // a switch's position
    void logv(const char* n, float v, float lo, float hi) { set(n, std::log(v / lo) / std::log(hi / lo)); }
    void program(int i) { e->dispatcher(e, effSetProgram, 0, i, nullptr, 0); }
    int programNow() const { return (int)e->dispatcher(e, effGetProgram, 0, 0, nullptr, 0); }
    std::string programName(int i) const { char b[64] = {0}; e->dispatcher(e, effGetProgramNameIndexed, i, 0, b, 0); return b; }
    int prog(const char* n) const
    {
        for (int i = 0; i < e->numPrograms; i++) if (programName(i) == n) return i;
        std::printf("FAIL  no program %s\n", n);
        fails++;
        return 0;
    }
    void panic() { std::vector<Note> ev = {{0, 0xB0, 123, 0}}; render(ev, 0.3); }

    // seconds of sound (the left output), with the MIDI events at their times
    std::vector<float> render(std::vector<Note> ev, double seconds, double* cost = nullptr)
    {
        std::sort(ev.begin(), ev.end(), [](const Note& a, const Note& b) { return a.at < b.at; });
        const size_t n = (size_t)(seconds * rate);
        std::vector<float> out(n);
        float L[256], R[256];
        float* io[2] = {L, R};
        size_t k = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t pos = 0; pos < n; pos += 256)
        {
            const size_t len = std::min<size_t>(256, n - pos);
            std::vector<VstMidiEvent> mes;
            while (k < ev.size() && (size_t)(ev[k].at * rate) < pos + len)
            {
                VstMidiEvent m;
                std::memset(&m, 0, sizeof m);
                m.type = kVstMidiType;
                m.byteSize = sizeof m;
                m.deltaFrames = (VstInt32)std::max<long>(0, (long)(ev[k].at * rate) - (long)pos);
                m.midiData[0] = (char)ev[k].status;
                m.midiData[1] = (char)ev[k].d1;
                m.midiData[2] = (char)ev[k].d2;
                mes.push_back(m);
                ++k;
            }
            if (!mes.empty())
            {
                std::vector<char> store(sizeof(VstEvents) + sizeof(VstEvent*) * mes.size());
                VstEvents* evs = reinterpret_cast<VstEvents*>(store.data());
                evs->numEvents = (VstInt32)mes.size();
                for (size_t i = 0; i < mes.size(); ++i) evs->events[i] = reinterpret_cast<VstEvent*>(&mes[i]);
                e->dispatcher(e, effProcessEvents, 0, 0, evs, 0);
            }
            std::memset(L, 0, sizeof L);
            std::memset(R, 0, sizeof R);
            e->processReplacing(e, io, io, (VstInt32)len);
            std::memcpy(&out[pos], L, len * 4);
        }
        if (cost) *cost = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        return out;
    }
    // keys held from 0 to hold, the sound for seconds
    std::vector<float> play(std::vector<int> keys, double hold, double seconds, double* cost = nullptr)
    {
        std::vector<Note> ev;
        for (int k : keys) { ev.push_back({0, 0x90, k, 100}); ev.push_back({hold, 0x80, k, 0}); }
        return render(ev, seconds, cost);
    }
};

static double rms(const std::vector<float>& v, size_t from, size_t to)
{
    double s = 0;
    to = std::min(to, v.size());
    for (size_t i = from; i < to; ++i) s += (double)v[i] * v[i];
    return std::sqrt(s / (double)(to > from ? to - from : 1));
}
static double peak(const std::vector<float>& v)
{
    double p = 0;
    for (float x : v) p = std::fmax(p, std::fabs(x));
    return p;
}
static bool finite(const std::vector<float>& v)
{
    for (float x : v) if (!std::isfinite(x)) return false;
    return true;
}
static double dB(double x) { return 20 * std::log10(x + 1e-12); }
// the loudness: the loudest 100 ms
static double loudness(const std::vector<float>& v, double rate)
{
    const size_t w = (size_t)(0.1 * rate);
    double best = 0;
    for (size_t i = 0; i + w <= v.size(); i += w / 2) best = std::fmax(best, rms(v, i, i + w));
    return best;
}
// the energy at f (a Hann-windowed DFT bin)
static double energyAt(const std::vector<float>& v, double rate, double f, size_t from, size_t to)
{
    double re = 0, im = 0;
    for (size_t i = from; i < to; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * (double)(i - from) / (double)(to - from));
        re += w * v[i] * std::cos(2 * M_PI * f * (double)i / rate);
        im += w * v[i] * std::sin(2 * M_PI * f * (double)i / rate);
    }
    return (re * re + im * im) / (double)((to - from) * (to - from));
}
// the strongest frequency between lo and hi
static double freq(const std::vector<float>& v, double rate, size_t from, size_t to, double lo = 40, double hi = 2000)
{
    double best = lo, bm = 0;
    for (double f = lo; f <= hi; f *= 1.003) { const double m = energyAt(v, rate, f, from, to); if (m > bm) { bm = m; best = f; } }
    const double c = best;
    for (double f = c * 0.995; f <= c * 1.005; f += c * 0.0002) { const double m = energyAt(v, rate, f, from, to); if (m > bm) { bm = m; best = f; } }
    return best;
}
static bool near(double a, double b, double cents) { return std::fabs(1200 * std::log2(a / b)) <= cents; }

static void writeWav(const std::string& path, const std::vector<float>& l, int rate)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t n = (uint32_t)l.size(), bytes = n * 2;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(1); u32((uint32_t)rate); u32((uint32_t)rate * 2); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (uint32_t i = 0; i < n; ++i)
    {
        int16_t a = (int16_t)std::lround(std::fmax(-1.0, std::fmin(1.0, (double)l[i])) * 32767);
        std::fwrite(&a, 2, 1, f);
    }
    std::fclose(f);
}

// a plain sound to measure: INIT, then the filter wide open and no envelope on it
static void plain(Plug& p)
{
    p.program(p.prog("INIT"));
    p.set("Cutoff", 1.0f);
    p.set("Resonance", 0.0f);
    p.set("VCF Depth 2", 0.0f);
    p.set("VCF Kbd", 0.0f);
    p.set("Sustain", 1.0f);
}

constexpr double kTarget = -15.0;     // dBFS, the loudest 100 ms of a program's test note

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    std::string wavDir;
    bool levels = false;
    for (int i = 2; i < argc; ++i)
    {
        if (std::string(argv[i]) == "--wav-dir" && i + 1 < argc) wavDir = argv[i + 1];
        if (std::string(argv[i]) == "--levels") levels = true;
    }
    void* lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { std::printf("FAIL  %s\n", dlerror()); return 1; }
    entry = (Entry)dlsym(lib, "VSTPluginMain");
    const double rate = 44100;
    Plug p;
    const int iVolume = p.find("Volume"), iProgram = p.find("Program");
    const int nProg = p.e->numPrograms;

    // the test note of a program: A2 and E3 held 1.6 s (POLY programs play both), 2.4 s in all
    auto fresh = [&]() {   // every program measured from the same state (the LFO's phase, S+H's value)
        p.e->dispatcher(p.e, effMainsChanged, 0, 0, nullptr, 0);
        p.e->dispatcher(p.e, effMainsChanged, 0, 1, nullptr, 0);
    };
    auto testNote = [&](int k) {
        p.program(k);
        fresh();
        return p.play({45, 52}, 1.6, 2.4);
    };

    if (levels)
    {
        std::vector<float> vol(nProg);
        for (int k = 0; k < nProg; ++k)
        {
            p.program(k);
            float v = 0.7f;
            for (int round = 0; round < 5; ++round)
            {
                p.set(iVolume, v);
                fresh();
                const double l = loudness(p.play({45, 52}, 1.6, 2.4), rate);
                // the level goes with the square of VOLUME (before the output's soft limit)
                v = (float)std::fmin(1.0, std::fmax(0.2, v * std::sqrt(std::pow(10.0, (kTarget - dB(l)) / 20.0))));
            }
            vol[k] = std::round(v * 100.0f);
        }
        std::printf("// generated by tests/plugin_test --levels: each factory program's VOLUME, so all of them play about as loud\n");
        std::printf("#pragma once\n\nstatic const float kProgramVolume[%d] = {", nProg);
        for (int k = 0; k < nProg; ++k) std::printf("%s%s%g", k ? "," : "", k % 16 == 0 ? "\n    " : " ", vol[k]);
        std::printf("};\n");
        return 0;
    }

    check(nProg == 118, "118 programs: " + std::to_string(nProg));
    check(p.programName(0) == "FELIS BASS" && p.programName(nProg - 1) == "INIT", "programs: " + p.programName(0) + " .. " + p.programName(nProg - 1));
    check(p.disp(iProgram) == "FELIS BASS", "starts on program 1: " + p.disp(iProgram));
    check(p.e->numParams == 62, "62 parameters: " + std::to_string(p.e->numParams));

    // ---- every program
    {
        int bad = 0, quiet = 0, loud = 0, clip = 0;
        double lo = 99, hi = -99;
        for (int k = 0; k < nProg; ++k)
        {
            const std::vector<float> v = testNote(k);
            const double l = dB(loudness(v, rate)), pk = peak(v);
            const std::string n = p.programName(k);
            if (!finite(v)) { bad++; std::printf("FAIL  %s: not finite\n", n.c_str()); }
            if (l < kTarget - 6) { quiet++; std::printf("FAIL  %s: %.1f dB\n", n.c_str(), l); }
            if (l > kTarget + 4) { loud++; std::printf("FAIL  %s: %.1f dB\n", n.c_str(), l); }
            if (pk > 0.99) { clip++; std::printf("FAIL  %s: peak %.2f\n", n.c_str(), pk); }
            lo = std::fmin(lo, l);
            hi = std::fmax(hi, l);
            if (!wavDir.empty())
            {
                char f[300];
                std::snprintf(f, sizeof f, "%s/%02d %s.wav", wavDir.c_str(), k + 1, n.c_str());
                writeWav(f, v, (int)rate);
            }
        }
        fails += bad + quiet + loud + clip;
        check(bad + quiet + loud + clip == 0, fmt("every program: finite, no clipping, loudness %.1f .. %.1f dB (target %.0f)", lo, hi, kTarget));
    }

    // ---- the keyboard
    {
        plain(p);
        auto v = p.play({57}, 1.0, 1.0);
        double f = freq(v, rate, 11025, 44100);
        check(near(f, 220, 8), fmt("A3 plays 220 Hz: %.2f", f));
        p.pick("Octave Shift", 2, 3);
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        f = freq(v, rate, 11025, 44100, 100, 3000);
        check(near(f, 880, 8), fmt("OCTAVE SHIFT +2: %.2f Hz", f));
        p.pick("Octave Shift", 1, 3);
        p.set("Pitch Bend", 0.5f + 7.0f / 24.0f);       // +7 semitones
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        f = freq(v, rate, 11025, 44100);
        check(near(f, 329.63, 10), fmt("PITCH BEND +7: %.2f Hz", f));
        p.set("Pitch Bend", 0.5f);
        // MIDI pitch wheel: two semitones
        p.panic();
        v = p.render({{0, 0xE0, 127, 127}, {0, 0x90, 57, 100}, {1.0, 0x80, 57, 0}}, 1.0);
        f = freq(v, rate, 11025, 44100);
        check(near(f, 246.94, 10), fmt("pitch wheel up: %.2f Hz (B3)", f));
        p.render({{0, 0xE0, 0, 64}}, 0.05);

        // MIDI CC: the controllers move their controls (74 cutoff, 71 resonance, 7 volume), switches by zones
        p.render({{0, 0xB0, 74, 127}, {0, 0xB0, 71, 0}, {0, 0xB0, 7, 127}}, 0.05);
        check(std::fabs(p.get(p.find("Cutoff")) - (1.0)) < 0.01 && std::fabs(p.get(p.find("Resonance")) - (0.0)) < 0.01 &&
                  std::fabs(p.get(p.find("Volume")) - (1.0)) < 0.01, "CC 74/71/7 move Cutoff, Resonance, Volume");
        p.render({{0, 0xB0, 74, 64}, {0, 0xB0, 89, 127}}, 0.05);
        check(std::fabs(p.get(p.find("Cutoff")) - (64.0 / 127.0)) < 0.01, "CC 74 at 64 is half");
        check(std::fabs(p.get(p.find("Kbd Control")) - (1.0)) < 0.01, "CC 89 at 127 puts the KBD CONTROL switch on POLY");
        // VCO 2 alone, FINE TUNE
        plain(p);
        p.pick("VCO1 Audio", 0, 2);
        p.set("VCO2 Saw", 0.8f);
        p.set("VCO2 Fine", 0.5f + 7.0f / 14.0f);       // +7 st
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        f = freq(v, rate, 11025, 44100);
        check(near(f, 329.63, 8), fmt("VCO 2 FINE TUNE +7: %.2f Hz", f));

        // VCO 1 off the keys: COARSE alone
        plain(p);
        p.pick("Kbd Control", 1, 3);
        p.logv("VCO1 Coarse", 150.0f, 0.2f, 2000.0f);
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        const double fa = freq(v, rate, 11025, 44100);
        p.panic();
        v = p.play({69}, 1.0, 1.0);
        const double fb = freq(v, rate, 11025, 44100);
        check(near(fa, 150, 10) && near(fb, 150, 10), fmt("KEYBOARD CONTROL OFF: VCO 1 stays at COARSE (%.1f, %.1f Hz)", fa, fb));
        check(p.disp(p.find("VCO1 Coarse")).find("Hz") != std::string::npos, "COARSE shows Hz when off the keys: " + p.disp(p.find("VCO1 Coarse")));

        // two notes: POLY gives VCO 1 the upper key (a triangle: no even harmonics; VCO 2 a square: none either)
        auto duo = [&](int mode) {
            plain(p);
            p.set("VCO1 Saw", 0.0f);
            p.set("VCO1 Triangle", 0.8f);
            p.set("VCO2 Square", 0.8f);
            p.pick("Kbd Control", mode, 3);
            p.panic();
            const auto w = p.play({57, 69}, 1.0, 1.0);
            return energyAt(w, rate, 440, 11025, 44100) / (energyAt(w, rate, 220, 11025, 44100) + 1e-12);
        };
        const double poly = duo(2), mono = duo(0);
        check(poly > 0.1 && mono < 0.01, fmt("POLY: VCO 1 plays the upper key (440 Hz against 220: %.3f; MONO: %.4f)", poly, mono));

        // GLIDE: 50 ms after the second key the pitch is still on its way
        plain(p);
        p.set("Glide", 0.4f);
        p.panic();
        v = p.render({{0, 0x90, 57, 100}, {0.5, 0x80, 57, 0}, {0.5, 0x90, 69, 100}, {1.5, 0x80, 69, 0}}, 1.5);
        const double early = freq(v, rate, (size_t)(0.52 * rate), (size_t)(0.6 * rate), 150, 600);
        const double late = freq(v, rate, (size_t)(1.2 * rate), (size_t)(1.5 * rate), 150, 600);
        check(early < 400 && near(late, 440, 15), fmt("GLIDE: %.0f Hz just after the key, %.1f Hz later", early, late));
        p.set("Glide", 0.0f);
    }

    // ---- sync: VCO 1 a fifth up follows VCO 2
    {
        plain(p);
        p.logv("VCO1 Coarse", 261.6256f * 1.4983f, 0.2f, 2000.0f);
        p.panic();
        auto v = p.play({57}, 1.0, 1.0);
        const double free = freq(v, rate, 11025, 44100);
        p.pick("Sync", 2, 3);
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        const double a = freq(v, rate, 11025, 44100, 150, 2000);
        check(near(free, 329.6, 10) && near(a, 220, 10), fmt("SYNC: VCO 1 at %.1f Hz free, at VCO 2's %.1f Hz in MODE A", free, a));
        // MODE B (soft): VCO 1 at 1.7 times VCO 2 is cut in the second half of its cycle: its own 374 Hz goes,
        // the sound is VCO 2's harmonics
        p.logv("VCO1 Coarse", 261.6256f * 1.7f, 0.2f, 2000.0f);
        p.pick("Sync", 1, 3);
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        const double own0 = energyAt(v, rate, 374, 11025, 44100);
        p.pick("Sync", 0, 3);
        p.panic();
        v = p.play({57}, 1.0, 1.0);
        const double own1 = energyAt(v, rate, 374, 11025, 44100), h2 = energyAt(v, rate, 440, 11025, 44100);
        check(own1 < own0 * 0.01 && h2 > own1 * 10, fmt("SYNC MODE B: VCO 1's own pitch %.1f dB down, VCO 2's harmonics instead",
                                                         10 * std::log10(own1 / own0)));
    }

    // ---- the filter
    {
        // at the top of Q it sings by itself, near its cutoff
        plain(p);
        p.set("VCO1 Saw", 0.0f);
        p.set("Cutoff", 0.5f);                          // 1.39 kHz (100 Hz .. 19.4 kHz over the travel)
        p.set("Resonance", 1.0f);
        p.panic();
        auto v = p.play({60}, 2.0, 2.0);
        const double l = dB(rms(v, 44100, 88200));
        const double f = freq(v, rate, 44100, 88200, 200, 2000);
        check(l > -30 && f > 1100 && f < 1800, fmt("Q at the top: the filter sings by itself (%.1f dB, %.0f Hz)", l, f));
        // more Q, less bass (no make-up gain, as the 2040)
        plain(p);
        p.set("Cutoff", 0.45f);
        p.panic();
        v = p.play({33}, 1.0, 1.0);
        const double e0 = energyAt(v, rate, 55, 11025, 44100);
        p.set("Resonance", 0.7f);
        p.panic();
        v = p.play({33}, 1.0, 1.0);
        const double e1 = energyAt(v, rate, 55, 11025, 44100);
        check(10 * std::log10(e1 / e0) < -4, fmt("Q thins the bass: the fundamental %.1f dB at Q 70 %%", 10 * std::log10(e1 / e0)));
        // keyboard tracking: the self-oscillating filter follows the key an octave an octave at MAX
        plain(p);
        p.set("VCO1 Saw", 0.0f);
        p.set("Cutoff", 0.0f);                          // 100 Hz, and an octave a key octave above C1
        p.set("Resonance", 1.0f);
        p.set("VCF Kbd", 1.0f);
        p.panic();
        v = p.play({36}, 1.5, 1.5);
        const double c1 = freq(v, rate, 33075, 66150, 100, 3000);
        p.panic();
        v = p.play({48}, 1.5, 1.5);
        const double c2 = freq(v, rate, 33075, 66150, 100, 3000);
        check(c2 / c1 > 1.8 && c2 / c1 < 2.2, fmt("VCF KEYBOARD CONTROL at MAX: an octave up moves it x%.2f", c2 / c1));
    }

    // ---- ADSR REPEAT and VCA BYPASS
    {
        plain(p);
        p.pick("ADSR Repeat", 2, 3);
        p.logv("LFO Freq", 6.0f, 0.03f, 30.0f);
        p.set("Sustain", 0.0f);
        p.logv("Decay", 0.05f, 0.005f, 8.0f);
        p.panic();
        auto v = p.play({57}, 2.0, 2.0);
        int peaks = 0;
        bool up = false;
        const size_t w = 441;
        for (size_t i = 44100; i + w <= 88200; i += w)
        {
            const double r = rms(v, i, i + w);
            if (!up && r > 0.05) { up = true; peaks++; }
            if (up && r < 0.01) up = false;
        }
        check(peaks >= 5 && peaks <= 7, "ADSR REPEAT GATED at 6 Hz: " + std::to_string(peaks) + " notes a second");
        p.pick("ADSR Repeat", 1, 3);
        plain(p);
        p.pick("VCA Mode", 0, 3);
        p.panic();
        v = p.render({}, 1.0);
        check(dB(rms(v, 22050, 44100)) > -30, fmt("VCA BYPASS: it sounds with no key (%.1f dB)", dB(rms(v, 22050, 44100))));
        p.pick("VCA Mode", 2, 3);
    }

    // ---- the patch bay
    {
        auto patch = [&](const char* socket, int source, float amount) {
            p.pick(socket, source, 12);
            std::string amt = std::string(socket) + " Amt";
            if (amt == "VCF Fc CV Amt") amt = "VCF Fc Amt";
            if (amt == "VCF Q CV Amt") amt = "VCF Q Amt";
            p.set(amt.c_str(), 0.5f + amount * 0.5f);
        };
        // KB CV into VCO1 CV: VCO 1 off the keys follows them again (an octave an octave at 100 %)
        plain(p);
        p.pick("Kbd Control", 1, 3);
        patch("VCO1 CV", 1, 1.0f);
        p.panic();
        auto v = p.play({72}, 1.0, 1.0);
        const double f = freq(v, rate, 11025, 44100, 100, 2000);
        check(near(f, 523.25, 10), fmt("KB CV into VCO1 CV: VCO 1 off the keys tracks again (C5: %.1f Hz)", f));
        // LFO square into GATE: the envelopes open four times a second with no key
        plain(p);
        p.pick("VCA Mode", 2, 3);
        p.set("Sustain", 0.0f);
        p.logv("Decay", 0.05f, 0.005f, 8.0f);
        p.logv("LFO Freq", 4.0f, 0.03f, 30.0f);
        patch("Gate In", 6, 1.0f);
        p.panic();
        v = p.render({}, 2.0);
        int peaks = 0;
        bool up = false;
        for (size_t i = 0; i + 441 <= v.size(); i += 441)
        {
            const double r = rms(v, i, i + 441);
            if (!up && r > 0.05) { up = true; peaks++; }
            if (up && r < 0.01) up = false;
        }
        check(peaks >= 7 && peaks <= 9, "LFO square into GATE: " + std::to_string(peaks) + " notes in 2 s, no key");
        // velocity into VCA CV: louder the harder (VOLUME down, under the output's soft limit)
        plain(p);
        p.set("Volume", 0.35f);
        patch("VCA CV", 10, 1.0f);
        p.panic();
        v = p.render({{0, 0x90, 57, 127}, {1.0, 0x80, 57, 0}}, 1.0);
        const double hard = rms(v, 11025, 33075);
        p.panic();
        v = p.render({{0, 0x90, 57, 20}, {1.0, 0x80, 57, 0}}, 1.0);
        const double soft = rms(v, 11025, 33075);
        check(dB(hard) - dB(soft) > 4, fmt("velocity into VCA CV: %.1f dB louder at 127 than at 20", dB(hard) - dB(soft)));
        // the mod wheel into VCF Fc opens the filter
        plain(p);
        p.set("Cutoff", 0.35f);
        patch("VCF Fc CV", 11, 1.0f);
        p.panic();
        v = p.render({{0, 0xB0, 1, 0}, {0, 0x90, 45, 100}, {1.0, 0x80, 45, 0}}, 1.0);
        const double dark = energyAt(v, rate, 1100, 11025, 44100);
        p.panic();
        v = p.render({{0, 0xB0, 1, 127}, {0, 0x90, 45, 100}, {1.0, 0x80, 45, 0}}, 1.0);
        const double bright = energyAt(v, rate, 1100, 11025, 44100);
        p.render({{0, 0xB0, 1, 0}}, 0.02);
        check(10 * std::log10(bright / dark) > 10, fmt("the mod wheel into VCF Fc: the 20th harmonic %.1f dB up", 10 * std::log10(bright / dark)));
        // ADSR into VCF Q: the resonance follows the envelope
        plain(p);
        p.set("Cutoff", 0.5f);
        p.set("Resonance", 0.0f);
        p.set("VCO1 Saw", 0.0f);
        patch("VCF Q CV", 3, 1.0f);
        p.panic();
        v = p.play({60}, 1.5, 1.5);
        check(dB(rms(v, 22050, 66150)) > -35, fmt("ADSR into VCF Q: the filter sings while the ADSR is up (%.1f dB)", dB(rms(v, 22050, 66150))));
    }

    // ---- the random patch generator: every kind, 30 patches each, all playable
    {
        const int iRandom = p.find("Random"), iKind = p.find("Random Kind"), iFc = p.find("Cutoff"), iSaw = p.find("VCO1 Saw");
        const char* kinds[] = {"Any", "Bass", "Lead", "Pad", "Duo", "FX"};
        int bad = 0, quiet = 0, clip = 0, same = 0, springs = 0, told = 0;
        double lo = 99, hi = -99;
        for (int k = 0; k < 6; ++k)
        {
            p.pick("Random Kind", k, 6);
            for (int n = 0; n < 30; ++n)
            {
                const float fc0 = p.get(iFc), saw0 = p.get(iSaw);
                automated.clear();
                p.set(iRandom, 1.0f);
                p.render({}, 0.01);
                if (p.get(iRandom) < 0.5f) springs++;
                if (std::find(automated.begin(), automated.end(), iFc) != automated.end()) told++;
                if (p.get(iFc) == fc0 && p.get(iSaw) == saw0) same++;
                p.e->dispatcher(p.e, effMainsChanged, 0, 0, nullptr, 0);
                p.e->dispatcher(p.e, effMainsChanged, 0, 1, nullptr, 0);
                const auto v = p.play({45, 52}, 1.6, 2.4);
                const double l = dB(loudness(v, rate));
                lo = std::fmin(lo, l);
                hi = std::fmax(hi, l);
                if (!finite(v)) bad++;
                if (l < -40) quiet++;
                if (peak(v) > 0.99) clip++;
            }
        }
        check(bad == 0 && quiet == 0 && clip == 0, fmt("RANDOM: 180 patches (30 of each kind) finite, sounding, no clipping (%.1f .. %.1f dB)", lo, hi) +
              (quiet ? " - " + std::to_string(quiet) + " silent" : "") + (clip ? " - " + std::to_string(clip) + " clipped" : ""));
        check(same == 0, "RANDOM: every press changes the patch (" + std::to_string(same) + " unchanged)");
        check(springs == 180 && told == 180, "RANDOM: the button springs back and the host is told the new values (" + std::to_string(springs) + ", " + std::to_string(told) + ")");
        check(p.disp(iKind) == std::string(kinds[5]), "RANDOM KIND stays where it is: " + p.disp(iKind));
        p.program(p.prog("INIT"));
        check(p.disp(iKind) == std::string(kinds[5]), "a program change leaves RANDOM KIND alone");
    }

    // ---- the switches over a knob's turn, programs, what the host is told
    {
        const int iKbd = p.find("Kbd Control");
        p.set(iKbd, 0.40f);
        check(std::fabs(p.get(iKbd) - 0.5f) < 1e-4f, fmt("a switch: 0.40 of the turn is OFF (%.3f)", p.get(iKbd)));
        p.set(iKbd, 0.70f);
        check(std::fabs(p.get(iKbd) - 1.0f) < 1e-4f && p.disp(iKbd) == "Poly", "and 0.70 POLY: " + p.disp(iKbd));
        automated.clear();
        const int acid = p.prog("ACID FELIS");
        p.program(acid);
        p.render({}, 0.02);
        const int iQ = p.find("Resonance");
        check(std::fabs(p.get(iQ) - 0.78f) < 1e-3f, fmt("a program sets its values (Q %.2f)", p.get(iQ)));
        check(std::find(automated.begin(), automated.end(), iQ) != automated.end(), "... and tells the host");
        check(p.programNow() == acid && p.disp(iProgram) == "ACID FELIS", "the program is " + p.disp(iProgram));
        // a project's state: a change, saved, a program's echo after it is loaded is not applied
        p.set(iQ, 0.33f);
        void* data = nullptr;
        const VstIntPtr size = p.e->dispatcher(p.e, effGetChunk, 0, 0, &data, 0);
        std::vector<char> saved((char*)data, (char*)data + size);
        Plug q;
        q.e->dispatcher(q.e, effSetChunk, 0, (VstIntPtr)saved.size(), saved.data(), 0);
        q.program(acid);
        check(std::fabs(q.get(iQ) - 0.33f) < 1e-3f, fmt("a project keeps its own values over the program's echo (Q %.2f)", q.get(iQ)));
        q.program(0);
        check(q.programNow() == 0 && std::fabs(q.get(iQ) - 0.35f) < 1e-3f, "then a program change loads");
        check(displayUpdates == 0, "never a display update");
    }

    // ---- 48 kHz, the cost
    {
        Plug h(48000);
        h.program(h.prog("INIT"));
        h.set("Cutoff", 1.0f);
        h.set("VCF Depth 2", 0.0f);
        h.set("VCF Kbd", 0.0f);
        h.set("Sustain", 1.0f);
        auto v = h.play({57}, 1.0, 1.0);
        const double f = freq(v, 48000, 12000, 48000);
        check(near(f, 220, 8), fmt("48 kHz: A3 at %.2f Hz", f));
        double cost = 0;
        p.program(p.prog("CROSS MOD"));
        p.panic();
        p.play({45, 52}, 9.0, 10.0, &cost);
        check(cost < 1.0, fmt("10 s of sound (x86, -O2) in %.3f s", cost));
    }

    std::printf("%s\n", fails ? "SOME FAILED" : "ALL PASSED (0 failures)");
    return fails ? 1 : 0;
}
