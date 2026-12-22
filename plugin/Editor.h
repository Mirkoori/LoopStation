#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "Processor.h"

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
  explicit Editor(Processor&);
  ~Editor() override { stopTimer(); processor.learning = -1; }
  void resized() override { web.setBounds(getLocalBounds()); }
private:
  void timerCallback() override;
  void handle(const juce::var& message);
  juce::WebBrowserComponent::Options options();

  Processor& processor;
  juce::String lastState;
  uint32_t lastVersion = 0;
  int ticks = 0;
  bool ready = false, redraw = true;
  juce::WebBrowserComponent web;
};
