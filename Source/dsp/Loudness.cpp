#include "Loudness.h"

namespace stmaster::dsp
{

void LoudnessMeter::prepare (double sampleRate, int numChannels)
{
    channels = juce::jlimit (1, 2, numChannels);
    const double fs = sampleRate > 0.0 ? sampleRate : 48000.0;

    // K-weighting (BS.1770 pre-filter + RLB high-pass), computed for this sample rate
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;
        shelf.buildPlan();
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        highPass.b0 = 1.0; highPass.b1 = -2.0; highPass.b2 = 1.0;
        highPass.a1 = 2.0 * (K * K - 1.0) / a0;
        highPass.a2 = (1.0 - K / Q + K * K) / a0;
        highPass.buildPlan();
    }
    blockLength = juce::jmax (1, juce::roundToInt (fs * 0.1));
    fifoPower.assign ((size_t) fifo.getTotalSize(), 0.0f);
    fifoPeak.assign ((size_t) fifo.getTotalSize(), 0.0f);
    intEnergy.assign (numBins, 0.0);
    lraEnergy.assign (numBins, 0.0);
    intCount.assign (numBins, 0u);
    lraCount.assign (numBins, 0u);
    shelf.reset();
    highPass.reset();
    for (auto& t : tp) t.reset();
    sum = 0.0;
    inBlock = 0;
    blockPeak = 0.0f;
    overallPeak = 0.0f;
    fifo.reset();
    reset();
}

void LoudnessMeter::push (const float* const* io, int numChannels, int n) noexcept
{
    if (resetRequest.exchange (false))
    {
        sum = 0.0;
        inBlock = 0;
        blockPeak = 0.0f;
        overallPeak = 0.0f;
    }
    const int nc = juce::jlimit (1, channels, numChannels);
    for (int done = 0; done < n;)
    {
        const int num = juce::jmin (n - done, blockLength - inBlock, 64);

        // both weighting filters on both channels via precomputed 4-step BlockSectionPlan on L1-resident Double2 tile
        {
            using namespace st::dsp;
            alignas (16) Double2 tile[64];
            const float* l = io[0] + done;
            const float* r = nc > 1 ? io[1] + done : nullptr;
            if (r != nullptr)
            {
                int i = 0;
                for (; i + 4 <= num; i += 4)
                {
                    Double2 l01, l23, r01, r23;
                    widen (load4 (l + i), l01, l23);
                    widen (load4 (r + i), r01, r23);
                    tile[i]     = zipLow  (l01, r01);
                    tile[i + 1] = zipHigh (l01, r01);
                    tile[i + 2] = zipLow  (l23, r23);
                    tile[i + 3] = zipHigh (l23, r23);
                }
                for (; i < num; ++i) tile[i] = pair ((double) l[i], (double) r[i]);
            }
            else
            {
                for (int i = 0; i < num; ++i) tile[i] = pair ((double) l[i], 0.0);
            }
            shelf.plan.processDouble2 (shelf.z1, shelf.z2, tile, num);
            highPass.plan.processDouble2 (highPass.z1, highPass.z2, tile, num);
            Double2 p0 = pair (0.0), p1 = pair (0.0), p2 = pair (0.0), p3 = pair (0.0);
            int i = 0;
            for (; i + 4 <= num; i += 4)
            {
                p0 += tile[i] * tile[i];
                p1 += tile[i + 1] * tile[i + 1];
                p2 += tile[i + 2] * tile[i + 2];
                p3 += tile[i + 3] * tile[i + 3];
            }
            Double2 power = (p0 + p1) + (p2 + p3);
            for (; i < num; ++i) power += tile[i] * tile[i];
            sum += first (power) + second (power);
        }
        for (int c = 0; c < nc; ++c)
        {
            float peaks[64];
            // poll() takes the running max across all blocks, so only peaks above overallPeak can affect truePeakDb.
            tp[(size_t) c].process (io[c] + done, peaks, num, overallPeak);
            const float pk = st::dsp::peakOf (peaks, num);
            if (pk > blockPeak) blockPeak = pk;
            if (pk > overallPeak) overallPeak = pk;
        }
        done += num;
        inBlock += num;
        if (inBlock >= blockLength)
        {
            int s1, n1, s2, n2;
            fifo.prepareToWrite (1, s1, n1, s2, n2);
            if (n1 > 0)
            {
                fifoPower[(size_t) s1] = (float) (sum / blockLength);
                fifoPeak[(size_t) s1] = blockPeak;
                fifo.finishedWrite (1);
            }
            sum = 0.0;
            inBlock = 0;
            blockPeak = 0.0f;
        }
    }
}

int LoudnessMeter::binFor (double lufs) noexcept
{
    // limited before it becomes an int: an infinite or not-a-number level has no int (the same bins for every finite one)
    const double bin = std::floor ((lufs + 70.0) * 10.0);
    if (! (bin > 0.0)) return 0;
    return bin >= (double) (numBins - 1) ? numBins - 1 : (int) bin;
}

void LoudnessMeter::reset()
{
    // drop what is queued, then let the audio side restart its block
    int s1, n1, s2, n2;
    fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
    fifo.finishedRead (n1 + n2);
    resetRequest = true;
    recent.fill (0.0);
    recentCount = recentPos = 0;
    std::fill (intEnergy.begin(), intEnergy.end(), 0.0);
    std::fill (lraEnergy.begin(), lraEnergy.end(), 0.0);
    std::fill (intCount.begin(), intCount.end(), 0u);
    std::fill (lraCount.begin(), lraCount.end(), 0u);
    blocks = 0;
    momentary = shortTerm = integrated = truePeakDb = silence;
    range = 0.0f;
}

