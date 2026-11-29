// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Stephane Schmitz
//
// Felis's sound: a duophonic synthesizer laid out like the 1970s two-oscillator "cat" (the CAT SRM and its 2020
// reissue). Original code; the architecture follows the instrument's published front panel and manual.
//
//   KEYBOARD  the lowest key held plays VCO 2 (always); VCO 1 plays the lowest key too (MONO), the highest one
//             (POLY: two notes at once) or no key (OFF: VCO 1 stays at its COARSE frequency). GLIDE, PITCH BEND
//             (an octave each way), OCTAVE SHIFT (two octaves down, none, two up).
//   LFO       0.03 Hz to 30 Hz, a sine (faded in by LFO DELAY after the first key) and a square. Each LFO cycle
//             clocks the sample and hold (of the noise, or of VCO 1's mix) and the ADSR's repeat.
//   VCO 1     COARSE 0.2 Hz to 2 kHz (VCO 1 can be a modulator), FINE; sub octave, sawtooth, triangle and pulse
//             at once, each its own level; two modulations of its pitch (sine, square or S+H; ADSR, AR or VCO 2)
//             and the pulse width (from a square to a narrow pulse: by the knob alone, the sine or the ADSR).
//   VCO 2     FINE TUNE; sub octave, square and sawtooth; two modulations (sine, square or S+H; ADSR, AR or
//             VCO 1); SYNC: VCO 1 follows VCO 2 (MODE A: hard; MODE B: soft, only the second half of VCO 1's
//             cycle is cut).
//   VCF       a four-pole low-pass made like the SSM2040 of the CAT SRM: four transconductance stages, the
//             output fed back to the input (Q), no gain make-up (more Q thins the bass), saturation at the
//             input, self-oscillation at the top of Q. Keyboard tracking (OFF to an octave an octave), two
//             modulations (sine, square or S+H; ADSR, AR or VCO 1, at audio rate). VCO 1 AUDIO takes VCO 1 out
//             of the sound (it still modulates). White noise into the filter.
//   VCA       the ADSR, the AR or BYPASS (always open: a drone).
//   PATCH     the panel's input sockets, patched inside: each of VCO1 CV (both VCOs, as on the instrument),
//             VCO2 CV, VCF Fc, VCF Q, VCA CV and GATE takes one source (the keyboard's CV, the gate, ADSR, AR, the
//             LFO's sine, square or S+H, VCO 1, VCO 2, velocity, the mod wheel) through an attenuator (-100 to
//             +100 %). GATE: the source above a quarter opens the envelopes as a key does.
//
// Everything runs at twice the host's rate and is brought down by a half-band filter.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace felis {

constexpr float kPi = 3.14159265358979f;
constexpr int kOS = 2;

// the choices, numbered from the bottom position of each switch up (a Q-Link turned up moves the lever up)
enum KbdMode { KbdMono = 0, KbdOff = 1, KbdPoly = 2 };
enum LfoSrc { SrcSH = 0, SrcSquare = 1, SrcSine = 2 };           // the upper modulation switches
enum EnvSrc { SrcOsc = 0, SrcAR = 1, SrcADSR = 2 };              // the lower ones (VCO 2, VCO 1, VCO 1)
enum PwSrc { PwDC = 0, PwADSR = 1, PwSine = 2 };
enum SyncMode { SyncB = 0, SyncOff = 1, SyncA = 2 };
enum Repeat { RepAuto = 0, RepOff = 1, RepGated = 2 };
enum ShSrc { ShNoise = 0, ShVco1 = 1 };
enum VcaMode { VcaBypass = 0, VcaAR = 1, VcaADSR = 2 };
enum PatchIn { InVco1 = 0, InVco2, InFc, InQ, InVca, InGate, kPatchIns };
enum PatchSrc { PsOff = 0, PsKbd, PsGate, PsADSR, PsAR, PsSine, PsSquare, PsSH, PsVco1, PsVco2, PsVelocity, PsModWheel, kPatchSrcs };

