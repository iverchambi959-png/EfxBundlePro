#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace ve
{
using Buffer = juce::AudioBuffer<float>;
using BufferPtr = std::shared_ptr<const Buffer>;

enum class Fx { reverse, delay, tape, stutter, reverb, pan, filter };
constexpr int numFx = 7;

struct ParamSpec { const char* name; double min, max, def; };
struct FxInfo { const char* name; juce::uint32 colour; std::array<ParamSpec, 3> params; int numParams; };
const FxInfo& info (Fx);

namespace ID
{
#define VE_ID(n) inline const juce::Identifier n { #n };
    VE_ID (REGIONS) VE_ID (REGION) VE_ID (fx) VE_ID (start) VE_ID (length) VE_ID (offset)
    VE_ID (mix) VE_ID (p1) VE_ID (p2) VE_ID (p3) VE_ID (suggested)
#undef VE_ID
}

struct Region
{
    Fx fx = Fx::reverse;
    double start = 0, length = 0.5, offset = 0, mix = 1.0; // segundos
    std::array<double, 3> p {};
    bool suggested = false;

    static Region withDefaults (Fx, double start, double length);
    static Region from (const juce::ValueTree&);
    juce::ValueTree toTree() const;
};

/** Motor offline: recibe el fragmento seco y devuelve solo la senal procesada (puede incluir cola).
    Para usar los DSP existentes del plugin, sustituya la entrada correspondiente del rack.
    Se llama desde un hilo secundario: cada llamada debe crear o reiniciar su propio estado. */
using Engine = std::function<Buffer (const Buffer& dry, const Region&, double sampleRate, double bpm)>;
using EngineRack = std::array<Engine, numFx>;
EngineRack makeDefaultEngines();

struct Rendered
{
    Buffer audio;
    double leadIn = 0;   // segundos de pre-audio anteriores al tiempo 0
    double sampleRate = 44100;
};

/** master nunca se modifica. shouldExit permite cancelar un render obsoleto. */
std::shared_ptr<const Rendered> render (const Buffer& master, double masterRate, const juce::ValueTree& regions,
                                        double targetRate, double bpm, const EngineRack&,
                                        const std::function<bool()>& shouldExit);

/** Devuelve sugerencias (suggested = true) a partir de la envolvente RMS. */
std::vector<Region> analyse (const Buffer&, double sampleRate, double bpm);
}