bool LoudnessMeter::poll()
{
    int s1, n1, s2, n2;
    const int ready = fifo.getNumReady();
    if (ready == 0) return false;
    fifo.prepareToRead (ready, s1, n1, s2, n2);

    auto take = [this] (int start, int count)
    {
        for (int k = 0; k < count; ++k)
        {
            const double p = fifoPower[(size_t) (start + k)];
            truePeakDb = juce::jmax (truePeakDb, juce::Decibels::gainToDecibels (fifoPeak[(size_t) (start + k)], silence));
            recent[(size_t) recentPos] = p;
            recentPos = (recentPos + 1) % (int) recent.size();
            recentCount = juce::jmin (recentCount + 1, (int) recent.size());
            ++blocks;

            // momentary: the last 4 blocks (400 ms, 75 % overlap) -> integrated histogram
            if (recentCount >= 4)
            {
                double m = 0.0;
                for (int j = 1; j <= 4; ++j) m += recent[(size_t) ((recentPos - j + 30) % 30)];
                m *= 0.25;
                const double l = toLufs (m);
                if (l >= -70.0) { const int b = binFor (l); intEnergy[(size_t) b] += m; ++intCount[(size_t) b]; }
            }
            // short-term: the last 30 blocks (3 s) -> loudness range histogram
            if (recentCount >= 30)
            {
                double st = 0.0;
                for (double v : recent) st += v;
                st /= 30.0;
                const double l = toLufs (st);
                if (l >= -70.0) { const int b = binFor (l); lraEnergy[(size_t) b] += st; ++lraCount[(size_t) b]; }
            }
        }
    };
    take (s1, n1);
    take (s2, n2);
    fifo.finishedRead (n1 + n2);

    auto meanOfLast = [this] (int count)
    {
        if (recentCount < count) return (double) -1.0;
        double m = 0.0;
        for (int j = 1; j <= count; ++j) m += recent[(size_t) ((recentPos - j + 30) % 30)];
        return m / count;
    };
    const double m4 = meanOfLast (4), m30 = meanOfLast (30);
    momentary = m4 < 0.0 ? silence : (float) juce::jmax ((double) silence, toLufs (m4));
    shortTerm = m30 < 0.0 ? (recentCount > 0 ? (float) juce::jmax ((double) silence, toLufs (meanOfLast (recentCount))) : silence)
                          : (float) juce::jmax ((double) silence, toLufs (m30));
    computeIntegratedAndRange();
    return true;
}

void LoudnessMeter::computeIntegratedAndRange()
{
    // integrated: absolute gate -70 LUFS, relative gate 10 LU below the mean of what passed it
    {
        double e = 0.0; uint64_t n = 0;
        for (int b = 0; b < numBins; ++b) { e += intEnergy[(size_t) b]; n += intCount[(size_t) b]; }
        if (n == 0) integrated = silence;
        else
        {
            const double gate = toLufs (e / (double) n) - 10.0;
            const int from = binFor (gate);
            double e2 = 0.0; uint64_t n2 = 0;
            for (int b = from; b < numBins; ++b) { e2 += intEnergy[(size_t) b]; n2 += intCount[(size_t) b]; }
            integrated = n2 > 0 ? (float) toLufs (e2 / (double) n2) : silence;
        }
    }
    // loudness range: short-term values, relative gate 20 LU, 10th to 95th percentile
    {
        double e = 0.0; uint64_t n = 0;
        for (int b = 0; b < numBins; ++b) { e += lraEnergy[(size_t) b]; n += lraCount[(size_t) b]; }
        if (n == 0) { range = 0.0f; return; }
        const double gate = toLufs (e / (double) n) - 20.0;
        const int from = binFor (gate);
        uint64_t total = 0;
        for (int b = from; b < numBins; ++b) total += lraCount[(size_t) b];
        if (total == 0) { range = 0.0f; return; }
        auto percentile = [&] (double q)
        {
            const auto target = (uint64_t) std::ceil (q * (double) total);
            uint64_t acc = 0;
            for (int b = from; b < numBins; ++b)
            {
                acc += lraCount[(size_t) b];
                if (acc >= juce::jmax ((uint64_t) 1, target)) return -70.0 + (b + 0.5) * 0.1;
            }
            return -70.0 + (numBins - 0.5) * 0.1;
        };
        range = (float) juce::jmax (0.0, percentile (0.95) - percentile (0.10));
    }
}

//==============================================================================
const std::array<StreamingService, 7>& getStreamingServices()
{
    static const std::array<StreamingService, 7> services {{
        { "Spotify", -14.0f, true }, { "Apple Music", -16.0f, false }, { "YouTube", -14.0f, false },
        { "Tidal", -14.0f, false }, { "Amazon Music", -14.0f, false }, { "Deezer", -15.0f, false },
        { "SoundCloud", -13.0f, false } }};
    return services;
}

float penaltyFor (const StreamingService& s, float integratedLufs, float truePeakDb) noexcept
{
    const float g = s.referenceLufs - integratedLufs;
    if (g <= 0.0f) return g;
    if (! s.turnsUp) return 0.0f;
    return juce::jmax (0.0f, juce::jmin (g, -1.0f - truePeakDb));   // turned up only as far as -1 dBTP allows
}

} // namespace stmaster::dsp