// The panel's values, in their units (levels and depths 0..1).
struct Settings
{
    float bend = 0;          // semitones, -12..12
    int octave = 1;          // 0: -2 octaves, 1: none, 2: +2
    float glide = 0;
    float lfoHz = 5;
    float v1Fine = 0;        // cents, -100..100
    float v1Coarse = 261.63f;// Hz at middle C (the keyboard's C4) when VCO 1 follows the keyboard
    int kbd = KbdMono;
    int v1Mod1Src = SrcSine; float v1Mod1 = 0;
    int v1Mod2Src = SrcADSR; float v1Mod2 = 0;
    int pwSrc = PwDC; float pw = 0;
    float v1Sub = 0, v1Saw = 0.8f, v1Tri = 0, v1Pulse = 0;
    float v2Fine = 0;        // semitones, -7..7
    int sync = SyncOff;
    int v2Mod1Src = SrcSine; float v2Mod1 = 0;
    int v2Mod2Src = SrcADSR; float v2Mod2 = 0;
    float v2Sub = 0, v2Square = 0, v2Saw = 0;
    bool v1Audio = true;
    float vcfKbd = 0.5f;
    int f1Src = SrcSine; float f1 = 0;
    int f2Src = SrcADSR; float f2 = 0.4f;
    float fc = 0.55f, q = 0.2f;
    float att = 0.01f, dec = 0.3f, sus = 0.7f, rel = 0.3f;   // seconds; sustain 0..1
    float arAtt = 0.01f, arRel = 0.3f;
    int repeat = RepOff;
    int sh = ShNoise;
    float lfoDelay = 0;      // seconds
    int vca = VcaADSR;
    float volume = 0.7f;
    float noise = 0;
    int patchSrc[kPatchIns] = {};
    float patchAmt[kPatchIns] = {};   // -1..1
};

// fast 2^x (good to ~1e-4 relative over the audio range)
inline float exp2f_fast(float x)
{
    x = std::max(-60.0f, std::min(30.0f, x));
    const float fl = std::floor(x);
    const float f = x - fl;
    const float p = 1.0f + f * (0.6951786f + f * (0.2261586f + f * 0.0781080f));
    return std::ldexp(p, (int)fl);
}

inline float softClip(float x) { return x / std::sqrt(1.0f + x * x); }   // smooth, |y| < 1

// An oscillator whose output is one sample late, so a jump (a wrap, a pulse edge, a sync reset) is smoothed on
// both sides of where it happened: the two-sample polynomial band-limited step.
struct BlepOut
{
    float prev = 0, cur = 0;
    // a step of height h, which happened f samples before the current sample (0 <= f < 1)
    void step(float h, float f)
    {
        prev += 0.5f * h * f * f;
        cur += 0.5f * h * (2.0f * f - f * f - 1.0f);
    }
    // the next naive value: returns the (corrected) previous one
    float push(float naive)
    {
        const float out = prev;
        prev = cur;
        cur = naive;
        return out;
    }
    void reset() { prev = cur = 0; }
};

struct Vco
{
    double ph = 0;          // 0..1
    bool subHigh = true;    // the sub octave's flip-flop
    BlepOut saw, tri, pulse, square, sub;

    void reset()
    {
        ph = 0;
        subHigh = true;
        saw.reset(); tri.reset(); pulse.reset(); square.reset(); sub.reset();
    }
    static float triOf(double p) { return p < 0.5 ? (float)(4.0 * p - 1.0) : (float)(3.0 - 4.0 * p); }
};

// the half-band decimator: 2x to 1x
struct Decimator
{
    static constexpr int kTaps = 47;
    float h[kTaps] = {};
    float buf[2 * kTaps] = {};
    int pos = 0;
    void design()
    {
        const int M = kTaps - 1;
        double sum = 0;
        for (int i = 0; i < kTaps; ++i)
        {
            const double n = i - M / 2.0;
            const double sinc = n == 0 ? 0.5 : std::sin(kPi * 0.5 * n) / (kPi * n);
            const double w = 0.42 - 0.5 * std::cos(2 * kPi * i / M) + 0.08 * std::cos(4 * kPi * i / M);   // Blackman
            h[i] = (float)(sinc * w);
            sum += h[i];
        }
        for (float& x : h) x = (float)(x / sum);
    }
    void reset() { std::memset(buf, 0, sizeof buf); pos = 0; }
    void push(float x)
    {
        buf[pos] = buf[pos + kTaps] = x;
        pos = (pos + 1) % kTaps;
    }
    float out() const
    {
        const float* b = buf + pos;          // oldest first
        float s = 0;
        for (int i = 0; i < kTaps; ++i) s += h[i] * b[i];
        return s;
    }
};

