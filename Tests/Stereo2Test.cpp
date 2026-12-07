// Messprogramm für FH Stereo 2 - läuft im Release-CI, Release nur wenn alles grün ist.
#include "Stereo2Dsp.h"
#include "PbTest.h"
#include <juce_dsp/juce_dsp.h>
#include <cstring>

using Settings = Stereo2Dsp::Settings;
using pbtest::Buffer;

namespace
{
    constexpr int blockSize = 512;

    /** In Host-Blöcken verarbeiten. */
    void run (Stereo2Dsp& dsp, Buffer& b, const Settings& s)
    {
        for (int start = 0; start < b.getNumSamples(); start += blockSize)
        {
            const int n = juce::jmin (blockSize, b.getNumSamples() - start);
            Buffer view (b.getArrayOfWritePointers(), b.getNumChannels(), start, n);
            dsp.process (view, s);
        }
    }

    Buffer processed (const Buffer& in, const Settings& s, double sr)
    {
        Stereo2Dsp dsp;
        dsp.prepare (sr, blockSize, in.getNumChannels());
        Buffer out (in);
        run (dsp, out, s);
        return out;
    }

    /** L = a, R = b aus zwei Signalen. */
    Buffer stereo (const Buffer& left, const Buffer& right)
    {
        Buffer b (2, left.getNumSamples());
        b.copyFrom (0, 0, left, 0, 0, left.getNumSamples());
        b.copyFrom (1, 0, right, 0, 0, right.getNumSamples());
        return b;
    }

    Buffer independentNoise (double seconds, double sr, float amp = 0.3f)
    {
        auto a = pbtest::noise (seconds, sr, amp, 1, 11);
        auto b = pbtest::noise (seconds, sr, amp, 1, 23);
        return stereo (a, b);
    }

    Buffer monoNoise (double seconds, double sr, float amp = 0.3f)
    {
        auto a = pbtest::noise (seconds, sr, amp, 1, 5);
        return stereo (a, a);
    }

    /** Reine Seite: L = x, R = -x. */
    Buffer sideOnly (const Buffer& x)
    {
        Buffer b = stereo (x, x);
        b.applyGain (1, 0, b.getNumSamples(), -1.0f);
        return b;
    }

    /** Mitte (0) oder Seite (1) als eigener Kanal. */
    Buffer msChannel (const Buffer& b, bool side)
    {
        Buffer out (1, b.getNumSamples());
        for (int i = 0; i < b.getNumSamples(); ++i)
            out.setSample (0, i, 0.5f * (b.getSample (0, i) + (side ? -1.0f : 1.0f) * b.getSample (1, i)));
        return out;
    }

    float rmsFrom (const Buffer& b, int start, int channel = 0) { return pbtest::rms (b, start, b.getNumSamples() - start, channel); }

    bool bitIdentical (const Buffer& a, const Buffer& b)
    {
        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            if (std::memcmp (a.getReadPointer (ch), b.getReadPointer (ch), sizeof (float) * (size_t) a.getNumSamples()) != 0)
                return false;
        return true;
    }

    float maxMonoSumError (const Buffer& in, const Buffer& out)
    {
        float m = 0.0f;
        for (int i = 0; i < in.getNumSamples(); ++i)
            m = juce::jmax (m, std::abs ((out.getSample (0, i) + out.getSample (1, i)) - (in.getSample (0, i) + in.getSample (1, i))));
        return m;
    }

    float correlationOf (const Buffer& b, int start)
    {
        double lr = 0, ll = 0, rr = 0;
        for (int i = start; i < b.getNumSamples(); ++i)
        {
            const double L = b.getSample (0, i), R = b.getSample (1, i);
            lr += L * R; ll += L * L; rr += R * R;
        }
        return (float) (lr / std::sqrt (juce::jmax (1.0e-20, ll * rr)));
    }

    Settings allWidths (float w)
    {
        Settings s;
        s.width = { w, w, w, w };
        return s;
    }

    float db (float ratio) { return pbtest::toDb (ratio); }

