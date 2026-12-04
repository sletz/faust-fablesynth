#include "FableEditor.h"

#include <cmath>
#include <functional>
#include <map>

namespace fable
{
//==============================================================================
// Tokens of the web page (web/style.css, from the original's DESIGN.md).
namespace colours
{
const juce::Colour cyan { 0xff4de8ff }, amber { 0xffffa14d }, violet { 0xffb18cff }, slate { 0xff9fb4d8 };
const juce::Colour voidBg { 0xff06070b }, panelHigh { 0xff181c26 }, panelLow { 0xff0d1017 }, well { 0xff07090e };
const juce::Colour knobBody { 0xff161b25 }, controlFill { 0xff11141c }, valueWell { 0xff0a0d13 };
const juce::Colour textIce { 0xffdfe6f3 }, textDim { 0xff6b768c }, pointer { 0xffe8edf7 };
const juce::Colour hairline { 0x12ffffff }, frameGhost { 0x309fb4d8 }, hot { 0xffff6a5a };
} // namespace colours

static juce::Font mono (float size, bool bold = false)
{
    return juce::Font (juce::Font::getDefaultMonospacedFontName(), size, bold ? juce::Font::bold : juce::Font::plain);
}

static juce::Font caps (float size)
{
    return mono (size, true).withExtraKerningFactor (0.14f);
}

static juce::Font display (float size)
{
    return juce::Font ("Avenir Next", size, juce::Font::plain).withExtraKerningFactor (0.14f);
}

static const ParamInfo* infoOf (const juce::String& pid)
{
    for (const auto& p : params)
        if (pid == p.pid)
            return &p;
    jassertfalse;
    return nullptr;
}

//==============================================================================
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour (juce::ComboBox::backgroundColourId, colours::controlFill);
        setColour (juce::ComboBox::textColourId, colours::textIce);
        setColour (juce::ComboBox::outlineColourId, colours::hairline);
        setColour (juce::ComboBox::arrowColourId, colours::textDim);
        setColour (juce::PopupMenu::backgroundColourId, colours::panelHigh);
        setColour (juce::PopupMenu::textColourId, colours::textIce);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, colours::cyan.withAlpha (0.18f));
        setColour (juce::PopupMenu::highlightedTextColourId, colours::cyan);
        setColour (juce::TextButton::buttonColourId, colours::panelLow);
        setColour (juce::TextButton::buttonOnColourId, colours::cyan);
        setColour (juce::TextButton::textColourOffId, colours::textIce);
        setColour (juce::TextButton::textColourOnId, colours::voidBg);
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override { return mono (11.0f); }
    juce::Font getPopupMenuFont() override { return mono (12.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return caps (10.0f); }

    void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box) override
    {
        const auto r = juce::Rectangle<float> (0, 0, float (w), float (h)).reduced (0.5f);
        g.setColour (colours::controlFill);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (box.hasKeyboardFocus (false) ? colours::cyan : colours::hairline);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        juce::Path arrow;
        const float x = float (w) - 10.0f, y = float (h) * 0.5f;
        arrow.addTriangle (x - 3.5f, y - 2.0f, x + 3.5f, y - 2.0f, x, y + 2.5f);
        g.setColour (colours::textDim);
        g.fillPath (arrow);
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (2, 0, box.getWidth() - 16, box.getHeight());
        label.setFont (getComboBoxFont (box));
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = b.getToggleState();
        g.setColour (on ? colours::cyan : colours::panelLow);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (on ? colours::cyan : (over || down ? colours::cyan.withAlpha (0.5f) : colours::hairline));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool) override
    {
        g.setFont (getTextButtonFont (b, b.getHeight()));
        g.setColour (b.getToggleState() ? colours::voidBg : (over ? colours::cyan : colours::textIce));
        g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
    }
};

//==============================================================================
// Knob: a rotary control of one host parameter; the value replaces the label
// while the pointer is over it. Double-click: default value.
class Knob : public juce::Component
{
public:
    enum Size { big = 60, normal = 46, small = 38, tiny = 26 };

    Knob (FableProcessor& p, const juce::String& pid, juce::Colour accentColour, Size s = normal, juce::String text = "<info>")
        : info (*infoOf (pid)), accent (accentColour), size (s)
    {
        label = text == "<info>" ? juce::String::fromUTF8 (info.label) : text;
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setMouseDragSensitivity (220);
        if (auto* param = p.parameter (pid))
        {
            attachment = std::make_unique<juce::SliderParameterAttachment> (*param, slider);
            slider.setDoubleClickReturnValue (true, info.def);
        }
        else
        {
            slider.setEnabled (false);
        }
        slider.setTooltip (parameterName (info));
        slider.onValueChange = [this] { repaint(); };
        slider.addMouseListener (this, false);
        slider.owner = this;
        addAndMakeVisible (slider);
    }

    int preferredWidth() const { return size == tiny ? 30 : int (size) + 12; }
    int preferredHeight() const { return size == tiny ? int (size) : int (size) + 14; }

    void resized() override
    {
        const int d = int (size);
        slider.setBounds ((getWidth() - d) / 2, 0, d, d);
    }

    void paint (juce::Graphics& g) override
    {
        if (size == tiny)
            return;
        const bool active = slider.isMouseOverOrDragging();
        g.setFont (caps (8.0f));
        g.setColour (active ? accent : colours::textDim);
        g.drawText (active ? formatValue (info, float (slider.getValue())) : label,
                    juce::Rectangle<int> (-10, int (size), getWidth() + 20, 13), juce::Justification::centred, false);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override { repaint(); }

private:
    struct Dial : public juce::Slider
    {
        Knob* owner = nullptr;
        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float r = juce::jmin (b.getWidth(), b.getHeight()) * 0.5f;
            const auto c = b.getCentre();
            const auto rp = getRotaryParameters();
            const float pos = float (valueToProportionOfLength (getValue()));
            const float angle = rp.startAngleRadians + pos * (rp.endAngleRadians - rp.startAngleRadians);
            const float stroke = r > 20 ? 4.0f : 3.0f;
            const float arcR = r - stroke * 0.5f - 0.5f;
            auto arc = [&] (float a0, float a1, juce::Colour col) {
                juce::Path p;
                p.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, a0, a1, true);
                g.setColour (col);
                g.strokePath (p, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            arc (rp.startAngleRadians, rp.endAngleRadians, colours::valueWell);
            // Bipolar controls fill from the centre.
            const auto& info = owner->info;
            const bool bipolar = info.min < 0 && info.max > 0;
            const float from = bipolar ? (rp.startAngleRadians + rp.endAngleRadians) * 0.5f : rp.startAngleRadians;
            if (std::abs (angle - from) > 0.01f)
                arc (juce::jmin (from, angle), juce::jmax (from, angle), isEnabled() ? owner->accent : colours::textDim);
            const float bodyR = r - stroke - 3.0f;
            g.setColour (colours::knobBody);
            g.fillEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2, bodyR * 2);
            g.setColour (juce::Colour (0x14ffffff));
            g.drawEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2, bodyR * 2, 1.0f);
            const auto tip = c.getPointOnCircumference (bodyR - 2.0f, angle);
            const auto base = c.getPointOnCircumference (bodyR * 0.35f, angle);
            g.setColour (colours::pointer);
            g.drawLine ({ base, tip }, r > 20 ? 2.2f : 1.6f);
        }
    };

    const ParamInfo& info;
    juce::Colour accent;
    Size size;
    juce::String label;
    Dial slider;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
};

//==============================================================================
// Menu: a choice parameter; items from `count` on are shown but disabled (the
// user wavetables are not part of the port).
class Menu : public juce::Component
{
public:
    Menu (FableProcessor& p, const juce::String& pid, juce::String text = "<info>", int count = -1)
        : info (*infoOf (pid))
    {
        label = text == "<info>" ? juce::String::fromUTF8 (info.label) : text;
        for (int i = 0; i < info.numOptions; ++i)
        {
            box.addItem (juce::String::fromUTF8 (info.options[i]), i + 1);
            if (count >= 0 && i >= count)
                box.setItemEnabled (i + 1, false);
        }
        box.setTooltip (parameterName (info));
        if (auto* param = p.parameter (pid))
        {
            attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                box.setSelectedItemIndex (juce::roundToInt (v - info.min), juce::dontSendNotification);
            });
            box.onChange = [this] {
                if (box.getSelectedItemIndex() >= 0)
                    attachment->setValueAsCompleteGesture (info.min + float (box.getSelectedItemIndex()));
            };
            attachment->sendInitialUpdate();
        }
        addAndMakeVisible (box);
    }

    bool hasLabel() const { return label.isNotEmpty(); }
    int preferredHeight() const { return hasLabel() ? 34 : 22; }

    void resized() override { box.setBounds (getLocalBounds().removeFromBottom (22)); }

    void paint (juce::Graphics& g) override
    {
        if (! hasLabel())
            return;
        g.setFont (caps (8.0f));
        g.setColour (colours::textDim);
        g.drawText (label, getLocalBounds().removeFromTop (11), juce::Justification::left, false);
    }

