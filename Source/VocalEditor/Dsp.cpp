#include "Dsp.h"

namespace ve
{
const FxInfo& info (Fx fx)
{
    static const std::array<FxInfo, numFx> table {{
        { "Reverse", 0xff9b59b6, {{ { "Pre-audio ms", 0, 3000, 0 }, { "Cola", 0, 1, 0.6 }, { "", 0, 1, 0 } }}, 2 },
        { "Delay",   0xff3498db, {{ { "Tiempo (beats)", 0.125, 2, 0.5 }, { "Feedback", 0, 0.9, 0.4 }, { "Tono Hz", 500, 16000, 5000 } }}, 3 },
        { "Tape",    0xffe67e22, {{ { "Curva stop", 0.5, 4, 1.5 }, { "Drive", 1, 8, 2 }, { "", 0, 1, 0 } }}, 2 },
        { "Stutter", 0xffe74c3c, {{ { "Division (beats)", 0.0625, 1, 0.25 }, { "Gate", 0.1, 1, 0.8 }, { "", 0, 1, 0 } }}, 2 },
        { "Reverb",  0xff2ecc71, {{ { "Sala", 0, 1, 0.7 }, { "Damping", 0, 1, 0.4 }, { "Pre-swell ms", 0, 3000, 0 } }}, 3 },
        { "Pan",     0xff1abc9c, {{ { "Pan", -1, 1, 0 }, { "Ciclo (beats)", 0.25, 4, 1 }, { "Auto-pan", 0, 1, 0.8 } }}, 3 },
        { "Filter",  0xfff1c40f, {{ { "Corte Hz", 80, 18000, 1200 }, { "Resonancia", 0.3, 8, 0.7 }, { "LP / HP / BP", 0, 2, 0 } }}, 3 } }};
    return table[(size_t) juce::jlimit (0, numFx - 1, (int) fx)];
}

Region Region::withDefaults (Fx f, double s, double len)
{
    Region r;
    r.fx = f; r.start = s; r.length = len;
    for (size_t i = 0; i < 3; ++i) r.p[i] = info (f).params[i].def;
    r.mix = (f == Fx::delay || f == Fx::reverb) ? 0.5 : 1.0;
    return r;
}

Region Region::from (const juce::ValueTree& t)
{
    Region r;
    r.fx = (Fx) juce::jlimit (0, numFx - 1, (int) t[ID::fx]);
    r.start = t[ID::start]; r.length = t[ID::length]; r.offset = t[ID::offset]; r.mix = t[ID::mix];
    r.p = { (double) t[ID::p1], (double) t[ID::p2], (double) t[ID::p3] };
    r.suggested = t[ID::suggested];
    return r;
}

juce::ValueTree Region::toTree() const
{
    return { ID::REGION, { { ID::fx, (int) fx }, { ID::start, start }, { ID::length, length }, { ID::offset, offset },
                           { ID::mix, mix }, { ID::p1, p[0] }, { ID::p2, p[1] }, { ID::p3, p[2] },
                           { ID::suggested, suggested } } };
}

namespace
{
Buffer withTail (const Buffer& dry, double seconds, double sr)
{
    Buffer out (dry.getNumChannels(), dry.getNumSamples() + (int) (seconds * sr));
    out.clear();
    for (int c = 0; c < dry.getNumChannels(); ++c) out.copyFrom (c, 0, dry, c, 0, dry.getNumSamples());
    return out;
}

Buffer reversed (const Buffer& in)
{
    Buffer out;
    out.makeCopyOf (in);
    out.reverse (0, out.getNumSamples());
    return out;
}

Buffer reverbWet (const Buffer& dry, double room, double damping, double sr, double minTail = 0)
{
    auto out = withTail (dry, juce::jmax (minTail, 0.5 + 3.0 * room), sr);
    juce::Reverb reverb;
    reverb.setSampleRate (sr);
    reverb.setParameters ({ (float) room, (float) damping, 0.33f, 0.0f, 1.0f, 0.0f });
    if (out.getNumChannels() > 1)
        reverb.processStereo (out.getWritePointer (0), out.getWritePointer (1), out.getNumSamples());
    else
        reverb.processMono (out.getWritePointer (0), out.getNumSamples());
    return out;
}

void fadeEdges (Buffer& b, double sr)
{
    const int n = juce::jmin ((int) (0.005 * sr), b.getNumSamples() / 2);
    if (n < 1) return;
    b.applyGainRamp (0, n, 0.0f, 1.0f);
    b.applyGainRamp (b.getNumSamples() - n, n, 1.0f, 0.0f);
}
}

EngineRack makeDefaultEngines()
{
    EngineRack rack;

    rack[(int) Fx::reverse] = [] (const Buffer& dry, const Region&, double, double) { return reversed (dry); };

    rack[(int) Fx::delay] = [] (const Buffer& dry, const Region& r, double sr, double bpm)
    {
        const int d = juce::jmax (1, (int) (r.p[0] * 60.0 / bpm * sr));
        const float fb = (float) juce::jlimit (0.0, 0.9, r.p[1]);
        const int repeats = fb > 0.001f ? juce::jlimit (1, 24, (int) std::ceil (std::log (0.01f) / std::log (fb))) : 1;
        const auto in = withTail (dry, repeats * d / sr, sr);
        Buffer out (in.getNumChannels(), in.getNumSamples());
        out.clear();
        const float a = 1.0f - (float) std::exp (-juce::MathConstants<double>::twoPi * juce::jmin (r.p[2], sr * 0.45) / sr);

        for (int c = 0; c < out.getNumChannels(); ++c)
        {
            float lp = 0;
            auto* o = out.getWritePointer (c);
            auto* x = in.getReadPointer (c);
            for (int i = d; i < out.getNumSamples(); ++i)
            {
                lp += a * (x[i - d] + fb * o[i - d] - lp);
                o[i] = lp;
            }
        }
        return out;
    };

    rack[(int) Fx::tape] = [] (const Buffer& dry, const Region& r, double, double)
    {
        Buffer out (dry.getNumChannels(), dry.getNumSamples());
        const int n = dry.getNumSamples();
        const float drive = (float) r.p[1], norm = 1.0f / std::tanh (drive);

        for (int c = 0; c < out.getNumChannels(); ++c)
        {
            auto* x = dry.getReadPointer (c);
            auto* o = out.getWritePointer (c);
            double pos = 0;
            for (int i = 0; i < n; ++i)
            {
                const double speed = 1.0 - std::pow ((double) i / n, r.p[0]); // 1 -> 0
                const int j = juce::jmin ((int) pos, n - 1), k = juce::jmin (j + 1, n - 1);
                const float s = x[j] + (float) (pos - j) * (x[k] - x[j]);
                o[i] = std::tanh (drive * s) * norm * (float) juce::jmin (1.0, speed * 8.0);
                pos += speed;
            }
        }
        return out;
    };

    rack[(int) Fx::stutter] = [] (const Buffer& dry, const Region& r, double sr, double bpm)
    {
        const int slice = juce::jlimit (1, juce::jmax (1, dry.getNumSamples()), (int) (r.p[0] * 60.0 / bpm * sr));
        const int gate = juce::jmax (1, (int) (slice * r.p[1]));
        const int fade = juce::jmax (1, juce::jmin (gate / 4, (int) (0.003 * sr)));
        Buffer out (dry.getNumChannels(), dry.getNumSamples());

        for (int c = 0; c < out.getNumChannels(); ++c)
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                const int q = i % slice;
                const float g = q >= gate ? 0.0f : juce::jmin (1.0f, (float) q / fade, (float) (gate - q) / fade);
                out.setSample (c, i, dry.getSample (c, q) * g);
            }
        return out;
    };

