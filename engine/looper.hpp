// Loop Lab: motore della loop station. Nessuna dipendenza, nessuna allocazione in process().
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

namespace ll {
constexpr int TRACKS = 4;
constexpr double MAX_SECONDS = 72.0;
constexpr int MAX_TAKES = 8;     // riprese per parte (meno se sono molto lunghe)
enum State { EMPTY, ARMED, REC, PLAY, DUB, STOPPED };
enum Cmd { MAIN, STOP, UNDO, CLEAR, REVERSE };

struct Track {
  State state = EMPTY;
  std::shared_ptr<float> mem[2];    // tutte le riprese, una dopo l'altra (memoria usata solo se scritta)
  float* buf[2] = { nullptr, nullptr };   // la ripresa selezionata
  std::vector<float> old[2];
  int takes = 0, sel = 0, fadeIn = 0;
  std::vector<uint32_t> mark;   // in quale sovraincisione il campione e' stato salvato
  uint32_t pass = 0;
  int len = 0, pos = 0, count = 0, tail = 0;
  double beats = 0, anchor = 0, start = 0, end = 0;  // beats > 0: loop agganciato al tempo
  bool synced = false, reversed = false, canUndo = false, byTransport = false;
  float gain = 0, vol = 1, dubGain = 0;
};

struct Settings {
  int bars = 4;            // 0 = durata libera
  bool quantize = true, click = false, follow = true, sequence = false;
  float feedback = 1, monitor = 1, master = 1;
  double latencyMs = 0;
};

class Looper {
public:
  Track t[TRACKS];
  Settings s;
  double beat = 0, bpm = 120, sr = 48000;
  int beatsPerBar = 4;
  int current = -1;                 // in sequenza: la traccia che sta suonando

  void init(double rate) {
    sr = rate; maxLen = (int)(MAX_SECONDS * rate);
    for (auto& x : t) {
      x = Track();
      for (int c = 0; c < 2; ++c) {
        x.mem[c] = std::shared_ptr<float>(static_cast<float*>(std::calloc((size_t)capacity(), sizeof(float))), std::free);
        x.buf[c] = x.mem[c].get(); x.old[c].assign((size_t)maxLen, 0.f);
      }
      x.mark.assign((size_t)maxLen, 0u);
    }
    beat = 0; hostWas = false; playing = false; bpm = 120; clickEnv = 0; current = -1; chain = -1; takeRec = false; recSeg = -1; seqAnchor = 0; seqWas = s.sequence;
  }
  int maxLength() const { return maxLen; }
  int capacity() const { return maxLen * 4; }
  int maxTakes(int len) const { return len > 0 ? std::min(MAX_TAKES, capacity() / len) : 0; }
  bool takesRunning() const { return takeRec; }

  // sceglie quale ripresa suona
  void select(int i, int n) {
    if (i < 0 || i >= TRACKS) return;
    auto& x = t[i];
    if (n < 0 || n >= x.takes || n == x.sel) return;
    if (x.state == DUB) x.state = PLAY;
    x.sel = n; x.canUndo = false; x.fadeIn = (int)(0.005 * sr); ++version;
    for (int c = 0; c < 2; ++c) x.buf[c] = x.mem[c].get() + (size_t)n * (size_t)x.len;
  }

  // una volta per blocco, prima di process()
  void transport(bool hostPlaying, double hostBeat, double hostBpm) {
    if (hostBpm > 20 && hostBpm < 999) bpm = hostBpm;
    if (hostPlaying) beat = hostBeat;
    if (s.follow && hostPlaying != hostWas)
      for (auto& x : t) {
        if (!hostPlaying && x.state != EMPTY && x.state != STOPPED) { stop(x); x.byTransport = x.len > 0; }
        else if (hostPlaying && x.state == STOPPED && x.byTransport) { x.state = PLAY; x.byTransport = false; x.pos = 0; }
      }
    if (s.follow && hostPlaying && !hostWas) seqAnchor = std::floor(beat / beatsPerBar + 1.0e-6) * beatsPerBar;
    if (s.follow && hostPlaying != hostWas) endTakes();
    hostWas = hostPlaying; playing = hostPlaying;
  }

  // cambio di modalita': i loop restano, fermi
  void mode() {
    if (s.sequence == seqWas) return;
    seqWas = s.sequence; current = -1; chain = -1; endTakes();
    for (auto& x : t) {
      stop(x); x.byTransport = false;
      if (s.sequence && x.len > 0 && x.beats <= 0) { x.beats = x.len / sr * bpm / 60.0; x.synced = true; }
    }
  }