private:
    const ParamInfo& info;
    juce::String label;
    juce::ComboBox box;
    std::unique_ptr<juce::ParameterAttachment> attachment;
};

//==============================================================================
// Toggle of a boolean parameter: a round power button or a pill.
class Toggle : public juce::Button
{
public:
    enum Style { power, pill };

    Toggle (FableProcessor& p, const juce::String& pid, Style s, juce::Colour accentColour, juce::String text = {})
        : juce::Button (text), style (s), accent (accentColour)
    {
        if (auto* param = p.parameter (pid))
        {
            attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                on = v > 0.5f;
                repaint();
                if (onState)
                    onState (on);
            });
            attachment->sendInitialUpdate();
        }
        setTooltip (parameterName (*infoOf (pid)));
    }

    std::function<void (bool)> onState;
    bool isOn() const { return on; }
    int preferredWidth() const { return style == power ? 16 : juce::roundToInt (caps (9.0f).getStringWidthFloat (getButtonText())) + 18; }

    void clicked() override
    {
        if (attachment != nullptr)
            attachment->setValueAsCompleteGesture (on ? 0.0f : 1.0f);
    }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        if (style == power)
        {
            r = r.withSizeKeepingCentre (15, 15);
            g.setColour (colours::controlFill);
            g.fillEllipse (r);
            g.setColour (over ? accent.withAlpha (0.6f) : colours::hairline);
            g.drawEllipse (r, 1.0f);
            const auto dot = r.reduced (4.0f);
            if (on)
            {
                g.setColour (accent.withAlpha (0.35f));
                g.fillEllipse (dot.expanded (2.5f));
            }
            g.setColour (on ? accent : colours::textDim);
            g.fillEllipse (dot);
            return;
        }
        g.setColour (colours::controlFill);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (on ? accent.withAlpha (0.5f) : (over ? accent.withAlpha (0.35f) : colours::hairline));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        g.setFont (caps (9.0f));
        g.setColour (on ? accent : colours::textDim);
        g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
    }

private:
    Style style;
    juce::Colour accent;
    bool on = false;
    std::unique_ptr<juce::ParameterAttachment> attachment;
};

//==============================================================================
// Displays. Each one reads the values it draws, and repaints when one moves
// (refresh, called by the editor's timer).
class View : public juce::Component
{
public:
    View (FableProcessor& p, juce::StringArray ids) : proc (p), watched (std::move (ids))
    {
        values.resize (size_t (watched.size()), std::numeric_limits<float>::quiet_NaN());
        setInterceptsMouseClicks (false, false);
    }

    void refresh()
    {
        bool changed = false;
        for (int i = 0; i < watched.size(); ++i)
        {
            const float v = proc.value (watched[i]);
            if (v != values[size_t (i)])
            {
                values[size_t (i)] = v;
                changed = true;
            }
        }
        if (changed)
            repaint();
    }

protected:
    float get (int i) const { return values[size_t (i)]; }

    static void grid (juce::Graphics& g, juce::Rectangle<float> r, int nx, int ny)
    {
        g.setColour (colours::hairline);
        for (int i = 1; i < nx; ++i)
            g.drawVerticalLine (juce::roundToInt (r.getX() + r.getWidth() * float (i) / float (nx)), r.getY(), r.getBottom());
        for (int i = 1; i < ny; ++i)
            g.drawHorizontalLine (juce::roundToInt (r.getY() + r.getHeight() * float (i) / float (ny)), r.getX(), r.getRight());
    }

    void paintWell (juce::Graphics& g) const
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::well);
        g.fillRoundedRectangle (r, 9.0f);
        g.setColour (colours::hairline);
        g.drawRoundedRectangle (r, 9.0f, 1.0f);
    }

    FableProcessor& proc;
    juce::StringArray watched;
    std::vector<float> values;
};

// The table's frames in perspective, the frame at POS in front.
class WavetableView : public View
{
public:
    WavetableView (FableProcessor& p, const juce::String& prefix, juce::Colour accentColour)
        : View (p, { prefix + ".table", prefix + ".pos", prefix + ".on" }), accent (accentColour) {}

    void paint (juce::Graphics& g) override
    {
        paintWell (g);
        const auto area = getLocalBounds().toFloat();
        const float w = area.getWidth(), h = area.getHeight();
        grid (g, area, 8, 4);
        const int t = juce::roundToInt (get (0));
        const float pos = get (1);
        if (! juce::isPositiveAndBelow (t, wtTables))
        {
            g.setColour (colours::textDim);
            g.setFont (mono (10.0f));
            g.drawText ("USER TABLES ARE NOT PART OF THE PORT", getLocalBounds(), juce::Justification::centred);
            return;
        }
        const int F = wtFrames, n = wtPoints;
        const float depth = juce::jmin (46.0f, h * 0.42f), shift = juce::jmin (70.0f, w * 0.16f);
        const float x0 = 8, ww = w - 16 - shift, yBase = h - 12, amp = (h - depth - 22) / 2;
        auto frame = [&] (int f, int i) { return wavetables[(t * F + f) * n + (i % n)]; };
        auto line = [&] (auto&& wave, float k, juce::Colour colour, float width) {
            const float dx = shift * k / float (F - 1), dy = depth * k / float (F - 1);
            juce::Path p;
            for (int i = 0; i <= n; ++i)
            {
                const float x = x0 + dx + ww * float (i) / float (n), y = yBase - amp - dy - amp * wave (i);
                if (i == 0)
                    p.startNewSubPath (x, y);
                else
                    p.lineTo (x, y);
            }
            g.setColour (colour);
            g.strokePath (p, juce::PathStrokeType (width));
        };
        for (int k = F - 1; k >= 0; --k)
            line ([&] (int i) { return frame (k, i); }, float (k), colours::frameGhost, 1.0f);
        const float fpos = pos * float (F - 1);
        const int f0 = int (std::floor (fpos)), f1 = juce::jmin (F - 1, f0 + 1);
        const float a = fpos - float (f0);
        const auto colour = get (2) > 0.5f ? accent : colours::textDim;
        line ([&] (int i) { return frame (f0, i) + (frame (f1, i) - frame (f0, i)) * a; }, fpos, colour.withAlpha (0.25f), 5.0f);
        line ([&] (int i) { return frame (f0, i) + (frame (f1, i) - frame (f0, i)) * a; }, fpos, colour, 2.0f);
        g.setColour (colours::textDim);
        g.setFont (mono (9.0f));
        g.drawText (juce::String (wtNames[t]) + " · FRAME " + juce::String (fpos + 1, 1) + "/" + juce::String (F),
                    juce::Rectangle<int> (8, 3, getWidth() - 16, 12), juce::Justification::left);
    }

private:
    juce::Colour accent;
};

// Envelope: attack, hold, decay to the sustain level, release.
class EnvView : public View
{
public:
    EnvView (FableProcessor& p, const juce::String& env, juce::Colour accentColour)
        : View (p, { env + ".a", env + ".h", env + ".d", env + ".s", env + ".r", env + ".model", env + ".ac", env + ".dc", env + ".rc" }),
          accent (accentColour) {}