    rack[(int) Fx::reverb] = [] (const Buffer& dry, const Region& r, double sr, double)
    {
        return reverbWet (dry, r.p[0], r.p[1], sr);
    };

    rack[(int) Fx::pan] = [] (const Buffer& dry, const Region& r, double sr, double bpm)
    {
        Buffer out (2, dry.getNumSamples());
        const double cycle = r.p[1] * 60.0 / bpm * sr;
        for (int i = 0; i < dry.getNumSamples(); ++i)
        {
            const double pan = juce::jlimit (-1.0, 1.0, r.p[0] + r.p[2] * std::sin (juce::MathConstants<double>::twoPi * i / cycle));
            out.setSample (0, i, dry.getSample (0, i) * (float) juce::jmin (1.0, 1.0 - pan));
            out.setSample (1, i, dry.getSample (dry.getNumChannels() - 1, i) * (float) juce::jmin (1.0, 1.0 + pan));
        }
        return out;
    };

    rack[(int) Fx::filter] = [] (const Buffer& dry, const Region& r, double sr, double)
    {
        Buffer out;
        out.makeCopyOf (dry);
        juce::dsp::StateVariableTPTFilter<float> f;
        f.prepare ({ sr, (juce::uint32) juce::jmax (1, out.getNumSamples()), (juce::uint32) out.getNumChannels() });
        using T = juce::dsp::StateVariableTPTFilterType;
        const int type = juce::roundToInt (r.p[2]);
        f.setType (type == 1 ? T::highpass : type == 2 ? T::bandpass : T::lowpass);
        f.setCutoffFrequency ((float) juce::jmin (r.p[0], sr * 0.45));
        f.setResonance ((float) r.p[1]);
        juce::dsp::AudioBlock<float> block (out);
        f.process (juce::dsp::ProcessContextReplacing<float> (block));
        return out;
    };
    return rack;
}

