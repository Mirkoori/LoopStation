#include "Processor.h"
#include "Editor.h"

namespace {
juce::AudioProcessorValueTreeState::ParameterLayout layout() {
  juce::AudioProcessorValueTreeState::ParameterLayout l;
  auto num = [&](const juce::String& id, const juce::String& name, float min, float max, float def) {
    l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id, 1}, name, juce::NormalisableRange<float>(min, max), def));
  };
  auto flag = [&](const char* id, const char* name, bool def) {
    l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id, 1}, name, def));
  };
  l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"bars", 1}, "Durata",
        juce::StringArray{"Libera", "1 battuta", "2 battute", "4 battute", "8 battute", "16 battute"}, 3));
  flag("sequence", "Modo sequenza", false);
  flag("quantize", "Aggancia alle battute", true);
  flag("click", "Click", false);
  flag("follow", "Segui trasporto", true);
  flag("monitor", "Ascolta ingresso", true);
  num("feedback", "Feedback sovraincisione", 0, 1, 1);
  num("master", "Volume uscita", 0, 1.5f, 1);
  num("latency", "Compensazione latenza ms", 0, 200, 0);
  num("tempo", "BPM (senza DAW)", 40, 220, 100);
  for (int i = 0; i < ll::TRACKS; ++i) num("vol" + juce::String(i), "Volume loop " + juce::String(i + 1), 0, 1.5f, 1);
  return l;
}
}