    void paint (juce::Graphics& g) override
    {
        paintWell (g);
        const auto area = getLocalBounds().toFloat();
        const float w = area.getWidth(), h = area.getHeight();
        grid (g, area, 8, 4);
        const float s = get (3), model = get (5);
        // Times on a square-root scale, so short and long envelopes both read.
        const float ta = std::sqrt (get (0)), th = std::sqrt (get (1)), td = std::sqrt (get (2)), tr = std::sqrt (get (4)), ts = 0.6f;
        float total = ta + th + td + ts + tr;
        if (total <= 0)
            total = 1;
        auto X = [&] (float t) { return 6 + (w - 12) * t / total; };
        auto Y = [&] (float v) { return h - 6 - (h - 14) * v; };
        // CLASSIC: linear attack, exponential decay and release; CURVE: the curve knobs.
        auto shape = [&] (float x, float c, bool rising) {
            const float k = model > 0.5f ? (c - 0.5f) * 10 : (rising ? 0.0f : 4.0f);
            if (std::abs (k) < 1e-3f)
                return x;
            return (1 - std::exp (-k * x)) / (1 - std::exp (-k));
        };
        juce::Path p;
        bool first = true;
        auto seg = [&] (float t0, float t1, float v0, float v1, float c, bool rising) {
            for (int i = 0; i <= 32; ++i)
            {
                const float x = float (i) / 32;
                const float px = X (t0 + (t1 - t0) * x), py = Y (v0 + (v1 - v0) * shape (x, c, rising));
                if (first)
                    p.startNewSubPath (px, py);
                else
                    p.lineTo (px, py);
                first = false;
            }
        };
        float t = 0;
        seg (t, t + ta, 0, 1, get (6), true);
        t += ta;
        seg (t, t + th, 1, 1, 0.5f, true);
        t += th;
        seg (t, t + td, 1, s, get (7), false);
        t += td;
        seg (t, t + ts, s, s, 0.5f, true);
        t += ts;
        seg (t, t + tr, s, 0, get (8), false);
        auto fill = p;
        fill.lineTo (X (total), h);
        fill.lineTo (X (0), h);
        fill.closeSubPath();
        g.setColour (accent.withAlpha (0.13f));
        g.fillPath (fill);
        g.setColour (accent);
        g.strokePath (p, juce::PathStrokeType (1.6f));
    }

private:
    juce::Colour accent;
};

// Magnitude of the analog prototypes, for display only (views.js filterMag).
static double filterMag (int type, double f, double fc, double res)
{
    const double q = 0.5 + res * res * 12, x = f / fc;
    const double re = 1 - x * x, im = x / q, den = std::hypot (re, im);
    switch (type)
    {
        case 0: return 1 / den;
        case 1: return 1 / (den * den) * juce::jmin (1.0, q * 0.7 + 0.3);
        case 2: return (x / q) / den * juce::jmax (1.0, q * 0.5);
        case 3: return (x * x) / den;
        case 4: return std::abs (1 - x * x) / den;
        case 5:
        {
            const double g = 0.3 + res * 0.65, ph = 2 * juce::MathConstants<double>::pi * x;
            return (1 - g) / std::hypot (1 - g * std::cos (ph), g * std::sin (ph)) * 1.4;
        }
        default:
        {
            double m = 0;
            const double ks[3][2] = { { 1, 1 }, { 2.4, 0.6 }, { 3.6, 0.4 } };
            for (auto& [k, gain] : ks)
            {
                const double y = f / (fc * k), qq = 4 + res * 8;
                m += gain * (y / qq) / std::hypot (1 - y * y, y / qq) * qq * 0.25;
            }
            return m;
        }
    }
}

// Response of filter 1 and, when on, filter 2.
class FilterView : public View
{
public:
    explicit FilterView (FableProcessor& p)
        : View (p, { "filter.on", "filter.type", "filter.cutoff", "filter.res",
                     "filter2.on", "filter2.type", "filter2.cutoff", "filter2.res", "filter.route" }) {}

    void paint (juce::Graphics& g) override
    {
        paintWell (g);
        const auto area = getLocalBounds().toFloat();
        const float w = area.getWidth(), h = area.getHeight();
        grid (g, area, 10, 4);
        auto Y = [&] (double db) { return float (h * 0.35 - db / 30 * h * 0.6); };
        auto curve = [&] (int base, juce::Colour colour) {
            if (get (base) < 0.5f)
                return;
            const int type = juce::roundToInt (get (base + 1));
            const double fc = get (base + 2), res = get (base + 3);
            juce::Path p;
            for (int i = 0; i <= int (w); i += 2)
            {
                const double f = 20 * std::pow (1000.0, double (i) / w);
                const float y = juce::jlimit (-2.0f, h + 2, Y (20 * std::log10 (juce::jmax (1e-6, filterMag (type, f, fc, res)))));
                if (i == 0)
                    p.startNewSubPath (float (i), y);
                else
                    p.lineTo (float (i), y);
            }
            g.setColour (colour);
            g.strokePath (p, juce::PathStrokeType (1.6f));
        };
        g.saveState();
        g.reduceClipRegion (getLocalBounds().reduced (1));
        curve (4, colours::violet);
        curve (0, colours::cyan);
        g.restoreState();
    }
};

// One cycle of the LFO shape (the port's lfoShape, lfoCustom).
class LfoView : public View
{
public:
    LfoView (FableProcessor& p, int lfo) : View (p, ids (lfo)) {}

    void paint (juce::Graphics& g) override
    {
        paintWell (g);
        const auto area = getLocalBounds().toFloat();
        const float w = area.getWidth(), h = area.getHeight();
        grid (g, area, 8, 2);
        const int shape = juce::roundToInt (get (0));
        const float phase = get (1);
        uint32_t seed = 12345;
        float held = 0;
        int lastStep = -1;
        juce::Path p;
        for (int i = 0; i <= int (w); ++i)
        {
            const float x = float (i) / w, ph = std::fmod (x + phase, 1.0f);
            float v;
            switch (shape)
            {
                case 0: v = std::sin (2 * juce::MathConstants<float>::pi * ph); break;
                case 1: v = 1 - 4 * std::abs (ph - 0.5f); break;
                case 2: v = 1 - 2 * ph; break;
                case 3: v = ph < 0.5f ? 1.0f : -1.0f; break;
                case 4:
                {
                    const int step = int (std::floor (x * 8));
                    if (step != lastStep)
                    {
                        seed = seed * 1103515245u + 12345u;
                        held = float (seed) / 4294967296.0f * 2 - 1;
                        lastStep = step;
                    }
                    v = held;
                    break;
                }
                default: v = custom (ph);
            }
            const float y = h / 2 - v * (h / 2 - 6);
            if (i == 0)
                p.startNewSubPath (float (i), y);
            else
                p.lineTo (float (i), y);
        }
        g.setColour (colours::amber);
        g.strokePath (p, juce::PathStrokeType (1.6f));
    }

private:
    static juce::StringArray ids (int l)
    {
        const juce::String pre = "lfo" + juce::String (l);
        juce::StringArray a { pre + ".shape", pre + ".phase", pre + ".pn" };
        for (int k = 1; k <= 16; ++k)
            a.addArray ({ pre + ".p" + juce::String (k) + ".x", pre + ".p" + juce::String (k) + ".y", pre + ".p" + juce::String (k) + ".c" });
        return a;
    }

    float custom (float ph) const
    {
        const int n = juce::roundToInt (get (2));
        if (n < 1)
            return 0;
        auto X = [&] (int i) { return get (3 + 3 * i); };
        auto Yv = [&] (int i) { return get (4 + 3 * i); };
        auto C = [&] (int i) { return get (5 + 3 * i); };
        int cnt = 0;
        for (int k = 0; k < n; ++k)
            cnt += X (k) <= ph ? 1 : 0;
        const bool before = cnt < 1;
        const int i = before ? n - 1 : cnt - 1;
        const float x0 = before ? X (i) - 1 : X (i), ya = Yv (i), c = C (i);
        const bool wraps = i == n - 1;
        const int j = wraps ? 0 : i + 1;
        const float x1 = wraps && ph >= X (i) ? X (j) + 1 : X (j), yb = Yv (j), span = x1 - x0;
        const float f0 = (ph - x0) / (span > 1e-9f ? span : 1.0f);
        const float kc = juce::jlimit (-1.0f, 1.0f, c) * 6;
        const float f = std::abs (c) >= 0.001f ? (std::exp (kc * f0) - 1) / (std::exp (kc) - 1) : f0;
        if (c > 1.5f)
            return 2 * ya - 1;
        return span > 1e-9f ? 2 * (ya + (yb - ya) * f) - 1 : 2 * yb - 1;
    }
};

//==============================================================================
// A panel of the device: title, optional power button and header controls.
class Panel : public juce::Component
{
public:
    Panel (const juce::String& panelTitle, juce::Colour accentColour) : title (panelTitle), accent (accentColour) {}

    juce::Colour accent;

    // The power button of the panel: dims the body while off.
    void setPower (FableProcessor& p, const juce::String& pid)
    {
        power = std::make_unique<Toggle> (p, pid, Toggle::power, accent);
        power->onState = [this] (bool on) { off = ! on; applyDim(); };
        addAndMakeVisible (*power);
        off = ! power->isOn();
    }

    template <typename C>
    C& add (std::unique_ptr<C> c, bool body = true)
    {
        auto& ref = *c;
        addAndMakeVisible (ref);
        if (body)
            bodyItems.push_back (&ref);
        owned.push_back (std::move (c));
        applyDim();
        return ref;
    }

