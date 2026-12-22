// salva/ricarica un progetto con loop e mappatura MIDI
#include "../plugin/Processor.h"
#include <cstdio>
static float play(Processor& p, float in, int blocks, juce::MidiBuffer midi = {}) {
  juce::AudioBuffer<float> b(2, 512); float last = 0;
  for (int i = 0; i < blocks; ++i) {
    for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill(b.getWritePointer(c), in, 512);
    p.processBlock(b, midi); midi.clear(); last = b.getSample(0, 100);
  }
  return last;
}
int main() {
  juce::ScopedJuceInitialiser_GUI gui; int fails = 0;
  auto check = [&](bool ok, const char* s) { std::printf("%s %s\n", ok ? "OK" : "NO", s); fails += !ok; };
  auto set = [](Processor& p, const char* id, float v) { auto* a = p.state.getParameter(id); a->setValueNotifyingHost(a->convertTo0to1(v)); };
  Processor a; a.setPlayConfigDetails(2, 2, 48000, 512); a.prepareToPlay(48000, 512);
  set(a, "quantize", 0); set(a, "bars", 0); set(a, "monitor", 0);
  a.learning = 0;
  juce::MidiBuffer pedal; pedal.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
  play(a, 0, 1, pedal); check(a.map[0] == 128 + 64, "MIDI learn");
  play(a, 0.5f, 100, pedal); play(a, 0.5f, 1, pedal);
  check(a.info[0].state == ll::PLAY, "il pedale registra e chiude");
  check(std::abs(play(a, 0, 40) - 0.5f) < 0.01f, "il loop suona");
  juce::MemoryBlock data; a.getStateInformation(data);
  Processor b; b.setStateInformation(data.getData(), (int)data.getSize());
  b.setPlayConfigDetails(2, 2, 44100, 512); b.prepareToPlay(44100, 512);
  check(b.info[0].state == ll::STOPPED && std::abs(b.info[0].seconds - a.info[0].seconds) < 0.01f, "progetto ricaricato, anche a 44.1 kHz");
  b.actions |= 1; play(b, 0, 1); check(std::abs(play(b, 0, 40) - 0.5f) < 0.01f, "stesso audio dopo il salvataggio");
  check(b.map[0] == 128 + 64, "mappatura salvata");
  Processor c; c.setPlayConfigDetails(2, 2, 48000, 512); c.prepareToPlay(48000, 512);
  set(c, "sequence", 1); set(c, "bars", 1); set(c, "monitor", 0);
  c.actions |= 1; play(c, 0.2f, 188 * 4); play(c, 0.4f, 188 * 5);
  check(c.info[0].takes >= 2, "riprese nel plugin");
  juce::MemoryBlock d2; c.getStateInformation(d2);
  Processor e; e.setStateInformation(d2.getData(), (int)d2.getSize()); e.setPlayConfigDetails(2, 2, 48000, 512); e.prepareToPlay(48000, 512);
  check(e.info[0].takes >= 2 && e.info[3].takes >= 1, "riprese salvate nel progetto");
  return fails;
}