  void command(int i, Cmd c) {
    mode();
    if (i < 0 || i >= TRACKS) return;
    auto& x = t[i];
    switch (c) {
      case MAIN:
        if (takeRec && (x.state == PLAY)) { endTakes(); break; }   // basta riprese, la sequenza continua
        if (x.state == EMPTY) record(i);
        else if (x.state == ARMED) x.state = EMPTY;                 // annulla
        else if (x.state == REC) closeRequest(x);
        else if (x.state == PLAY) dub(i);
        else if (x.state == DUB) x.state = PLAY;
        else if (s.sequence) playAll();
        else { x.state = PLAY; x.pos = 0; x.byTransport = false; }
        break;
      case STOP:
        endTakes();
        if (!s.sequence) { stop(x); x.byTransport = false; }
        else if (x.state == REC || x.state == ARMED) { stop(x); restart(); }   // scarta e suona le precedenti
        else stopAll();
        break;
      case UNDO:
        if (x.canUndo) {                                            // annulla / ripristina
          if (x.state == DUB) x.state = PLAY;
          for (int j = 0; j < x.len; ++j) if (x.mark[(size_t)j] == x.pass)
            for (int c2 = 0; c2 < 2; ++c2) std::swap(x.buf[c2][(size_t)j], x.old[c2][(size_t)j]);
          ++version;
        }
        break;
      case CLEAR: endTakes(); clear(x); break;
      case REVERSE: x.reversed = !x.reversed; break;
    }
  }
  void stopAll() { mode(); endTakes(); for (auto& x : t) { stop(x); x.byTransport = false; } current = -1; }
  void playAll() { mode(); if (s.sequence) restart(); for (auto& x : t) if (x.state == STOPPED) { x.state = PLAY; x.pos = 0; x.byTransport = false; } }
  void clearAll() { endTakes(); for (auto& x : t) clear(x); }

  // in e out possono essere gli stessi buffer
  void process(const float* inL, const float* inR, float* outL, float* outR, int n) {
    const double perSample = bpm / 60.0 / sr;
    const int lat = (int)(s.latencyMs * 0.001 * sr);
    const int fade = (int)(0.01 * sr);
    const float smooth = (float)(1.0 - std::exp(-1.0 / (0.008 * sr)));
    mode();
    for (int k = 0; k < n; ++k) {
      sequence();
      if (takeRec) recordTake(inL ? inL[k] : 0.f, inR ? inR[k] : 0.f, lat, perSample);
      const float in[2] = { inL ? inL[k] : 0.f, inR ? inR[k] : 0.f };
      float mix[2] = { in[0] * s.monitor, in[1] * s.monitor };
      for (int i = 0; i < TRACKS; ++i) {
        auto& x = t[i];
        if (x.state == ARMED && beat >= x.start - perSample * 0.5) { x.state = REC; x.count = 0; }
        if (x.state == REC) capture(x, in, lat, perSample);
        const bool sounding = x.state == PLAY || x.state == DUB;
        if (s.sequence) {
          if (!sounding || i != current || x.len <= 0) { x.gain = 0; continue; }
        } else {
          const float target = sounding ? x.vol : 0.f;
          x.gain += (target - x.gain) * smooth;
          if (x.len <= 0 || (!sounding && x.gain < 1.0e-4f)) continue;
        }

        const double where = position(x);
        if (s.sequence)      // 3 ms di sfumatura ai bordi di ogni parte
          x.gain = x.vol * (float)std::clamp(std::min(where, x.len - where) / (0.003 * sr), 0.0, 1.0);
        if (x.fadeIn > 0) { x.gain *= 1.f - (float)x.fadeIn / (float)(0.005 * sr); --x.fadeIn; }
        const int i0 = std::min((int)where, x.len - 1), i1 = (i0 + 1) % x.len;
        const float fr = (float)(where - i0);
        int w = x.synced ? (int)(where + 0.5) - lat : x.pos - lat;       // scrittura: compensa la latenza
        w = ((w % x.len) + x.len) % x.len;
        const int wi = x.reversed ? x.len - 1 - w : w;

        if (x.tail > 0) {                          // giunta: la coda sfuma dentro l'inizio
          const int j = fade - x.tail;
          if (j < x.len) { const float g = (float)j / fade;
            for (int c = 0; c < 2; ++c) x.buf[c][(size_t)j] = x.buf[c][(size_t)j] * g + in[c] * (1.f - g); }
          --x.tail;
        }
        if (x.state == DUB) {
          x.dubGain = std::min(1.f, x.dubGain + 1.f / (0.005f * (float)sr));
          if (x.mark[(size_t)wi] != x.pass) {
            x.mark[(size_t)wi] = x.pass;
            for (int c = 0; c < 2; ++c) x.old[c][(size_t)wi] = x.buf[c][(size_t)wi];
          }
          for (int c = 0; c < 2; ++c) x.buf[c][(size_t)wi] = x.old[c][(size_t)wi] * s.feedback + in[c] * x.dubGain;
          x.canUndo = true;
        }
        const int r0 = x.reversed ? x.len - 1 - i0 : i0, r1 = x.reversed ? x.len - 1 - i1 : i1;
        for (int c = 0; c < 2; ++c) mix[c] += x.gain * (x.buf[c][(size_t)r0] * (1.f - fr) + x.buf[c][(size_t)r1] * fr);
        if (!x.synced) x.pos = (x.pos + 1) % x.len;
      }
      if (chain >= 0) advance(lat);
      click(mix, perSample);
      outL[k] = mix[0] * s.master;
      if (outR) outR[k] = mix[1] * s.master;
      beat += perSample;
    }
  }

