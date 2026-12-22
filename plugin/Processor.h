#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <mutex>
#include "../engine/looper.hpp"

constexpr int FIRST_TAKE = ll::TRACKS * 5 + 3;                      // 5 comandi per traccia + stop/play/cancella tutti
constexpr int NUM_ACTIONS = FIRST_TAKE + ll::TRACKS * ll::MAX_TAKES;   // + scelta delle riprese
static_assert(NUM_ACTIONS <= 64);
constexpr int PEAKS = 160;

class Processor final : public juce::AudioProcessor {
public:
  Processor();
  void prepareToPlay(double sampleRate, int blockSize) override;
  void releaseResources() override {}
  bool isBusesLayoutSupported(const BusesLayout&) const override;
  void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
  juce::AudioProcessorEditor* createEditor() override;
  bool hasEditor() const override { return true; }
  const juce::String getName() const override { return "LOOP LAB"; }
  bool acceptsMidi() const override { return true; }
  bool producesMidi() const override { return false; }
  double getTailLengthSeconds() const override { return ll::MAX_SECONDS; }
  int getNumPrograms() override { return 1; }
  int getCurrentProgram() override { return 0; }
  void setCurrentProgram(int) override {}
  const juce::String getProgramName(int) override { return {}; }
  void changeProgramName(int, const juce::String&) override {}
  void getStateInformation(juce::MemoryBlock&) override;
  void setStateInformation(const void*, int) override;

  juce::AudioProcessorValueTreeState state;

  // scambio con l'interfaccia
  std::atomic<uint64_t> actions { 0 };
  std::atomic<int> learning { -1 };
  std::array<std::atomic<int>, NUM_ACTIONS> map;   // -1, oppure 0..127 nota, 128..255 CC
  struct Info { std::atomic<int> state { 0 }; std::atomic<float> progress { 0 }, seconds { 0 }; std::atomic<bool> undo { false }, reversed { false }, current { false }, taking { false }; std::atomic<int> takes { 0 }, sel { 0 }; };
  std::array<Info, ll::TRACKS> info;
  std::atomic<float> beat { 0 }, bpm { 120 }, level { 0 };
  std::atomic<bool> hostPlaying { false }, hostTempo { false };
  std::atomic<uint32_t> version { 0 };
  std::vector<float> peaks(int track);

private:
  struct Saved { std::vector<float> ch[2]; double rate = 48000, beats = 0; bool reversed = false; int takes = 1, sel = 0; };
  void apply(int i, const Saved&);
  void publish();
  void runActions();
  ll::Looper looper;
  juce::SpinLock audioLock;       // l'audio fa solo tryLock
  std::mutex resizeLock;          // protegge la riallocazione dei buffer
  std::array<Saved, ll::TRACKS> pending;
  bool prepared = false;
  std::array<std::atomic<float>*, ll::TRACKS> vol {};
  std::atomic<float> *bars, *quantize, *click, *follow, *monitor, *feedback, *master, *latency, *tempo, *sequence;
  std::vector<float> left, right;
};
