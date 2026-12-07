#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>
#include "BandSplit.h"

/** DSP von FH Stereo 2: Stereobreite in bis zu vier Bändern, ohne Latenz.

    Mitte M = (L+R)/2 bleibt immer unberührt - die Monosumme L+R ändert sich nur, wenn "Side Return" Seiten-
    anteile in die Mitte holt. Bearbeitet wird nur die Seite S = (L-R)/2:
      - Breite je Band: S wird in vier phasengleiche Bänder geteilt (BandSplit) und je Band mit 1 + Breite/100
        gewichtet (-100 % = mono, 0 % = unverändert, +100 % = doppelte Seite).
      - Mono Spread: erzeugt aus der um 1-20 ms verzögerten Mitte eine künstliche Seite, je Band so stark wie die
        positive Breite. Bleibt monokompatibel, weil die künstliche Seite in L und R gegenphasig liegt.
      - Side Return: was beim Schmalermachen aus der Seite entfernt wird, wandert (mit diesem Pegel) in die Mitte.
      - Amount skaliert alles zusammen, Bass Mono entfernt zum Schluss die Seite unter einer Frequenz.

    Bei neutraler Einstellung (alle Breiten 0 % oder Amount 0, Bass Mono aus) bleibt das Signal bitgenau: Das
    Ergebnis wird als Differenz zum Eingang addiert, und die ist dann exakt 0. Beim Verlassen der Neutralstellung
    wird in 30 ms von der unberührten zur gefilterten Seite übergeblendet. */
class Stereo2Dsp
{
public:
    static constexpr int numBands = BandSplit::numBands;
    static constexpr float bassMonoOffHz = 10.0f;     // am Anschlag links: Bass Mono aus
    static constexpr float returnOffDb = -30.0f;      // am Anschlag links: Side Return aus
    static constexpr float maxSpreadMs = 20.0f;
    static constexpr float spreadDepth = 0.7f;        // künstliche Seite bei +100 % (relativ zur Mitte)

    struct Settings
    {
        int bands = 4;                                 // 1..4 aktive Bänder
        std::array<float, 3> split { 120.0f, 1000.0f, 6000.0f };   // Trennfrequenzen in Hz
        std::array<float, numBands> width { 0.0f, 0.0f, 0.0f, 0.0f };   // -100 .. +100 %
        float amount = 1.0f;                           // 0..1
        bool spread = false;
        float spreadMs = 6.0f;                         // 1..20 ms
        float returnDb = returnOffDb;                  // <= returnOffDb: aus, sonst -30..+12 dB
        float bassMonoHz = bassMonoOffHz;              // <= bassMonoOffHz: aus, sonst 20..500 Hz
    };

    /** Aufsteigend sortierte, begrenzte Trennfrequenzen (wie verarbeitet). Bei weniger als vier Bändern zählen
        nur split[0 .. bands-2], die übrigen liegen am oberen Rand. */
    static std::array<float, 3> sortedSplits (const Settings&, double sampleRate);

    /** Breite (%) des Bandes b - Bänder ab 'bands' übernehmen die des letzten aktiven Bandes. */
    static float bandWidth (const Settings&, int b);

    /** Faktor für die Seite in Band b: 1 + Amount * Breite / 100. */
    static float sideGain (const Settings&, int b);

    /** true = nichts zu tun, das Signal bleibt bitgenau. */
    static bool isNeutral (const Settings&);

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    /** Verarbeitet den Block an Ort und Stelle (Mono: unverändert). Einstellungen werden geglättet. */
    void process (juce::AudioBuffer<float>&, const Settings&);

    //==============================================================================
    /** Messwerte des Ausgangs für die Anzeige (Audio-Thread schreibt, Oberfläche liest). */
    struct Meters
    {
        static constexpr int scopeSize = 4096;         // Paare L/R

        std::atomic<float> correlation { 1.0f };       // -1 .. +1 (Stille: 1)
        std::array<std::atomic<float>, numBands> bandWidth {};   // Seite/(Mitte+Seite)*2: 0 mono, 1 breit, 2 gegenphasig
        std::atomic<float> level { 0.0f };             // Spitze des Ausgangs (für die Skalierung des Vektorskops)
        std::atomic<int> scopeWrite { 0 };
        std::array<float, 2 * scopeSize> scope {};     // L, R, L, R ...

        /** Kopiert die letzten n Paare (älteste zuerst). */
        void readScope (std::vector<float>& lr, int n) const;
    };

    Meters& meters() noexcept               { return meter; }
    const Meters& meters() const noexcept   { return meter; }

private:
    void updateFilters (const std::array<float, 3>& hz);
    void measure (const float* l, const float* r, int n);

    /** Band b ist auf mono gestellt (Faktor 0, also −100 % bei Amount 100 %). */
    static bool isMonoBand (const Settings&, int b);

    /** Steile Flanke (Linkwitz-Riley 8. Ordnung = Butterworth 4 zweimal) für die Mono-Kante. */
    struct Edge8
    {
        Svf stage[4];
        void set (Svf::Mode mode, double hz, double sr) noexcept;
        void reset() noexcept               { for (auto& s : stage) s.reset(); }
        float process (float x) noexcept    { for (auto& s : stage) x = s.process (x); return x; }
    };

    double sampleRate = 44100.0;

    BandSplit sideSplit, spreadSplit, outMidSplit, outSideSplit;
    Svf bassHp[2];

    // Mono-Kanten: Ein Band auf mono ist erst wirklich mono, wenn die Flanken der Nachbarbänder (LR4, 24 dB/Okt)
    // nicht mehr hineinreichen. An Weiche k (zwischen Band k und k+1) gibt es darum eine zusätzliche LR8-Flanke:
    // Ist Band k mono, laufen alle Bänder darüber durch den Hochpass edgeHp[k]; ist Band k+1 mono, laufen alle
    // Bänder darunter durch den Tiefpass edgeLp[k][j] (eine Instanz je Band j). Alle Bänder auf einer Seite
    // bekommen dieselbe Flanke - so bleiben sie phasengleich und ihre Summe flach.
    static constexpr int numEdges = numBands - 1;
    Edge8 edgeHp[numEdges], edgeLp[numEdges][numEdges];
    juce::SmoothedValue<float> monoHp[numEdges], monoLp[numEdges];

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> splitHz[3] { 120.0f, 1000.0f, 6000.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> bassHz { 100.0f };
    juce::SmoothedValue<float> gain[numBands], spreadGain[numBands], returnGain[numBands];
    juce::SmoothedValue<float> processed { 0.0f }, bassAmount { 0.0f }, delaySamples { 288.0f };

    std::vector<float> delayLine;
    int delayWrite = 0;

    // Messung
    double corrLR = 0.0, corrLL = 0.0, corrRR = 0.0;
    std::array<double, numBands> energyMid {}, energySide {};
    float peakHold = 0.0f;
    Meters meter;
};
