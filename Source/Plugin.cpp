#include "PbPlugin.h"
#include "Stereo2Dsp.h"
#include "ProEditor.h"

using namespace juce;

/** FH Stereo 2: Stereobreite in bis zu vier Bändern für Mix und Master, ohne Latenz.
    Breite je Band (in der Anzeige ziehen), Mono Spread für Mono-Material, Side Return, Amount, Bass Mono,
    Vektorskop, Korrelation und gemessene Breite je Band. */
class Stereo2Processor : public pb::Processor
{
public:
    Stereo2Processor() : pb::Processor (createLayout()) {}

    /** "Off" / "Aus" als Eingabe für den linken Anschlag (beide Sprachen). */
    static bool isOffText (const String& t)
    {
        const auto text = t.trim();
        return text.startsWithIgnoreCase (pb::i18n::lookup ("kit.off", pb::Language::english))
            || text.startsWithIgnoreCase (pb::i18n::lookup ("kit.off", pb::Language::german));
    }

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::choiceParam ("bands", "param.bands", { "1", "2", "3", "4" }, 3));
        layout.add (pb::hzParam ("split1", "param.split1", 20.0f, 20000.0f, 120.0f));
        layout.add (pb::hzParam ("split2", "param.split2", 20.0f, 20000.0f, 1000.0f));
        layout.add (pb::hzParam ("split3", "param.split3", 20.0f, 20000.0f, 6000.0f));
        static const char* const widthKeys[] { "param.width1", "param.width2", "param.width3", "param.width4" };
        static_assert (std::size (widthKeys) == Stereo2Dsp::numBands);
        for (int b = 1; b <= Stereo2Dsp::numBands; ++b)
            layout.add (pb::floatParam ("width" + String (b), widthKeys[b - 1], -100.0f, 100.0f, 0.0f, "%", 0.0f, 0));
        layout.add (pb::percentParam ("amount", "param.amount", 1.0f));
        layout.add (pb::boolParam ("spread", "param.spread", false));
        layout.add (pb::msParam ("spreadTime", "param.spreadTime", 1.0f, Stereo2Dsp::maxSpreadMs, 6.0f));

        // Side Return: am linken Anschlag aus, sonst Pegel, mit dem entfernte Seitenanteile in die Mitte gehen
        layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (
            ParameterID { "return", 1 }, "param.return", NormalisableRange<float> (Stereo2Dsp::returnOffDb, 12.0f), Stereo2Dsp::returnOffDb,
            AudioParameterFloatAttributes()
                .withLabel ("dB")
                .withStringFromValueFunction ([] (float v, int)
                {
                    return v <= Stereo2Dsp::returnOffDb + 0.01f ? pb::tr ("kit.off") : String (v, 1) + " dB";
                })
                .withValueFromStringFunction ([] (const String& t)
                {
                    return isOffText (t) ? Stereo2Dsp::returnOffDb : t.getFloatValue();
                })));

        // Bass Mono wie in PB Stereo: am linken Anschlag aus, sonst Trennfrequenz
        NormalisableRange<float> bassRange (Stereo2Dsp::bassMonoOffHz, 500.0f);
        bassRange.setSkewForCentre (100.0f);
        layout.add (std::make_unique<pb::Translated<AudioParameterFloat>> (
            ParameterID { "bassMono", 1 }, "param.bassMono", bassRange, Stereo2Dsp::bassMonoOffHz,
            AudioParameterFloatAttributes()
                .withLabel ("Hz")
                .withStringFromValueFunction ([] (float v, int)
                {
                    return v <= Stereo2Dsp::bassMonoOffHz + 0.01f ? pb::tr ("kit.off") : String (roundToInt (jmax (20.0f, v))) + " Hz";
                })
                .withValueFromStringFunction ([] (const String& t)
                {
                    return isOffText (t) ? Stereo2Dsp::bassMonoOffHz : t.getFloatValue();
                })));
        return layout;
    }

    StringArray getEditorParameters() const override { return {}; }   // eigener Editor (createEditor)

    // Akzent der Profi-Linie (palette.json): FH Stereo 2
    Colour getPluginColour() const override { return pb::pro::accentFor ("Stereo 2").dark; }

    /** Werks-Presets: nur Abweichungen vom Standard (4 Bänder, 120 Hz / 1 kHz / 6 kHz, alle Breiten 0 %,
        Amount 100 %, Mono Spread aus mit 6 ms, Side Return aus, Bass Mono aus). Bänder als Index (3 = 4 Bänder). */
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "Master", "Master etwas offener",   { { "width1", -20 }, { "width3", 10 }, { "width4", 20 } } },
            { "Master", "Master breit, Bass fest", { { "width1", -50 }, { "width3", 20 }, { "width4", 35 }, { "bassMono", 80 } } },
            { "Master", "Master Mitte fokussieren", { { "width2", -20 }, { "width3", -10 } } },

            { "Bus", "Bus Bass mono",              { { "bassMono", 120 } } },
            { "Bus", "Bus Höhen breiter",      { { "bands", 1 }, { "split1", 3000 }, { "width2", 30 } } },

            { "Drums", "Drums kompakt",            { { "split1", 150 }, { "width1", -100 }, { "width2", -40 }, { "width4", 20 } } },
            { "Drums", "Becken breit",             { { "bands", 1 }, { "split1", 5000 }, { "width1", -15 }, { "width2", 45 } } },

            { "Synth", "Pad weit",             { { "width1", -40 }, { "width2", 40 }, { "width3", 60 }, { "width4", 60 } } },
            { "Synth", "Lead breit, Bass mono",    { { "split1", 200 }, { "width1", -100 }, { "width2", 20 }, { "width3", 40 }, { "width4", 40 } } },
            { "Synth", "Mono-Synth aufspreizen",   { { "spread", 1 }, { "spreadTime", 8 }, { "width2", 60 }, { "width3", 70 }, { "width4", 70 }, { "bassMono", 150 } } },

            { "Kreativ", "Mono-Check",             { { "width1", -100 }, { "width2", -100 }, { "width3", -100 }, { "width4", -100 } } },
            { "Kreativ", "Schmal, Seiten in die Mitte", { { "width2", -80 }, { "width3", -80 }, { "width4", -80 }, { "return", 0 } } },
            { "Kreativ", "Extrem breit",           { { "width1", 30 }, { "width2", 100 }, { "width3", 100 }, { "width4", 100 }, { "spread", 1 }, { "spreadTime", 14 }, { "bassMono", 200 } } },
        };
    }

    // Editor der FH Profi-Linie (Source/ProEditor.h). Editor-Bild ohne Host (PB_DEMO=1): Breiten wie im Mockup und ein echter
    // DSP-Lauf mit einem Testsignal füllt Vektorskop und Messwerte.
    AudioProcessorEditor* createEditor() override
    {
        const Stereo2Dsp::Meters* m = &dsp.meters();
        if (SystemStats::getEnvironmentVariable ("PB_DEMO", {}).isNotEmpty())
        {
            for (auto [id, v] : { std::pair<const char*, float> { "width1", -60.0f }, { "width3", 25.0f }, { "width4", 60.0f }, { "bassMono", 80.0f } })
                if (auto* p = params.getParameter (id))
                    p->setValueNotifyingHost (p->convertTo0to1 (v));
            runDemo();
            m = &demo.meters();
        }
        return new s2ui::Editor (*this, [this] { return settings(); }, *m);
    }

    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override { dsp.process (buffer, settings()); }