Processor::Processor()
  : AudioProcessor(BusesProperties()
      .withInput("Input", juce::AudioChannelSet::stereo(), true)
      .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
    state(*this, nullptr, "LOOPLAB", layout()) {
  for (auto& m : map) m = -1;
  auto raw = [this](const char* id) { return state.getRawParameterValue(id); };
  bars = raw("bars"); quantize = raw("quantize"); click = raw("click"); follow = raw("follow"); monitor = raw("monitor"); sequence = raw("sequence");
  feedback = raw("feedback"); master = raw("master"); latency = raw("latency"); tempo = raw("tempo");
  for (int i = 0; i < ll::TRACKS; ++i) vol[(size_t)i] = state.getRawParameterValue("vol" + juce::String(i));
}

bool Processor::isBusesLayoutSupported(const BusesLayout& l) const {
  const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
  const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
  return (in == mono && (out == mono || out == stereo)) || (in == stereo && out == stereo);
}

void Processor::prepareToPlay(double sampleRate, int blockSize) {
  const std::lock_guard<std::mutex> resize(resizeLock);
  const juce::SpinLock::ScopedLockType lock(audioLock);
  left.assign((size_t)juce::jmax(blockSize, 8192), 0.f);
  right.assign(left.size(), 0.f);
  if (prepared && juce::exactlyEqual(looper.sr, sampleRate)) return;   // i loop restano
  if (prepared)                                                        // cambio di frequenza: conserva i loop
    for (int i = 0; i < ll::TRACKS; ++i) {
      const auto& t = looper.t[i];
      if (t.len > 0) {
        auto& s = pending[(size_t)i];
        for (int c = 0; c < 2; ++c) s.ch[c].assign(t.mem[c].get(), t.mem[c].get() + (size_t)t.len * t.takes);
        s.rate = looper.sr; s.beats = t.beats; s.reversed = t.reversed; s.takes = t.takes; s.sel = t.sel;
      }
    }
  looper.init(sampleRate);
  prepared = true;
  for (int i = 0; i < ll::TRACKS; ++i) { apply(i, pending[(size_t)i]); pending[(size_t)i] = {}; }
  publish();
}

void Processor::apply(int i, const Saved& s) {
  const int takes = juce::jmax(1, s.takes), n = (int)s.ch[0].size() / takes;
  if (n == 0) return;
  if (juce::exactlyEqual(s.rate, looper.sr)) { looper.restore(i, s.ch[0].data(), s.ch[1].data(), n, s.beats, s.reversed, takes, s.sel); return; }
  const double ratio = s.rate / looper.sr;
  const int m = juce::jmin(looper.maxLength(), (int)std::llround(n / ratio));
  const int kept = juce::jmin(takes, looper.maxTakes(m));
  std::vector<float> out[2];
  for (int c = 0; c < 2; ++c) {
    out[c].resize((size_t)m * kept);
    for (int k = 0; k < kept; ++k)
      for (int j = 0; j < m; ++j) {
        const double p = j * ratio; const int a = juce::jmin(n - 1, (int)p), b = (a + 1) % n; const float f = (float)(p - a);
        out[c][(size_t)k * m + j] = s.ch[c][(size_t)k * n + a] * (1 - f) + s.ch[c][(size_t)k * n + b] * f;
      }
  }
  looper.restore(i, out[0].data(), out[1].data(), m, s.beats, s.reversed, kept, s.sel);
}

void Processor::runActions() {
  auto bits = actions.exchange(0);
  for (int a = 0; a < NUM_ACTIONS; ++a) {
    if ((bits & (uint64_t(1) << a)) == 0) continue;
    if (a < ll::TRACKS * 5) looper.command(a / 5, (ll::Cmd)(a % 5));
    else if (a == ll::TRACKS * 5) looper.stopAll();
    else if (a == ll::TRACKS * 5 + 1) looper.playAll();
    else if (a == ll::TRACKS * 5 + 2) looper.clearAll();
    else looper.select((a - FIRST_TAKE) / ll::MAX_TAKES, (a - FIRST_TAKE) % ll::MAX_TAKES);
  }
}

void Processor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
  juce::ScopedNoDenormals noDenormals;
  const juce::SpinLock::ScopedTryLockType lock(audioLock);
  const int total = buffer.getNumSamples();
  const int ins = getTotalNumInputChannels(), outs = getTotalNumOutputChannels();
  if (!lock.isLocked() || !prepared) { for (int c = ins; c < outs; ++c) buffer.clear(c, 0, total); return; }

  auto& s = looper.s;
  const int b = (int)bars->load();
  s.bars = b == 0 ? 0 : 1 << (b - 1);
  s.quantize = quantize->load() > 0.5f; s.click = click->load() > 0.5f; s.follow = follow->load() > 0.5f;
  s.sequence = sequence->load() > 0.5f;
  s.monitor = monitor->load() > 0.5f ? 1.f : 0.f;
  s.feedback = feedback->load(); s.master = master->load(); s.latencyMs = latency->load();
  for (int i = 0; i < ll::TRACKS; ++i) looper.t[i].vol = vol[(size_t)i]->load();

  bool playing = false, fromHost = false; double ppq = 0, hostBpm = tempo->load();
  if (auto* head = getPlayHead())
    if (auto pos = head->getPosition()) {
      playing = pos->getIsPlaying();
      ppq = pos->getPpqPosition().orFallback(0.0);
      if (auto v = pos->getBpm()) { hostBpm = *v; fromHost = true; }
      if (auto sig = pos->getTimeSignature()) looper.beatsPerBar = juce::jmax(1, juce::roundToInt(sig->numerator * 4.0 / sig->denominator));
    }
  looper.mode();
  looper.transport(playing, ppq, hostBpm);
  hostPlaying = playing; hostTempo = fromHost;

  float peak = 0;
  for (int c = 0; c < ins; ++c) peak = juce::jmax(peak, buffer.getMagnitude(c, 0, total));
  level = juce::jmax(peak, level.load() * 0.85f);

  auto render = [&](int from, int to) {
    for (int at = from; at < to;) {
      const int n = juce::jmin(to - at, (int)left.size());
      const float* inL = ins > 0 ? buffer.getReadPointer(0) + at : nullptr;
      const float* inR = ins > 1 ? buffer.getReadPointer(1) + at : inL;
      looper.process(inL, inR, left.data(), right.data(), n);
      if (outs > 1) { buffer.copyFrom(0, at, left.data(), n); buffer.copyFrom(1, at, right.data(), n); }
      else if (outs == 1) { auto* o = buffer.getWritePointer(0) + at; for (int i = 0; i < n; ++i) o[i] = 0.5f * (left[(size_t)i] + right[(size_t)i]); }
      at += n;
    }
  };

  runActions();                                   // dall'interfaccia
  int done = 0;
  for (const auto meta : midi) {                  // pedaliera / controller: al campione
    const auto m = meta.getMessage();
    int key = -1;
    if (m.isNoteOn()) key = m.getNoteNumber();
    else if (m.isController() && m.getControllerValue() >= 64) key = 128 + m.getControllerNumber();
    if (key < 0) continue;
    const int target = learning.load();
    if (target >= 0) { for (auto& x : map) if (x == key) x = -1; map[(size_t)target] = key; learning = -1; continue; }
    for (int a = 0; a < NUM_ACTIONS; ++a)
      if (map[(size_t)a] == key) {
        const int at = juce::jlimit(done, total, meta.samplePosition);
        render(done, at); done = at;
        actions |= uint64_t(1) << a; runActions();
      }
  }
  render(done, total);
  publish();
}

