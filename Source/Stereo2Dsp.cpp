#include "Stereo2Dsp.h"
#include <algorithm>

namespace
{
    // Bass Mono: Butterworth 4. Ordnung = zwei Stufen mit diesen Güten (wie PB Stereo)
    constexpr double bassQ1 = 0.54119610014619698, bassQ2 = 1.3065629648763766;
    constexpr int filterUpdateInterval = 16;   // Koeffizienten beim Verschieben der Trennfrequenzen alle 16 Samples
    constexpr double meterSeconds = 0.3;       // Zeitkonstante von Korrelation und Bandbreite
}

//==============================================================================
std::array<float, 3> Stereo2Dsp::sortedSplits (const Settings& s, double sr)
{
    // Nur die ersten (Bänder - 1) Trennfrequenzen zählen; die übrigen Weichen liegen oben am Rand - ihre Bänder
    // haben dieselbe Breite wie das letzte aktive Band, am Betrag ändern sie also nichts.
    auto hz = s.split;
    const float top = (float) juce::jmin (20000.0, 0.45 * sr);
    const int used = juce::jlimit (1, numBands, s.bands) - 1;
    for (int k = 0; k < 3; ++k)
        hz[(size_t) k] = k < used ? juce::jlimit (20.0f, top, hz[(size_t) k]) : top;
    std::sort (hz.begin(), hz.end());
    return hz;
}

float Stereo2Dsp::bandWidth (const Settings& s, int b)
{
    const int last = juce::jlimit (1, numBands, s.bands) - 1;
    return juce::jlimit (-100.0f, 100.0f, s.width[(size_t) juce::jmin (b, last)]);
}

float Stereo2Dsp::sideGain (const Settings& s, int b)
{
    return 1.0f + juce::jlimit (0.0f, 1.0f, s.amount) * bandWidth (s, b) / 100.0f;
}

bool Stereo2Dsp::isMonoBand (const Settings& s, int b)
{
    return sideGain (s, b) <= 1.0e-6f;
}

void Stereo2Dsp::Edge8::set (Svf::Mode mode, double hz, double sr) noexcept
{
    for (int k = 0; k < 4; ++k)
        stage[k].set (mode, hz, k % 2 == 0 ? bassQ1 : bassQ2, 0.0, sr);
}

bool Stereo2Dsp::isNeutral (const Settings& s)
{
    for (int b = 0; b < numBands; ++b)
        if (sideGain (s, b) != 1.0f)
            return false;
    return s.bassMonoHz <= bassMonoOffHz + 0.01f;
}

//==============================================================================
void Stereo2Dsp::prepare (double sr, int, int)
{
    sampleRate = sr;
    for (auto& f : splitHz)
        f.reset (sr, 0.05);
    bassHz.reset (sr, 0.03);
    for (int b = 0; b < numBands; ++b)
    {
        gain[b].reset (sr, 0.03);
        spreadGain[b].reset (sr, 0.03);
        returnGain[b].reset (sr, 0.03);
        if (b < numEdges)
        {
            monoHp[b].reset (sr, 0.03);
            monoLp[b].reset (sr, 0.03);
        }
        if (gain[b].getTargetValue() == 0.0f && ! gain[b].isSmoothing())
            gain[b].setCurrentAndTargetValue (1.0f);   // erster Aufruf: unverändert
    }
    processed.reset (sr, 0.03);
    bassAmount.reset (sr, 0.03);
    delaySamples.reset (sr, 0.05);

    delayLine.assign ((size_t) (maxSpreadMs * 0.001 * sr) + 8, 0.0f);
    reset();
}