// The four-pole OTA cascade with feedback (an SSM2040's structure), each stage a trapezoidal integrator; the
// feedback loop is solved without a delay, the input stage saturates.
struct Vcf
{
    float s[4] = {};
    void reset() { std::memset(s, 0, sizeof s); }
    float process(float x, float g, float k)
    {
        const float G = g / (1.0f + g);
        const float b = 1.0f - G;
        // y4 = G^4 u + sigma  (sigma from the states)
        const float sigma = G * G * G * b * s[0] + G * G * b * s[1] + G * b * s[2] + b * s[3];
        const float G4 = G * G * G * G;
        float u = (x - k * sigma) / (1.0f + k * G4);
        // the input OTA's limit (the 2040 overdrives softly; self-oscillation settles here)
        u = 1.6f * softClip(u * (1.0f / 1.6f));
        float in = u;
        for (int i = 0; i < 4; ++i)
        {
            const float v = (in - s[i]) * G;
            const float y = v + s[i];
            s[i] = y + v;
            in = y;
        }
        return in;
    }
};

// An analogue-style envelope: the attack runs at a target above the peak (an RC charging), decay and release fall
// exponentially. Times are to the peak and to about 1 % of the way.
struct Env
{
    enum Stage { Idle, Attack, Decay, Release };
    Stage stage = Idle;
    float v = 0;
    void reset() { stage = Idle; v = 0; }
    void trigger() { stage = Attack; }
    void release() { if (stage != Idle) stage = Release; }
    // ca, cd, cr: the per-sample coefficients; sus: the sustain (1 for the AR)
    float tick(float ca, float cd, float cr, float sus)
    {
        switch (stage)
        {
            case Attack:
                v += (1.3f - v) * ca;
                if (v >= 1.0f) { v = 1.0f; stage = Decay; }
                break;
            case Decay: v += (sus - v) * cd; break;
            case Release:
                v += (0.0f - v) * cr;
                if (v < 1e-5f) { v = 0; stage = Idle; }
                break;
            default: break;
        }
        return v;
    }
};

class Engine
{
public:
    void prepare(double hostRate)
    {
        fs_ = (float)(hostRate * kOS);
        dec_.design();
        reset();
    }

    void reset()
    {
        v1_.reset(); v2_.reset();
        vcf_.reset(); adsr_.reset(); ar_.reset(); dec_.reset();
        lfoPh_ = 0; shValue_ = 0; lfoDelayAmt_ = 0;
        held_ = 0; gate_ = false; adsrGate_ = false; extGate_ = false;
        v1mix_ = v2mix_ = 0;
        noise_ = 0x9E3779B9u;
        p1_ = p2_ = kbdCv_ = 60;
        tgt1_ = tgt2_ = 60;
        first_ = true;
    }

    void setWheel(float semitones) { wheel_ = semitones; }
    void setModWheel(float v) { modWheel_ = v; }

    void noteOn(int note, float velocity = 0.8f)
    {
        velocity_ = velocity;
        for (int i = 0; i < held_; ++i)
            if (keys_[i] == note) return;
        if (held_ < kMaxKeys) keys_[held_++] = (uint8_t)note;
        assign();
        if (!gate_ && !extGate_ && delayInc_ < 1.0f) lfoDelayAmt_ = 0;   // the LFO delay counts from the first key
        gate_ = true;
        adsr_.trigger();                       // every new key starts the envelopes again
        ar_.trigger();
    }

    void noteOff(int note)
    {
        int j = 0;
        for (int i = 0; i < held_; ++i)
            if (keys_[i] != note) keys_[j++] = keys_[i];
        held_ = j;
        if (held_ > 0) assign();
        else gate_ = false;                    // (the envelopes close in controlTick, unless GATE holds them)
    }