    // Header controls, right-aligned.
    template <typename C>
    C& addExtra (std::unique_ptr<C> c)
    {
        extras.push_back (c.get());
        return add (std::move (c), false);
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::panelHigh);
        g.fillRoundedRectangle (r, 12.0f);
        g.setColour (colours::hairline);
        g.drawRoundedRectangle (r, 12.0f, 1.0f);
        g.setFont (display (11.0f));
        g.setColour (colours::textIce);
        g.drawText (title, juce::Rectangle<int> (power ? 36 : 12, 8, 200, 22), juce::Justification::centredLeft, false);
    }

    void resized() override
    {
        if (power)
            power->setBounds (12, 11, 16, 16);
        int x = getWidth() - 12;
        for (auto* e : extras)
        {
            const int w = e->getProperties().getWithDefault ("width", 110);
            e->setBounds (x - w, 8, w, 22);
            x -= w + 6;
        }
        layout (getLocalBounds().withTrimmedTop (36).reduced (12, 0).withTrimmedBottom (12));
    }

protected:
    virtual void layout (juce::Rectangle<int>) {}

    // Lays out knobs left to right from (x, y); returns the row height.
    static int row (juce::Rectangle<int> area, const std::vector<Knob*>& knobs, int gap = 4)
    {
        int x = area.getX(), h = 0;
        for (auto* k : knobs)
        {
            k->setBounds (x, area.getY(), k->preferredWidth(), k->preferredHeight());
            x += k->preferredWidth() + gap;
            h = juce::jmax (h, k->preferredHeight());
        }
        return h;
    }

private:
    juce::String title;
    std::unique_ptr<Toggle> power;
    bool off = false;
    std::vector<juce::Component*> bodyItems, extras;
    std::vector<std::unique_ptr<juce::Component>> owned;

    void applyDim()
    {
        for (auto* c : bodyItems)
            c->setAlpha (off ? 0.38f : 1.0f);
    }
};

// Small tab buttons switching pages inside a panel.
class TabRow : public juce::Component
{
public:
    TabRow (juce::StringArray names, juce::Colour accentColour, std::function<void (int)> select)
        : accent (accentColour), onSelect (std::move (select))
    {
        for (int i = 0; i < names.size(); ++i)
        {
            auto* b = buttons.add (new juce::TextButton (names[i]));
            b->setClickingTogglesState (false);
            b->onClick = [this, i] { choose (i); };
            b->setColour (juce::TextButton::buttonOnColourId, accent);
            addAndMakeVisible (b);
        }
        choose (0);
    }

    void choose (int i)
    {
        for (int k = 0; k < buttons.size(); ++k)
            buttons[k]->setToggleState (k == i, juce::dontSendNotification);
        onSelect (i);
    }

    void resized() override
    {
        int x = 0;
        for (auto* b : buttons)
        {
            b->setBounds (x, 0, 28, getHeight());
            x += 31;
        }
    }

private:
    juce::Colour accent;
    std::function<void (int)> onSelect;
    juce::OwnedArray<juce::TextButton> buttons;
};

//==============================================================================
// EDIT page panels (web/gui/layout.js).

class OscPanel : public Panel
{
public:
    OscPanel (FableProcessor& p, const juce::String& prefix, const juce::String& title, juce::Colour accentColour)
        : Panel (title, accentColour)
    {
        setPower (p, prefix + ".on");
        auto& table = addExtra (std::make_unique<Menu> (p, prefix + ".table", "", wtTables));
        table.getProperties().set ("width", 96);
        view = &add (std::make_unique<WavetableView> (p, prefix, accent));
        pos = &add (std::make_unique<Knob> (p, prefix + ".pos", accent, Knob::big));
        warp = &add (std::make_unique<Menu> (p, prefix + ".warp"));
        warpAmt = &add (std::make_unique<Knob> (p, prefix + ".warpamt", accent, Knob::small, "WARP"));
        for (auto* k : { ".oct", ".semi", ".fine", ".unison", ".detune", ".spread", ".blend", ".pan", ".level" })
            knobs.push_back (&add (std::make_unique<Knob> (p, prefix + k, accent, Knob::small)));
    }

    std::vector<View*> views() { return { view }; }

private:
    void layout (juce::Rectangle<int> r) override
    {
        auto top = r.removeFromTop (190);
        auto side = top.removeFromRight (104);
        view->setBounds (top.withTrimmedRight (8));
        pos->setBounds (side.removeFromTop (pos->preferredHeight()).withSizeKeepingCentre (pos->preferredWidth(), pos->preferredHeight()));
        side.removeFromTop (6);
        warp->setBounds (side.removeFromTop (warp->preferredHeight()).reduced (4, 0));
        side.removeFromTop (8);
        warpAmt->setBounds (side.removeFromTop (warpAmt->preferredHeight()).withSizeKeepingCentre (warpAmt->preferredWidth(), warpAmt->preferredHeight()));
        r.removeFromTop (10);
        int x = r.getX();
        const int gap = (r.getWidth() - int (knobs.size()) * knobs[0]->preferredWidth()) / int (knobs.size() - 1);
        for (auto* k : knobs)
        {
            k->setBounds (x, r.getY(), k->preferredWidth(), k->preferredHeight());
            x += k->preferredWidth() + gap;
        }
    }

    WavetableView* view;
    Knob *pos, *warpAmt;
    Menu* warp;
    std::vector<Knob*> knobs;
};

class UtilPanel : public Panel
{
public:
    explicit UtilPanel (FableProcessor& p) : Panel ("UTIL", colours::amber)
    {
        for (auto [pre, title, menu] : { std::tuple { "sub", "SUB", "sub.shape" }, std::tuple { "noise", "NOISE", "noise.type" } })
        {
            Block b;
            b.power = &add (std::make_unique<Toggle> (p, juce::String (pre) + ".on", Toggle::power, accent), false);
            b.title = title;
            b.menu = &add (std::make_unique<Menu> (p, menu, ""));
            const juce::String lvl = juce::String (pre) + ".level";
            if (juce::String (pre) == "sub")
                b.knobs = { &add (std::make_unique<Knob> (p, "sub.oct", accent, Knob::small)), &add (std::make_unique<Knob> (p, lvl, accent, Knob::small)) };
            else
                b.knobs = { &add (std::make_unique<Knob> (p, lvl, accent, Knob::small)) };
            blocks.push_back (b);
        }
        mono = &add (std::make_unique<Toggle> (p, "master.mono", Toggle::pill, accent, "MONO"));
        legato = &add (std::make_unique<Toggle> (p, "master.legato", Toggle::pill, accent, "LEGATO"));
        voiceKnobs = { &add (std::make_unique<Knob> (p, "master.glide", accent, Knob::small)),
                       &add (std::make_unique<Knob> (p, "master.volume", accent, Knob::small, "OUTPUT")) };
    }

    void paint (juce::Graphics& g) override
    {
        Panel::paint (g);
        g.setFont (caps (9.0f));
        g.setColour (colours::textIce);
        for (auto& [y, text] : titles)
            g.drawText (text, juce::Rectangle<int> (34, y, 80, 18), juce::Justification::centredLeft, false);
        g.setColour (colours::hairline);
        for (auto y : separators)
            g.drawHorizontalLine (y, 12.0f, float (getWidth() - 12));
    }

private:
    struct Block
    {
        Toggle* power;
        juce::String title;
        Menu* menu;
        std::vector<Knob*> knobs;
    };

    void layout (juce::Rectangle<int> r) override
    {
        titles.clear();
        separators.clear();
        const int blockH = r.getHeight() / 3;
        for (size_t i = 0; i < blocks.size(); ++i)
        {
            auto& b = blocks[i];
            auto area = r.removeFromTop (blockH);
            if (i > 0)
                separators.push_back (area.getY() - 4);
            auto head = area.removeFromTop (22);
            b.power->setBounds (head.removeFromLeft (16).withSizeKeepingCentre (16, 16));
            titles.push_back ({ head.getY() + 2, b.title });
            b.menu->setBounds (head.removeFromRight (80));
            area.removeFromTop (6);
            row (area, b.knobs);
        }
        separators.push_back (r.getY() - 4);
        auto head = r.removeFromTop (22);
        titles.push_back ({ head.getY() + 2, "VOICE" });
        titles.back().first = head.getY() + 2;
        head.removeFromLeft (52);
        mono->setBounds (head.removeFromLeft (mono->preferredWidth()).reduced (0, 2));
        head.removeFromLeft (4);
        legato->setBounds (head.removeFromLeft (legato->preferredWidth()).reduced (0, 2));
        r.removeFromTop (6);
        row (r, { voiceKnobs[0], voiceKnobs[1] });
    }