void Stereo2Dsp::reset()
{
    for (auto& f : splitHz)
        f.setCurrentAndTargetValue (f.getTargetValue());
    bassHz.setCurrentAndTargetValue (bassHz.getTargetValue());
    for (int b = 0; b < numBands; ++b)
    {
        gain[b].setCurrentAndTargetValue (gain[b].getTargetValue());
        spreadGain[b].setCurrentAndTargetValue (spreadGain[b].getTargetValue());
        returnGain[b].setCurrentAndTargetValue (returnGain[b].getTargetValue());
    }
    for (int k = 0; k < numEdges; ++k)
    {
        monoHp[k].setCurrentAndTargetValue (monoHp[k].getTargetValue());
        monoLp[k].setCurrentAndTargetValue (monoLp[k].getTargetValue());
        edgeHp[k].reset();
        for (auto& e : edgeLp[k])
            e.reset();
    }
    processed.setCurrentAndTargetValue (processed.getTargetValue());
    bassAmount.setCurrentAndTargetValue (bassAmount.getTargetValue());
    delaySamples.setCurrentAndTargetValue (delaySamples.getTargetValue());

    for (auto* split : { &sideSplit, &spreadSplit, &outMidSplit, &outSideSplit })
        split->reset();
    for (auto& f : bassHp)
        f.reset();
    updateFilters ({ splitHz[0].getCurrentValue(), splitHz[1].getCurrentValue(), splitHz[2].getCurrentValue() });
    bassHp[0].set (Svf::Mode::highpass, bassHz.getCurrentValue(), bassQ1, 0.0, sampleRate);
    bassHp[1].set (Svf::Mode::highpass, bassHz.getCurrentValue(), bassQ2, 0.0, sampleRate);

    std::fill (delayLine.begin(), delayLine.end(), 0.0f);
    delayWrite = 0;

    corrLR = corrLL = corrRR = 0.0;
    energyMid.fill (0.0);
    energySide.fill (0.0);
    peakHold = 0.0f;
    meter.correlation.store (1.0f);
    for (auto& w : meter.bandWidth)
        w.store (0.0f);
    meter.level.store (0.0f);
}

void Stereo2Dsp::updateFilters (const std::array<float, 3>& hz)
{
    const float f[3] = { hz[0], juce::jmax (hz[0], hz[1]), juce::jmax (hz[0], hz[1], hz[2]) };
    for (auto* split : { &sideSplit, &spreadSplit, &outMidSplit, &outSideSplit })
        split->set (f, sampleRate);

    for (int k = 0; k < numEdges; ++k)
    {
        edgeHp[k].set (Svf::Mode::highpass, f[k], sampleRate);
        for (int j = 0; j <= k; ++j)
            edgeLp[k][j].set (Svf::Mode::lowpass, f[k], sampleRate);
    }
}

