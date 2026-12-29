#include "VocalEditor/EditorView.h"

/** Host minimo. En EfxBundlePro: anada ve::Workspace como miembro de su processor
    y llame a workspace.process() ANTES de su cadena de efectos actual. */
class EfxProcessor : public juce::AudioProcessor
{
public:
    EfxProcessor() : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

    const juce::String getName() const override        { return "EfxBundlePro"; }
    void prepareToPlay (double sr, int) override       { workspace.prepare (sr, getTotalNumInputChannels()); }
    void releaseResources() override                   { workspace.pause(); }

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto out = l.getMainOutputChannelSet();
        return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
               && l.getMainInputChannelSet() == out;
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        workspace.process (buffer, getPlayHead());
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                    { return true; }
    bool acceptsMidi() const override                  { return false; }
    bool producesMidi() const override                 { return false; }
    double getTailLengthSeconds() const override       { return 4.0; }
    int getNumPrograms() override                      { return 1; }
    int getCurrentProgram() override                   { return 0; }
    void setCurrentProgram (int) override              {}
    const juce::String getProgramName (int) override   { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& d) override       { d = workspace.save(); }
    void setStateInformation (const void* d, int size) override    { workspace.load (d, size); }

    ve::Workspace workspace;
};

class EfxEditor : public juce::AudioProcessorEditor, public juce::DragAndDropContainer
{
public:
    explicit EfxEditor (EfxProcessor& p)
        : AudioProcessorEditor (p),
          view (p.workspace, p.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        addAndMakeVisible (view);
        setResizable (true, true);
        setResizeLimits (940, 480, 2400, 1400);
        setSize (1100, 640);
    }
    void resized() override { view.setBounds (getLocalBounds()); }

private:
    ve::EditorView view;
};

juce::AudioProcessorEditor* EfxProcessor::createEditor() { return new EfxEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new EfxProcessor(); }