  // 0..1, per l'interfaccia
  float progress(int i) const {
    const auto& x = t[i];
    if (x.state == REC) {
      if (x.end > x.start) return (float)std::clamp((beat - x.start) / (x.end - x.start), 0.0, 1.0);
      return (float)x.count / (float)maxLen;
    }
    if (x.len <= 0 || x.state == STOPPED || (s.sequence && i != current)) return 0;
    double p = position(x) / x.len;
    return (float)(x.reversed ? 1.0 - p : p);
  }
  // cambia ogni volta che il contenuto di un loop cambia (per ridisegnare le onde)
  uint32_t contentVersion() const { return version; }

  // ripristino di un loop salvato: l e r contengono le riprese una dopo l'altra
  void restore(int i, const float* l, const float* r, int n, double beats, bool reversed, int takes = 1, int sel = 0) {
    auto& x = t[i]; clear(x);
    n = std::min(n, maxLen); if (n <= 0) return;
    takes = std::clamp(takes, 1, maxTakes(n));
    std::copy(l, l + (size_t)n * takes, x.mem[0].get()); std::copy(r, r + (size_t)n * takes, x.mem[1].get());
    x.len = n; x.takes = takes; x.beats = beats; x.synced = beats > 0; x.reversed = reversed; x.anchor = 0; x.state = STOPPED;
    x.sel = std::clamp(sel, 0, takes - 1);
    for (int c = 0; c < 2; ++c) x.buf[c] = x.mem[c].get() + (size_t)x.sel * n;
    ++version;
  }

private:
  int maxLen = 0;
  bool playing = false, hostWas = false, seqWas = false;
  int chain = -1;               // prossima traccia da registrare in sequenza
  bool takeRec = false, recWhole = false;   // registrazione continua delle riprese
  int recSeg = -1, recAt = 0;
  double chainStart = 0, seqAnchor = 0;
  uint32_t version = 0, passes = 0;
  float clickEnv = 0, clickPhase = 0, clickStep = 0;
  long long lastBeat = -1000000;