    void allOff()
    {
        held_ = 0;
        gate_ = false;
        adsr_.release();
        ar_.release();
    }

    bool silent() const { return adsr_.stage == Env::Idle && ar_.stage == Env::Idle && !gate_ && !extGate_; }

    // n samples at the host's rate into out (mono)
    void render(const Settings& st, float* out, int n)
    {
        setup(st);
        for (int i = 0; i < n; ++i)
        {
            controlTick(st);
            for (int o = 0; o < kOS; ++o)
                dec_.push(audioTick(st));
            out[i] = dec_.out();
        }
    }

    // what the tests look at
    float vco1Hz() const { return f1_; }
    float vco2Hz() const { return f2_; }
    float cutoffHz() const { return fcHz_; }
    float lfoSine() const { return std::sin(2 * kPi * (float)lfoPh_); }

private:
    static constexpr int kMaxKeys = 16;

    // which key each oscillator plays
    void assign()
    {
        int lo = keys_[0], hi = keys_[0];
        for (int i = 1; i < held_; ++i)
        {
            lo = std::min<int>(lo, keys_[i]);
            hi = std::max<int>(hi, keys_[i]);
        }
        tgt2_ = (float)lo;
        tgt1Poly_ = (float)hi;
        tgt1Mono_ = (float)lo;
        if (first_) { p1_ = p2_ = (float)lo; first_ = false; }
    }

    static float coefFor(float seconds, float fs) { return 1.0f - std::exp(-1.0f / std::max(1e-5f, seconds * fs)); }

    // per block: the coefficients
    void setup(const Settings& st)
    {
        const float hostFs = fs_ / kOS;
        ca_ = coefFor(st.att / 1.466f, hostFs);       // 0 to the peak, running at 1.3
        cd_ = coefFor(st.dec / 4.6f, hostFs);
        cr_ = coefFor(st.rel / 4.6f, hostFs);
        arA_ = coefFor(st.arAtt / 1.466f, hostFs);
        arR_ = coefFor(st.arRel / 4.6f, hostFs);
        const float tau = 0.0004f + 1.6f * st.glide * st.glide * st.glide;
        cg_ = st.glide <= 0.0f ? 1.0f : coefFor(tau, hostFs);
        lfoInc_ = st.lfoHz / hostFs;
        delayInc_ = st.lfoDelay <= 0.001f ? 1.0f : 1.0f / (st.lfoDelay * hostFs);
    }

    float white()
    {
        noise_ ^= noise_ << 13; noise_ ^= noise_ >> 17; noise_ ^= noise_ << 5;
        return (float)(int32_t)noise_ * (1.0f / 2147483648.0f);
    }

    // at the host's rate: keys, glide, LFO, sample and hold, envelopes
    void controlTick(const Settings& st)
    {
        tgt1_ = st.kbd == KbdPoly ? tgt1Poly_ : tgt1Mono_;
        p1_ += (tgt1_ - p1_) * cg_;
        p2_ += (tgt2_ - p2_) * cg_;
        kbdCv_ = p2_;

        lfoPh_ += lfoInc_;
        bool cycle = false;
        if (lfoPh_ >= 1.0) { lfoPh_ -= std::floor(lfoPh_); cycle = true; }
        const bool sqHigh = lfoPh_ < 0.5;
        if (cycle) shValue_ = st.sh == ShVco1 ? std::max(-1.0f, std::min(1.0f, v1mix_)) : white();
        if (delayInc_ >= 1.0f) lfoDelayAmt_ = 1.0f;            // no delay: the sine always runs
        else if (gate_ || extGate_) lfoDelayAmt_ = std::min(1.0f, lfoDelayAmt_ + delayInc_);
        sine_ = std::sin(2 * kPi * (float)lfoPh_) * lfoDelayAmt_;
        square_ = sqHigh ? 1.0f : -1.0f;

        // the GATE socket: a patched source opens the envelopes as a key does
        const bool ext = st.patchSrc[InGate] != PsOff && st.patchAmt[InGate] * source(st.patchSrc[InGate], st) > 0.25f;
        if (ext && !extGate_)
        {
            if (!gate_ && delayInc_ < 1.0f) lfoDelayAmt_ = 0;
            adsr_.trigger();
            ar_.trigger();
        }
        extGate_ = ext;
        const bool open = gate_ || extGate_;

        // the ADSR's gate: the keys; repeated at the LFO's rate while a key is held (GATED) or always (AUTO)
        const bool g = st.repeat == RepOff ? open : (st.repeat == RepGated ? (open && sqHigh) : sqHigh);
        if (g && !adsrGate_ && st.repeat != RepOff) adsr_.trigger();
        if (!g && adsrGate_) adsr_.release();
        if (st.repeat == RepOff && !open) adsr_.release();
        adsrGate_ = g;
        if (!open) ar_.release();
        adsrV_ = adsr_.tick(ca_, cd_, cr_, st.sus);
        arV_ = ar_.tick(arA_, 1.0f, arR_, 1.0f);
    }