std::shared_ptr<const Rendered> render (const Buffer& master, double masterRate, const juce::ValueTree& regions,
                                        double targetRate, double bpm, const EngineRack& rack,
                                        const std::function<bool()>& shouldExit)
{
    // 1. Copia estereo del original a la frecuencia de la sesion
    const double ratio = masterRate / targetRate;
    const int n = master.getNumChannels() > 0 ? (int) (master.getNumSamples() / ratio) : 0;
    Buffer base (2, n);
    for (int c = 0; c < 2 && n > 0; ++c)
    {
        const int src = juce::jmin (c, master.getNumChannels() - 1);
        if (juce::approximatelyEqual (ratio, 1.0))
            base.copyFrom (c, 0, master, src, 0, n);
        else
        {
            juce::LagrangeInterpolator interp;
            interp.process (ratio, master.getReadPointer (src), base.getWritePointer (c), n, master.getNumSamples(), 0);
        }
    }

    struct Layer { Buffer wet; juce::int64 at; float gain; };
    std::vector<Layer> layers;
    std::vector<float> dryGain ((size_t) n, 1.0f);

    for (const auto& tree : regions)
    {
        if (shouldExit()) return {};
        const auto r = Region::from (tree);
        if (r.suggested) continue;

        const int s = juce::jlimit (0, n, (int) (r.start * targetRate));
        const int len = juce::jlimit (0, n - s, (int) (r.length * targetRate));
        if (len < 16) continue;

        Buffer dry (2, len);
        for (int c = 0; c < 2; ++c) dry.copyFrom (c, 0, base, c, s, len);

        const double preMs = r.fx == Fx::reverse ? r.p[0] : r.fx == Fx::reverb ? r.p[2] : 0.0;
        juce::int64 at = s + (juce::int64) std::llround (r.offset * targetRate);
        Buffer wet;

        if (preMs >= 1.0)
        {
            // Swell: invertir -> reverb -> invertir. Termina justo donde empieza la region.
            auto tail = reverbWet (reversed (dry), r.fx == Fx::reverb ? r.p[0] : r.p[1], 0.4, targetRate, preMs * 0.001);
            const int pre = juce::jmin ((int) (preMs * 0.001 * targetRate), tail.getNumSamples() - len);
            wet.setSize (2, pre);
            for (int c = 0; c < 2; ++c) wet.copyFrom (c, 0, tail, c, len, pre);
            wet.reverse (0, pre);
            at -= pre;
        }
        else
        {
            wet = rack[(size_t) r.fx] (dry, r, targetRate, bpm);

            if (r.fx != Fx::delay && r.fx != Fx::reverb) // efectos de insercion: sustituyen al seco
            {
                const int fade = juce::jmax (1, juce::jmin (len / 4, (int) (0.005 * targetRate)));
                for (int i = 0; i < len; ++i)
                    dryGain[(size_t) (s + i)] *= 1.0f - (float) r.mix * juce::jmin (1.0f, (float) i / fade, (float) (len - i) / fade);
            }
        }
        fadeEdges (wet, targetRate);
        layers.push_back ({ std::move (wet), at, (float) r.mix });
    }

    juce::int64 first = 0, last = n;
    for (auto& l : layers)
    {
        first = juce::jmin (first, l.at);
        last = juce::jmax (last, l.at + l.wet.getNumSamples());
    }

    auto out = std::make_shared<Rendered>();
    out->sampleRate = targetRate;
    out->leadIn = (double) -first / targetRate;
    out->audio.setSize (2, (int) (last - first));
    out->audio.clear();

    for (int c = 0; c < 2; ++c)
    {
        auto* o = out->audio.getWritePointer (c) - first;
        for (int i = 0; i < n; ++i) o[i] = base.getSample (c, i) * dryGain[(size_t) i];
        for (auto& l : layers)
            out->audio.addFrom (c, (int) (l.at - first), l.wet, juce::jmin (c, l.wet.getNumChannels() - 1),
                                0, l.wet.getNumSamples(), l.gain);
    }
    return out;
}