    std::vector<Block> blocks;
    Toggle *mono, *legato;
    std::vector<Knob*> voiceKnobs;
    std::vector<std::pair<int, juce::String>> titles;
    std::vector<int> separators;
};

class FilterPanel : public Panel
{
public:
    explicit FilterPanel (FableProcessor& p) : Panel ("FILTER", colours::cyan)
    {
        auto& route = addExtra (std::make_unique<Menu> (p, "filter.route", ""));
        route.getProperties().set ("width", 100);
        view = &add (std::make_unique<FilterView> (p));
        for (auto [pre, name, acc] : { std::tuple { "filter", "F1", colours::cyan }, std::tuple { "filter2", "F2", colours::violet } })
        {
            Row r;
            r.name = name;
            r.power = &add (std::make_unique<Toggle> (p, juce::String (pre) + ".on", Toggle::power, accent), false);
            r.type = &add (std::make_unique<Menu> (p, juce::String (pre) + ".type", ""));
            for (auto* k : { ".cutoff", ".res", ".drive", ".env", ".key" })
                r.knobs.push_back (&add (std::make_unique<Knob> (p, juce::String (pre) + k, acc, Knob::small)));
            auto knobs = r.knobs;
            auto type = r.type;
            r.power->onState = [knobs, type] (bool on) {
                for (auto* k : knobs)
                    k->setAlpha (on ? 1.0f : 0.38f);
                type->setAlpha (on ? 1.0f : 0.38f);
            };
            rows.push_back (r);
        }
    }

    std::vector<View*> views() { return { view }; }

    void paint (juce::Graphics& g) override
    {
        Panel::paint (g);
        g.setFont (caps (9.0f));
        for (auto& r : rows)
        {
            g.setColour (colours::hairline);
            g.drawHorizontalLine (r.power->getY() - 6, 12.0f, float (getWidth() - 12));
            g.setColour (colours::textIce);
            g.drawText (r.name, juce::Rectangle<int> (r.power->getRight() + 6, r.power->getY(), 30, 16), juce::Justification::centredLeft, false);
        }
    }

private:
    struct Row
    {
        juce::String name;
        Toggle* power;
        Menu* type;
        std::vector<Knob*> knobs;
    };

    void layout (juce::Rectangle<int> r) override
    {
        view->setBounds (r.removeFromTop (84));
        r.removeFromTop (12);
        for (auto& row_ : rows)
        {
            auto area = r.removeFromTop ((r.getHeight() + 6) / (&row_ == &rows[0] ? 2 : 1));
            auto head = area.removeFromTop (22);
            row_.power->setBounds (head.removeFromLeft (16).withSizeKeepingCentre (16, 16));
            head.removeFromLeft (34);
            row_.type->setBounds (head.removeFromLeft (90));
            area.removeFromTop (4);
            int x = area.getX();
            for (auto* k : row_.knobs)
            {
                k->setBounds (x, area.getY(), k->preferredWidth(), k->preferredHeight());
                x += k->preferredWidth() + 14;
            }
            r.removeFromTop (12);
        }
    }

    FilterView* view;
    std::vector<Row> rows;
};

// One envelope: display, model, ADSR with hold, CURVE shapes.
class EnvBlock : public juce::Component
{
public:
    EnvBlock (FableProcessor& p, const juce::String& env, juce::Colour accent)
        : view (p, env, accent), model (p, env + ".model", "")
    {
        addAndMakeVisible (view);
        addAndMakeVisible (model);
        for (auto* k : { ".a", ".h", ".d", ".s", ".r" })
            addAndMakeVisible (knobs.add (new Knob (p, env + k, accent, Knob::small)));
        for (auto* k : { ".ac", ".dc", ".rc" })
            addAndMakeVisible (curves.add (new Knob (p, env + k, accent, Knob::small)));
        modelId = env + ".model";
        proc = &p;
    }

    void refresh()
    {
        view.refresh();
        const float a = proc->value (modelId) > 0.5f ? 1.0f : 0.35f;
        for (auto* k : curves)
            k->setAlpha (a);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        view.setBounds (r.removeFromTop (84));
        r.removeFromTop (6);
        model.setBounds (r.removeFromTop (22).removeFromLeft (100));
        r.removeFromTop (6);
        auto place = [] (juce::Rectangle<int> area, juce::OwnedArray<Knob>& ks, int count) {
            const int w = area.getWidth() / count;
            for (int i = 0; i < ks.size(); ++i)
                ks[i]->setBounds (area.getX() + i * w + (w - ks[i]->preferredWidth()) / 2, area.getY(), ks[i]->preferredWidth(), ks[i]->preferredHeight());
        };
        place (r.removeFromTop (54), knobs, 5);
        r.removeFromTop (2);
        place (r.removeFromTop (54), curves, 5);
    }

private:
    EnvView view;
    Menu model;
    juce::OwnedArray<Knob> knobs, curves;
    juce::String modelId;
    FableProcessor* proc = nullptr;
};

class EnvPanel : public Panel
{
public:
    EnvPanel (FableProcessor& p, const juce::String& title, juce::Colour accentColour, juce::StringArray envs)
        : Panel (title, accentColour)
    {
        for (auto& e : envs)
            pages.push_back (&add (std::make_unique<EnvBlock> (p, e, accent)));
        if (pages.size() > 1)
            tabs = &add (std::make_unique<TabRow> (juce::StringArray { "1", "2" }, accent, [this] (int i) {
                for (size_t k = 0; k < pages.size(); ++k)
                    pages[k]->setVisible (int (k) == i);
            }));
    }

    void refresh()
    {
        for (auto* e : pages)
            e->refresh();
    }

private:
    void layout (juce::Rectangle<int> r) override
    {
        if (tabs != nullptr)
        {
            tabs->setBounds (r.removeFromTop (18).removeFromLeft (70));
            r.removeFromTop (6);
        }
        for (auto* e : pages)
            e->setBounds (r);
    }

    std::vector<EnvBlock*> pages;
    TabRow* tabs = nullptr;
};

class LfoBlock : public juce::Component
{
public:
    LfoBlock (FableProcessor& p, int l)
        : view (p, l)
    {
        const juce::String pre = "lfo" + juce::String (l);
        const auto acc = colours::amber;
        addAndMakeVisible (view);
        shape = std::make_unique<Menu> (p, pre + ".shape", "");
        addAndMakeVisible (*shape);
        for (auto [id, text] : { std::pair { ".sync", "SYNC" }, std::pair { ".retrig", "RETRIG" }, std::pair { ".oneshot", "1-SHOT" } })
            addAndMakeVisible (toggles.add (new Toggle (p, pre + id, Toggle::pill, acc, text)));
        rate = std::make_unique<Knob> (p, pre + ".rate", acc, Knob::small);
        div = std::make_unique<Menu> (p, pre + ".syncrate");
        rise = std::make_unique<Knob> (p, pre + ".rise", acc, Knob::small);
        phase = std::make_unique<Knob> (p, pre + ".phase", acc, Knob::small);
        bpm = std::make_unique<Knob> (p, "seq.bpm", acc, Knob::small, "BPM");
        for (juce::Component* c : { (juce::Component*) rate.get(), (juce::Component*) div.get(), (juce::Component*) rise.get(),
                                    (juce::Component*) phase.get(), (juce::Component*) bpm.get() })
            addAndMakeVisible (c);
        syncId = pre + ".sync";
        proc = &p;
    }

    void refresh()
    {
        view.refresh();
        const bool sync = proc->value (syncId) > 0.5f;
        rate->setVisible (! sync);
        div->setVisible (sync);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        view.setBounds (r.removeFromTop (84));
        r.removeFromTop (8);
        auto head = r.removeFromTop (22);
        shape->setBounds (head.removeFromLeft (96));
        for (auto* t : toggles)
        {
            head.removeFromLeft (6);
            t->setBounds (head.removeFromLeft (t->preferredWidth()).reduced (0, 2));
        }
        r.removeFromTop (8);
        auto knobs = r.removeFromTop (54);
        rate->setBounds (knobs.getX(), knobs.getY(), rate->preferredWidth(), rate->preferredHeight());
        div->setBounds (knobs.getX(), knobs.getY() + 4, 76, div->preferredHeight());
        int x = knobs.getX() + 90;
        for (auto* k : { rise.get(), phase.get(), bpm.get() })
        {
            k->setBounds (x, knobs.getY(), k->preferredWidth(), k->preferredHeight());
            x += k->preferredWidth() + 18;
        }
    }

private:
    LfoView view;
    std::unique_ptr<Menu> shape, div;
    juce::OwnedArray<Toggle> toggles;
    std::unique_ptr<Knob> rate, rise, phase, bpm;
    juce::String syncId;
    FableProcessor* proc = nullptr;
};