    // a patch source's value: the keyboard's CV in octaves from middle C, the others -1..1 or 0..1
    float source(int s, const Settings& st) const
    {
        switch (s)
        {
            case PsKbd: return (kbdCv_ + (float)(st.octave - 1) * 24.0f - 60.0f) / 12.0f;
            case PsGate: return gate_ ? 1.0f : 0.0f;
            case PsADSR: return adsrV_;
            case PsAR: return arV_;
            case PsSine: return sine_;
            case PsSquare: return square_;
            case PsSH: return shValue_;
            case PsVco1: return oscOf(v1mix_, sawN_);
            case PsVco2: return oscOf(v2mix_, saw2N_);
            case PsVelocity: return velocity_;
            case PsModWheel: return modWheel_;
            default: return 0.0f;
        }
    }
    // what socket i gets: its source through its attenuator, times the socket's range (the keyboard's CV at 100 %
    // is an octave an octave on the pitch and the cutoff)
    float patched(int i, const Settings& st, float range, float kbdRange) const
    {
        const int s = st.patchSrc[i];
        if (s == PsOff || st.patchAmt[i] == 0.0f) return 0.0f;
        return st.patchAmt[i] * source(s, st) * (s == PsKbd ? kbdRange : range);
    }

    float lfoMod(int src) const { return src == SrcSine ? sine_ : (src == SrcSquare ? square_ : shValue_); }
    float envMod(int src, float osc) const { return src == SrcADSR ? adsrV_ : (src == SrcAR ? arV_ : osc); }

    // one oscillator sample: advance, the naive waves, the band-limited steps (sync: a reset at frac f back)
    void runVco1(float dt, float width, bool reset, float fr)
    {
        Vco& o = v1_;
        const double old = o.ph;
        double p = old + dt;
        auto wrapEvents = [&](double atPhase, float f) {
            (void)atPhase;
            o.saw.step(-2.0f, f);
            o.sub.step(o.subHigh ? -2.0f : 2.0f, f);
            o.subHigh = !o.subHigh;
        };
        bool wrapped = false;
        if (p >= 1.0)
        {
            p -= 1.0;
            const float f = std::min(0.999f, (float)(p / dt));
            wrapEvents(1.0, f);
            if (width < 1.0f) o.pulse.step(2.0f, f);           // low to high at the cycle's start
            wrapped = true;
        }
        // the pulse's falling edge
        if (!wrapped ? (old < width && p >= width) : (p >= width))
            o.pulse.step(-2.0f, std::min(0.999f, (float)((p - width) / dt)));
        double at = p - fr * dt;                               // where VCO 1 was when VCO 2 restarted
        if (at < 0) at += 1.0;
        if (reset && (syncHard_ || at >= 0.5))
        {
            // the jumps to phase 0
            const float sawA = (float)(2.0 * at - 1.0);
            o.saw.step(-1.0f - sawA, fr);
            o.tri.step(-1.0f - Vco::triOf(at), fr);
            if (at >= width) o.pulse.step(2.0f, fr);
            o.sub.step(o.subHigh ? -2.0f : 2.0f, fr);
            o.subHigh = !o.subHigh;
            p = fr * dt;
        }
        o.ph = p;
        sawN_ = o.saw.push((float)(2.0 * p - 1.0));
        triN_ = o.tri.push(Vco::triOf(p));
        pulseN_ = o.pulse.push(p < width ? 1.0f : -1.0f);
        sub1N_ = o.sub.push(o.subHigh ? 1.0f : -1.0f);
    }