std::vector<Region> analyse (const Buffer& b, double sr, double bpm)
{
    std::vector<Region> result;
    const int hop = juce::jmax (1, (int) (0.01 * sr)), frames = b.getNumSamples() / hop;
    if (frames < 10 || b.getNumChannels() == 0) return result;

    std::vector<float> db ((size_t) frames);
    float peak = -120.0f;
    for (int f = 0; f < frames; ++f)
    {
        float rms = 0;
        for (int c = 0; c < b.getNumChannels(); ++c) rms = juce::jmax (rms, b.getRMSLevel (c, f * hop, hop));
        db[(size_t) f] = juce::Decibels::gainToDecibels (rms, -120.0f);
        peak = juce::jmax (peak, db[(size_t) f]);
    }
    const float threshold = juce::jmax (-55.0f, peak - 32.0f);

    std::vector<std::pair<int, int>> phrases; // [inicio, fin) en tramas; pausas < 250 ms se unen
    for (int f = 0; f < frames; ++f)
        if (db[(size_t) f] > threshold)
        {
            if (! phrases.empty() && f - phrases.back().second < 25) phrases.back().second = f + 1;
            else phrases.push_back ({ f, f + 1 });
        }

    const double beat = 60.0 / bpm, total = b.getNumSamples() / sr;
    auto add = [&] (Fx fx, double start, double length)
    {
        auto r = Region::withDefaults (fx, juce::jmax (0.0, start), length);
        r.length = juce::jmin (length, total - r.start);
        r.suggested = true;
        if (fx == Fx::reverse) r.p[0] = beat * 1000.0;
        result.push_back (r);
    };

    int index = 0;
    for (auto [from, to] : phrases)
    {
        const double start = from * 0.01, end = to * 0.01;
        if (end - start < 0.2) continue;
        add (Fx::reverse, start, juce::jmin (0.4, end - start));
        const double tail = juce::jmin (beat * 0.5, (end - start) * 0.4);
        add (index++ % 2 == 0 ? Fx::delay : Fx::reverb, end - tail, tail);

        for (int f = from + 40; f < to - 60; ++f) // primer transiente interno claro
            if (db[(size_t) f] - db[(size_t) f - 3] > 9.0f && db[(size_t) f] > threshold + 6.0f)
            {
                add (Fx::stutter, f * 0.01, beat * 0.5);
                break;
            }
    }
    return result;
}
}