class LfoPanel : public Panel
{
public:
    explicit LfoPanel (FableProcessor& p) : Panel ("LFO", colours::amber)
    {
        for (int l = 1; l <= 4; ++l)
            pages.push_back (&add (std::make_unique<LfoBlock> (p, l)));
        tabs = &add (std::make_unique<TabRow> (juce::StringArray { "1", "2", "3", "4" }, accent, [this] (int i) {
            for (size_t k = 0; k < pages.size(); ++k)
                pages[k]->setVisible (int (k) == i);
        }));
    }

    void refresh()
    {
        for (auto* b : pages)
            b->refresh();
    }

private:
    void layout (juce::Rectangle<int> r) override
    {
        tabs->setBounds (r.removeFromTop (18).removeFromLeft (130));
        r.removeFromTop (6);
        for (auto* b : pages)
            b->setBounds (r);
    }

    std::vector<LfoBlock*> pages;
    TabRow* tabs = nullptr;
};

//==============================================================================
// MATRIX page: macros and performance controls, the 16 routes.
class MatrixPanel : public Panel
{
public:
    explicit MatrixPanel (FableProcessor& p) : Panel ("MOD MATRIX", colours::amber), proc (p)
    {
        for (int m = 1; m <= 4; ++m)
            macros.push_back (&add (std::make_unique<Knob> (p, "macro" + juce::String (m), accent, Knob::normal, "M" + juce::String (m))));
        macros.push_back (&add (std::make_unique<Knob> (p, "perf.modwheel", accent, Knob::normal, "WHEEL")));
        macros.push_back (&add (std::make_unique<Knob> (p, "perf.aftertouch", accent, Knob::normal, "PRESS")));
        for (int s = 1; s <= 16; ++s)
        {
            const juce::String m = "mat" + juce::String (s);
            Route r;
            r.src = &add (std::make_unique<Menu> (p, m + ".src", ""));
            r.dst = &add (std::make_unique<Menu> (p, m + ".dst", ""));
            r.amt = &add (std::make_unique<Knob> (p, m + ".amt", accent, Knob::tiny));
            r.pol = &add (std::make_unique<Menu> (p, m + ".pol", ""));
            r.aux = &add (std::make_unique<Menu> (p, m + ".aux", ""));
            r.crv = &add (std::make_unique<Knob> (p, m + ".crv", accent, Knob::tiny));
            r.srcId = m + ".src";
            r.dstId = m + ".dst";
            routes.push_back (r);
        }
    }

    void refresh()
    {
        for (auto& r : routes)
        {
            const bool used = proc.value (r.srcId) > 0 && proc.value (r.dstId) > 0;
            for (juce::Component* c : { (juce::Component*) r.src, (juce::Component*) r.dst, (juce::Component*) r.amt,
                                        (juce::Component*) r.pol, (juce::Component*) r.aux, (juce::Component*) r.crv })
                c->setAlpha (used ? 1.0f : 0.45f);
        }
    }

    void paint (juce::Graphics& g) override
    {
        Panel::paint (g);
        g.setFont (caps (9.0f));
        g.setColour (colours::textDim);
        g.drawText ("MACROS", juce::Rectangle<int> (12, 40, 200, 14), juce::Justification::left);
        g.drawText ("PERFORMANCE", juce::Rectangle<int> (12, 150, 200, 14), juce::Justification::left);
        g.setFont (caps (8.0f));
        for (auto& [x, text] : headers)
            g.drawText (text, juce::Rectangle<int> (x, 40, 120, 14), juce::Justification::left);
        g.setFont (mono (10.0f));
        for (size_t i = 0; i < routes.size(); ++i)
            g.drawText (juce::String (int (i) + 1), juce::Rectangle<int> (columnX - 30, routes[i].src->getY(), 22, 22), juce::Justification::centredRight);
    }

private:
    struct Route
    {
        Menu *src, *dst, *pol, *aux;
        Knob *amt, *crv;
        juce::String srcId, dstId;
    };

    void layout (juce::Rectangle<int> r) override
    {
        auto left = r.removeFromLeft (230);
        left.removeFromTop (22);
        row (left.removeFromTop (64), { macros[0], macros[1], macros[2], macros[3] }, 0);
        left.removeFromTop (46);
        row (left.removeFromTop (64), { macros[4], macros[5] }, 8);
        r.removeFromLeft (40);
        columnX = r.getX();
        // # | SOURCE | DESTINATION | AMOUNT | POL | AUX | CURVE
        const int widths[] = { 170, 210, 50, 110, 170, 50 };
        const char* names[] = { "SOURCE", "DESTINATION", "AMOUNT", "POL", "AUX", "CURVE" };
        headers.clear();
        int x = r.getX();
        std::vector<int> xs;
        for (int i = 0; i < 6; ++i)
        {
            xs.push_back (x);
            headers.push_back ({ x, names[i] });
            x += widths[i] + 12;
        }
        r.removeFromTop (20);
        const int rowH = juce::jmin (30, r.getHeight() / 16);
        for (auto& route : routes)
        {
            auto line = r.removeFromTop (rowH);
            const int y = line.getY() + (rowH - 22) / 2;
            route.src->setBounds (xs[0], y, widths[0], 22);
            route.dst->setBounds (xs[1], y, widths[1], 22);
            route.amt->setBounds (xs[2] + (widths[2] - 30) / 2, line.getY() + (rowH - 26) / 2, 30, 26);
            route.pol->setBounds (xs[3], y, widths[3], 22);
            route.aux->setBounds (xs[4], y, widths[4], 22);
            route.crv->setBounds (xs[5] + (widths[5] - 30) / 2, line.getY() + (rowH - 26) / 2, 30, 26);
        }
    }

    FableProcessor& proc;
    std::vector<Knob*> macros;
    std::vector<Route> routes;
    std::vector<std::pair<int, juce::String>> headers;
    int columnX = 0;
};

//==============================================================================
// FX CHAIN page.

class KnobPanel : public Panel
{
public:
    KnobPanel (FableProcessor& p, const juce::String& title, juce::Colour accentColour, const juce::String& power,
               juce::StringArray knobIds, const juce::String& menu = {})
        : Panel (title, accentColour)
    {
        setPower (p, power);
        if (menu.isNotEmpty())
            addExtra (std::make_unique<Menu> (p, menu, "")).getProperties().set ("width", 100);
        for (auto& k : knobIds)
            knobs.push_back (&add (std::make_unique<Knob> (p, k, accent)));
    }

private:
    void layout (juce::Rectangle<int> r) override
    {
        r.removeFromTop (6);
        int x = r.getX();
        const int w = knobs[0]->preferredWidth();
        const int gap = juce::jmin (24, (r.getWidth() - int (knobs.size()) * w) / juce::jmax (1, int (knobs.size()) - 1));
        for (auto* k : knobs)
        {
            k->setBounds (x, r.getY(), w, k->preferredHeight());
            x += w + gap;
        }
    }

    std::vector<Knob*> knobs;
};

class EqPanel : public Panel
{
public:
    explicit EqPanel (FableProcessor& p) : Panel ("EQ", colours::cyan)
    {
        setPower (p, "fx.eq.on");
        const char* bands[4][6] = { { "low", "lfreq", "lq", "ltype", "lon", "LOW" },
                                    { "mid", "mfreq", "mq", "mtype", "mon", "MID" },
                                    { "mid2", "m2freq", "m2q", "m2type", "m2on", "MID 2" },
                                    { "high", "hfreq", "hq", "htype", "hon", "HIGH" } };
        for (auto& b : bands)
        {
            Band band;
            band.title = b[5];
            band.power = &add (std::make_unique<Toggle> (p, juce::String ("fx.eq.") + b[4], Toggle::power, accent));
            band.type = &add (std::make_unique<Menu> (p, juce::String ("fx.eq.") + b[3], ""));
            band.knobs = { &add (std::make_unique<Knob> (p, juce::String ("fx.eq.") + b[0], accent, Knob::small, "GAIN")),
                           &add (std::make_unique<Knob> (p, juce::String ("fx.eq.") + b[1], accent, Knob::small, "FREQ")),
                           &add (std::make_unique<Knob> (p, juce::String ("fx.eq.") + b[2], accent, Knob::small, "Q")) };
            this->bands.push_back (band);
        }
    }