void Processor::publish() {
  for (int i = 0; i < ll::TRACKS; ++i) {
    const auto& t = looper.t[i]; auto& o = info[(size_t)i];
    o.state = (int)t.state; o.progress = looper.progress(i);
    o.seconds = t.len > 0 ? (float)(t.len / looper.sr) : 0.f;
    o.undo = t.canUndo; o.reversed = t.reversed; o.current = looper.current == i; o.taking = looper.takesRunning(); o.takes = t.takes; o.sel = t.sel;
  }
  beat = (float)looper.beat; bpm = (float)looper.bpm; version = looper.contentVersion();
}

std::vector<float> Processor::peaks(int i) {
  std::vector<float> p(PEAKS, 0.f);
  const std::lock_guard<std::mutex> resize(resizeLock);
  if (!prepared) return p;
  const auto& t = looper.t[i];
  const int n = t.len > 0 ? t.len : (t.state == ll::REC ? juce::jmin(t.count, looper.maxLength()) : 0);
  if (n <= 0) return p;
  for (int k = 0; k < PEAKS; ++k) {
    const int a = (int)((int64_t)n * k / PEAKS), b = (int)((int64_t)n * (k + 1) / PEAKS), step = juce::jmax(1, (b - a) / 64);
    for (int j = a; j < b; j += step) p[(size_t)k] = juce::jmax(p[(size_t)k], std::abs(t.buf[0][(size_t)j]), std::abs(t.buf[1][(size_t)j]));
  }
  return p;
}

