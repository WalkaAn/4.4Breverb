// v4.4: Reverb Napas di dalam StereoChain.
//   g++ -O2 -std=c++17 -o test_napas_chain test_napas_chain.cpp && ./test_napas_chain
// Yang dicek:
//  a) Napas OFF / tidak dipasang -> vokal (dry) SAMA PERSIS (bit demi bit).
//  b) Napas ON -> dry + gema = keluaran; gema yang dilaporkan (lastWet) = selisihnya.
//  c) EQ gema hanya mengubah gema, tidak mengubah dry.
//  d) Jalur mono (stereo=false) tetap jalan dan terbatas.
#include <cstdio>
#include <random>
#include <vector>
#include "../../app/src/main/cpp/compressor.h"

static const float SR = 48000.f;

struct Out { std::vector<float> l, r, wl, wr; };

static Out run(NapasReverb* nr, const NapasReverb::Params* np, bool stereo, bool limOn = true) {
    StereoChain ch; ch.reset();
    VocalEq veq; ch.veq = &veq; ch.veqOn = false;
    ch.napas = nr;
    ProcParams p; p.limOn = limOn; p.ceilDb = -1; p.outGain = 0.8f;
    std::mt19937 g(11); std::normal_distribution<float> nd(0.f, 0.15f);
    Out o;
    for (int i = 0; i < (int)(SR * 3); ++i) {
        if (i % 64 == 0) { ch.prepare(SR, p); if (nr && np) nr->setParams(*np); }
        float x = nd(g);
        if ((i / 24000) % 2) x = 0.f;
        float yl, yr, red;
        ch.process(x, x * 0.9f, stereo, p, yl, yr, red);
        o.l.push_back(yl); o.r.push_back(yr); o.wl.push_back(ch.lastWetL); o.wr.push_back(ch.lastWetR);
    }
    return o;
}

int main() {
    int bad = 0;
    Out base = run(nullptr, nullptr, true);

    NapasReverb off; off.init(SR);
    NapasReverb::Params po; po.on = false;
    Out a = run(&off, &po, true);
    bool same = true;
    for (size_t i = 0; i < base.l.size(); ++i) if (base.l[i] != a.l[i] || base.r[i] != a.r[i]) { same = false; break; }
    printf("a) Napas OFF -> keluaran identik dengan tanpa Napas: %s\n", same ? "YA" : "TIDAK");
    if (!same) ++bad;

    NapasReverb on; on.init(SR);
    NapasReverb::Params pn; pn.on = true; pn.wetDb = -6; pn.duckDepthPct = 50;
    Out b = run(&on, &pn, true, false);   // limiter dimatikan agar penjumlahan bisa dicek persis
    Out b0 = run(nullptr, nullptr, true, false);
    double maxErr = 0, wetRms = 0;
    for (size_t i = 0; i < b.l.size(); ++i) {
        maxErr = std::max<double>(maxErr, std::fabs((b.l[i] - b0.l[i]) - b.wl[i]));
        maxErr = std::max<double>(maxErr, std::fabs((b.r[i] - b0.r[i]) - b.wr[i]));
        wetRms += (double)b.wl[i] * b.wl[i];
    }
    printf("b) keluaran - dry = gema yang dilaporkan: galat terbesar %.2e, RMS gema %.4f\n", maxErr, std::sqrt(wetRms / b.l.size()));
    if (maxErr > 1e-5) ++bad;

    NapasReverb eqr; eqr.init(SR);
    NapasReverb::Params pe = pn; pe.eqOn = true;
    for (int k = 0; k < 15; ++k) pe.eqDb[k] = k < 5 ? -12.f : (k > 9 ? 9.f : 0.f);
    Out c = run(&eqr, &pe, true, false);
    // dry = keluaran - gema; harus sama dengan dry tanpa Napas
    double dryErr = 0, wetDiff = 0;
    for (size_t i = 0; i < c.l.size(); ++i) {
        dryErr = std::max<double>(dryErr, std::fabs((c.l[i] - c.wl[i]) - b0.l[i]));
        wetDiff += std::fabs(c.wl[i] - b.wl[i]);
    }
    printf("c) EQ gema aktif: dry tetap sama (galat %.2e), gema berubah (selisih total %.2f)\n", dryErr, wetDiff);
    if (dryErr > 1e-5 || wetDiff < 1.0) ++bad;

    NapasReverb mono; mono.init(SR);
    Out d = run(&mono, &pn, false);
    float pk = 0; bool fin = true;
    for (size_t i = 0; i < d.l.size(); ++i) { pk = std::max(pk, std::fabs(d.l[i])); if (!std::isfinite(d.l[i]) || d.l[i] != d.r[i]) fin = false; }
    printf("d) jalur mono: puncak %.3f, L = R dan terbatas: %s\n", pk, fin ? "YA" : "TIDAK");
    if (!fin) ++bad;
    printf(bad ? "ADA YANG GAGAL\n" : "SEMUA OK\n");
    return bad;
}
