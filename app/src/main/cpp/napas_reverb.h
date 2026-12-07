#pragma once
// v4.4: Reverb "Napas" untuk strip A mic.
//   - FDN (feedback delay network) 8 jalur: ringan di CPU HP, ekor halus.
//   - Ducking "bernapas": ekor menipis saat vokal bunyi, mekar lagi di jeda (gerak halus, tanpa
//     saklar mendadak).
//   - EQ 15 pita khusus jalur gema (wet): dipasang SESUDAH reverb, SEBELUM dijumlah ke vokal.
//     Suara asli (dry) tidak lewat sini sama sekali.
// Kelas ini hanya MENGHASILKAN gema (wet). Penjumlahan ke vokal dilakukan oleh StereoChain.
// Reverb Freeverb lama (Reverb di effects.h) tidak diubah dan tetap berdiri sendiri.

#include <algorithm>
#include <cmath>
#include <vector>

#include "effects.h"
#include "dsp_base.h"

// ---- FDN 8 jalur ----
class FdnReverb {
public:
    static constexpr int kN = 8;

    void init(float sampleRate) {
        sr = sampleRate;
        cap = 0;
        // Panjang jalur dasar (ms): tidak saling kelipatan supaya ekor tidak "berbunyi" satu nada.
        static const float baseMs[kN] = {23.3f, 29.7f, 34.1f, 38.9f, 44.3f, 50.9f, 57.7f, 65.3f};
        for (int i = 0; i < kN; ++i) {
            baseLen[i] = baseMs[i] * 0.001f * sr;
            // ukuran paling besar = skala 2,0; semua jalur memakai kapasitas yang sama (satu indeks tulis)
            cap = std::max(cap, static_cast<size_t>(baseLen[i] * 2.0f + 64.f));
            lenCur[i] = baseLen[i];
            lenTgt[i] = baseLen[i];
            lp[i] = 0.f;
            gCur[i] = gTgt[i] = 0.5f;
            phase[i] = 0.137f * static_cast<float>(i);
            phaseInc[i] = (0.17f + 0.037f * static_cast<float>(i)) / sr;  // 0,17 .. 0,43 Hz
        }
        for (int i = 0; i < kN; ++i) buf[i].assign(cap, 0.f);
        w = 0;
        pre.assign(static_cast<size_t>(sr * 0.21f) + 4, 0.f);
        preW = 0;
        preCur = preTgt = 0.f;
        modDepth = 0.00018f * sr;
        lenSlew = 1.f - std::exp(-1.f / (0.10f * sr));
        gSlew = 1.f - std::exp(-1.f / (0.02f * sr));
        setParams(50.f, 15.f, 50.f);
    }

    void reset() {
        for (int i = 0; i < kN; ++i) {
            std::fill(buf[i].begin(), buf[i].end(), 0.f);
            lp[i] = 0.f;
        }
        std::fill(pre.begin(), pre.end(), 0.f);
        w = 0;
        preW = 0;
    }

    // sizePct 0..100 (ukuran ruang + lama ekor), preMs 0..200, dampPct 0..100 (peredam treble).
    void setParams(float sizePct, float preMs, float dampPct) {
        const float size = std::min(std::max(sizePct, 0.f), 100.f) * 0.01f;
        const float damp = std::min(std::max(dampPct, 0.f), 100.f) * 0.01f;
        const float scale = 0.5f * std::pow(4.f, size);          // 0,5 .. 2,0
        const float rt60 = 0.3f * std::pow(14.f, size);           // 0,3 s .. 4,2 s
        for (int i = 0; i < kN; ++i) {
            lenTgt[i] = baseLen[i] * scale;
            gTgt[i] = std::pow(10.f, -3.f * lenTgt[i] / (sr * rt60));
        }
        // peredam: penapis lolos-bawah satu kutub di tiap jalur umpan balik; 18 kHz .. 1 kHz.
        const float fc = 18000.f * std::pow(1000.f / 18000.f, damp);
        dampA = std::exp(-6.2831853f * std::min(fc, sr * 0.45f) / sr);
        const float maxPre = static_cast<float>(pre.size() - 3);
        preTgt = std::min(std::max(preMs * 0.001f * sr, 0.f), maxPre);
    }