    juce::String u (const char* utf8) { return juce::String::fromUTF8 (utf8); }
}

int main()
{
    pbtest::Report r ("FH Stereo 2");
    constexpr double sr = 48000.0;
    const int settle = (int) (0.25 * sr);   // Glättung und Überblendung abwarten

    //==========================================================================
    // 1. Neutral = bitgenau
    {
        const auto in = independentNoise (1.0, sr);
        r.check (bitIdentical (in, processed (in, Settings(), sr)), "Standard (alle Breiten 0 %): Ausgang bitgenau gleich Eingang");

        Settings s;
        s.spread = true; s.spreadMs = 20.0f; s.returnDb = 6.0f; s.amount = 0.5f; s.bands = 2; s.split = { 300.0f, 50.0f, 9000.0f };
        r.check (bitIdentical (in, processed (in, s, sr)), u ("0 % mit Mono Spread, Side Return, Amount 50 %, 2 Bändern: bitgenau"));

        auto a0 = allWidths (100.0f);
        a0.amount = 0.0f;
        a0.spread = true;
        r.check (bitIdentical (in, processed (in, a0, sr)), "Amount 0 % bei +100 % Breite: bitgenau");

        for (double rate : { 44100.0, 96000.0 })
        {
            const auto x = independentNoise (0.5, rate);
            r.check (bitIdentical (x, processed (x, Settings(), rate)), "bitgenau auch bei " + juce::String (rate / 1000.0, 1) + " kHz");
        }

        // zurück auf neutral: nach der Überblendung wieder bitgenau
        Stereo2Dsp dsp;
        dsp.prepare (sr, blockSize, 2);
        auto warm = independentNoise (0.5, sr);
        run (dsp, warm, allWidths (60.0f));
        auto x = independentNoise (0.5, sr);
        auto y = x;
        run (dsp, y, Settings());          // Überblendung
        auto x2 = independentNoise (0.5, sr);
        auto y2 = x2;
        run (dsp, y2, Settings());
        r.check (bitIdentical (x2, y2), u ("nach +60 % zurück auf 0 %: wieder bitgenau"));
    }

    //==========================================================================
    // 2. Bandtrennung: Summe der vier Bänder flach
    {
        float worstCalc = 0.0f, worstMeasured = 0.0f;
        bool selective = true;
        const std::array<std::array<float, 3>, 4> cases { { { 100.0f, 1000.0f, 10000.0f }, { 120.0f, 1000.0f, 6000.0f },
                                                            { 60.0f, 61.0f, 15000.0f }, { 500.0f, 500.0f, 500.0f } } };
        for (const auto& c : cases)
        {
            BandSplit split;
            split.set (c.data(), sr);

            // berechnet: |Summe| bei 400 Frequenzen
            for (int k = 0; k < 400; ++k)
            {
                const double hz = 10.0 * std::pow (2200.0, k / 399.0);
                std::complex<double> sum;
                for (int b = 0; b < 4; ++b)
                    sum += split.response (b, hz, sr);
                worstCalc = juce::jmax (worstCalc, std::abs (db ((float) std::abs (sum))));
            }

            // gemessen: Impulsantwort der Summe, FFT 2^16
            constexpr int order = 16, size = 1 << order;
            std::vector<float> data (2 * size, 0.0f);
            split.reset();
            for (int i = 0; i < size; ++i)
            {
                float bands[4];
                split.process (i == 0 ? 1.0f : 0.0f, bands);
                data[(size_t) i] = bands[0] + bands[1] + bands[2] + bands[3];
            }
            juce::dsp::FFT fft (order);
            fft.performFrequencyOnlyForwardTransform (data.data());
            for (int bin = 1; bin < size / 2; ++bin)
            {
                const double hz = bin * sr / size;
                if (hz >= 10.0 && hz <= 20000.0)
                    worstMeasured = juce::jmax (worstMeasured, std::abs (db (data[(size_t) bin])));
            }
        }

        // Trennschärfe: Band in seiner Mitte offen, die anderen zu
        BandSplit split;
        const float f[3] = { 100.0f, 1000.0f, 10000.0f };
        split.set (f, sr);
        const double centres[4] = { 30.0, 316.0, 3162.0, 19000.0 };
        for (int b = 0; b < 4; ++b)
            for (int o = 0; o < 4; ++o)
            {
                const float level = db ((float) std::abs (split.response (o, centres[b], sr)));
                if (o == b ? level < -0.6f : level > -25.0f)
                    selective = false;
            }

        r.check (worstCalc < 1.0e-4f, "Bandsumme berechnet flach: max. Abweichung " + pbtest::fmt (worstCalc, 6) + " dB (10 Hz - 22 kHz)");
        r.check (worstMeasured < 0.01f, "Bandsumme gemessen (Impuls, FFT) flach: max. " + pbtest::fmt (worstMeasured, 4) + " dB");
        r.check (selective, u ("Bänder trennen: in der Bandmitte >= -0,6 dB, Nachbarn <= -25 dB"));
    }

    //==========================================================================
    // 3. Breite gesamt
    {
        const auto in = independentNoise (2.0, sr);
        const auto sideIn = msChannel (in, true), midIn = msChannel (in, false);
        const float sideRms = rmsFrom (sideIn, settle);

        const auto check = [&] (const Settings& s, float expectDb, const juce::String& what)
        {
            const auto out = processed (in, s, sr);
            const float got = db (rmsFrom (msChannel (out, true), settle) / sideRms);
            r.check (pbtest::near (got, expectDb, 0.1f), what + ": Seite " + pbtest::fmt (got) + " dB (soll " + pbtest::fmt (expectDb) + ")");
            return out;
        };

        const auto wide = check (allWidths (100.0f), 6.02f, "+100 %");
        check (allWidths (50.0f), 3.52f, "+50 %");
        check (allWidths (-50.0f), -6.02f, u ("−50 %"));
        auto half = allWidths (100.0f);
        half.amount = 0.5f;
        check (half, 3.52f, "+100 % mit Amount 50 %");

        float midErr = 0.0f;
        const auto midOut = msChannel (wide, false);
        for (int i = 0; i < in.getNumSamples(); ++i)
            midErr = juce::jmax (midErr, std::abs (midOut.getSample (0, i) - midIn.getSample (0, i)));
        r.check (midErr < 1.0e-6f, u ("+100 %: Mitte unverändert (max. ") + juce::String (midErr, 9) + ")");

        const auto mono = processed (in, allWidths (-100.0f), sr);
        float diff = 0.0f;
        for (int i = settle; i < mono.getNumSamples(); ++i)
            diff = juce::jmax (diff, std::abs (mono.getSample (0, i) - mono.getSample (1, i)));
        r.check (diff < 1.0e-5f, u ("−100 %: L = R (mono), max. Differenz ") + juce::String (diff, 8));
    }

    //==========================================================================
    // 4. Breite je Band
    {
        Settings base;
        base.split = { 100.0f, 1000.0f, 10000.0f };
        const double freqs[4] = { 30.0, 316.0, 3162.0, 19000.0 };

        for (float w : { -100.0f, 100.0f })
        {
            bool ok = true;
            juce::String detail;
            for (int b = 0; b < 4; ++b)
            {
                auto s = base;
                s.width[(size_t) b] = w;
                for (int f = 0; f < 4; ++f)
                {
                    const auto in = sideOnly (pbtest::sine (freqs[f], 1.0, sr, 0.3f, 1));
                    const auto out = processed (in, s, sr);
                    const int start = (int) (0.5 * sr);
                    const float gotDb = db (pbtest::magnitudeAt (msChannel (out, true), freqs[f], sr, 0, start, (int) (0.5 * sr) - 1)
                                            / pbtest::magnitudeAt (msChannel (in, true), freqs[f], sr, 0, start, (int) (0.5 * sr) - 1));
                    const bool inBand = f == b;
                    const bool good = inBand ? (w < 0 ? gotDb < -25.0f : pbtest::near (gotDb, 6.02f, 0.3f))
                                             : (w < 0 ? pbtest::near (gotDb, 0.0f, 0.3f) : pbtest::near (gotDb, 0.0f, 0.3f));
                    if (! good)
                    {
                        ok = false;
                        detail << " Band " << (b + 1) << " @" << juce::roundToInt (freqs[f]) << " Hz: " << pbtest::fmt (gotDb) << " dB;";
                    }
                }
            }
            r.check (ok, juce::String (w > 0 ? "+100 %" : u ("−100 %")) + " in je einem Band: nur dieses Band betroffen" + detail);
        }

        // weniger Bänder: 2 Bänder, Trennung 2 kHz - Band 2 gilt auch für alles darüber
        Settings two;
        two.bands = 2;
        two.split = { 2000.0f, 300.0f, 500.0f };   // split2/3 zählen bei 2 Bändern nicht
        two.width = { 0.0f, 100.0f, -100.0f, -100.0f };
        float low = 0.0f, high = 0.0f;
        for (double hz : { 200.0, 8000.0 })
        {
            const auto in = sideOnly (pbtest::sine (hz, 1.0, sr, 0.3f, 1));
            const auto out = processed (in, two, sr);
            const int start = (int) (0.5 * sr);
            const float g = db (pbtest::magnitudeAt (msChannel (out, true), hz, sr, 0, start, (int) (0.5 * sr) - 1) / 0.3f);
            (hz < 1000.0 ? low : high) = g;
        }
        r.check (pbtest::near (low, 0.0f, 0.3f) && pbtest::near (high, 6.02f, 0.3f),
                 u ("2 Bänder (2 kHz): 200 Hz ") + pbtest::fmt (low) + " dB, 8 kHz " + pbtest::fmt (high) + u (" dB (Bänder 3/4 folgen Band 2)"));
    }

    //==========================================================================
    // 4b. Ein Band auf mono ist in seinem Bereich wirklich mono - auch nahe der Weiche, wo die Flanken der
    //     Nachbarbänder (LR4) sonst hineinreichen (Hörtest: Bass auf mono war noch "ein bisschen stereo")
    {
        const int start = (int) (0.5 * sr), len = (int) (1.0 * sr) - 1;
        // Seite des Ausgangs bei hz relativ zur Seite des Eingangs (Eingang: L = Sinus, R = 0 -> Mitte und Seite)
        const auto sideDb = [&] (const Settings& s, double hz)
        {
            Buffer in (2, (int) (1.5 * sr));
            in.clear();
            in.copyFrom (0, 0, pbtest::sine (hz, 1.5, sr, 0.3f, 1), 0, 0, in.getNumSamples());
            const auto out = processed (in, s, sr);
            return db (pbtest::magnitudeAt (msChannel (out, true), hz, sr, 0, start, len)
                       / pbtest::magnitudeAt (msChannel (in, true), hz, sr, 0, start, len));
        };
        const auto worstOf = [&] (const Settings& s, std::initializer_list<double> freqs, juce::String& detail)
        {
            float worst = -300.0f;
            for (double hz : freqs)
            {
                const float d = sideDb (s, hz);
                worst = juce::jmax (worst, d);
                detail << juce::roundToInt (hz) << " Hz " << pbtest::fmt (d) << " dB; ";
            }
            return worst;
        };

        // Bass mono (Weiche 120 Hz), Nachbar +100 % mit Mono Spread - der ungünstigste Fall
        Settings bass;
        bass.split = { 120.0f, 1000.0f, 6000.0f };
        bass.width = { -100.0f, 100.0f, 0.0f, 0.0f };
        bass.spread = true;
        juce::String d1;
        const float bassWorst = worstOf (bass, { 20.0, 30.0, 40.0, 50.0, 60.0 }, d1);
        r.check (bassWorst < -60.0f, u ("Band 1 auf −100 % (Weiche 120 Hz, Nachbar +100 % mit Spread): Seite bis 60 Hz <= -60 dB (") + d1 + ")");

        juce::String d2;
        const float edge = worstOf (bass, { 85.0 }, d2);
        r.check (edge < -30.0f, u ("… und knapp unter der Weiche (85 Hz) <= -30 dB (") + d2 + ")");

        Settings bassOnly;
        bassOnly.split = bass.split;
        bassOnly.width = { -100.0f, 0.0f, 0.0f, 0.0f };
        const float above = sideDb (bassOnly, 500.0), above2 = sideDb (bassOnly, 2000.0);
        r.check (pbtest::near (above, 0.0f, 0.3f) && pbtest::near (above2, 0.0f, 0.3f),
                 "Bass mono: Seite darüber unverändert (500 Hz " + pbtest::fmt (above) + " dB, 2 kHz " + pbtest::fmt (above2) + " dB)");

        // mittleres und oberstes Band mono
        Settings midMono;
        midMono.split = { 100.0f, 1000.0f, 10000.0f };
        midMono.width = { 0.0f, -100.0f, 0.0f, 0.0f };
        juce::String d3;
        const float midWorst = worstOf (midMono, { 250.0, 316.0, 400.0 }, d3);
        r.check (midWorst < -60.0f, u ("Band 2 auf −100 % (100 Hz - 1 kHz): Seite in der Bandmitte <= -60 dB (") + d3 + ")");

        Settings topMono;
        topMono.split = { 100.0f, 1000.0f, 8000.0f };
        topMono.width = { 0.0f, 0.0f, 0.0f, -100.0f };
        juce::String d4;
        const float topWorst = worstOf (topMono, { 16000.0, 19000.0 }, d4);
        r.check (topWorst < -60.0f, u ("Band 4 auf −100 % (ab 8 kHz): Seite ab 16 kHz <= -60 dB (") + d4 + ")");
    }

    //==========================================================================
    // 5. Monosumme bleibt unverändert (ohne Side Return), auch mit Mono Spread und Bass Mono
    {
        juce::Random rng (99);
        float worst = 0.0f;
        for (int k = 0; k < 24; ++k)
        {
            Settings s;
            s.bands = 1 + rng.nextInt (4);
            s.split = { 20.0f + rng.nextFloat() * 2000.0f, 200.0f + rng.nextFloat() * 8000.0f, 1000.0f + rng.nextFloat() * 15000.0f };
            for (auto& w : s.width)
                w = rng.nextFloat() * 200.0f - 100.0f;
            s.amount = rng.nextFloat();
            s.spread = rng.nextBool();
            s.spreadMs = 1.0f + 19.0f * rng.nextFloat();
            s.bassMonoHz = rng.nextBool() ? 20.0f + 480.0f * rng.nextFloat() : Stereo2Dsp::bassMonoOffHz;
            const auto in = k % 2 == 0 ? independentNoise (0.4, sr) : monoNoise (0.4, sr);
            worst = juce::jmax (worst, maxMonoSumError (in, processed (in, s, sr)));
        }
        r.check (worst < 2.0e-6f, u ("Monosumme L+R unverändert in 24 Zufallseinstellungen (max. Fehler ") + juce::String (worst, 8) + ")");
    }

    //==========================================================================
    // 6. Mono Spread macht Mono-Material breit, monokompatibel, mit der eingestellten Zeit
    {
        const auto in = monoNoise (1.5, sr);
        for (float ms : { 1.0f, 6.0f, 20.0f })
        {
            Settings s = allWidths (100.0f);
            s.bands = 1;
            s.spread = true;
            s.spreadMs = ms;
            const auto out = processed (in, s, sr);

            const float corr = correlationOf (out, settle);
            const float monoErr = maxMonoSumError (in, out);

            // Verzögerung: Kreuzkorrelation Seite(aus) gegen Mitte(ein)
            const auto side = msChannel (out, true), mid = msChannel (in, false);
            int bestLag = 0;
            double best = 0.0;
            for (int lag = 0; lag <= (int) (0.022 * sr); ++lag)
            {
                double acc = 0.0;
                for (int i = settle; i < in.getNumSamples(); ++i)
                    acc += (double) side.getSample (0, i) * mid.getSample (0, i - lag);
                if (std::abs (acc) > best) { best = std::abs (acc); bestLag = lag; }
            }
            const int expect = juce::roundToInt (ms * 0.001 * sr);
            r.check (corr < 0.5f && corr > 0.1f && monoErr < 2.0e-6f && std::abs (bestLag - expect) <= 2,
                     "Mono Spread " + juce::String (ms, 0) + " ms: Korrelation " + pbtest::fmt (corr) + u (", Verzögerung ")
                         + juce::String (bestLag) + " Samples (soll " + juce::String (expect) + u ("), Monosumme unverändert"));
        }

        // nur dort, wo die Breite positiv ist: Band 1 bei 0 % bleibt mono
        Settings s;
        s.split = { 500.0f, 1000.0f, 6000.0f };
        s.width = { 0.0f, 100.0f, 100.0f, 100.0f };
        s.spread = true;
        const auto lowIn = stereo (pbtest::sine (80.0, 1.0, sr, 0.3f, 1), pbtest::sine (80.0, 1.0, sr, 0.3f, 1));
        const auto lowOut = processed (lowIn, s, sr);
        const float lowSide = db (pbtest::magnitudeAt (msChannel (lowOut, true), 80.0, sr, 0, settle) / 0.3f);
        r.check (lowSide < -30.0f, "Mono Spread wirkt nicht im Band mit 0 %: Seite bei 80 Hz " + pbtest::fmt (lowSide) + " dB");
    }

    //==========================================================================
    // 7. Side Return
    {
        const auto in = sideOnly (pbtest::noise (1.5, sr, 0.3f, 1, 3));
        const float inRms = rmsFrom (msChannel (in, true), settle);

        Settings s = allWidths (-100.0f);
        auto off = processed (in, s, sr);
        r.check (pbtest::peak (off, settle) < 1.0e-5f, u ("Nur Seite, −100 %, Side Return aus: Ausgang still"));

        for (float g : { 0.0f, -6.0f })
        {
            s.returnDb = g;
            const auto out = processed (in, s, sr);
            const float midDb = db (rmsFrom (msChannel (out, false), settle) / inRms);
            const float sideRest = pbtest::peak (msChannel (out, true), settle);
            r.check (pbtest::near (midDb, g, 0.3f) && sideRest < 1.0e-5f,
                     "Side Return " + juce::String (g, 0) + " dB: entfernte Seite in der Mitte mit "
                         + pbtest::fmt (midDb) + " dB, Ausgang mono");
        }
    }

    //==========================================================================
    // 8. Bass Mono
    {
        Settings s;
        s.bassMonoHz = 150.0f;
        const auto check = [&] (double hz)
        {
            const auto in = sideOnly (pbtest::sine (hz, 1.0, sr, 0.3f, 1));
            const auto out = processed (in, s, sr);
            return db (pbtest::magnitudeAt (msChannel (out, true), hz, sr, 0, settle) / 0.3f);
        };
        const float low = check (40.0), high = check (2000.0);
        r.check (low < -20.0f && pbtest::near (high, 0.0f, 0.2f),
                 "Bass Mono 150 Hz: Seite bei 40 Hz " + pbtest::fmt (low) + " dB, bei 2 kHz " + pbtest::fmt (high) + " dB");
    }

    //==========================================================================
    // 9. Korrelationsmesser und Breite je Band
    {
        const auto meterFor = [&] (const Buffer& x)
        {
            Stereo2Dsp dsp;
            dsp.prepare (sr, blockSize, 2);
            auto y = x;
            run (dsp, y, Settings());
            const auto& m = dsp.meters();
            return std::pair<float, std::array<float, 4>> { m.correlation.load(),
                                                            { m.bandWidth[0].load(), m.bandWidth[1].load(),
                                                              m.bandWidth[2].load(), m.bandWidth[3].load() } };
        };

        const auto mono = meterFor (monoNoise (2.0, sr));
        const auto anti = meterFor (sideOnly (pbtest::noise (2.0, sr, 0.3f, 1, 4)));
        const auto wide = meterFor (independentNoise (2.0, sr));

        r.check (mono.first > 0.99f && anti.first < -0.99f && std::abs (wide.first) < 0.1f,
                 "Korrelation: mono " + pbtest::fmt (mono.first) + ", gegenphasig " + pbtest::fmt (anti.first)
                     + ", unkorreliert " + pbtest::fmt (wide.first));

        bool bandsOk = true;
        for (int b = 0; b < 4; ++b)
            bandsOk = bandsOk && mono.second[(size_t) b] < 0.01f && anti.second[(size_t) b] > 1.99f
                      && pbtest::near (wide.second[(size_t) b], 1.0f, 0.25f);
        r.check (bandsOk, "Breite je Band: mono 0, gegenphasig 2, unkorreliert ~1 (Band 1: " + pbtest::fmt (wide.second[0])
                              + ", Band 4: " + pbtest::fmt (wide.second[3]) + ")");
    }

    //==========================================================================
    // 10. Keine Knackser bei Sprüngen von Breite und Trennfrequenz
    {
        const int n = (int) (2.0 * sr);
        Buffer x (2, n);
        for (int i = 0; i < n; ++i)
        {
            const double ph = juce::MathConstants<double>::twoPi * 500.0 * i / sr;
            x.setSample (0, i, 0.3f * (float) std::sin (ph));
            x.setSample (1, i, 0.3f * (float) std::sin (ph + 1.2));
        }
        const float natural = 0.3f * (float) (juce::MathConstants<double>::twoPi * 500.0 / sr);

        Stereo2Dsp dsp;
        dsp.prepare (sr, blockSize, 2);
        auto y = x;
        for (int start = 0, k = 0; start < n; start += blockSize, ++k)
        {
            Settings s = allWidths ((k / 8) % 2 == 0 ? 100.0f : -100.0f);
            s.split = { (k / 5) % 2 == 0 ? 100.0f : 5000.0f, 1000.0f, 8000.0f };
            s.spread = (k / 6) % 2 == 0;
            s.bassMonoHz = (k / 7) % 2 == 0 ? 300.0f : Stereo2Dsp::bassMonoOffHz;
            Buffer view (y.getArrayOfWritePointers(), 2, start, juce::jmin (blockSize, n - start));
            dsp.process (view, s);
        }
        const float step = juce::jmax (pbtest::maxStep (y, 0), pbtest::maxStep (y, 1));
        r.check (step < 3.5f * natural && pbtest::allFinite (y),
                 u ("Sprünge von Breite, Trennung, Spread, Bass Mono: größter Schritt ") + pbtest::fmt (step, 4)
                     + " (Sinus selbst " + pbtest::fmt (natural, 4) + ")");
    }

    //==========================================================================
    // 11. Latenz 0, Mono, Stille, Extremwerte
    {
        auto imp = pbtest::impulse (4096, 0);
        imp.clear (1, 0, 4096);
        const auto out = processed (imp, allWidths (50.0f), sr);
        r.check (pbtest::indexOfPeak (out, 0) == 0, "Latenz 0: Impuls kommt sofort (Position " + juce::String (pbtest::indexOfPeak (out, 0)) + ")");

        auto mono = pbtest::noise (0.5, sr, 0.5f, 1);
        const auto monoOut = processed (mono, allWidths (100.0f), sr);
        r.check (bitIdentical (mono, monoOut), u ("Mono-Spur bleibt unverändert"));

        Settings loud = allWidths (100.0f);
        loud.spread = true; loud.spreadMs = 20.0f; loud.returnDb = 12.0f; loud.bassMonoHz = 500.0f;
        const auto silent = processed (pbtest::silence (0.5, sr), loud, sr);
        r.check (pbtest::peak (silent) < 1.0e-9f, "Stille bleibt still (alles aufgedreht)");

        const auto extreme = processed (pbtest::noise (1.0, sr, 1.0f), loud, sr);
        r.check (pbtest::allFinite (extreme), u ("lautes Rauschen, alles aufgedreht: keine ungültigen Werte"));
    }

    return r.finish();
}