  bool anyContent() const { for (auto& x : t) if (x.state != EMPTY) return true; return false; }
  double nextBar() const { return std::ceil(beat / beatsPerBar - 1.0e-6) * beatsPerBar; }
  double position(const Track& x) const {
    if (!x.synced) return x.pos;
    double f = (beat - x.anchor) / x.beats; f -= std::floor(f);
    double p = f * x.len;
    if (std::abs(p - std::round(p)) < 1.0e-3) p = std::round(p);
    return p >= x.len ? 0.0 : p;
  }
  // quale parte suona adesso: 1, 2, 3, 4 e poi da capo
  void sequence() {
    current = -1;
    if (!s.sequence) return;
    double total = 0;
    for (auto& x : t) {
      if (x.state == REC || x.state == ARMED) return;
      if (x.state == PLAY || x.state == DUB) total += x.beats;
    }
    if (total <= 0 || beat < seqAnchor - 1.0e-6) return;
    double p = std::fmod(std::max(0.0, beat - seqAnchor), total);
    if (total - p < 1.0e-6) p = 0;
    for (int i = 0; i < TRACKS; ++i) {
      auto& x = t[i];
      if (x.state != PLAY && x.state != DUB) continue;
      if (p < x.beats - 1.0e-6) { current = i; x.anchor = beat - std::max(0.0, p); return; }
      p = std::max(0.0, p - x.beats);
    }
  }
  void endTakes() { takeRec = false; recSeg = -1; }   // il giro incompleto si scarta
  // l'ingresso (ritardato della latenza) va in una ripresa nuova della parte a cui appartiene
  void recordTake(float l, float r, int lat, double perSample) {
    double total = 0;
    for (auto& x : t) if (x.state == PLAY) total += x.beats;
    const double when = beat - lat * perSample - seqAnchor;
    if (total <= 0 || when < -perSample * 0.5) return;
    double p = std::fmod(std::max(0.0, when), total);
    if (total - p < perSample * 0.5) p = 0;
    for (int i = 0; i < TRACKS; ++i) {
      auto& x = t[i];
      if (x.state != PLAY) continue;
      if (p >= x.beats - perSample * 0.5) { p = std::max(0.0, p - x.beats); continue; }
      const int at = std::clamp((int)(p / x.beats * x.len + 0.5), 0, x.len - 1);
      if (i != recSeg || at < recAt) {           // parte nuova o giro nuovo
        closeTake();
        recSeg = i; recWhole = at <= 2;
      }
      recAt = at;
      if (x.takes < maxTakes(x.len)) {
        const size_t j = (size_t)x.takes * x.len + at;
        x.mem[0].get()[j] = l; x.mem[1].get()[j] = r;
        if (at >= x.len - 1) { closeTake(); recSeg = i; recWhole = false; }
      }
      return;
    }
  }
  void closeTake() {
    if (recSeg < 0) return;
    auto& x = t[recSeg];
    if (recWhole && x.len > 0 && recAt >= x.len - 3 && x.takes < maxTakes(x.len)) { ++x.takes; ++version; }
    recWhole = false;
  }
  // riparte dalla prima parte
  void restart() {
    for (auto& x : t) if (x.state == STOPPED) { x.state = PLAY; x.byTransport = false; }
    if (!playing) beat = 0;
    seqAnchor = playing ? nextBar() : 0;
  }
  // finita una parte: registra la successiva, oppure fa partire la sequenza
  void advance(int lat) {
    const int i = chain; chain = -1;
    if (i < TRACKS && t[i].state == EMPTY) {
      auto& x = t[i];
      prepare(x); x.synced = true; x.state = REC; x.start = chainStart; x.count = lat;
      if (s.bars > 0) x.end = x.start + barsBeats();
    } else {
      seqAnchor = chainStart; takeRec = i >= TRACKS; recSeg = -1;
      for (auto& x : t) if (x.state == STOPPED) x.state = PLAY;
    }
  }
  double barsBeats() const { return std::min<double>(s.bars * beatsPerBar, std::floor(maxBeats() / beatsPerBar) * beatsPerBar); }
  void prepare(Track& x) {
    x.len = 0; x.count = 0; x.pos = 0; x.tail = 0; x.reversed = false; x.canUndo = false; x.byTransport = false; x.end = 0; x.beats = 0;
    x.takes = 0; x.sel = 0;
    for (int c = 0; c < 2; ++c) x.buf[c] = x.mem[c].get();
  }
  void record(int i) {
    // un solo loop in registrazione alla volta
    for (auto& y : t) { if (y.state == REC) closeRequest(y); else if (y.state == ARMED) y.state = EMPTY; else if (y.state == DUB) y.state = PLAY; }
    auto& x = t[i];
    endTakes(); prepare(x); current = -1; chain = -1;
    x.synced = s.quantize || s.sequence;
    if (!s.quantize) {
      x.state = REC; x.start = beat;
      if (s.bars > 0) x.end = beat + barsBeats();
      return;
    }
    if (!playing && !anyContent()) beat = 0;       // primo loop con la DAW ferma: parte subito
    if (s.sequence && !playing) beat = 0;          // in sequenza con la DAW ferma: subito
    x.start = nextBar();
    if (s.bars > 0) x.end = x.start + barsBeats();
    x.state = ARMED;
  }
  double maxBeats() const { return MAX_SECONDS * bpm / 60.0; }
  void closeRequest(Track& x) {
    if (!x.synced || !s.quantize) { x.end = beat; return; }   // libero: chiude subito
    double bars = (beat - x.start) / beatsPerBar;  // premuto appena dopo l'"uno": vale la battuta finita
    double whole = std::floor(bars);
    bars = std::max(1.0, (whole >= 1 && bars - whole < 0.15) ? whole : std::ceil(bars));
    x.end = x.start + bars * beatsPerBar;
  }
  void capture(Track& x, const float* in, int lat, double perSample) {
    const int j = x.count - lat;
    if (x.synced) {
      // a tempo: l'indice segue i battiti, cosi' un cambio di bpm non sfasa il loop
      if (x.len == 0) x.len = -1;
      const double total = x.end > x.start ? x.end - x.start : 0;
      if (j >= 0 && j < maxLen) { x.buf[0][(size_t)j] = in[0]; x.buf[1][(size_t)j] = in[1]; }
      ++x.count;
      const bool done = (total > 0 && (beat + perSample - x.start) >= total + lat * perSample - perSample * 0.5) || j + 1 >= maxLen;
      if (!done) return;
      x.beats = total > 0 ? total : (x.count - lat) * perSample;
      finish(x, std::min(maxLen, std::max(1, j + 1)), x.start);
      if (j + 1 >= maxLen) x.beats = x.len * perSample;
    } else {
      if (x.end > 0 && beat >= x.end - perSample * 0.5 && x.count - lat >= 0 && x.end > x.start) {
        if (j >= 0) { finish(x, std::max(1, j), 0); x.pos = lat % x.len; return; }
      }
      if (j >= 0 && j < maxLen) { x.buf[0][(size_t)j] = in[0]; x.buf[1][(size_t)j] = in[1]; }
      ++x.count;
      if (j + 1 >= maxLen) { finish(x, maxLen, 0); x.pos = lat % x.len; }
    }
  }
  void finish(Track& x, int n, double anchor) {
    x.len = n; x.takes = 1; x.anchor = anchor; x.pos = 0; x.state = PLAY; x.gain = x.vol;
    x.tail = (int)(0.01 * sr); x.dubGain = 0; ++version;
    if (s.sequence) { x.tail = 0; x.gain = 0; chain = (int)(&x - t) + 1; chainStart = x.start + x.beats; }
  }
  void dub(int i) {
    for (auto& y : t) if (y.state == DUB) y.state = PLAY; else if (y.state == REC) closeRequest(y);
    auto& x = t[i];
    x.state = DUB; x.pass = ++passes; x.dubGain = 0; ++version;
  }
  void stop(Track& x) {
    if (x.state == ARMED) x.state = EMPTY;
    else if (x.state == REC) { x.state = EMPTY; x.len = 0; x.takes = 0; }   // stop in registrazione = scarta
    else if (x.state != EMPTY) x.state = STOPPED;
    x.tail = 0;
  }
  void clear(Track& x) {
    x.state = EMPTY; x.len = 0; x.takes = 0; x.sel = 0; x.buf[0] = x.mem[0].get(); x.buf[1] = x.mem[1].get(); x.beats = 0; x.canUndo = false; x.reversed = false; x.byTransport = false; x.gain = 0; x.tail = 0; ++version;
  }
  void click(float* mix, double perSample) {
    bool armed = false, any = false;
    for (auto& x : t) { armed |= x.state == ARMED || x.state == REC; any |= x.state != EMPTY && x.state != STOPPED; }
    const auto b = (long long)std::floor(beat + perSample * 0.5);
    if (b != lastBeat) {
      lastBeat = b;
      if (s.click && (any || armed || playing)) {
        clickEnv = 0.25f; clickPhase = 0;
        clickStep = (float)(6.283185 * (((b % beatsPerBar) + beatsPerBar) % beatsPerBar == 0 ? 1600.0 : 1000.0) / sr);
      }
    }
    if (clickEnv > 1.0e-4f) {
      const float v = std::sin(clickPhase) * clickEnv;
      clickPhase += clickStep; clickEnv *= (float)std::exp(-1.0 / (0.012 * sr));
      mix[0] += v; mix[1] += v;
    }
  }
};
}
