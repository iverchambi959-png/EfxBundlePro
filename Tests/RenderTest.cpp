#include "../Source/VocalEditor/Dsp.h"
#include <iostream>

#define CHECK(x) if (! (x)) { std::cerr << "FALLO: " #x " linea " << __LINE__ << '\n'; return 1; }

int main()
{
    using namespace ve;
    const double sr = 48000;
    Buffer master (1, (int) sr * 3);
    master.clear();
    for (int i = (int) sr / 2; i < (int) sr * 2; ++i) master.setSample (0, i, 0.5f * std::sin (0.03f * (float) i));
    Buffer original;
    original.makeCopyOf (master);
    const auto rack = makeDefaultEngines();
    auto never = [] { return false; };

    for (int f = 0; f < numFx; ++f)
    {
        juce::ValueTree regions (ID::REGIONS);
        regions.appendChild (Region::withDefaults ((Fx) f, 0.5, 0.5).toTree(), nullptr);
        auto out = render (master, sr, regions, 44100, 120, rack, never);
        CHECK (out != nullptr && out->audio.getNumSamples() >= 3 * 44100 - 2)
        CHECK (std::isfinite (out->audio.getMagnitude (0, out->audio.getNumSamples())))
    }

    juce::ValueTree regions (ID::REGIONS);
    auto swell = Region::withDefaults (Fx::reverse, 0.5, 0.4);
    swell.p[0] = 1000;
    regions.appendChild (swell.toTree(), nullptr);
    auto out = render (master, sr, regions, sr, 120, rack, never);
    CHECK (std::abs (out->leadIn - 0.5) < 0.001)                              // 1 s antes de 0,5 s
    CHECK (out->audio.getMagnitude (0, (int) (0.9 * sr), (int) (0.09 * sr)) > 0.001f) // hay pre-audio
    CHECK (std::abs (out->audio.getSample (0, (int) (1.5 * sr)) - master.getSample (0, (int) sr)) < 1.0e-5f)

    for (int i = 0; i < master.getNumSamples(); ++i) CHECK (master.getSample (0, i) == original.getSample (0, i))
    CHECK (analyse (master, sr, 120).size() >= 2)
    std::cout << "OK\n";
    return 0;
}