//==============================================================================
void Stereo2Dsp::process (juce::AudioBuffer<float>& buffer, const Settings& s)
{
    const auto hz = sortedSplits (s, sampleRate);
    for (int k = 0; k < 3; ++k)
        splitHz[k].setTargetValue (hz[(size_t) k]);

    const float returnLevel = s.returnDb > returnOffDb + 0.01f ? juce::Decibels::decibelsToGain (juce::jmin (12.0f, s.returnDb)) : 0.0f;
    const float amount = juce::jlimit (0.0f, 1.0f, s.amount);
    for (int b = 0; b < numBands; ++b)
    {
        const float g = sideGain (s, b);
        gain[b].setTargetValue (g);
        spreadGain[b].setTargetValue (s.spread ? spreadDepth * amount * juce::jmax (0.0f, bandWidth (s, b)) / 100.0f : 0.0f);
        returnGain[b].setTargetValue (returnLevel * juce::jmax (0.0f, 1.0f - g));
    }
    for (int k = 0; k < numEdges; ++k)
    {
        const bool lowMono = isMonoBand (s, k), highMono = isMonoBand (s, k + 1);
        monoHp[k].setTargetValue (lowMono && ! highMono ? 1.0f : 0.0f);
        monoLp[k].setTargetValue (highMono && ! lowMono ? 1.0f : 0.0f);
    }
    processed.setTargetValue (isNeutral (s) ? 0.0f : 1.0f);

    const bool bassOn = s.bassMonoHz > bassMonoOffHz + 0.01f;
    bassAmount.setTargetValue (bassOn ? 1.0f : 0.0f);
    if (bassOn)
        bassHz.setTargetValue (juce::jlimit (20.0f, 500.0f, s.bassMonoHz));

    delaySamples.setTargetValue ((float) (juce::jlimit (1.0f, maxSpreadMs, s.spreadMs) * 0.001 * sampleRate));

    const int n = buffer.getNumSamples();

    if (buffer.getNumChannels() < 2)
    {
        // Mono: es gibt keine Seite - unverändert lassen
        for (auto& f : splitHz) f.skip (n);
        for (int b = 0; b < numBands; ++b)
        {
            gain[b].skip (n); spreadGain[b].skip (n); returnGain[b].skip (n);
        }
        for (int k = 0; k < numEdges; ++k) { monoHp[k].skip (n); monoLp[k].skip (n); }
        processed.skip (n);
        bassAmount.skip (n);
        bassHz.skip (n);
        delaySamples.skip (n);
        return;
    }

    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    const int delaySize = (int) delayLine.size();

    for (int i = 0; i < n; ++i)
    {
        // Trennfrequenzen gleiten (Koeffizienten alle 16 Samples)
        if (splitHz[0].isSmoothing() || splitHz[1].isSmoothing() || splitHz[2].isSmoothing())
        {
            std::array<float, 3> f;
            for (int k = 0; k < 3; ++k)
                f[(size_t) k] = splitHz[k].getNextValue();
            const bool done = ! (splitHz[0].isSmoothing() || splitHz[1].isSmoothing() || splitHz[2].isSmoothing());
            if (done || i % filterUpdateInterval == 0)
                updateFilters (f);
        }

        if (bassHz.isSmoothing())
        {
            const double f = bassHz.getNextValue();
            bassHp[0].set (Svf::Mode::highpass, f, bassQ1, 0.0, sampleRate);
            bassHp[1].set (Svf::Mode::highpass, f, bassQ2, 0.0, sampleRate);
        }

        const float L = l[i], R = r[i];
        const float mid = 0.5f * (L + R);
        const float side = 0.5f * (L - R);

        // Seite in vier Bänder
        float sideBand[numBands];
        sideSplit.process (side, sideBand);

        // Mono Spread: verzögerte Mitte als künstliche Seite (läuft immer mit, damit das Zuschalten nicht knackt)
        delayLine[(size_t) delayWrite] = mid;
        const float d = delaySamples.getNextValue();
        float readPos = (float) delayWrite - d;
        if (readPos < 0.0f)
            readPos += (float) delaySize;
        const int i0 = (int) readPos;
        const float frac = readPos - (float) i0;
        const int i1 = i0 + 1 < delaySize ? i0 + 1 : 0;
        const float delayed = delayLine[(size_t) i0] + frac * (delayLine[(size_t) i1] - delayLine[(size_t) i0]);
        if (++delayWrite >= delaySize)
            delayWrite = 0;

        float spreadBand[numBands];
        spreadSplit.process (delayed, spreadBand);

        float c[numBands], toMid = 0.0f;
        for (int b = 0; b < numBands; ++b)
        {
            c[b] = gain[b].getNextValue() * sideBand[b] + spreadGain[b].getNextValue() * spreadBand[b];
            toMid += returnGain[b].getNextValue() * sideBand[b];
        }

        // Mono-Kanten (Filter laufen immer mit, Zu- und Abschalten wird überblendet):
        // Band b bekommt den Hochpass jeder Weiche k < b und den Tiefpass jeder Weiche k >= b.
        float mh[numEdges], ml[numEdges];
        for (int k = 0; k < numEdges; ++k)
        {
            mh[k] = monoHp[k].getNextValue();
            ml[k] = monoLp[k].getNextValue();
        }
        float newSide = c[numBands - 1];
        for (int k = numEdges - 1; k >= 0; --k)
        {
            const float hp = edgeHp[k].process (newSide);
            newSide += mh[k] * (hp - newSide);

            float x = c[k];
            for (int e = k; e < numEdges; ++e)
            {
                const float lp = edgeLp[e][k].process (x);
                x += ml[e] * (lp - x);
            }
            newSide += x;
        }

        // Differenz zum Eingang: bei neutraler Einstellung exakt 0 (bitgenau)
        const float p = processed.getNextValue();
        float dSide = p * (newSide - side);
        const float dMid = p * toMid;

        // Bass Mono: Seite unter der Frequenz entfernen (Filter laufen immer mit)
        const float s1 = side + dSide;
        const float high = bassHp[1].process (bassHp[0].process (s1));
        dSide += bassAmount.getNextValue() * (high - s1);

        if (dSide != 0.0f || dMid != 0.0f)
        {
            l[i] = L + dMid + dSide;
            r[i] = R + dMid - dSide;
        }
    }

    measure (l, r, n);
}

