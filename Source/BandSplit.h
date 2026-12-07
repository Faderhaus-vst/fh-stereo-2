#pragma once

#include "Svf.h"
#include <complex>

/** Vierband-Weiche ohne Latenz: Linkwitz-Riley 4. Ordnung (24 dB/Okt) an drei Trennfrequenzen, als Baum mit
    Allpass-Ausgleich. Alle vier Bänder haben dieselbe Phase, ihre Summe ist ein reiner Allpass
    (Betrag überall exakt 1). Deshalb lässt sich jedes Band mit einem eigenen Faktor gewichten, ohne dass an den
    Trennfrequenzen Löcher oder Buckel entstehen.

        tief  = LP(f2) -> AP(f3) -> LP(f1) / HP(f1)  = Band 1 / Band 2
        hoch  = HP(f2) -> AP(f1) -> LP(f3) / HP(f3)  = Band 3 / Band 4

    Frequenzen aufsteigend (f1 <= f2 <= f3); gleiche Frequenzen sind erlaubt (ein Band wird dann leer). */
class BandSplit
{
public:
    static constexpr int numBands = 4;
    static constexpr double butterQ = 0.70710678118654752;

    void set (const float hz[3], double sampleRate) noexcept
    {
        lp1.set (Svf::Mode::lowpass, hz[0], sampleRate);   hp1.set (Svf::Mode::highpass, hz[0], sampleRate);
        lp2.set (Svf::Mode::lowpass, hz[1], sampleRate);   hp2.set (Svf::Mode::highpass, hz[1], sampleRate);
        lp3.set (Svf::Mode::lowpass, hz[2], sampleRate);   hp3.set (Svf::Mode::highpass, hz[2], sampleRate);
        ap1.set (Svf::Mode::allpass, hz[0], butterQ, 0.0, sampleRate);
        ap3.set (Svf::Mode::allpass, hz[2], butterQ, 0.0, sampleRate);
    }

    void reset() noexcept
    {
        for (auto* f : { &lp1, &hp1, &lp2, &hp2, &lp3, &hp3 })
            f->reset();
        ap1.reset();
        ap3.reset();
    }

    /** Ein Sample in vier Bänder. */
    void process (float x, float out[numBands]) noexcept
    {
        const float low = ap3.process (lp2.process (x));
        const float high = ap1.process (hp2.process (x));
        out[0] = lp1.process (low);
        out[1] = hp1.process (low);
        out[2] = lp3.process (high);
        out[3] = hp3.process (high);
    }

    /** Exakter Frequenzgang eines Bandes (gleiche Formeln wie die Verarbeitung). */
    std::complex<double> response (int band, double hz, double sampleRate) const noexcept
    {
        if (band < 2)
            return lp2.response (hz, sampleRate) * ap3.response (hz, sampleRate)
                   * (band == 0 ? lp1.response (hz, sampleRate) : hp1.response (hz, sampleRate));
        return hp2.response (hz, sampleRate) * ap1.response (hz, sampleRate)
               * (band == 2 ? lp3.response (hz, sampleRate) : hp3.response (hz, sampleRate));
    }

private:
    /** LR4 = zwei gleiche Butterworth-Stufen 2. Ordnung. */
    struct Lr4
    {
        void set (Svf::Mode mode, double hz, double sampleRate) noexcept
        {
            a.set (mode, hz, butterQ, 0.0, sampleRate);
            b.set (mode, hz, butterQ, 0.0, sampleRate);
        }
        void reset() noexcept                 { a.reset(); b.reset(); }
        float process (float x) noexcept      { return b.process (a.process (x)); }
        std::complex<double> response (double hz, double sampleRate) const noexcept
        {
            return a.response (hz, sampleRate) * b.response (hz, sampleRate);
        }
        Svf a, b;
    };

    Lr4 lp1, hp1, lp2, hp2, lp3, hp3;
    Svf ap1, ap3;
};