    // Satu sampel: masukan mono -> gema stereo (belum diberi level / ducking).
    void process(float x, float& oL, float& oR) {
        // pre-delay (pecahan, geser halus)
        preCur += (preTgt - preCur) * lenSlew;
        pre[preW] = x;
        float rp = static_cast<float>(preW) - preCur;
        if (rp < 0.f) rp += static_cast<float>(pre.size());
        size_t i0 = static_cast<size_t>(rp);
        const float fr = rp - static_cast<float>(i0);
        if (i0 >= pre.size()) i0 -= pre.size();
        size_t i1 = i0 + 1;
        if (i1 >= pre.size()) i1 = 0;
        const float xd = pre[i0] + (pre[i1] - pre[i0]) * fr;
        if (++preW >= pre.size()) preW = 0;

        float z[kN];
        float tapL = 0.f, tapR = 0.f;
        for (int i = 0; i < kN; ++i) {
            lenCur[i] += (lenTgt[i] - lenCur[i]) * lenSlew;
            gCur[i] += (gTgt[i] - gCur[i]) * gSlew;
            // modulasi lambat: parabola ~ sinus, cukup untuk melepas "logam" ekor
            phase[i] += phaseInc[i];
            if (phase[i] >= 1.f) phase[i] -= 1.f;
            const float p = phase[i] * 2.f - 1.f;  // -1..1
            const float lfo = 4.f * p * (1.f - std::fabs(p));
            float d = lenCur[i] + lfo * modDepth;
            const float capF = static_cast<float>(cap - 2);
            if (d > capF) d = capF;
            if (d < 2.f) d = 2.f;
            float rpos = static_cast<float>(w) - d;
            const size_t n = cap;
            if (rpos < 0.f) rpos += static_cast<float>(n);
            size_t a = static_cast<size_t>(rpos);
            const float f = rpos - static_cast<float>(a);
            if (a >= n) a -= n;
            size_t b = a + 1;
            if (b >= n) b = 0;
            const float y = buf[i][a] + (buf[i][b] - buf[i][a]) * f;
            lp[i] = flushDenormal(y + (lp[i] - y) * dampA);  // lolos-bawah
            const float t = lp[i];
            z[i] = t * gCur[i];
            // keluaran: dua baris Hadamard berbeda untuk kiri dan kanan (tak berkorelasi)
            tapL += (i & 1 ? -t : t);
            tapR += ((i >> 1) & 1 ? -t : t);
        }
        // matriks Hadamard 8x8 (ortogonal, tanpa kehilangan tenaga) = pencampur umpan balik
        for (int len = 1; len < kN; len <<= 1) {
            for (int i = 0; i < kN; i += len << 1) {
                for (int j = i; j < i + len; ++j) {
                    const float a = z[j], b = z[j + len];
                    z[j] = a + b;
                    z[j + len] = a - b;
                }
            }
        }
        static const float kIn[kN] = {1.f, -1.f, 1.f, 1.f, -1.f, 1.f, -1.f, -1.f};
        const float inG = 0.5f * xd;
        for (int i = 0; i < kN; ++i) {
            buf[i][w] = flushDenormal(z[i] * 0.35355339f + inG * kIn[i]);
        }
        if (++w >= cap) w = 0;
        oL = tapL * kOutScale;
        oR = tapR * kOutScale;
    }

private:
    static constexpr float kOutScale = 0.35355339f;
    float sr = 48000.f;
    float baseLen[kN] = {};
    float lenCur[kN] = {}, lenTgt[kN] = {};
    float gCur[kN] = {}, gTgt[kN] = {};
    float lp[kN] = {};
    float phase[kN] = {}, phaseInc[kN] = {};
    std::vector<float> buf[kN];
    size_t cap = 0;
    size_t w = 0;
    std::vector<float> pre;
    size_t preW = 0;
    float preCur = 0.f, preTgt = 0.f;
    float dampA = 0.5f, modDepth = 8.f, lenSlew = 0.0002f, gSlew = 0.001f;
};

// ---- Reverb Napas lengkap: FDN + level + ducking + EQ khusus gema ----
class NapasReverb {
public:
    static constexpr int kEqBands = VocalEq::kBands;  // 15, titik tengah 1 kHz

    struct Params {
        bool on = false;
        float sizePct = 50.f;
        float preMs = 15.f;
        float wetDb = -12.f;       // <= -89 = senyap
        float dampPct = 50.f;
        float duckDepthPct = 60.f; // seberapa menipis saat vokal bunyi
        float duckRecoverMs = 800.f; // lama sampai ekor mekar penuh lagi setelah vokal berhenti
        bool eqOn = false;
        float eqDb[kEqBands] = {};
    };