//==============================================================================
void Stereo2Dsp::measure (const float* l, const float* r, int n)
{
    double lr = 0.0, ll = 0.0, rr = 0.0;
    std::array<double, numBands> em {}, es {};
    float pk = 0.0f;
    int w = meter.scopeWrite.load (std::memory_order_relaxed);

    for (int i = 0; i < n; ++i)
    {
        const float L = l[i], R = r[i];
        lr += (double) L * R;
        ll += (double) L * L;
        rr += (double) R * R;
        pk = juce::jmax (pk, std::abs (L), std::abs (R));

        float mb[numBands], sb[numBands];
        outMidSplit.process (0.5f * (L + R), mb);
        outSideSplit.process (0.5f * (L - R), sb);
        for (int b = 0; b < numBands; ++b)
        {
            em[(size_t) b] += (double) mb[b] * mb[b];
            es[(size_t) b] += (double) sb[b] * sb[b];
        }

        meter.scope[(size_t) (2 * w)] = L;
        meter.scope[(size_t) (2 * w + 1)] = R;
        if (++w >= Meters::scopeSize)
            w = 0;
    }
    meter.scopeWrite.store (w, std::memory_order_release);

    const double a = std::exp (-(double) n / (meterSeconds * sampleRate));
    corrLR = a * corrLR + lr;
    corrLL = a * corrLL + ll;
    corrRR = a * corrRR + rr;
    const double norm = std::sqrt (corrLL * corrRR);
    meter.correlation.store (norm > 1.0e-12 ? (float) juce::jlimit (-1.0, 1.0, corrLR / norm) : 1.0f);

    for (int b = 0; b < numBands; ++b)
    {
        energyMid[(size_t) b] = a * energyMid[(size_t) b] + em[(size_t) b];
        energySide[(size_t) b] = a * energySide[(size_t) b] + es[(size_t) b];
        const double total = energyMid[(size_t) b] + energySide[(size_t) b];
        meter.bandWidth[(size_t) b].store (total > 1.0e-12 ? (float) (2.0 * energySide[(size_t) b] / total) : 0.0f);
    }

    peakHold = juce::jmax (pk, peakHold * (float) std::exp (-(double) n / (1.5 * sampleRate)));
    meter.level.store (peakHold);
}

void Stereo2Dsp::Meters::readScope (std::vector<float>& lr, int count) const
{
    count = juce::jlimit (0, scopeSize, count);
    lr.resize ((size_t) (2 * count));
    int start = scopeWrite.load (std::memory_order_acquire) - count;
    if (start < 0)
        start += scopeSize;
    for (int k = 0; k < count; ++k)
    {
        const int idx = (start + k) % scopeSize;
        lr[(size_t) (2 * k)] = scope[(size_t) (2 * idx)];
        lr[(size_t) (2 * k + 1)] = scope[(size_t) (2 * idx + 1)];
    }
}
