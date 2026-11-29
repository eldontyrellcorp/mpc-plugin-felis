// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Stephane Schmitz
//
// render: plays Felis with panel positions and notes into a WAV, to compare with a recording of the instrument.
//   render build/native/felis.so out.wav SECONDS [Name=position ...] [note:start:length ...]
// A position is the control's travel 0..1 (a switch: its choice's number, as "Kbd Control=#2"); a note is a MIDI
// note, its start and its length in seconds. The sample rate is 48 kHz.
#include "mpc_vst2_abi.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>

typedef AEffect* (*Entry)(audioMasterCallback);
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    static VstTimeInfo ti;
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterGetTime) { std::memset(&ti, 0, sizeof ti); ti.sampleRate = 48000; ti.tempo = 120; return (VstIntPtr)&ti; }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc < 4) { std::fprintf(stderr, "render plugin.so out.wav seconds [Name=pos] [note:start:len]\n"); return 2; }
    void* lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
    AEffect* e = ((Entry)dlsym(lib, "VSTPluginMain"))(host);
    const double sr = 48000;
    e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
    e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, (float)sr);
    e->dispatcher(e, effSetBlockSize, 0, 64, nullptr, 0);
    e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
    auto find = [&](const std::string& n) {
        for (int i = 0; i < e->numParams; ++i) { char b[64] = {0}; e->dispatcher(e, effGetParamName, i, 0, b, 0); if (n == b) return i; }
        std::fprintf(stderr, "no parameter %s\n", n.c_str());
        std::exit(1);
    };
    struct N { int note; double on, off; };
    std::vector<N> notes;
    for (int a = 4; a < argc; ++a)
    {
        std::string s = argv[a];
        const size_t eq = s.find('=');
        if (eq != std::string::npos)
        {
            const int i = find(s.substr(0, eq));
            std::string v = s.substr(eq + 1);
            if (v[0] == '#')
            {
                // a choice: k of n, the middle of its zone (n from the display changing)
                std::vector<std::string> seen;
                for (int k = 0; k <= 200; ++k)
                {
                    e->setParameter(e, i, (float)k / 200.0f);
                    char b[64] = {0};
                    e->dispatcher(e, effGetParamDisplay, i, 0, b, 0);
                    if (seen.empty() || seen.back() != b) seen.push_back(b);
                }
                const int count = (int)seen.size(), k = std::atoi(v.c_str() + 1);
                e->setParameter(e, i, ((float)k + 0.5f) / (float)count);
            }
            else e->setParameter(e, i, (float)std::atof(v.c_str()));
            continue;
        }
        int nt; double st, ln;
        if (std::sscanf(s.c_str(), "%d:%lf:%lf", &nt, &st, &ln) == 3) notes.push_back({nt, st, st + ln});
    }
    const size_t total = (size_t)(std::atof(argv[3]) * sr);
    std::vector<float> out(total);
    float L[64], R[64];
    float* io[2] = {L, R};
    for (size_t pos = 0; pos < total; pos += 64)
    {
        std::vector<VstMidiEvent> ev;
        for (const N& n : notes)
            for (int on = 0; on < 2; ++on)
            {
                const double t = on ? n.on : n.off;
                const long at = (long)(t * sr);
                if (at >= (long)pos && at < (long)pos + 64)
                {
                    VstMidiEvent m;
                    std::memset(&m, 0, sizeof m);
                    m.type = kVstMidiType; m.byteSize = sizeof m; m.deltaFrames = (VstInt32)(at - (long)pos);
                    m.midiData[0] = (char)(on ? 0x90 : 0x80); m.midiData[1] = (char)n.note; m.midiData[2] = (char)(on ? 100 : 0);
                    ev.push_back(m);
                }
            }
        if (!ev.empty())
        {
            std::vector<char> store(sizeof(VstEvents) + sizeof(VstEvent*) * ev.size());
            VstEvents* evs = reinterpret_cast<VstEvents*>(store.data());
            evs->numEvents = (VstInt32)ev.size();
            for (size_t i = 0; i < ev.size(); ++i) evs->events[i] = reinterpret_cast<VstEvent*>(&ev[i]);
            e->dispatcher(e, effProcessEvents, 0, 0, evs, 0);
        }
        std::memset(L, 0, sizeof L);
        std::memset(R, 0, sizeof R);
        e->processReplacing(e, io, io, 64);
        for (size_t i = 0; i < 64 && pos + i < total; ++i) out[pos + i] = L[i];
    }
    FILE* f = std::fopen(argv[2], "wb");
    const uint32_t n = (uint32_t)total, bytes = n * 2;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(1); u32(48000); u32(96000); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (float x : out) { int16_t s = (int16_t)std::lround(std::fmax(-1.0, std::fmin(1.0, (double)x)) * 32767); std::fwrite(&s, 2, 1, f); }
    std::fclose(f);
    return 0;
}
