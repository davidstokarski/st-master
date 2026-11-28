#pragma once
#include "Blocks.h"

namespace stmaster::dsp
{

/** Loudness metering after ITU-R BS.1770-4 / EBU R 128 and EBU Tech 3342 (loudness range).

    Audio thread: `push()` K-weights the output, sums 100 ms blocks of mean-square power into a lock-free FIFO and keeps
    the true-peak maximum (4x interpolation). Message thread: `poll()` turns the blocks into momentary (400 ms),
    short-term (3 s), gated integrated loudness, loudness range and true peak. `reset()` (message thread) starts a fresh
    measurement; the audio side picks it up at its next block. */
class LoudnessMeter
{
public:
    void prepare (double sampleRate, int numChannels);

    // ---- audio thread ----
    void push (const float* const* io, int numChannels, int n) noexcept;

    // ---- message thread ----
    /** Consumes new blocks; returns true if a reading changed. */
    bool poll();
    void reset();

    static constexpr float silence = -100.0f;
    float getMomentary() const noexcept { return momentary; }
    float getShortTerm() const noexcept { return shortTerm; }
    float getIntegrated() const noexcept { return integrated; }
    float getRange() const noexcept { return range; }
    float getTruePeakDb() const noexcept { return truePeakDb; }
    /** Seconds of audio measured since the last reset. */
    double getSeconds() const noexcept { return (double) blocks * 0.1; }

    /** For tests: blocks the FIFO holds that poll() hasn't read. */
    int getPendingBlocks() const noexcept { return fifo.getNumReady(); }

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        std::array<double, 2> z1 {}, z2 {};
        double process (int c, double x) noexcept
        {
            const double y = b0 * x + z1[(size_t) c];
            z1[(size_t) c] = b1 * x - a1 * y + z2[(size_t) c];
            z2[(size_t) c] = b2 * x - a2 * y;
            return y;
        }
        void reset() noexcept { z1.fill (0.0); z2.fill (0.0); }
    };

    Biquad shelf, highPass;
    std::array<TruePeakDetector, 2> tp;
    double sum = 0.0;
    int blockLength = 4800, inBlock = 0, channels = 2;
    float blockPeak = 0.0f;
    std::atomic<bool> resetRequest { false };

    // FIFO of 100 ms blocks: mean-square power (summed over channels) and the block's true peak
    juce::AbstractFifo fifo { 1 << 14 };
    std::vector<float> fifoPower, fifoPeak;

    // message side
    static constexpr int numBins = 1000;       // 0.1 LU bins from -70 to +30 LUFS
    std::array<double, 30> recent {};          // last 3 s of block powers
    int recentCount = 0, recentPos = 0;
    std::vector<double> intEnergy, lraEnergy;
    std::vector<uint32_t> intCount, lraCount;
    int64_t blocks = 0;
    float momentary = silence, shortTerm = silence, integrated = silence, range = 0.0f, truePeakDb = silence;

    static int binFor (double lufs) noexcept;
    static double toLufs (double power) noexcept { return power > 0.0 ? -0.691 + 10.0 * std::log10 (power) : (double) silence; }
    void computeIntegratedAndRange();
};

/** Streaming platforms' playback normalisation (the Loudness Penalty preview). */
struct StreamingService
{
    const char* name;
    float referenceLufs;
    bool turnsUp;      // raises quiet tracks (limited so peaks stay at -1 dBTP)
};
const std::array<StreamingService, 7>& getStreamingServices();
/** The gain (dB) a service applies on playback to a track with this integrated loudness and true peak. */
float penaltyFor (const StreamingService&, float integratedLufs, float truePeakDb) noexcept;

} // namespace stmaster::dsp
