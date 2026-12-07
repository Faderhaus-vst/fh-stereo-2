#pragma once

// FH Stereo 2 im Look der FH Profi-Linie (kit/FhPro.h). Vorlage: profi-linie-handoff, Abschnitt "FH Stereo 2"
// (Anzeigen wie im bisherigen Plugin, im FH-Look), mockups/quelle/Stereo2.dc.html (Maße in Design-Pixeln 960 x 520).
//
//   links   je Band eine Breitenlinie -100..+100 % mit Punktgriff (senkrecht ziehen) und Wert darüber, Split-Linien mit
//           Kreisgriff oben (waagerecht ziehen), unten je Band die gemessene Breite ("Measured")
//   rechts  Vektorskop als Vollkreis mit L/M/R und Punktwolke, darunter die Korrelation -1..+1
//   unten   Konsole: Bands 1-4 als Pillen, Amount als Ring, MONO SPREAD mit Spread Time, Bass Mono, Side Return

#include "FhPro.h"
#include "Stereo2Dsp.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace s2ui
{
    namespace pro = pb::pro;

    //==============================================================================
    /** Beschriftung über einem Bauteil (BANDS). */
    class Caption : public juce::Component
    {
    public:
        explicit Caption (const juce::String& textKey) : key (textKey)   { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics& g) override
        {
            pro::drawText (g, pro::upper (pb::tr (key)), getLocalBounds().toFloat(), pro::font (10.5f, pro::Weight::bold, 0.13f),
                           pro::lookOf (*this).tokens().muted, juce::Justification::centredLeft);
        }

    private:
        juce::String key;
    };

    inline juce::Colour negative (bool dark)   { return dark ? juce::Colour (0xffff8a7a) : juce::Colour (0xffc0392b); }

    //==============================================================================
    /** Anzeige wie im bisherigen Plugin, im FH-Look: links je Band eine Breitenlinie -100..+100 % mit Punktgriff
        (senkrecht ziehen), Split-Linien mit Kreisgriff oben (waagerecht ziehen), unten "Measured"; rechts in einer Box
        das Vektorskop (Vollkreis, L/M/R, Punktwolke) und die Korrelation -1..+1. */
    class Display : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        Display (juce::AudioProcessorValueTreeState& p, std::function<Stereo2Dsp::Settings()> settingsFn, const Stereo2Dsp::Meters& m)
            : params (p), settings (std::move (settingsFn)), meters (m)
        {
        }

        bool hitTest (int x, int y) override   { return y < 358 && x < 596; }

        void paint (juce::Graphics& g) override
        {
            const auto& look = pro::lookOf (*this);
            paintBands (g, look);
            paintScope (g, look);
        }

        //--- Maus ----------------------------------------------------------------------
        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto h = hitAt (e.position);
            if (h.split != hoverSplit || h.band != hoverBand)
            {
                hoverSplit = h.split;
                hoverBand = h.split >= 0 ? -1 : h.band;
                setMouseCursor (hoverSplit >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                                : hoverBand >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override   { hoverSplit = hoverBand = -1; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto h = hitAt (e.position);
            if (h.split >= 0)
            {
                dragSplit = h.split;
                drag = std::make_unique<pro::ParamRef> (params, splitParamId (h.split));
            }
            else if (h.band >= 0)
            {
                dragBand = h.band;
                drag = std::make_unique<pro::ParamRef> (params, "width" + juce::String (h.band + 1));
            }
            if (drag != nullptr)
            {
                dragStart = drag->plain();
                drag->begin();
            }
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (drag == nullptr)
                return;
            const float fine = e.mods.isShiftDown() ? pro::interact::fineFactor : 1.0f;
            if (dragSplit >= 0)
            {
                const auto s = settings();
                const auto splits = Stereo2Dsp::sortedSplits (s, 48000.0);
                const int bands = numBands (s);
                const float lo = dragSplit == 0 ? 20.0f : splits[(size_t) dragSplit - 1] * 1.15f;
                const float hi = dragSplit >= bands - 2 ? 20000.0f : splits[(size_t) dragSplit + 1] / 1.15f;
                const float x = bx (dragStart) + (float) e.getDistanceFromDragStartX() * fine;
                drag->setPlain (juce::jlimit (lo, juce::jmax (lo, hi), hzFor (x)));
            }
            else
            {
                // 220 px = voller Weg (-100..+100 %)
                drag->setPlain (juce::jlimit (-100.0f, 100.0f, dragStart - (float) e.getDistanceFromDragStartY() * fine * 200.0f / 220.0f));
            }
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (drag != nullptr)
                drag->end();
            drag.reset();
            dragSplit = dragBand = -1;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto h = hitAt (e.position);
            if (h.split >= 0)      pro::ParamRef (params, splitParamId (h.split)).reset();
            else if (h.band >= 0)  pro::ParamRef (params, "width" + juce::String (h.band + 1)).reset();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto h = hitAt (e.position);
            if (h.band >= 0 && h.split < 0)
            {
                pro::ParamRef r (params, "width" + juce::String (h.band + 1));
                r.setOnce01 (r.value01() + pro::interact::wheelDelta (w, e.mods.isShiftDown()) * 2.5f);
            }
        }

        juce::String getTooltip() override
        {
            return getMouseXYRelative().x < 596 ? pb::tr ("tip.bands") : juce::String();
        }

    private:
        static constexpr float cy = 178.0f, ox = 773.0f, oy = 160.0f, scopeR = 112.0f;
        struct Hit { int split = -1, band = -1; };

        static float bx (float hz)    { return 20.0f + std::log (hz / 20.0f) / std::log (1000.0f) * 560.0f; }
        static float hzFor (float x)  { return 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (x - 20.0f) / 560.0f)); }
        static float wy (float w)     { return cy - juce::jlimit (-100.0f, 100.0f, w) / 100.0f * 110.0f; }
        static int numBands (const Stereo2Dsp::Settings& s)   { return juce::jlimit (1, Stereo2Dsp::numBands, s.bands); }

        static std::pair<float, float> region (const std::array<float, 3>& splits, int bands, int b)
        {
            return { b == 0 ? 20.0f : bx (splits[(size_t) b - 1]), b == bands - 1 ? 580.0f : bx (splits[(size_t) b]) };
        }

        /** ID des Parameters, der die k-kleinste Trennfrequenz hält (der DSP sortiert, die Parameter nicht). */
        juce::String splitParamId (int k) const
        {
            const int used = juce::jlimit (1, 3, settings().bands - 1);
            std::vector<std::pair<float, int>> v;
            for (int i = 0; i < used; ++i)
                v.push_back ({ params.getRawParameterValue ("split" + juce::String (i + 1))->load(), i });
            std::sort (v.begin(), v.end());
            return "split" + juce::String (v[(size_t) juce::jlimit (0, used - 1, k)].second + 1);
        }

        Hit hitAt (juce::Point<float> p) const
        {
            const auto s = settings();
            const int bands = numBands (s);
            const auto splits = Stereo2Dsp::sortedSplits (s, 48000.0);
            Hit h;
            float best = 8.0f;
            for (int k = 0; k < bands - 1; ++k)
            {
                const float d = std::abs (p.x - bx (splits[(size_t) k]));
                if (d < best && p.y < 300.0f)
                {
                    best = d;
                    h.split = k;
                }
            }
            for (int b = 0; b < bands; ++b)
            {
                const auto [x0, x1] = region (splits, bands, b);
                if (p.x >= x0 && p.x < x1 && p.y < 300.0f)
                    h.band = b;
            }
            return h;
        }

        void paintBands (juce::Graphics& g, const pro::Look& look) const
        {
            const auto& T = look.tokens();
            const auto acc = look.acc();
            const auto small = pro::font (10.0f, pro::Weight::semiBold, 0.0f, true);

            for (auto [hz, text] : { std::pair<float, const char*> { 50.0f, "50" }, { 100.0f, "100" }, { 200.0f, "200" }, { 500.0f, "500" },
                                     { 1000.0f, "1k" }, { 2000.0f, "2k" }, { 5000.0f, "5k" }, { 10000.0f, "10k" } })
            {
                g.setColour (T.grid);
                g.fillRect (juce::Rectangle<float> (bx (hz) - 0.5f, 24.0f, 1.0f, 306.0f));
                pro::drawText (g, text, { bx (hz) + 3.0f, 334.0f, 40.0f, pro::lineHeight (10.0f) }, small, T.faint, juce::Justification::centredLeft);
            }
            g.setColour (T.grid2);
            g.fillRect (juce::Rectangle<float> (20.0f, cy - 0.5f, 560.0f, 1.0f));
            for (float w : { 100.0f, 50.0f, -50.0f, -100.0f })
            {
                g.setColour (T.grid);
                g.fillRect (juce::Rectangle<float> (20.0f, wy (w) - 0.5f, 560.0f, 1.0f));
                pro::drawText (g, pro::fmt::realMinus ((w > 0.0f ? "+" : "-") + juce::String ((int) std::abs (w))),
                               { 516.0f, wy (w) - 14.0f, 60.0f, pro::lineHeight (10.0f) }, small, T.faint, juce::Justification::centredRight);
            }
            pro::drawText (g, pro::upper (pb::tr ("label.measured")), { 24.0f, 312.0f, 200.0f, pro::lineHeight (9.5f) },
                           pro::font (9.5f, pro::Weight::bold, 0.12f), T.muted, juce::Justification::centredLeft);

            const auto s = settings();
            const int bands = numBands (s);
            const auto splits = Stereo2Dsp::sortedSplits (s, 48000.0);
            const float amount = juce::jlimit (0.0f, 1.0f, s.amount);
            const auto handleBg = look.dark ? juce::Colour (0xff16181b) : juce::Colours::white;

            for (int b = 0; b < bands; ++b)
            {
                const auto [r0, r1] = region (splits, bands, b);
                const float x0 = r0 + 4.0f, x1 = r1 - 4.0f, raw = Stereo2Dsp::bandWidth (s, b), y = wy (raw * amount);
                const bool active = hoverBand == b || dragBand == b;
                juce::Path line;
                line.startNewSubPath (x0, y);
                line.lineTo (x1, y);
                g.setColour (acc.withAlpha (active ? 0.3f : 0.16f));
                g.strokePath (line, juce::PathStrokeType (8.0f));
                g.setColour (look.lineColour());
                g.strokePath (line, juce::PathStrokeType (2.4f));

                const float cx = (r0 + r1) * 0.5f;
                const float hr = active ? 8.0f * pro::interact::hoverGrow : 8.0f;
                const auto handle = juce::Rectangle<float> (2.0f * hr, 2.0f * hr).withCentre ({ cx, y });
                g.setColour (handleBg);
                g.fillEllipse (handle);
                g.setColour (acc);
                g.drawEllipse (handle.reduced (1.25f), 2.5f);
                if (x1 - x0 >= 40.0f)
                {
                    const int i = juce::roundToInt (raw);
                    pro::drawText (g, pro::fmt::realMinus ((i > 0 ? "+" : "") + juce::String (i) + " %"), { cx - 50.0f, y - 30.0f, 100.0f, pro::lineHeight (12.0f) },
                                   pro::font (12.0f, pro::Weight::bold, 0.0f, true), active ? look.accText() : T.text);
                }

                // gemessene Breite des Ausgangs: 0 mono, 1 breit, 2 gegenphasig (ab 1,6 Warnfarbe)
                const float measured = meters.bandWidth[(size_t) b].load();
                const float mw = x1 - x0;
                g.setColour (T.track);
                g.fillRoundedRectangle ({ x0, 304.0f, mw, 4.0f }, 2.0f);
                const float frac = juce::jlimit (0.04f, 1.0f, measured * 0.5f);
                g.setColour ((measured > 1.6f ? negative (look.dark) : acc).withAlpha (0.7f));
                g.fillRoundedRectangle ({ x0 + mw * 0.5f - frac * mw * 0.5f, 304.0f, frac * mw, 4.0f }, 2.0f);
            }

            for (int k = 0; k < bands - 1; ++k)
            {
                const float x = bx (splits[(size_t) k]);
                const bool active = hoverSplit == k || dragSplit == k;
                g.setColour (acc);
                g.fillRect (juce::Rectangle<float> (x - 0.8f, 34.0f, 1.6f, 262.0f));
                const float r = active ? 6.0f * pro::interact::hoverGrow : 6.0f;
                const auto c = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre ({ x, 26.0f });
                g.setColour (handleBg);
                g.fillEllipse (c);
                g.setColour (acc);
                g.drawEllipse (c, 2.0f);
                if (active)
                {
                    const auto text = pro::fmt::hz (splits[(size_t) k]);
                    const auto cb = pro::chipBounds ({}, text, pro::ChipStyle::accent);
                    const bool left = x > 520.0f;
                    pro::drawChip (g, { left ? x - 12.0f - cb.getWidth() : x + 12.0f, 15.0f }, text, look);
                }
            }
        }

        void paintScope (juce::Graphics& g, const pro::Look& look) const
        {
            const auto& T = look.tokens();
            const auto acc = look.acc();
            const auto box = juce::Rectangle<float> (600.0f, 14.0f, 346.0f, 350.0f);
            g.setColour (look.dark ? juce::Colour (12, 14, 16).withAlpha (0.55f) : juce::Colours::white.withAlpha (0.7f));
            g.fillRoundedRectangle (box, 12.0f);
            g.setColour (T.line2);
            g.drawRoundedRectangle (box.reduced (0.5f), 12.0f, 1.0f);

            const juce::Point<float> c (ox, oy);
            const float d = scopeR * 0.70710678f;
            juce::Path grid;
            grid.addEllipse (juce::Rectangle<float> (2.0f * scopeR, 2.0f * scopeR).withCentre (c));
            grid.addEllipse (juce::Rectangle<float> (scopeR, scopeR).withCentre (c));
            grid.startNewSubPath (ox - scopeR, oy); grid.lineTo (ox + scopeR, oy);
            grid.startNewSubPath (ox, oy - scopeR); grid.lineTo (ox, oy + scopeR);
            grid.startNewSubPath (ox - d, oy - d);  grid.lineTo (ox + d, oy + d);
            grid.startNewSubPath (ox + d, oy - d);  grid.lineTo (ox - d, oy + d);
            g.setColour (T.grid);
            g.strokePath (grid, juce::PathStrokeType (1.0f));

            const auto lab = pro::font (10.0f, pro::Weight::bold);
            pro::drawText (g, "M", { ox - 20.0f, oy - scopeR - 16.0f, 40.0f, pro::lineHeight (10.0f) }, lab, T.muted);
            pro::drawText (g, "L", { ox - d - 14.0f, oy - d - 14.0f, 12.0f, pro::lineHeight (10.0f) }, lab, T.muted, juce::Justification::centredLeft);
            pro::drawText (g, "R", { ox + d + 6.0f, oy - d - 14.0f, 12.0f, pro::lineHeight (10.0f) }, lab, T.muted, juce::Justification::centredLeft);

            // Punktwolke: Skalierung folgt dem Pegel, damit auch leise Signale das Bild füllen
            const float target = 0.9f / juce::jmax (0.03f, meters.level.load());
            scale = scale <= 0.0f ? target : scale + 0.25f * (target - scale);
            meters.readScope (points, 1024);
            {
                juce::Graphics::ScopedSaveState save (g);
                juce::Path clip;
                clip.addEllipse (juce::Rectangle<float> (2.0f * scopeR, 2.0f * scopeR).withCentre (c));
                g.reduceClipRegion (clip);
                const float k = scopeR * scale * 0.70710678f;
                for (size_t i = 0; i + 1 < points.size(); i += 2)
                {
                    const float L = points[i], R = points[i + 1];
                    g.setColour (acc.withAlpha (0.3f + 0.55f * std::abs (std::sin ((float) i))));
                    g.fillEllipse (ox + (R - L) * k - 1.6f, oy - (L + R) * k - 1.6f, 3.2f, 3.2f);
                }
            }

            // Korrelation
            const float corr = juce::jlimit (-1.0f, 1.0f, meters.correlation.load());
            pro::drawText (g, pro::upper (pb::tr ("label.correlation")), { 624.0f, 308.0f, 200.0f, pro::lineHeight (9.5f) },
                           pro::font (9.5f, pro::Weight::bold, 0.12f), T.muted, juce::Justification::centredLeft);
            pro::drawText (g, pro::fmt::realMinus ((corr > 0.0f ? "+" : corr < 0.0f ? "-" : "") + pro::fmt::number (std::abs (corr), 2)),
                           { 822.0f, 306.0f, 100.0f, pro::lineHeight (11.0f) }, pro::font (11.0f, pro::Weight::bold, 0.0f, true), T.text,
                           juce::Justification::centredRight);
            const auto tiny = pro::font (9.0f, pro::Weight::semiBold, 0.0f, true);
            pro::drawText (g, pro::fmt::realMinus ("-1"), { 624.0f, 340.0f, 30.0f, pro::lineHeight (9.0f) }, tiny, T.faint, juce::Justification::centredLeft);
            pro::drawText (g, "+1", { 892.0f, 340.0f, 30.0f, pro::lineHeight (9.0f) }, tiny, T.faint, juce::Justification::centredRight);
            g.setColour (T.track);
            g.fillRoundedRectangle ({ 624.0f, 330.0f, 298.0f, 6.0f }, 3.0f);
            g.setColour (corr < 0.0f ? negative (look.dark) : acc);
            g.fillRoundedRectangle ({ corr >= 0.0f ? ox : ox + corr * 149.0f, 330.0f, juce::jmax (2.0f, std::abs (corr) * 149.0f), 6.0f }, 3.0f);
            g.setColour (T.faint);
            g.fillRect (juce::Rectangle<float> (ox - 0.5f, 326.0f, 1.0f, 14.0f));
        }

        juce::AudioProcessorValueTreeState& params;
        std::function<Stereo2Dsp::Settings()> settings;
        const Stereo2Dsp::Meters& meters;
        mutable std::vector<float> points;
        mutable float scale = 0.0f;
        std::unique_ptr<pro::ParamRef> drag;
        float dragStart = 0.0f;
        int dragSplit = -1, dragBand = -1, hoverSplit = -1, hoverBand = -1;
    };

    //==============================================================================
    class Editor : public pro::Editor
    {
    public:
        Editor (pb::Processor& p, std::function<Stereo2Dsp::Settings()> settingsFn, const Stereo2Dsp::Meters& m)
            : pro::Editor (p, pro::accentFor ("Stereo 2")), display (p.params, std::move (settingsFn), m), bandsCaption ("param.bands"),
              bands (p.params, "bands", 22, 9, 11.0f), amount (p.params, "amount"), spread (p.params, "spread", "param.spread"),
              spreadTime (p.params, "spreadTime", 84), bassMono (p.params, "bassMono", 58), sideReturn (p.params, "return", 58)
        {
            auto& c = content();
            c.addAndMakeVisible (display);
            c.addAndMakeVisible (shade);
            for (auto* comp : std::initializer_list<juce::Component*> { &bandsCaption, &bands, &amount, &spread, &spreadTime, &bassMono, &sideReturn })
                c.addAndMakeVisible (comp);

            bassMono.setFormatter ([] (float v) { return v <= Stereo2Dsp::bassMonoOffHz + 0.01f ? pb::tr ("kit.off") : pro::fmt::hz (juce::jmax (20.0f, v)); });
            sideReturn.setFormatter ([] (float v) { return v <= Stereo2Dsp::returnOffDb + 0.01f ? pb::tr ("kit.off") : pro::fmt::db (v); });
            sideReturn.setBipolar (false);   // linker Anschlag = Aus: Bogen vom Anfang
            spread.setTooltipKey ("tip.spread");
            sideReturn.setTooltipKey ("tip.return");
            bassMono.setTooltipKey ("tip.bassMono");

            setHintKey ("hint.stereo");
            layoutContent();
            tick();
        }

    protected:
        void layoutContent() override
        {
            // Konsole: 162 hoch am unteren Rand des Inhalts (Oberkante 358), Maße aus Stereo2.dc.html
            constexpr int top = contentH - 162;
            display.setBounds (0, 0, designW, contentH);
            shade.setBounds (0, top, designW, 162);
            bandsCaption.setBounds (24, top + 22, 200, 14);
            bands.setBounds (24, top + 22 + 14 + 6, bands.preferredSize().x, 22);
            amount.setTopCentre (230, top + 4);
            spread.setTopCentre (420, top + 26);
            spreadTime.setTopCentre (420, top + 68);
            bassMono.setTopCentre (560, top + 60 - (58 + 12) / 2);
            sideReturn.setTopCentre (670, top + 60 - (58 + 12) / 2);
        }

        void tick() override
        {
            display.repaint (0, 0, designW, 366);
        }

    private:
        Display display;
        pro::ConsoleShade shade;
        Caption bandsCaption;
        pro::Pills bands;
        pro::RingKnob amount;
        pro::GlowTag spread;
        pro::ArcSlider spreadTime;
        pro::Knob bassMono, sideReturn;
    };
}
