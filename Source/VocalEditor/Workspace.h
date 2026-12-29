#pragma once
#include "Dsp.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

namespace ve
{
/** Nucleo del editor vocal. Se integra en cualquier AudioProcessor:
    prepare() en prepareToPlay, process() en processBlock, save()/load() en el estado.
    ChangeBroadcaster avisa a la interfaz (hilo de mensajes). */
class Workspace : public juce::ChangeBroadcaster,
                  private juce::Timer,
                  private juce::ValueTree::Listener
{
public:
    explicit Workspace (EngineRack = makeDefaultEngines());
    ~Workspace() override;

    void prepare (double sampleRate, int numInputChannels);
    void process (juce::AudioBuffer<float>&, juce::AudioPlayHead*);

    // Todo lo siguiente: solo desde el hilo de mensajes
    juce::Result import (const juce::File&);
    void setMaster (BufferPtr, double sampleRate, double anchorSeconds);
    void startCapture (bool waitForHost);
    void stopCapture();
    bool isCapturing() const           { return capturing.load(); }

    void addRegion (const Region&);
    void runAuto();
    void play();
    void pause()                       { playing = false; }
    void stop()                        { playing = false; position = loopOn ? loopStart.load() : 0.0; }
    void seek (double t)               { position = t; }
    bool isPlaying() const             { return playing.load() || hostPlaying.load(); }
    double getPosition() const         { return position.load(); }

    juce::Result exportWav (const juce::File&) const;
    bool isRendering() const           { return dirty || pool.getNumJobs() > 0 || resultReady.load(); }

    BufferPtr getMaster() const        { return master; }
    double getMasterRate() const       { return masterRate; }
    double getDuration() const         { return master != nullptr ? master->getNumSamples() / masterRate : 0.0; }
    double getAnchor() const           { return anchor.load(); }
    std::shared_ptr<const Rendered> getRendered() const { return published; }

    juce::MemoryBlock save() const;
    void load (const void*, int size); // cualquier hilo

    juce::ValueTree regions { ID::REGIONS };
    juce::UndoManager undo;
    juce::AudioFormatManager formats;

    std::atomic<bool> loopOn { false };
    std::atomic<double> loopStart { 0.0 }, loopEnd { 4.0 }, bpm { 120.0 };
    std::atomic<int> beatsPerBar { 4 };

private:
    class Job;
    void timerCallback() override;
    void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { dirty = true; changed(); }
    void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override             { dirty = true; changed(); }
    void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override      { dirty = true; changed(); }
    void changed()                     { sendChangeMessage(); }
    void apply (const juce::MemoryBlock&);

    const EngineRack rack;
    BufferPtr master;
    double masterRate = 44100, sessionRate = 44100, renderedBpm = 120;
    bool dirty = false;

    juce::SpinLock playLock, captureLock, resultLock;
    std::shared_ptr<const Rendered> playing_, published, result; // playing_ lo lee el hilo de audio
    std::atomic<bool> resultReady { false }, capturing { false }, playing { false }, hostPlaying { false };
    std::atomic<int> generation { 0 };
    std::atomic<double> position { 0.0 }, anchor { 0.0 };

    Buffer captureBuffer;
    std::atomic<int> captured { 0 };
    int inputChannels = 2;
    bool captureNeedsHost = false, captureAnchored = false;
    double captureAnchor = 0;

    juce::CriticalSection stateLock;
    juce::MemoryBlock pendingState;

    juce::ThreadPool pool { juce::ThreadPoolOptions().withNumberOfThreads (1) };
};
}