    // VCO 2: returns whether it restarted this sample (and where)
    bool runVco2(float dt, float& fr)
    {
        Vco& o = v2_;
        const double old = o.ph;
        double p = old + dt;
        bool wrapped = false;
        if (p >= 1.0)
        {
            p -= 1.0;
            fr = std::min(0.999f, (float)(p / dt));
            o.saw.step(-2.0f, fr);
            o.square.step(2.0f, fr);
            o.sub.step(o.subHigh ? -2.0f : 2.0f, fr);
            o.subHigh = !o.subHigh;
            wrapped = true;
        }
        if (!wrapped ? (old < 0.5 && p >= 0.5) : (p >= 0.5))
            o.square.step(-2.0f, std::min(0.999f, (float)((p - 0.5) / dt)));
        o.ph = p;
        saw2N_ = o.saw.push((float)(2.0 * p - 1.0));
        sq2N_ = o.square.push(p < 0.5 ? 1.0f : -1.0f);
        sub2N_ = o.sub.push(o.subHigh ? 1.0f : -1.0f);
        return wrapped;
    }

    static float level(float x) { return x * x; }          // an audio fader's taper

    // at twice the host's rate: the oscillators, the filter, the VCA
    float audioTick(const Settings& st)
    {
        const float octShift = (float)(st.octave - 1) * 24.0f;
        const float bend = st.bend + wheel_;
        // pitch modulations, in octaves (depth knobs are squared: fine at the bottom)
        const float m1 = sq(st.v1Mod1) * 1.0f * lfoMod(st.v1Mod1Src)
                       + sq(st.v1Mod2) * (st.v1Mod2Src == SrcOsc ? 3.0f : 4.0f) * envMod(st.v1Mod2Src, oscOf(v2mix_, saw2N_));
        const float m2 = sq(st.v2Mod1) * 1.0f * lfoMod(st.v2Mod1Src)
                       + sq(st.v2Mod2) * (st.v2Mod2Src == SrcOsc ? 3.0f : 4.0f) * envMod(st.v2Mod2Src, oscOf(v1mix_, sawN_));
        // the sockets: VCO1 CV moves both oscillators, VCO2 CV the second one (2 octaves at 100 %)
        const float cv1 = patched(InVco1, st, 2.0f, 1.0f), cv2 = patched(InVco2, st, 2.0f, 1.0f);
        float semi1 = st.v1Fine * 0.01f;
        if (st.kbd != KbdOff) semi1 += p1_ + octShift + bend - 60.0f;
        f1_ = st.v1Coarse * exp2f_fast(semi1 / 12.0f + m1 + cv1);
        f2_ = 440.0f * exp2f_fast((p2_ + octShift + bend + st.v2Fine - 69.0f) / 12.0f + m2 + cv1 + cv2);
        const float nyq = 0.45f * fs_;
        const float dt1 = std::min(f1_, nyq) / fs_, dt2 = std::min(f2_, nyq) / fs_;

        float pwMod = st.pwSrc == PwDC ? 1.0f : (st.pwSrc == PwADSR ? adsrV_ : 0.5f + 0.5f * sine_);
        const float width = 0.5f - 0.46f * st.pw * pwMod;

        float fr = 0;
        const bool reset = runVco2(dt2, fr) && st.sync != SyncOff;
        syncHard_ = st.sync == SyncA;
        runVco1(dt1, width, reset, fr);

        v1mix_ = level(st.v1Sub) * sub1N_ + level(st.v1Saw) * sawN_ + level(st.v1Tri) * triN_ + level(st.v1Pulse) * pulseN_;
        v2mix_ = level(st.v2Sub) * sub2N_ + level(st.v2Square) * sq2N_ + level(st.v2Saw) * saw2N_;
        // (and the circuit's own hiss, far down: a filter at the top of Q starts to sing from it)
        const float hiss = white();
        const float x = 0.5f * ((st.v1Audio ? v1mix_ : 0.0f) + v2mix_ + 2.5f * level(st.noise) * hiss) + 1e-5f * hiss;

        // the cutoff, in octaves above 20 Hz
        // (calibrated on two recordings of the instrument, 2026-11-29, a plucked riff and a pad: Fc's travel 100 Hz
        // .. 19.4 kHz; the keyboard's CV from the bottom C, as its 0..8 V KB CV; the lower depth knob an audio-taper
        // pot, travel^4.5 (four recordings: 6.5 octaves of ADSR at 78 %; at 60 % they disagree between 1.7 and 3, the
        // taper makes a reading's error large: 2.0), ADSR : AR : VCO 1 in the ratio of their swings, 8.8 V : 6.5 V :
        // 4 V; the upper one two octaves each way, linear)
        const float f2 = std::pow(st.f2, 4.5f);
        float oct = 2.3219f + st.fc * 7.6f
                  + st.vcfKbd * (kbdCv_ + octShift - 24.0f) / 12.0f
                  + st.f1 * 2.0f * lfoMod(st.f1Src)
                  + f2 * (st.f2Src == SrcOsc ? 9.0f : (st.f2Src == SrcAR ? 14.7f : 19.9f)) * envMod(st.f2Src, oscOf(v1mix_, sawN_))
                  + patched(InFc, st, 5.0f, 1.0f);
        fcHz_ = std::min(20.0f * exp2f_fast(oct), 0.42f * fs_);
        const float g = std::tan(kPi * std::max(5.0f, fcHz_) / fs_);
        const float k = 4.4f * std::max(0.0f, std::min(1.0f, st.q + patched(InQ, st, 1.0f, 0.5f)));
        const float y = vcf_.process(x, g, k);

        float amp = st.vca == VcaBypass ? 1.0f : (st.vca == VcaAR ? arV_ : adsrV_);
        if (st.patchSrc[InVca] != PsOff) amp = std::max(0.0f, std::min(2.0f, amp + patched(InVca, st, 1.0f, 0.5f)));
        return softClip(2.6f * y * amp * level(st.volume)) * 0.9f;
    }