    void paint (juce::Graphics& g) override
    {
        Panel::paint (g);
        g.setFont (caps (9.0f));
        for (size_t i = 0; i < bands.size(); ++i)
        {
            const auto& b = bands[i];
            g.setColour (colours::textIce);
            g.drawText (b.title, juce::Rectangle<int> (b.power->getRight() + 6, b.power->getY(), 60, 16), juce::Justification::centredLeft);
            if (i > 0)
            {
                g.setColour (colours::hairline);
                g.drawVerticalLine (b.power->getX() - 8, float (b.power->getY()), float (getHeight() - 14));
            }
        }
    }

private:
    struct Band
    {
        juce::String title;
        Toggle* power;
        Menu* type;
        std::vector<Knob*> knobs;
    };

    void layout (juce::Rectangle<int> r) override
    {
        const int w = r.getWidth() / 4;
        for (auto& b : bands)
        {
            auto col = r.removeFromLeft (w).reduced (8, 0);
            auto head = col.removeFromTop (18);
            b.power->setBounds (head.removeFromLeft (16).withSizeKeepingCentre (16, 16));
            col.removeFromTop (6);
            b.type->setBounds (col.removeFromTop (22));
            col.removeFromTop (8);
            int x = col.getX();
            const int kw = b.knobs[0]->preferredWidth();
            const int gap = (col.getWidth() - 3 * kw) / 2;
            for (auto* k : b.knobs)
            {
                k->setBounds (x, col.getY(), kw, k->preferredHeight());
                x += kw + gap;
            }
        }
    }

    std::vector<Band> bands;
};

class EchoPanel : public Panel
{
public:
    explicit EchoPanel (FableProcessor& p) : Panel ("TAPE ECHO", colours::amber), proc (p)
    {
        setPower (p, "fx.delay.on");
        addExtra (std::make_unique<Menu> (p, "fx.delay.mode", "")).getProperties().set ("width", 100);
        time = &add (std::make_unique<Knob> (p, "fx.delay.time", accent, Knob::small));
        div = &add (std::make_unique<Menu> (p, "fx.delay.div"));
        sync = &add (std::make_unique<Toggle> (p, "fx.delay.sync", Toggle::pill, accent, "SYNC"));
        top = { &add (std::make_unique<Knob> (p, "fx.delay.fb", accent, Knob::small)),
                &add (std::make_unique<Knob> (p, "fx.delay.mix", accent, Knob::small)) };
        for (auto* k : { "fx.delay.tone", "fx.delay.sat", "fx.delay.wow", "fx.delay.flutter", "fx.delay.width" })
            bottom.push_back (&add (std::make_unique<Knob> (p, k, accent, Knob::small)));
    }

    void refresh()
    {
        const bool s = proc.value ("fx.delay.sync") > 0.5f;
        time->setVisible (! s);
        div->setVisible (s);
    }

private:
    void layout (juce::Rectangle<int> r) override
    {
        auto a = r.removeFromTop (56);
        time->setBounds (a.getX(), a.getY(), time->preferredWidth(), time->preferredHeight());
        div->setBounds (a.getX(), a.getY() + 4, 80, div->preferredHeight());
        sync->setBounds (a.getX() + 92, a.getY() + 12, sync->preferredWidth(), 20);
        int x = a.getX() + 160;
        for (auto* k : top)
        {
            k->setBounds (x, a.getY(), k->preferredWidth(), k->preferredHeight());
            x += k->preferredWidth() + 20;
        }
        r.removeFromTop (8);
        x = r.getX();
        for (auto* k : bottom)
        {
            k->setBounds (x, r.getY(), k->preferredWidth(), k->preferredHeight());
            x += k->preferredWidth() + 20;
        }
    }

    FableProcessor& proc;
    Knob* time;
    Menu* div;
    Toggle* sync;
    std::vector<Knob*> top, bottom;
};

