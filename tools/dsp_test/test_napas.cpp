// v4.4: uji Reverb Napas (FDN + ducking + EQ gema) di host.
//   g++ -O2 -std=c++17 -o test_napas test_napas.cpp && ./test_napas
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include "../../app/src/main/cpp/napas_reverb.h"

static const float SR = 48000.f;

static float rms(const std::vector<float>& v, size_t a, size_t b) {
    double s = 0;
    for (size_t i = a; i < b; ++i) s += (double)v[i] * v[i];
    return (float)std::sqrt(s / std::max<size_t>(1, b - a));
}

int main() {
    int bad = 0;
    // 1) Lama ekor (RT60) dari respons impuls
    printf("1) lama ekor dari impuls (target 0,3 / 1,1 / 4,2 detik):\n");
    for (float size : {0.f, 50.f, 100.f}) {
        NapasReverb r; r.init(SR);
        NapasReverb::Params p; p.on = true; p.sizePct = size; p.wetDb = 0; p.dampPct = 0; p.preMs = 0;
        p.duckDepthPct = 0;
        for (int i = 0; i < 2000; ++i) { if (i % 64 == 0) r.setParams(p); float a, b; r.process(0, 0, true, a, b); }
        const int N = (int)(SR * 8);
        std::vector<float> h(N);
        for (int i = 0; i < N; ++i) {
            if (i % 64 == 0) r.setParams(p);
            float a, b; r.process(i == 0 ? 1.f : 0.f, i == 0 ? 1.f : 0.f, true, a, b);
            h[i] = 0.5f * (a + b);
        }
        // integrasi Schroeder terbalik
        std::vector<double> e(N);
        double acc = 0;
        for (int i = N - 1; i >= 0; --i) { acc += (double)h[i] * h[i]; e[i] = acc; }
        int t60 = -1;
        for (int i = 0; i < N; ++i) if (10 * std::log10(e[i] / e[0] + 1e-30) < -60) { t60 = i; break; }
        // ekstrapolasi dari -5..-35 dB
        int t5 = -1, t35 = -1;
        for (int i = 0; i < N; ++i) {
            const double d = 10 * std::log10(e[i] / e[0] + 1e-30);
            if (t5 < 0 && d < -5) t5 = i;
            if (t35 < 0 && d < -35) { t35 = i; break; }
        }
        const float rt = t35 > 0 ? 2.f * (t35 - t5) / SR : -1.f;
        printf("   ukuran %3.0f%% -> RT60 ~ %.2f s (T60 langsung: %.2f s)\n", size, rt, t60 > 0 ? t60 / SR : -1.f);
    }

    // 2) Kalibrasi level: derau 1 detik lalu hening; bandingkan RMS wet vs dry
    printf("2) level gema vs suara asli (derau stereo, Jumlah gema 0 dB):\n");
    for (float size : {20.f, 50.f, 80.f}) {
        NapasReverb r; r.init(SR);
        NapasReverb::Params p; p.on = true; p.sizePct = size; p.wetDb = 0; p.dampPct = 50; p.preMs = 0;
        p.duckDepthPct = 0;
        std::mt19937 g(1); std::normal_distribution<float> nd(0.f, 0.1f);
        std::vector<float> wet, dry;
        float lpState = 0;
        for (int i = 0; i < (int)(SR * 6); ++i) {
            if (i % 64 == 0) r.setParams(p);
            float x = nd(g);
            lpState += 0.3f * (x - lpState);  // sedikit digelapkan seperti suara
            const float in = i < SR * 3 ? lpState : 0.f;
            float a, b; r.process(in, in, true, a, b);
            if (i > SR * 1 && i < SR * 3) { wet.push_back(0.5f * (a + b)); dry.push_back(in); }
        }
        printf("   ukuran %3.0f%% -> wet/dry = %+.1f dB\n", size, 20 * std::log10(rms(wet, 0, wet.size()) / rms(dry, 0, dry.size())));
    }

    // 3) Ducking: salvo "vokal" (0,6 s bunyi, 0,9 s jeda) -> kurva gain ducking harus halus
    printf("3) ducking bernapas (kedalaman 80%%, pulih 800 ms):\n");
    {
        NapasReverb r; r.init(SR);
        NapasReverb::Params p; p.on = true; p.sizePct = 60; p.wetDb = 0; p.duckDepthPct = 80; p.duckRecoverMs = 800;
        std::mt19937 g(2); std::normal_distribution<float> nd(0.f, 0.12f);
        std::vector<float> wet;
        float prevMag = 0, maxStep = 0;
        const int total = (int)(SR * 4.5);
        for (int i = 0; i < total; ++i) {
            if (i % 64 == 0) r.setParams(p);
            const float t = i / SR;
            const float phase = std::fmod(t, 1.5f);
            const float in = phase < 0.6f ? nd(g) : 0.f;
            float a, b; r.process(in, in, true, a, b);
            wet.push_back(0.5f * (a + b));
        }
        // kurva gain ducking (diambil ulang dengan jalan yang sama)
        {
            NapasReverb r2; r2.init(SR);
            std::mt19937 g2(2); std::normal_distribution<float> nd2(0.f, 0.12f);
            float prevG = 1.f, maxStepG = 0;
            printf("   gain ducking tiap 100 ms (1.00 = penuh):\n   ");
            for (int i = 0; i < total; ++i) {
                if (i % 64 == 0) r2.setParams(p);
                const float in = std::fmod(i / SR, 1.5f) < 0.6f ? nd2(g2) : 0.f;
                float a, b; r2.process(in, in, true, a, b);
                const float dg = r2.duckGainNow();
                maxStepG = std::max(maxStepG, std::fabs(dg - prevG)); prevG = dg;
                if (i % 4800 == 4799) { printf("%5.2f", dg); if ((i / 4800) % 15 == 14) printf("\n   "); }
            }
            printf("\n   langkah gain terbesar antar-sampel: %.5f (halus bila < 0,001)\n", maxStepG);
            if (maxStepG > 0.001f) ++bad;
        }
        // RMS wet per 100 ms
        printf("   RMS gema tiap 100 ms (dB):\n   ");
        for (int k = 0; k < 45; ++k) {
            printf("%5.0f", 20 * std::log10(rms(wet, k * 4800, (k + 1) * 4800) + 1e-9f));
            if (k % 15 == 14) printf("\n   ");
        }
        printf("\n");
        (void)prevMag; (void)maxStep;
    }

    // 4) kelancaran gain ducking: ukur langkah terbesar antar-sampel pada gain, dengan sinyal 1.0 konstan
    //    (lihat lewat gema DC: memakai pulsa vokal keras dan baca laju turun/naik tertinggi)
    printf("4) stabilitas: parameter diacak sambil jalan, cari NaN / Inf / lonjakan:\n");
    {
        NapasReverb r; r.init(SR);
        std::mt19937 g(7); std::uniform_real_distribution<float> u(0.f, 1.f); std::normal_distribution<float> nd(0.f, 0.2f);
        double mx = 0; long nan = 0;
        for (int i = 0; i < (int)(SR * 60); ++i) {
            if (i % 480 == 0) {
                NapasReverb::Params p;
                p.on = u(g) > 0.15f;
                p.sizePct = u(g) * 100; p.preMs = u(g) * 200; p.wetDb = u(g) > 0.1f ? -40 + u(g) * 46 : -90;
                p.dampPct = u(g) * 100; p.duckDepthPct = u(g) * 100; p.duckRecoverMs = 50 + u(g) * 3950;
                p.eqOn = u(g) > 0.3f;
                for (int b = 0; b < 15; ++b) p.eqDb[b] = (u(g) - 0.5f) * 24.f;
                r.setParams(p);
            }
            const float in = ((i / 24000) % 3 == 0) ? nd(g) : 0.f;
            float a, b; r.process(in, in * 0.9f, true, a, b);
            if (!std::isfinite(a) || !std::isfinite(b)) ++nan;
            mx = std::max<double>(mx, std::max(std::fabs(a), std::fabs(b)));
        }
        printf("   NaN/Inf: %ld   puncak terbesar: %.2f\n", nan, mx);
        if (nan) ++bad;
    }

    // 5) OFF: ekor harus menghilang halus, lalu benar-benar senyap (dan jalur dilepas)
    printf("5) mematikan reverb saat ekor penuh:\n");
    {
        NapasReverb r; r.init(SR);
        NapasReverb::Params p; p.on = true; p.sizePct = 90; p.wetDb = 0; p.duckDepthPct = 0;
        std::mt19937 g(3); std::normal_distribution<float> nd(0.f, 0.2f);
        for (int i = 0; i < (int)(SR * 2); ++i) { if (i % 64 == 0) r.setParams(p); float a, b; float x = nd(g); r.process(x, x, true, a, b); }
        p.on = false;
        float maxStep = 0, prev = 0; bool wasActive = true; int silentAt = -1;
        for (int i = 0; i < (int)(SR * 1); ++i) {
            if (i % 64 == 0) r.setParams(p);
            float a, b; r.process(0, 0, true, a, b);
            maxStep = std::max(maxStep, std::fabs(a - prev)); prev = a;
            if (silentAt < 0 && !r.active()) silentAt = i;
        }
        printf("   selisih sampel terbesar saat mati: %.4f   aktif=%d (berhenti setelah %d ms)\n",
               maxStep, (int)r.active(), silentAt < 0 ? -1 : (int)(silentAt / SR * 1000));
        (void)wasActive;
        if (r.active()) ++bad;
        // hidupkan lagi: tidak boleh ada sisa ekor lama
        p.on = true;
        float peak = 0;
        for (int i = 0; i < 4800; ++i) { if (i % 64 == 0) r.setParams(p); float a, b; r.process(0, 0, true, a, b); peak = std::max(peak, std::fabs(a)); }
        printf("   hidup lagi tanpa masukan: puncak = %.6f (harus 0)\n", peak);
        if (peak > 1e-6f) ++bad;
    }

    // 6) beban CPU
    printf("6) beban CPU (ON, EQ ON, 48 kHz):\n");
    {
        NapasReverb r; r.init(SR);
        NapasReverb::Params p; p.on = true; p.eqOn = true; p.sizePct = 70;
        for (int b = 0; b < 15; ++b) p.eqDb[b] = (b % 3) - 1.f;
        r.setParams(p);
        std::mt19937 g(5); std::normal_distribution<float> nd(0.f, 0.2f);
        const int N = (int)(SR * 10);
        auto t0 = std::chrono::steady_clock::now();
        float acc = 0;
        for (int i = 0; i < N; ++i) { float a, b; float x = nd(g); r.process(x, x, true, a, b); acc += a; }
        auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        printf("   10 detik audio diproses dalam %.0f ms (%.1f%% satu inti di host; acc=%g)\n", ms, ms / 100.0, acc);
    }
    printf(bad ? "ADA YANG GAGAL\n" : "SEMUA OK\n");
    return bad ? 1 : 0;
}