// I loop vengono salvati nel progetto, in FLAC a 24 bit.
void Processor::getStateInformation(juce::MemoryBlock& data) {
  std::array<Saved, ll::TRACKS> loops;
  {
    const std::lock_guard<std::mutex> resize(resizeLock);
    for (int i = 0; i < ll::TRACKS; ++i) {
      auto& s = loops[(size_t)i];
      int n = 0;
      { const juce::SpinLock::ScopedLockType lock(audioLock); if (prepared && looper.t[i].state != ll::REC) n = looper.t[i].len; }
      if (n <= 0) { if (!prepared) s = pending[(size_t)i]; continue; }
      const auto& t = looper.t[i];
      const int takes = juce::jmax(1, t.takes);
      for (auto& c : s.ch) c.resize((size_t)n * takes);
      const juce::SpinLock::ScopedLockType lock(audioLock);
      for (int c = 0; c < 2; ++c) std::copy(t.mem[c].get(), t.mem[c].get() + (size_t)n * takes, s.ch[c].begin());
      s.rate = looper.sr; s.beats = t.beats; s.reversed = t.reversed; s.takes = takes; s.sel = t.sel;
    }
  }
  auto tree = state.copyState();
  juce::StringArray keys;
  for (auto& m : map) keys.add(juce::String(m.load()));
  tree.setProperty("midi", keys.joinIntoString(","), nullptr);
  for (int c = tree.getNumChildren(); --c >= 0;) if (tree.getChild(c).hasType("LOOP")) tree.removeChild(c, nullptr);
  for (int i = 0; i < ll::TRACKS; ++i) {
    auto& s = loops[(size_t)i];
    const int n = (int)s.ch[0].size();
    if (n == 0) continue;
    float peak = 1.f;                                   // le sovraincisioni possono superare 0 dB
    for (auto& c : s.ch) for (float v : c) peak = juce::jmax(peak, std::abs(v));
    juce::AudioBuffer<float> audio(2, n);
    for (int c = 0; c < 2; ++c) { audio.copyFrom(c, 0, s.ch[c].data(), n); audio.applyGain(c, 0, n, 1.f / peak); }
    juce::MemoryBlock flac;
    {
      juce::FlacAudioFormat format;
      std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::MemoryOutputStream>(flac, false);
      auto writer = format.createWriterFor(out, juce::AudioFormatWriterOptions().withSampleRate(s.rate).withNumChannels(2).withBitsPerSample(24));
      if (writer == nullptr) continue;
      writer->writeFromAudioSampleBuffer(audio, 0, n);
    }
    juce::ValueTree loop("LOOP");
    loop.setProperty("track", i, nullptr); loop.setProperty("rate", s.rate, nullptr); loop.setProperty("beats", s.beats, nullptr);
    loop.setProperty("reversed", s.reversed, nullptr); loop.setProperty("gain", peak, nullptr); loop.setProperty("audio", flac, nullptr);
    loop.setProperty("takes", s.takes, nullptr); loop.setProperty("sel", s.sel, nullptr);
    tree.appendChild(loop, nullptr);
  }
  juce::MemoryOutputStream stream(data, false);
  tree.writeToStream(stream);
}

void Processor::setStateInformation(const void* data, int size) {
  auto tree = juce::ValueTree::readFromData(data, (size_t)size);
  if (!tree.hasType("LOOPLAB")) return;
  auto keys = juce::StringArray::fromTokens(tree.getProperty("midi").toString(), ",", "");
  for (int i = 0; i < NUM_ACTIONS; ++i) map[(size_t)i] = i < keys.size() ? keys[i].getIntValue() : -1;
  std::array<Saved, ll::TRACKS> loops;
  for (int c = tree.getNumChildren(); --c >= 0;) {
    auto child = tree.getChild(c);
    if (!child.hasType("LOOP")) continue;
    const int i = child["track"];
    const auto* flac = child["audio"].getBinaryData();
    tree.removeChild(c, nullptr);
    if (i < 0 || i >= ll::TRACKS || flac == nullptr) continue;
    juce::FlacAudioFormat format;
    std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::MemoryInputStream(*flac, false), true));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0) continue;
    const int n = (int)juce::jmin<int64_t>(reader->lengthInSamples, (int64_t)(ll::MAX_SECONDS * 4 * 192000));
    juce::AudioBuffer<float> audio(2, n);
    reader->read(&audio, 0, n, 0, true, true);
    audio.applyGain((float)child["gain"]);
    auto& s = loops[(size_t)i];
    for (int ch = 0; ch < 2; ++ch) s.ch[ch].assign(audio.getReadPointer(ch), audio.getReadPointer(ch) + n);
    s.rate = reader->sampleRate; s.beats = child["beats"]; s.reversed = child["reversed"];
    s.takes = juce::jlimit(1, ll::MAX_TAKES, (int)child.getProperty("takes", 1)); s.sel = child.getProperty("sel", 0);
  }
  state.replaceState(tree);
  const bool seq = sequence->load() > 0.5f;
  const std::lock_guard<std::mutex> resize(resizeLock);
  const juce::SpinLock::ScopedLockType lock(audioLock);
  if (!prepared) { pending = std::move(loops); return; }
  looper.s.sequence = seq; looper.mode();
  looper.clearAll();
  for (int i = 0; i < ll::TRACKS; ++i) apply(i, loops[(size_t)i]);
  publish();
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
