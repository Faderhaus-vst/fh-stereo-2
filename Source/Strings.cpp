// FH Stereo 2: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: PB Kit\I18N.md.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        { "param.bands",         "Bands",            "Bänder" },
        { "param.split1",        "Split 1",          "Split 1" },
        { "param.split2",        "Split 2",          "Split 2" },
        { "param.split3",        "Split 3",          "Split 3" },
        { "param.width1",        "Width 1",          "Breite 1" },
        { "param.width2",        "Width 2",          "Breite 2" },
        { "param.width3",        "Width 3",          "Breite 3" },
        { "param.width4",        "Width 4",          "Breite 4" },
        { "param.amount",        "Amount",           "Amount" },
        { "param.spread",        "Mono Spread",      "Mono Spread" },
        { "param.spreadTime",    "Spread Time",      "Spread-Zeit" },
        { "param.return",        "Side Return",      "Side Return" },
        { "param.bassMono",      "Bass Mono",        "Bass Mono" },

        // Anzeige
        { "label.measured",      "MEASURED",         "GEMESSEN" },
        { "label.correlation",   "CORRELATION",      "KORRELATION" },
        { "hint.stereo",         "Drag a band's point up to widen, down to narrow · drag the split handles sideways",
                                 "Punkt eines Bands hoch ziehen = breiter, runter = schmaler · Split-Griffe seitlich ziehen" },
        { "tip.bands",           "Width per band: drag the point up/down (Shift = fine, double-click = 0 %), drag a split handle sideways",
                                 "Breite je Band: Punkt hoch/runter ziehen (Shift = fein, Doppelklick = 0 %), Split-Griff seitlich ziehen" },
        { "tip.spread",          "Mono Spread: creates width from mono material (short delay on the side signal)",
                                 "Mono Spread: macht Mono-Material breit (kurze Verzögerung auf dem Seitensignal)" },
        { "tip.return",          "Side Return: sends removed side content back into the centre (left stop = off)",
                                 "Side Return: entfernte Seitenanteile gehen in die Mitte (linker Anschlag = aus)" },
        { "tip.bassMono",        "Bass Mono: below this frequency everything is mono (left stop = off)",
                                 "Bass Mono: unterhalb dieser Frequenz ist alles mono (linker Anschlag = aus)" },

        // Werks-Presets (Schlüssel = bisheriger deutscher Name)
        { "Master etwas offener",        "Master a Bit More Open",   "Master etwas offener" },
        { "Master breit, Bass fest",     "Master Wide, Tight Bass",  "Master breit, Bass fest" },
        { "Master Mitte fokussieren",    "Master Focus Center",      "Master Mitte fokussieren" },
        { "Bus Bass mono",               "Bus Mono Bass",            "Bus Bass mono" },
        { "Bus Höhen breiter",           "Bus Wider Highs",          "Bus Höhen breiter" },
        { "Drums kompakt",               "Drums Compact",            "Drums kompakt" },
        { "Becken breit",                "Wide Cymbals",             "Becken breit" },
        { "Pad weit",                    "Wide Pad",                 "Pad weit" },
        { "Lead breit, Bass mono",       "Wide Lead, Mono Bass",     "Lead breit, Bass mono" },
        { "Mono-Synth aufspreizen",      "Spread Mono Synth",        "Mono-Synth aufspreizen" },
        { "Mono-Check",                  "Mono Check",               "Mono-Check" },
        { "Schmal, Seiten in die Mitte", "Narrow, Sides to Center",  "Schmal, Seiten in die Mitte" },
        { "Extrem breit",                "Extra Wide",               "Extrem breit" },
    };
    return table;
}