//==============================================================================
// The whole window: top bar, the three pages, the keyboard.
class Content : public juce::Component, private juce::Timer
{
public:
    explicit Content (FableProcessor& p)
        : proc (p), keyboard (p.keyboard, juce::MidiKeyboardComponent::horizontalKeyboard)
    {
        // Top bar
        for (int i = 0; i < numPresets; ++i)
            presets.addItem (p.getProgramName (i), i + 1);
        presets.addItem (juce::String::fromUTF8 ("\xe2\x80\x94 edited \xe2\x80\x94"), 1000);
        presets.setItemEnabled (1000, false);
        presets.onChange = [this] {
            const int id = presets.getSelectedId();
            if (id >= 1 && id <= numPresets && id - 1 != shownProgram)
                proc.setCurrentProgram (id - 1);
        };
        addAndMakeVisible (presets);
        prev.onClick = [this] { proc.setCurrentProgram ((proc.getCurrentProgram() + numPresets - 1) % numPresets); };
        next.onClick = [this] { proc.setCurrentProgram ((proc.getCurrentProgram() + 1) % numPresets); };
        stop.onClick = [this] {
            proc.keyboard.allNotesOff (0);
            proc.panic();
        };
        stop.setTooltip ("All notes off");
        prev.setName ("Program Previous");
        next.setName ("Program Next");
        stop.setName ("Stop");
        presets.setName ("Program");
        for (auto* b : { &prev, &next, &stop })
            addAndMakeVisible (b);
        const char* names[] = { "EDIT", "MATRIX", "FX CHAIN" };
        for (int i = 0; i < 3; ++i)
        {
            auto* b = pageButtons.add (new juce::TextButton (names[i]));
            b->setName (names[i]);
            b->onClick = [this, i] { showPage (i); };
            addAndMakeVisible (b);
        }

        // EDIT
        oscA = std::make_unique<OscPanel> (p, "oscA", "OSC A", colours::cyan);
        oscB = std::make_unique<OscPanel> (p, "oscB", "OSC B", colours::violet);
        util = std::make_unique<UtilPanel> (p);
        filter = std::make_unique<FilterPanel> (p);
        amp = std::make_unique<EnvPanel> (p, "AMP ENV", colours::pointer, juce::StringArray { "env1" });
        modEnv = std::make_unique<EnvPanel> (p, "MOD ENV", colours::violet, juce::StringArray { "env2", "env3" });
        lfos = std::make_unique<LfoPanel> (p);
        // MATRIX
        matrix = std::make_unique<MatrixPanel> (p);
        // FX CHAIN
        eq = std::make_unique<EqPanel> (p);
        ott = std::make_unique<KnobPanel> (p, "OTT", colours::violet, "fx.ott.on", juce::StringArray { "fx.ott.depth", "fx.ott.time", "fx.ott.up", "fx.ott.down" });
        comp = std::make_unique<KnobPanel> (p, "COMP", colours::violet, "fx.comp.on", juce::StringArray { "fx.comp.thr", "fx.comp.ratio", "fx.comp.att", "fx.comp.rel" });
        drive = std::make_unique<KnobPanel> (p, "DRIVE", colours::amber, "fx.drive.on", juce::StringArray { "fx.drive.amt", "fx.drive.tone", "fx.drive.mix" }, "fx.drive.type");
        chorus = std::make_unique<KnobPanel> (p, "CHORUS", colours::violet, "fx.chorus.on", juce::StringArray { "fx.chorus.rate", "fx.chorus.depth", "fx.chorus.mix" });
        echo = std::make_unique<EchoPanel> (p);
        reverb = std::make_unique<KnobPanel> (p, "REVERB", colours::cyan, "fx.reverb.on", juce::StringArray { "fx.reverb.size", "fx.reverb.damp", "fx.reverb.mix" }, "fx.reverb.type");

        pages[0] = { oscA.get(), oscB.get(), util.get(), filter.get(), amp.get(), modEnv.get(), lfos.get() };
        pages[1] = { matrix.get() };
        pages[2] = { eq.get(), ott.get(), comp.get(), drive.get(), chorus.get(), echo.get(), reverb.get() };
        for (auto& page : pages)
            for (auto* c : page)
                addChildComponent (c);
        views = { oscA->views()[0], oscB->views()[0], filter->views()[0] };

        // Keyboard: C2..C7, C4 = MIDI 60 as on the web page; A W S E D... play.
        keyboard.setAvailableRange (36, 96);
        keyboard.setOctaveForMiddleC (4);
        keyboard.setColour (juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour (0xffe6eaf2));
        keyboard.setColour (juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour (0xff141824));
        keyboard.setColour (juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour (0x66000000));
        keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, colours::cyan);
        keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, colours::cyan.withAlpha (0.25f));
        keyboard.setColour (juce::MidiKeyboardComponent::shadowColourId, juce::Colour (0x44000000));
        keyboard.setColour (juce::MidiKeyboardComponent::upDownButtonBackgroundColourId, colours::panelLow);
        keyboard.setColour (juce::MidiKeyboardComponent::upDownButtonArrowColourId, colours::textDim);
        keyboard.setVelocity (0.8f, true);
        addAndMakeVisible (keyboard);

        showPage (0);
        startTimerHz (30);
    }

    void showPage (int page)
    {
        currentPage = page;
        for (int i = 0; i < 3; ++i)
        {
            pageButtons[i]->setToggleState (i == page, juce::dontSendNotification);
            for (auto* c : pages[size_t (i)])
                c->setVisible (i == page);
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::voidBg);
        auto bar = getLocalBounds().removeFromTop (barHeight).toFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff10131b), 0, 0, colours::voidBg, 0, bar.getBottom(), false));
        g.fillRect (bar);
        g.setColour (colours::hairline);
        g.drawHorizontalLine (barHeight, 0, float (getWidth()));
        g.setFont (display (17.0f));
        g.setColour (colours::textIce);
        g.drawText ("FABLESYNTH", 16, 12, 150, 24, juce::Justification::centredLeft);
        g.setColour (colours::cyan);
        g.drawText ("WT-1", 158, 12, 60, 24, juce::Justification::centredLeft);
        g.setFont (caps (9.0f));
        g.setColour (colours::textDim);
        g.drawText ("FAUST", 214, 17, 60, 16, juce::Justification::centredLeft);

        g.setFont (mono (11.0f));
        g.setColour (colours::textDim);
        g.drawText (status, statusArea, juce::Justification::centredRight);
        const auto m = meterArea.toFloat();
        g.setColour (colours::valueWell);
        g.fillRoundedRectangle (m, 3.0f);
        const float db = meterPeak > 0 ? 20 * std::log10 (meterPeak) : -90.0f;
        const float frac = juce::jlimit (0.0f, 1.0f, (db + 60) / 60);
        g.setColour (db > -1 ? colours::hot : colours::cyan);
        g.fillRoundedRectangle (m.withWidth (m.getWidth() * frac), 3.0f);

        auto keys = getLocalBounds().removeFromBottom (keyboardHeight);
        g.setColour (colours::panelLow);
        g.fillRect (keys);
        g.setColour (colours::hairline);
        g.drawHorizontalLine (keys.getY(), 0, float (getWidth()));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bar = r.removeFromTop (barHeight).reduced (16, 12);
        bar.removeFromLeft (264);
        prev.setBounds (bar.removeFromLeft (26));
        bar.removeFromLeft (4);
        presets.setBounds (bar.removeFromLeft (230));
        bar.removeFromLeft (4);
        next.setBounds (bar.removeFromLeft (26));
        bar.removeFromLeft (18);
        for (auto* b : pageButtons)
        {
            b->setBounds (bar.removeFromLeft (b->getButtonText().length() * 9 + 22));
            bar.removeFromLeft (4);
        }
        bar.removeFromLeft (14);
        stop.setBounds (bar.removeFromLeft (56));
        meterArea = bar.removeFromRight (90).withSizeKeepingCentre (90, 6);
        bar.removeFromRight (10);
        statusArea = bar;

        auto keys = r.removeFromBottom (keyboardHeight).reduced (16, 8);
        keyboard.setBounds (keys);
        keyboard.setKeyWidth (float (keys.getWidth()) / 36.0f);

        auto area = r.reduced (16, 12);
        const int gap = 8;
        const float col = float (area.getWidth() - 11 * gap) / 12.0f;
        auto cols = [&] (int from, int span) { return juce::Range<int> (area.getX() + juce::roundToInt (float (from) * (col + float (gap))),
                                                                        area.getX() + juce::roundToInt (float (from + span) * (col + float (gap)) - float (gap))); };
        auto place = [&] (juce::Component& c, int from, int span, int y, int h) {
            const auto x = cols (from, span);
            c.setBounds (x.getStart(), y, x.getLength(), h);
        };
        const int y0 = area.getY(), h1 = 296, y1 = y0 + h1 + gap, h2 = area.getBottom() - y1;
        place (*oscA, 0, 5, y0, h1);
        place (*oscB, 5, 5, y0, h1);
        place (*util, 10, 2, y0, h1);
        place (*filter, 0, 4, y1, h2);
        place (*amp, 4, 2, y1, h2);
        place (*modEnv, 6, 2, y1, h2);
        place (*lfos, 8, 4, y1, h2);
        matrix->setBounds (area);
        // The FX panels need less height than the EDIT ones: centred in the page.
        const int f1 = 200, f2 = 200, fy0 = y0 + (area.getHeight() - f1 - gap - f2) / 2, fy = fy0 + f1 + gap;
        place (*eq, 0, 6, fy0, f1);
        place (*ott, 6, 3, fy0, f1);
        place (*comp, 9, 3, fy0, f1);
        place (*drive, 0, 3, fy, f2);
        place (*chorus, 3, 3, fy, f2);
        place (*echo, 6, 4, fy, f2);
        place (*reverb, 10, 2, fy, f2);
    }

private:
    static constexpr int barHeight = 52, keyboardHeight = 92;

    void timerCallback() override
    {
        for (auto* v : views)
            v->refresh();
        amp->refresh();
        modEnv->refresh();
        lfos->refresh();
        matrix->refresh();
        echo->refresh();

        // Preset menu: the current program, or "edited".
        const int program = proc.getCurrentProgram();
        const bool edited = proc.edited.load();
        if (program != shownProgram || edited != shownEdited)
        {
            shownProgram = program;
            shownEdited = edited;
            presets.setSelectedId (edited ? 1000 : program + 1, juce::dontSendNotification);
            if (edited)
                presets.setText (proc.getProgramName (program) + " *", juce::dontSendNotification);
        }

        const float pk = proc.peak.exchange (0.0f);
        meterPeak = juce::jmax (pk, meterPeak * 0.8f);
        const double rate = proc.rate.load();
        status = (rate > 0 ? juce::String (rate / 1000, 1) + " kHz  " : juce::String())
               + juce::String (proc.activeVoices.load()) + "/8 voices  load "
               + juce::String (proc.load.getLoadAsPercentage(), 1) + " %";
        repaint (getLocalBounds().removeFromTop (barHeight));

        if (! focusGiven && isShowing())
        {
            keyboard.grabKeyboardFocus();
            focusGiven = true;
        }
    }

    FableProcessor& proc;
    juce::ComboBox presets;
    juce::TextButton prev { juce::String::fromUTF8 ("\xe2\x97\x80") }, next { juce::String::fromUTF8 ("\xe2\x96\xb6") }, stop { "STOP" };
    juce::OwnedArray<juce::TextButton> pageButtons;
    juce::MidiKeyboardComponent keyboard;
    std::unique_ptr<OscPanel> oscA, oscB;
    std::unique_ptr<UtilPanel> util;
    std::unique_ptr<FilterPanel> filter;
    std::unique_ptr<EnvPanel> amp, modEnv;
    std::unique_ptr<LfoPanel> lfos;
    std::unique_ptr<MatrixPanel> matrix;
    std::unique_ptr<EqPanel> eq;
    std::unique_ptr<KnobPanel> ott, comp, drive, chorus, reverb;
    std::unique_ptr<EchoPanel> echo;
    std::array<std::vector<juce::Component*>, 3> pages;
    std::vector<View*> views;
    int currentPage = 0, shownProgram = -1;
    bool shownEdited = false, focusGiven = false;
    juce::String status;
    juce::Rectangle<int> statusArea, meterArea;
    float meterPeak = 0;
};
} // namespace fable

//==============================================================================
FableEditor::FableEditor (FableProcessor& p)
    : AudioProcessorEditor (p),
      lookAndFeel (std::make_unique<fable::LookAndFeel>()),
      content (nullptr)
{
    setLookAndFeel (lookAndFeel.get());
    content = std::make_unique<fable::Content> (p);
    addAndMakeVisible (*content);
    setSize (width, height);
}

FableEditor::~FableEditor()
{
    content = nullptr;
    setLookAndFeel (nullptr);
}

void FableEditor::paint (juce::Graphics& g) { g.fillAll (fable::colours::voidBg); }
void FableEditor::resized() { content->setBounds (getLocalBounds()); }
void FableEditor::showPage (int page) { content->showPage (page); }