private:
    Stereo2Dsp::Settings settings() const
    {
        Stereo2Dsp::Settings s;
        s.bands = (int) param ("bands") + 1;
        s.split = { param ("split1"), param ("split2"), param ("split3") };
        for (int b = 0; b < Stereo2Dsp::numBands; ++b)
            s.width[(size_t) b] = param ("width" + String (b + 1));
        s.amount = param ("amount");
        s.spread = param ("spread") > 0.5f;
        s.spreadMs = param ("spreadTime");
        s.returnDb = param ("return");
        s.bassMonoHz = param ("bassMono");
        return s;
    }

    /** Testsignal für das Editor-Bild: Bass mono, Mitten leicht breit, Höhen unkorreliert. */
    void runDemo()
    {
        constexpr double sr = 48000.0;
        constexpr int block = 512;
        demo.prepare (sr, block, 2);
        AudioBuffer<float> buffer (2, block);
        Random rng (7);
        float hl = 0.0f, hr = 0.0f;
        int t = 0;
        for (int k = 0; k < 120; ++k)
        {
            for (int i = 0; i < block; ++i, ++t)
            {
                const double x = MathConstants<double>::twoPi * t / sr;
                const float bass = 0.30f * (float) std::sin (55.0 * x);
                const float midL = 0.16f * (float) std::sin (220.0 * x + 0.35), midR = 0.16f * (float) std::sin (220.0 * x);
                const float nl = rng.nextFloat() * 2.0f - 1.0f, nr = rng.nextFloat() * 2.0f - 1.0f;
                hl = nl - 0.6f * hl;   // hell gefärbtes Rauschen
                hr = nr - 0.6f * hr;
                buffer.setSample (0, i, bass + midL + 0.10f * hl);
                buffer.setSample (1, i, bass + midR + 0.10f * hr);
            }
            demo.process (buffer, settings());
        }
    }

    Stereo2Dsp dsp, demo;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Stereo2Processor(); }
