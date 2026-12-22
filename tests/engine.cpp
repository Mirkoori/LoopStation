#include "../engine/looper.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ll;
static int fails = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "OK" : "NO", what); if (!ok) ++fails; }
static std::vector<float> run(Looper& l, int n, float value, int block = 97) {
  std::vector<float> out((size_t)n), r((size_t)n), in((size_t)n, value);
  for (int i = 0; i < n; i += block) { int m = std::min(block, n - i); l.process(in.data()+i, in.data()+i, out.data()+i, r.data()+i, m); }
  return out;
}
int main() {
  const double sr = 48000; const int bar = 96000;   // 120 bpm, 4/4
  Looper l; l.init(sr); l.s.monitor = 0; l.s.bars = 1;
  l.command(0, MAIN); run(l, bar, 0.5f);
  check(l.t[0].state == PLAY && std::abs(l.t[0].len - bar) <= 1, "loop di 1 battuta si chiude da solo");
  auto o = run(l, bar, 0.f);
  check(std::abs(o[1000]-0.5f) < 1e-3 && std::abs(o[bar-10]-0.5f) < 1e-3, "riproduce quello che ha registrato");
  l.command(0, MAIN); run(l, bar, 0.25f); l.command(0, MAIN);
  o = run(l, bar, 0.f); check(std::abs(o[40000]-0.75f) < 1e-3, "sovraincisione");
  l.command(0, UNDO); o = run(l, bar, 0.f); check(std::abs(o[40000]-0.5f) < 1e-3, "annulla");
  l.command(0, UNDO); o = run(l, bar, 0.f); check(std::abs(o[40000]-0.75f) < 1e-3, "ripristina");
  l.command(0, STOP); run(l, 4800, 0.f); o = run(l, 4800, 0.f); check(std::abs(o[100]) < 1e-3, "stop");
  l.command(0, MAIN); o = run(l, bar, 0.f); check(o[40000] > 0.7f, "riparte");
  l.command(0, CLEAR); check(l.t[0].state == EMPTY, "cancella");

  l.init(sr); l.s.bars = 0;                          // libera a battute
  l.command(1, MAIN); run(l, bar + 30000, 0.3f); l.command(1, MAIN); run(l, bar, 0.3f);
  check(l.t[1].state == PLAY && std::abs(l.t[1].len - 2*bar) <= 1, "durata libera chiusa su battuta intera");
  l.command(2, MAIN); check(l.t[2].state == ARMED, "secondo loop aspetta l'uno");
  l.init(sr); l.s.quantize = false;
  l.command(0, MAIN); run(l, 12345, 0.3f); l.command(0, MAIN); run(l, 10, 0.3f);
  check(l.t[0].state == PLAY && std::abs(l.t[0].len - 12345) <= 2, "senza quantizzazione: durata esatta");

  l.init(sr); l.s.quantize = true; l.s.bars = 1;     // latenza
  l.s.latencyMs = 10; l.command(0, MAIN);
  { std::vector<float> in((size_t)bar + 1000, 0.f), out(in.size()), r(in.size()); in[480 + 5000] = 1.f;
    l.process(in.data(), in.data(), out.data(), r.data(), (int)in.size()); }
  check(l.t[0].state == PLAY && l.t[0].buf[0][5000] > 0.99f, "compensazione latenza");

  l.init(sr); l.s.latencyMs = 0;                     // trasporto della DAW
  l.transport(true, 0.0, 120); l.command(0, MAIN); run(l, bar, 0.4f, 512);
  l.transport(false, 0.0, 120); check(l.t[0].state == STOPPED, "stop della DAW ferma i loop");
  l.transport(true, 8.0, 120); check(l.t[0].state == PLAY, "play della DAW li fa ripartire");
  l.transport(true, 8.0, 90); o = run(l, 1000, 0.f); check(std::abs(o[900]-0.4f) < 1e-3, "cambio bpm senza buchi");
  // sequenza: 1 -> 2 -> 3 -> 4 registrate di seguito, poi suonate in ordine
  for (int lat : {0, 10}) {
    l.s = Settings(); l.init(sr); l.s.monitor = 0; l.s.bars = 1; l.s.sequence = true; l.s.latencyMs = lat;
    const int d = (int)(lat * 48);
    l.command(0, MAIN);
    { std::vector<float> in((size_t)(4*bar + d), 0.f), out(in.size()), r(in.size());
      for (int i = d; i < (int)in.size(); ++i) in[(size_t)i] = 0.1f * (float)std::min(4, (i - d) / bar + 1);
      l.process(in.data(), in.data(), out.data(), r.data(), (int)in.size()); }
    bool all = true; for (auto& x : l.t) all &= x.state == PLAY && std::abs(x.len - bar) <= 1;
    check(all, "sequenza: registra le 4 parti una dopo l'altra");
    bool pure = true; for (int i = 0; i < 4; ++i) pure &= std::abs(l.t[i].buf[0][100] - 0.1f*(i+1)) < 1e-4 && std::abs(l.t[i].buf[0][bar-100] - 0.1f*(i+1)) < 1e-4;
    check(pure, "sequenza: ogni parte contiene solo il suo audio");
    o = run(l, 5*bar, 0.f);
    bool order = true; for (int i = 0; i < 5; ++i) { int at = i*bar + bar/2 - d; order &= std::abs(o[(size_t)at] - 0.1f*(i%4+1)) < 1e-3; }
    check(order, "sequenza: suona 1, 2, 3, 4 e da capo, una alla volta");
  }
  l.s = Settings(); l.init(sr); l.s.monitor = 0; l.s.bars = 16; l.s.sequence = true; l.transport(false, 0, 100);
  l.command(0, MAIN); run(l, 16*4*28800 + 100, 0.2f, 512);
  check(l.t[0].len == 16*4*28800 && l.t[1].state == REC, "sequenza: 16 battute, poi passa alla 2");
  l.command(1, STOP); o = run(l, 48000, 0.f);
  check(l.t[1].state == EMPTY && std::abs(o[24000]-0.2f) < 1e-3, "sequenza: Ferma in registrazione suona le parti fatte");
  l.stopAll(); o = run(l, 1000, 0.f); check(std::abs(o[500]) < 1e-3, "sequenza: stop");
  l.playAll(); o = run(l, 1000, 0.f); check(std::abs(o[500]-0.2f) < 1e-3, "sequenza: riparte");
  l.s = Settings(); l.init(sr); l.s.monitor = 0; l.s.bars = 0; l.s.quantize = false; l.s.sequence = true;
  l.command(0, MAIN); run(l, 30000, 0.1f); l.command(0, MAIN); run(l, 20000, 0.2f); l.command(1, MAIN); run(l, 10, 0.f);
  check(std::abs(l.t[0].len-30000) < 3 && std::abs(l.t[1].len-20000) < 4 && l.t[2].state == REC, "sequenza libera: un tasto passa alla successiva");

  // riprese: dopo le 4 parti ogni giro ne registra una nuova
  for (int lat : {0, 10}) {
    l.s = Settings(); l.init(sr); l.s.monitor = 0; l.s.bars = 1; l.s.sequence = true; l.s.latencyMs = lat;
    const int d = (int)(lat * 48), cycle = 4 * bar;
    l.command(0, MAIN);
    std::vector<float> in((size_t)(3*cycle + d + bar/2), 0.f), out(in.size()), r(in.size());
    for (int i = d; i < (int)in.size(); ++i) in[(size_t)i] = 0.1f * (float)((i-d)/cycle + 1) + 0.01f * (float)(((i-d)/bar) % 4);
    l.process(in.data(), in.data(), out.data(), r.data(), (int)in.size());
    bool n = true; for (auto& x : l.t) n &= x.takes == 3; check(n && l.takesRunning(), "riprese: una per giro");
    check(std::abs(out[(size_t)(cycle + bar/2)] - 0.1f) < 1e-3, "riprese: intanto senti la prima");
    l.stopAll(); check(!l.takesRunning() && l.t[0].takes == 3, "riprese: stop, il giro a meta' si scarta");
    l.select(1, 2); l.playAll(); o = run(l, 2*bar, 0.f);
    check(std::abs(o[bar/2-d] - 0.1f) < 1e-3 && std::abs(o[bar+bar/2-d] - 0.31f) < 1e-3, "riprese: suona quella scelta");
    bool clean = true; for (int i = 0; i < 4; ++i) for (int k = 0; k < 3; ++k) { const float* b = l.t[i].mem[0].get() + (size_t)k*l.t[i].len; const float v = 0.1f*(k+1)+0.01f*i;
      clean &= std::abs(b[10]-v) < 1e-3 && std::abs(b[l.t[i].len-10]-v) < 1e-3; }
    check(clean, "riprese: ognuna contiene solo il suo giro");
    check(!l.takesRunning(), "riprese: riparti non registra");
  }
  return fails ? 1 : 0;
}