    void init(float sampleRate) {
        sr = sampleRate;
        fdn.init(sr);
        eq.reset();
        envAtk = 1.f - std::exp(-1.f / (0.003f * sr));
        envRel = 1.f - std::exp(-1.f / (0.060f * sr));
        duckDown = 1.f - std::exp(-1.f / (0.050f * sr));
        onSlew = 1.f - std::exp(-1.f / (0.010f * sr));
        wetSlew = 1.f - std::exp(-1.f / (0.010f * sr));
        env = 0.f;
        duckG = 1.f;
        onG = 0.f;
        wetG = 0.f;
        tail = false;
        setParams(Params());
    }

    void reset() {
        fdn.reset();
        eq.reset();
        env = 0.f;
        duckG = 1.f;
        onG = 0.f;
        tail = false;
    }

    // Dipanggil sekali per blok (dari thread audio).
    void setParams(const Params& p) {
        wantOn = p.on;
        fdn.setParams(p.sizePct, p.preMs, p.dampPct);
        wetT = dbToLinSilent(p.wetDb) * kWetCal;
        duckDepth = std::min(std::max(p.duckDepthPct, 0.f), 100.f) * 0.01f;
        const float rec = std::max(p.duckRecoverMs, 20.f);
        duckUp = 1.f - std::exp(-1.f / (rec * 0.001f / 3.f * sr));  // 95% pulih dalam [rec] ms
        eqOn = p.eqOn;
        if (eqOn) eq.setup(sr, p.eqDb);
        if (p.on) tail = true;
    }

    // Masih ada gema yang berjalan (jalur harus tetap stereo supaya ekornya selesai).
    bool active() const { return wantOn || tail; }
    float duckGainNow() const { return duckG; }  // untuk uji dan tampilan

    // Masukan = sinyal vokal pada titik reverb. Keluaran = gema saja (wet), sudah diberi level,
    // ducking, dan EQ gema. stereo=false: hanya l yang dipakai.
    void process(float l, float r, bool stereo, float& wl, float& wr) {
        if (!wantOn && !tail) {
            wl = wr = 0.f;
            return;
        }
        const float x = stereo ? 0.5f * (l + r) : l;
        const float key = stereo ? std::max(std::fabs(l), std::fabs(r)) : std::fabs(l);

        float oL, oR;
        fdn.process(x, oL, oR);

        // ---- ducking: pembaca level -> "ada vokal" 0..1 -> gain gema bergerak halus ----
        env += (key - env) * (key > env ? envAtk : envRel);
        float p = (env - kDuckLo) * (1.f / (kDuckHi - kDuckLo));
        p = std::min(std::max(p, 0.f), 1.f);
        p = p * p * (3.f - 2.f * p);  // smoothstep: tanpa tikungan tajam
        const float target = 1.f - duckDepth * p;
        duckG += (target - duckG) * (target < duckG ? duckDown : duckUp);

        // ---- on/off dan level, semuanya digeser halus ----
        onG += ((wantOn ? 1.f : 0.f) - onG) * onSlew;
        wetG += (wetT - wetG) * wetSlew;
        const float g = onG * wetG * duckG;
        wl = oL * g;
        wr = oR * g;
        if (eqOn) eq.process(wl, wr);

        if (!wantOn && onG < 1e-4f) {  // sudah senyap: bersihkan supaya tidak ada sisa ekor lama
            fdn.reset();
            eq.reset();
            onG = 0.f;
            env = 0.f;
            duckG = 1.f;
            tail = false;
            wl = wr = 0.f;
        }
    }

private:
    // Kalibrasi: pada Jumlah gema 0 dB, derau stereo dengan ekor ~1 detik kira-kira sama keras
    // dengan suara aslinya (angka diukur di tools/dsp_test/test_napas.cpp).
    static constexpr float kWetCal = 2.6f;
    static constexpr float kDuckLo = 0.0025f;  // ~ -52 dBFS: di bawah ini dianggap tidak ada vokal
    static constexpr float kDuckHi = 0.016f;   // ~ -36 dBFS: di atas ini vokal penuh

    float sr = 48000.f;
    FdnReverb fdn;
    VocalEq eq;
    bool wantOn = false, tail = false, eqOn = false;
    float envAtk = 0.f, envRel = 0.f, duckDown = 0.f, duckUp = 0.f, onSlew = 0.f, wetSlew = 0.f;
    float env = 0.f, duckG = 1.f, onG = 0.f, wetG = 0.f, wetT = 0.f, duckDepth = 0.f;
};
