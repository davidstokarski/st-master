#include "FactoryPresets.h"
#include "Params.h"

namespace stmaster
{

void registerFactoryPresets (st::PresetManager& pm)
{
    using namespace ids;
    using Values = std::vector<std::pair<juce::String, float>>;
    auto add = [&pm] (const char* name, const char* category, const Values& v) { pm.addFactoryPreset (name, category, v); };

    add ("Init", "Basics", {});

    // Masters: the threshold is only a starting point (Global Lock keeps yours)
    add ("Balanced Master", "Master", { { threshold, -3.0f }, { balance, 50.0f } });
    add ("Loud & Punchy", "Master", { { threshold, -5.0f }, { balance, 72.0f }, { release, 0.12f } });
    add ("Open & Transparent", "Master", { { threshold, -2.0f }, { balance, 30.0f }, { smooth, 0.25f }, { release, 0.25f },
                                           { sustainLink, 60.0f }, { transientLink, 20.0f }, { linkLock, 0.0f } });
    add ("Dense Modern", "Master", { { threshold, -7.0f }, { balance, 62.0f }, { release, 0.10f }, { sustainLink, 50.0f },
                                     { transientLink, 50.0f } });
    add ("Heavy Guitars", "Master", { { threshold, -6.0f }, { balance, 80.0f }, { smooth, 0.12f }, { release, 0.12f } });
    add ("Bass-Heavy Club", "Master", { { threshold, -5.0f }, { balance, 40.0f }, { release, 0.35f }, { sustainLink, 80.0f },
                                        { transientLink, 30.0f }, { linkLock, 0.0f } });
    add ("Acoustic & Jazz", "Master", { { threshold, -1.5f }, { balance, 12.0f }, { smooth, 0.4f }, { release, 0.40f },
                                        { sustainLink, 100.0f }, { transientLink, 100.0f } });
    add ("Pure Limiter", "Master", { { threshold, -3.0f }, { balance, 0.0f }, { release, 0.30f }, { sustainLink, 100.0f },
                                     { transientLink, 100.0f } });
    add ("Pure Clipper", "Master", { { threshold, -2.0f }, { balance, 100.0f } });
    add ("Soft Clipper", "Master", { { threshold, -3.0f }, { balance, 100.0f }, { smooth, 0.9f } });

    // Buses and tracks: 1:1 so only the peaks change
    add ("Drum Bus Peak Trim", "Bus", { { threshold, -3.0f }, { balance, 90.0f }, { unityGain, 1.0f } });
    add ("Snare Tamer", "Bus", { { threshold, -4.0f }, { balance, 65.0f }, { smooth, 0.2f }, { unityGain, 1.0f } });
    add ("Vocal Peak Catcher", "Bus", { { threshold, -4.0f }, { balance, 20.0f }, { release, 0.40f }, { smooth, 0.5f },
                                        { unityGain, 1.0f } });
    add ("Bus Safety Ceiling", "Bus", { { threshold, -1.0f }, { balance, 0.0f }, { unityGain, 1.0f }, { sustainLink, 100.0f },
                                        { transientLink, 100.0f } });

    // Delivery: these set the output stage (turn Global Lock off to load it)
    add ("Streaming -1 dBTP", "Delivery", { { threshold, -4.0f }, { balance, 50.0f }, { output, -1.0f }, { truePeak, 1.0f },
                                            { oversampling, 2.0f }, { dither, 5.0f } });
    add ("CD 16-bit", "Delivery", { { threshold, -4.0f }, { balance, 50.0f }, { output, -0.3f }, { truePeak, 1.0f },
                                    { dither, 1.0f }, { noiseShaping, 2.0f } });
    add ("Broadcast R128", "Delivery", { { threshold, -2.0f }, { balance, 25.0f }, { output, -1.0f }, { truePeak, 1.0f } });
}

} // namespace stmaster