    static float sq(float x) { return x * x; }
    // a VCO as a modulation source: its mix, or its sawtooth when all its levels are down
    static float oscOf(float mix, float saw) { return std::fabs(mix) > 1e-6f ? std::max(-1.0f, std::min(1.0f, mix)) : saw; }

    float fs_ = 88200;
    Vco v1_, v2_;
    Vcf vcf_;
    Env adsr_, ar_;
    Decimator dec_;
    uint8_t keys_[kMaxKeys] = {};
    int held_ = 0;
    bool gate_ = false, adsrGate_ = false, first_ = true, syncHard_ = true;
    float tgt1_ = 60, tgt2_ = 60, tgt1Poly_ = 60, tgt1Mono_ = 60, p1_ = 60, p2_ = 60, kbdCv_ = 60;
    float wheel_ = 0, modWheel_ = 0, velocity_ = 0.8f;
    bool extGate_ = false;
    double lfoPh_ = 0;
    float lfoInc_ = 0, delayInc_ = 1, lfoDelayAmt_ = 0;
    float sine_ = 0, square_ = 0, shValue_ = 0;
    float adsrV_ = 0, arV_ = 0;
    float ca_ = 0, cd_ = 0, cr_ = 0, arA_ = 0, arR_ = 0, cg_ = 1;
    float v1mix_ = 0, v2mix_ = 0;
    float sawN_ = 0, triN_ = 0, pulseN_ = 0, sub1N_ = 0, saw2N_ = 0, sq2N_ = 0, sub2N_ = 0;
    float f1_ = 0, f2_ = 0, fcHz_ = 0;
    uint32_t noise_ = 0x9E3779B9u;
};

}  // namespace felis
