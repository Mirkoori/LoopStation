#include "Editor.h"
#include <BinaryData.h>

juce::WebBrowserComponent::Options Editor::options() {
  using Web = juce::WebBrowserComponent;
  return Web::Options()
    .withBackend(Web::Options::Backend::webview2)   // ignorato su macOS e Linux
    .withWinWebView2Options(Web::Options::WinWebView2()
        .withUserDataFolder(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("LOOPLAB")))
    .withNativeIntegrationEnabled()
    .withEventListener("msg", [this](const juce::var& v) { handle(v["m"]); })
    .withResourceProvider([](const juce::String& path) -> std::optional<Web::Resource> {
      if (path != "/" && path != "/index.html") return std::nullopt;
      const auto* begin = reinterpret_cast<const std::byte*>(BinaryData::index_html);
      return Web::Resource{ { begin, begin + BinaryData::index_htmlSize }, "text/html; charset=utf-8" };
    });
}

Editor::Editor(Processor& p) : AudioProcessorEditor(p), processor(p), web(options()) {
  addAndMakeVisible(web);
  setResizable(true, true);
  setResizeLimits(800, 480, 2200, 1400);
  setSize(1180, 700);
  web.goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
  startTimerHz(30);
}

void Editor::handle(const juce::var& m) {
  const auto name = m[0].toString();
  if (name == "ready") { ready = true; redraw = true; lastState.clear(); }
  else if (name == "act") {
    const int a = m[1];
    if (a >= 0 && a < NUM_ACTIONS) processor.actions |= uint64_t(1) << a;
  }
  else if (name == "set") {
    if (auto* p = processor.state.getParameter(m[1].toString())) p->setValueNotifyingHost(p->convertTo0to1((float)m[2]));
  }
  else if (name == "gesture") {
    if (auto* p = processor.state.getParameter(m[1].toString())) { if ((int)m[2] != 0) p->beginChangeGesture(); else p->endChangeGesture(); }
  }
  else if (name == "learn") { const int a = m[1]; processor.learning = a < NUM_ACTIONS ? a : -1; }
  else if (name == "unmap") { for (auto& k : processor.map) k = -1; processor.learning = -1;
    processor.updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true)); }
}

void Editor::timerCallback() {
  if (!ready) return;

  auto* settings = new juce::DynamicObject();
  for (auto* id : { "bars", "quantize", "click", "follow", "monitor", "feedback", "master", "latency", "tempo", "sequence", "vol0", "vol1", "vol2", "vol3" })
    settings->setProperty(id, (double)processor.state.getRawParameterValue(id)->load());
  juce::Array<juce::var> keys;
  for (auto& k : processor.map) keys.add(k.load());
  settings->setProperty("midi", keys);
  settings->setProperty("learning", processor.learning.load());
  const juce::var now(settings);
  const auto text = juce::JSON::toString(now, true);
  if (text != lastState) { lastState = text; web.emitEventIfBrowserIsVisible("state", now); }

  juce::Array<juce::var> tracks;
  bool recording = false;
  for (auto& t : processor.info) {
    auto* o = new juce::DynamicObject();
    const int s = t.state.load();
    recording |= s == ll::REC || s == ll::DUB;
    o->setProperty("s", s); o->setProperty("p", t.progress.load()); o->setProperty("sec", t.seconds.load());
    o->setProperty("undo", t.undo.load()); o->setProperty("rev", t.reversed.load()); o->setProperty("cur", t.current.load()); o->setProperty("taking", t.taking.load());
    o->setProperty("takes", t.takes.load()); o->setProperty("sel", t.sel.load());
    tracks.add(juce::var(o));
  }
  auto* meter = new juce::DynamicObject();
  meter->setProperty("tracks", tracks);
  meter->setProperty("beat", processor.beat.load()); meter->setProperty("bpm", processor.bpm.load());
  meter->setProperty("level", processor.level.load());
  meter->setProperty("playing", processor.hostPlaying.load()); meter->setProperty("host", processor.hostTempo.load());
  web.emitEventIfBrowserIsVisible("meter", juce::var(meter));

  const auto version = processor.version.load();
  if (redraw || version != lastVersion || (recording && ++ticks % 3 == 0)) {
    redraw = false; lastVersion = version;
    juce::Array<juce::var> waves;
    for (int i = 0; i < ll::TRACKS; ++i) {
      juce::Array<juce::var> w;
      for (float v : processor.peaks(i)) w.add((double)v);
      waves.add(juce::var(w));
    }
    web.emitEventIfBrowserIsVisible("waves", waves);
  }
}
