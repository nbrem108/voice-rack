// Voice Rack: live SM7B voice chain. Apogee Duet input 1 -> VST3 chain -> VB-Cable (CABLE Input) for Teams.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "BinaryData.h"

using namespace juce;

//==============================================================================
static const File vst3Root { "C:\\Program Files\\Common Files\\VST3" };
static File appDir()     { return File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("VoiceRack"); }
static File presetsDir() { return appDir().getChildFile ("presets"); }
static File soundsDir()  { return appDir().getChildFile ("sounds"); }
static File userVst3Root() { return File::getSpecialLocation (File::windowsLocalAppData).getChildFile ("Programs\\Common\\VST3"); } // per-user installs
static File startupLink(){ return File::getSpecialLocation (File::userApplicationDataDirectory)
                                 .getChildFile ("Microsoft\\Windows\\Start Menu\\Programs\\Startup\\Voice Rack.lnk"); }

struct SlotDef { const char* label; const char* file; bool defaultOn; };
static constexpr SlotDef slotDefs[] = {
    { "Denoise",    "rnnoise.vst3",             true  }, // RNNoise (werman/noise-suppression-for-voice): AI noise removal, typing / fans
    { "Gate",       "kHs Gate.vst3",            true  },
    { "Leveler",    "builtin:leveler",          true  }, // built in (class Leveler): rides your level like a fader
    { "EQ",         "TDR Nova.vst3",            true  }, // Ozone 11 EQ ignored host-set band gains; Nova takes them
    { "Compressor", "TDR Kotelnikov.vst3",      true  }, // was MCompressor: cleaner, program-dependent release
    { "De-esser",   "TDR Nova.vst3",            true  }, // one dynamic band at 6-8 kHz
    { "Bus Comp",   "Solid Bus Comp.vst3",      false },
    // Creative FX (Kilohearts Essentials), off unless a preset turns them on. Before the limiter so it catches their peaks.
    { "Pitch",      "Auburn Sounds Graillon 3.vst3", false }, // free edition: pitch + formant shift (Voice Match, Chipmunk)
    { "Chorus",     "kHs Chorus.vst3",          false },
    { "Phaser",     "kHs Phaser.vst3",          false },
    { "Flanger",    "kHs Flanger.vst3",         false },
    { "Delay",      "kHs Delay.vst3",           false },
    { "Reverb",     "kHs Reverb.vst3",          false },
    { "Limiter",    "kHs Limiter.vst3",         true  },
};
static constexpr int numSlots = (int) std::size (slotDefs);
// GR = level change across the main compressor minus its own Makeup + Out Gain (so makeup does not hide it).
static constexpr int compSlot = 4;

static const char* guideText =
    "Presets (calibrated to your voice on 2026-10-12)\n\n"
    "Radio         your spec: 5:1, warm low shelf, presence, air\n"
    "Broadcast     denser, brighter, louder\n"
    "Natural       light touch\n"
    "Podcast Warm  rounded lows, smooth top\n"
    "Clarity       most presence, for laptop speakers\n"
    "Late Night    deep and close\n"
    "Quiet Talk    soft speech (baby on your lap)\n"
    "FX - ...      telephone, walkie-talkie, megaphone, AM radio,\n"
    "              movie trailer, next room, plus pitch / chorus /\n"
    "              phaser / flanger / delay / reverb ones\n\n"
    "EQ and de-esser are TDR Nova; the de-esser is a dynamic\n"
    "7 kHz band that only acts on sharp 's' sounds.\n"
    "Denoise (RNNoise) removes typing and fans; the Leveler keeps\n"
    "your level steady when you lean back or talk softly.\n"
    "Tune (sliders icon) measures your room and voice and sets\n"
    "the gate and Leveler for every preset.\n"
    "Click a card to fine-tune by ear, then save with +.\n"
    "Every plugin state and toggle is captured, and the last\n"
    "preset loads on launch.\n\n";

static float toDb (float g) { return Decibels::gainToDecibels (g, -100.0f); }

//==============================================================================
// Theme: light and airy, one burst of colour (paint splash) behind the hero. Font: Inter (SIL OFL, Resources/fonts).
namespace Theme
{
    const Colour bg { 0xfff6f5f8 }, bg2 { 0xffe8e7ee }, ink { 0xff2e2d38 }, muted { 0xff8b8a99 }, line { 0xffd9d8e0 },
                 blue { 0xff3d7bff }, violet { 0xff9b4dff }, pink { 0xffff3fa4 }, orange { 0xffff8a3d }, yellow { 0xffffc93d },
                 coral { 0xffff5a6e };

    inline Typeface::Ptr light, regular, semi; // set by Look, which outlives every window

    static ColourGradient spectrum (Rectangle<float> r) // blue -> violet -> pink -> orange -> yellow, left to right
    {
        ColourGradient cg (blue, r.getX(), 0, yellow, r.getRight(), 0, false);
        cg.addColour (0.3, violet);
        cg.addColour (0.6, pink);
        cg.addColour (0.82, orange);
        return cg;
    }

    static Font caps (float size) { return Font (FontOptions (size, Font::bold)).withExtraKerningFactor (0.14f); }

    // Ink burst: strokes painted at 1/4 size and blurred (watercolour), then crisp splatter on top.
    // Runs once per resize; a full-size blur would be too slow.
    static Image makeSplash (int w, int h)
    {
        constexpr int k = 4;
        const auto spec = spectrum ({ 0, 0, (float) w, 1 });
        auto centreY = [&] (float t) { return (float) h * (0.66f - 0.3f * t) + std::sin (t * 7.0f) * (float) h * 0.04f; };
        auto spread  = [&] (float t) { return (float) h * (0.05f + 0.2f * std::sin (t * MathConstants<float>::pi)); };

        Image small (Image::ARGB, w / k, h / k, true);
        {
            Graphics g (small);
            g.addTransform (AffineTransform::scale (1.0f / k));
            Random rnd (5);
            for (int i = 0; i < 260; ++i)
            {
                const float t = rnd.nextFloat(), fade = std::sqrt (std::sin (t * MathConstants<float>::pi));
                const float x = t * (float) w, y = centreY (t) + (rnd.nextFloat() - 0.5f) * 2 * spread (t) * rnd.nextFloat();
                const float len = 40 + rnd.nextFloat() * 160, ang = -0.3f + (rnd.nextFloat() - 0.5f) * 0.5f;
                g.setColour (spec.getColourAtPosition (jlimit (0.0f, 1.0f, t + (rnd.nextFloat() - 0.5f) * 0.1f))
                                 .withAlpha ((0.12f + 0.3f * rnd.nextFloat()) * fade));
                g.drawLine ({ x - std::cos (ang) * len / 2, y - std::sin (ang) * len / 2,
                              x + std::cos (ang) * len / 2, y + std::sin (ang) * len / 2 }, 6 + rnd.nextFloat() * 28 * fade);
            }
        }
        Image soft (Image::ARGB, small.getWidth(), small.getHeight(), true);
        ImageConvolutionKernel blur (9);
        blur.createGaussianBlur (2.5f);
        blur.applyToImage (soft, small, small.getBounds());

        Image out (Image::ARGB, w, h, true);
        Graphics g (out);
        g.setImageResamplingQuality (Graphics::highResamplingQuality);
        g.drawImage (soft, out.getBounds().toFloat());
        Random rnd (9);
        for (int i = 0; i < 700; ++i)
        {
            const float t = rnd.nextFloat(), d = 0.8f + std::pow (rnd.nextFloat(), 4.0f) * 7;
            const float x = t * (float) w, y = centreY (t) + (rnd.nextFloat() - 0.5f) * 2 * spread (t) * (0.6f + rnd.nextFloat());
            g.setColour (spec.getColourAtPosition (t).withAlpha (0.3f + rnd.nextFloat() * 0.6f));
            g.fillEllipse (x, y, d, d * (0.7f + rnd.nextFloat() * 0.6f));
        }
        return out;
    }

    static void drawPanel (Graphics& g, Rectangle<float> r)
    {
        DropShadow (Colours::black.withAlpha (0.07f), 24, { 0, 8 }).drawForRectangle (g, r.toNearestInt());
        g.setColour (Colours::white.withAlpha (0.5f));
        g.fillRoundedRectangle (r, 12);
        g.setColour (Colours::white);
        g.drawRoundedRectangle (r.reduced (0.5f), 12, 1.0f);
    }

    static void drawHeader (Graphics& g, Rectangle<float> r)
    {
        const String title ("VOICE RACK");
        const auto f = Font (FontOptions (light).withHeight (32.0f)).withExtraKerningFactor (0.32f);
        g.setFont (f);
        auto t = r.withTrimmedTop (16).withHeight (38);
        g.setGradientFill (spectrum (t.withWidth (GlyphArrangement::getStringWidth (f, title))));
        g.drawText (title, t, Justification::centredLeft);
        g.setColour (muted);
        g.setFont (caps (9.5f));
        g.drawText ("LIVE VOICE CHAIN  /  SM7B TO TEAMS", r.withTrimmedTop (54).withHeight (14), Justification::centredLeft);
    }

    struct Look : LookAndFeel_V4
    {
        Look() : LookAndFeel_V4 ({ bg, Colours::white, Colours::white, line, ink, violet, Colours::white, violet, ink })
        {
            light   = Typeface::createSystemTypefaceFor (BinaryData::InterExtraLight_ttf, BinaryData::InterExtraLight_ttfSize);
            regular = Typeface::createSystemTypefaceFor (BinaryData::InterRegular_ttf, BinaryData::InterRegular_ttfSize);
            semi    = Typeface::createSystemTypefaceFor (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize);
            setColour (TextButton::textColourOffId, ink);
            setColour (TextButton::textColourOnId, Colours::white);
            setColour (Label::textColourId, ink);
            setColour (ComboBox::backgroundColourId, Colours::white);
            setColour (ComboBox::textColourId, ink);
            setColour (PopupMenu::highlightedBackgroundColourId, violet);
        }
        ~Look() override { light = regular = semi = nullptr; }

        // every default sans-serif font becomes Inter; bold maps to SemiBold
        Typeface::Ptr getTypefaceForFont (const Font& f) override
        {
            if (f.getTypefaceName() == Font::getDefaultSansSerifFontName() && regular != nullptr)
                return f.isBold() ? semi : regular;
            return LookAndFeel_V4::getTypefaceForFont (f);
        }

        // property "pill" = fully rounded chip
        void drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down) override
        {
            auto r = b.getLocalBounds().toFloat().reduced (1.0f);
            const float rad = b.getProperties()["pill"] ? r.getHeight() / 2 : 7.0f;
            if (b.getToggleState())
            {
                if (b.isColourSpecified (TextButton::buttonOnColourId)) g.setColour (b.findColour (TextButton::buttonOnColourId));
                else g.setGradientFill (ColourGradient (violet, r.getX(), 0, pink, r.getRight(), 0, false));
                g.fillRoundedRectangle (r, rad);
            }
            else
            {
                g.setColour (Colours::white.withAlpha (down ? 1.0f : over ? 0.95f : 0.75f));
                g.fillRoundedRectangle (r, rad);
                g.setColour (over ? violet.withAlpha (0.5f) : line);
                g.drawRoundedRectangle (r, rad, 1.0f);
            }
        }

        Font getTextButtonFont (TextButton&, int) override { return caps (10.0f); }

        // slim switch, then the button text (if any)
        void drawToggleButton (Graphics& g, ToggleButton& b, bool over, bool) override
        {
            auto r = b.getLocalBounds().toFloat();
            auto sw = r.removeFromLeft (34).withSizeKeepingCentre (26, 14);
            const bool on = b.getToggleState();
            if (on) g.setGradientFill (ColourGradient (violet, sw.getX(), 0, pink, sw.getRight(), 0, false));
            else    g.setColour (over ? line.darker (0.08f) : line);
            g.fillRoundedRectangle (sw, 7);
            g.setColour (Colours::white);
            g.fillEllipse (Rectangle<float> (10, 10).withCentre ({ on ? sw.getRight() - 7 : sw.getX() + 7, sw.getCentreY() }));
            g.setColour (ink);
            g.setFont (FontOptions (13.0f));
            g.drawText (b.getButtonText(), r.withTrimmedLeft (4), Justification::centredLeft);
        }

        void drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box) override
        {
            auto r = Rectangle<float> ((float) w, (float) h).reduced (0.5f);
            g.setColour (Colours::white);
            g.fillRoundedRectangle (r, 7);
            g.setColour (box.isMouseOver (true) ? violet.withAlpha (0.5f) : line);
            g.drawRoundedRectangle (r, 7, 1.0f);
            Path chevron;
            chevron.startNewSubPath ((float) w - 18, (float) h * 0.42f);
            chevron.lineTo ((float) w - 14, (float) h * 0.58f);
            chevron.lineTo ((float) w - 10, (float) h * 0.42f);
            g.setColour (muted);
            g.strokePath (chevron, PathStrokeType (1.5f, PathStrokeType::curved, PathStrokeType::rounded));
        }
    };

    // Windows 11: match the native title bar to the background. Declared here to avoid windows.h clashing with juce names.
    extern "C" __declspec(dllimport) long __stdcall DwmSetWindowAttribute (void*, unsigned long, const void*, unsigned long);
    static void tintTitleBar (Component& c)
    {
        if (auto* peer = c.getPeer())
        {
            const unsigned long caption = 0x00f8f5f6, text = 0x00382d2e, border = 0x00e0d8d9; // COLORREF = 0x00BBGGRR
            DwmSetWindowAttribute (peer->getNativeHandle(), 35, &caption, sizeof caption);
            DwmSetWindowAttribute (peer->getNativeHandle(), 36, &text, sizeof text);
            DwmSetWindowAttribute (peer->getNativeHandle(), 34, &border, sizeof border);
        }
    }
}
#pragma comment (lib, "dwmapi.lib")

//==============================================================================
struct EditorWindow : DocumentWindow
{
    EditorWindow (const String& name, AudioProcessorEditor* ed)
        : DocumentWindow (name, Theme::bg, closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        Theme::tintTitleBar (*this);
        centreWithSize (getWidth(), getHeight());
    }
    void closeButtonPressed() override { setVisible (false); } // ponytail: kept alive, reopened on next Edit
};

struct Slot
{
    String label, file;
    std::unique_ptr<AudioPluginInstance> plugin;
    std::atomic<bool> enabled { true };
    std::unique_ptr<EditorWindow> editor; // declared after plugin: destroyed first
};

//==============================================================================
// Scrolling waveform (JUCE built-in), fed straight from the audio callback.
struct Scope : AudioVisualiserComponent
{
    String name, badge;   // badge: top-right note (loudness on the AFTER scope)
    Colour badgeColour;

    Scope (const String& n, Colour waveform) : AudioVisualiserComponent (1), name (n)
    {
        setBufferSize (512);       // columns
        setSamplesPerBlock (256);  // ~2.7 s across at 48 kHz
        setColours (Colours::white.withAlpha (0.55f), waveform);
        setRepaintRate (30);
    }

    void paint (Graphics& g) override
    {
        AudioVisualiserComponent::paint (g);
        g.setColour (Theme::line);
        g.drawRect (getLocalBounds());
        g.setColour (Theme::muted);
        g.setFont (Theme::caps (9.5f));
        g.drawText (name, getLocalBounds().reduced (6, 3), Justification::topLeft);
        g.setColour (badgeColour);
        g.drawText (badge, getLocalBounds().reduced (6, 3), Justification::topRight);
    }

    // dB scale (-60..0 dBFS) instead of linear: speech fills the height, compression shows as a flatter top.
    void paintChannel (Graphics& g, Rectangle<float> area, const Range<float>* levels, int numLevels, int nextSample) override
    {
        auto toDisplay = [] (float v)
        {
            auto m = jlimit (0.0f, 1.0f, (Decibels::gainToDecibels (std::abs (v), -60.0f) + 60.0f) / 60.0f);
            return v < 0 ? -m : m;
        };
        scaled.resize ((size_t) numLevels);
        for (int i = 0; i < numLevels; ++i)
            scaled[(size_t) i] = { toDisplay (levels[i].getStart()), toDisplay (levels[i].getEnd()) };
        AudioVisualiserComponent::paintChannel (g, area, scaled.data(), numLevels, nextSample);
    }

private:
    std::vector<Range<float>> scaled;
};

//==============================================================================
// Leveler: slow automatic gain that holds your speech near Target (lean back or talk softly and it rides the fader up).
// Built in, but a normal AudioPluginInstance, so slots, presets and the API (params / set) treat it like any plugin.
// It only learns while the level is above "Freeze below", so pauses and room noise never get pulled up.
class Leveler : public AudioPluginInstance
{
public:
    AudioParameterFloat* target   = param ("target", "Target", -50, -16, -46, " dB");
    AudioParameterFloat* maxBoost = param ("boost", "Max boost", 0, 18, 9, " dB");
    AudioParameterFloat* maxCut   = param ("cut", "Max cut", 0, 12, 6, " dB");
    AudioParameterFloat* speed    = param ("speed", "Speed", 0.5f, 8, 2, " s");
    AudioParameterFloat* freeze   = param ("freeze", "Freeze below", -70, -30, -55, " dB");

    Leveler() : AudioPluginInstance (BusesProperties().withInput ("In", AudioChannelSet::stereo())
                                                      .withOutput ("Out", AudioChannelSet::stereo()))
    {
        for (auto* x : { target, maxBoost, maxCut, speed, freeze }) AudioProcessor::addParameter (x); // AudioPluginInstance hides it
    }

    void prepareToPlay (double sr, int) override { sampleRate = sr; level = target->get(); gainDb = 0; }
    void processBlock (AudioBuffer<float>& b, MidiBuffer&) override
    {
        const int step = (int) (sampleRate / 100); // 10 ms
        for (int start = 0; start < b.getNumSamples(); start += step)
        {
            const int len = jmin (step, b.getNumSamples() - start);
            const float db = Decibels::gainToDecibels (b.getRMSLevel (0, start, len), -100.0f);
            if (db > freeze->get())
                level += (db - level) * jmin (1.0f, (float) len / (speed->get() * (float) sampleRate));
            const float want = jlimit (-maxCut->get(), maxBoost->get(), target->get() - level);
            const float next = gainDb + (want - gainDb) * 0.05f; // ~0.2 s glide
            for (int c = 0; c < b.getNumChannels(); ++c)
                b.applyGainRamp (c, start, len, Decibels::decibelsToGain (gainDb), Decibels::decibelsToGain (next));
            gainDb = next;
        }
    }

    const String getName() const override { return "Leveler"; }
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override { return new GenericAudioProcessorEditor (*this); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock& mb) override
    {
        XmlElement x ("Leveler");
        for (auto* p : getParameters()) x.setAttribute ("p" + String (p->getParameterIndex()), p->getValue());
        copyXmlToBinary (x, mb);
    }
    void setStateInformation (const void* d, int size) override
    {
        if (auto x = getXmlFromBinary (d, size))
            for (auto* p : getParameters())
                p->setValueNotifyingHost ((float) x->getDoubleAttribute ("p" + String (p->getParameterIndex()), p->getValue()));
    }
    void fillInPluginDescription (PluginDescription& d) const override
    {
        d.name = d.descriptiveName = "Leveler";
        d.pluginFormatName = "Built-in";
        d.manufacturerName = "Voice Rack";
    }

private:
    double sampleRate = 48000;
    float level = -40, gainDb = 0;

    static AudioParameterFloat* param (const char* id, const char* name, float lo, float hi, float def, const char* unit)
    {
        return new AudioParameterFloat (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi), def,
                                        AudioParameterFloatAttributes()
                                            .withStringFromValueFunction ([unit] (float v, int) { return String (v, 1) + unit; })
                                            .withValueFromStringFunction ([] (const String& t) { return t.retainCharacters ("-.0123456789").getFloatValue(); }));
    }
};

//==============================================================================
// Listen: a copy of what Teams hears on a second output (headphones). That device runs on its own clock,
// so a small FIFO bridges the two. Message thread calls setOn; audio threads call push / the callback.
class Monitor : public AudioIODeviceCallback
{
public:
    String device; // "" = Windows default output
    std::atomic<bool> on { false };

    ~Monitor() override { setOn (false); }

    String setOn (bool shouldBeOn)
    {
        on = false;
        dm.removeAudioCallback (this);
        dm.closeAudioDevice();
        if (! shouldBeOn) return {};
        fifo.reset();
        AudioDeviceManager::AudioDeviceSetup s;
        s.outputDeviceName = device;
        s.sampleRate = 48000.0;
        auto err = dm.initialise (0, 2, nullptr, false, {}, device.isEmpty() ? nullptr : &s);
        if (err.isEmpty() && dm.getCurrentAudioDevice() == nullptr) err = "could not open " + device;
        if (err.isEmpty()) { dm.addAudioCallback (this); on = true; }
        return err;
    }

    void push (const float* d, int n)
    {
        if (! on) return;
        const auto w = fifo.write (jmin (n, fifo.getFreeSpace()));
        FloatVectorOperations::copy (buf.data() + w.startIndex1, d, w.blockSize1);
        FloatVectorOperations::copy (buf.data() + w.startIndex2, d + w.blockSize1, w.blockSize2);
    }

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                           const AudioIODeviceCallbackContext&) override
    {
        // ponytail: fixed ~20 ms slack, drift handled by dropping the excess (tiny click); resample if it ever matters
        const int maxLag = n + 960;
        if (fifo.getNumReady() > maxLag) fifo.read (fifo.getNumReady() - maxLag);
        for (int c = 0; c < numOut; ++c)
        {
            if (out[c] == nullptr) continue;
            if (c > 0 && out[0] != nullptr) { FloatVectorOperations::copy (out[c], out[0], n); continue; }
            const auto r = fifo.read (jmin (n, fifo.getNumReady()));
            FloatVectorOperations::copy (out[c], buf.data() + r.startIndex1, r.blockSize1);
            FloatVectorOperations::copy (out[c] + r.blockSize1, buf.data() + r.startIndex2, r.blockSize2);
            FloatVectorOperations::clear (out[c] + r.blockSize1 + r.blockSize2, n - r.blockSize1 - r.blockSize2);
        }
    }
    void audioDeviceAboutToStart (AudioIODevice*) override {}
    void audioDeviceStopped() override {}

private:
    AbstractFifo fifo { 16384 };
    std::vector<float> buf = std::vector<float> (16384);
    AudioDeviceManager dm;
};

//==============================================================================
class Engine : public AudioIODeviceCallback
{
public:
    std::array<Slot, numSlots> slots;
    AudioDeviceManager dm;
    std::atomic<bool> bypassAll { false };
    std::atomic<bool> paused { false }; // silence to the output, chain idle; IN meter stays live
    Monitor monitor;                     // "Listen": hear yourself on headphones
    std::atomic<uint32> lastSignalMs { Time::getMillisecondCounter() }; // last callback with any input, see watchdog()
    std::atomic<float> inPeak { 0 }, outPeak { 0 }, grDb { 0 };    // read + reset by UI
    std::atomic<float> apiIn { 0 }, apiOut { 0 }, apiGr { 0 };     // read + reset by control API
    std::atomic<float> compStaticGainDb { 0 };                      // compressor Makeup + Out Gain, see refreshCompGain()
    Scope scopeIn { "BEFORE   DUET INPUT 1, DB SCALE", Colour (0xff8f98b8) }, scopeOut { "AFTER   TO TEAMS", Theme::violet };
    std::atomic<float> lufs { -100 };    // short-term (3 s) loudness of what Teams gets, see measureLoudness()
    double sampleRate = 48000;
    // Tune: the raw mic (before the chain) is recorded into `capture` until it is full.
    std::vector<float> capture;
    std::atomic<int> captured { 0 };
    std::atomic<bool> capturing { false };

    // ponytail: only restart a capture after the previous one finished (the UI enforces it); no lock on the vector
    void startCapture (double seconds)
    {
        capture.assign ((size_t) (seconds * sampleRate), 0.0f);
        captured = 0;
        capturing = true;
    }

    // Soundboard: one clip at a time, mixed in after the chain. The old clip is freed here, on the message thread.
    void playSound (std::unique_ptr<AudioBuffer<float>> clip)
    {
        const SpinLock::ScopedLockType sl (soundLock);
        std::swap (sound, clip);
        soundPos = 0;
    }

    Engine()
    {
        formats.addFormat (std::make_unique<VST3PluginFormat>());
        for (int i = 0; i < numSlots; ++i)
        {
            slots[(size_t) i].label = slotDefs[i].label;
            slots[(size_t) i].file  = slotDefs[i].file;
            slots[(size_t) i].enabled = slotDefs[i].defaultOn;
        }
    }

    ~Engine() override
    {
        dm.removeAudioCallback (this);
        dm.closeAudioDevice();
    }

    void loadPlugins()
    {
        for (auto& s : slots)
        {
            if (s.file == "builtin:leveler") { s.plugin = std::make_unique<Leveler>(); continue; }
            auto found = vst3Root.findChildFiles (File::findFilesAndDirectories, true, s.file);
            found.addArray (userVst3Root().findChildFiles (File::findFilesAndDirectories, true, s.file));
            if (found.isEmpty()) continue;

            OwnedArray<PluginDescription> types;
            VST3PluginFormat().findAllTypesForFile (types, found[0].getFullPathName());
            if (types.isEmpty()) continue;

            String err;
            s.plugin = formats.createPluginInstance (*types[0], 48000.0, 512, err);
            if (s.plugin != nullptr)
                forceStereo (*s.plugin);
        }
    }

    String openDevices (const String& inName, const String& outName)
    {
        AudioDeviceManager::AudioDeviceSetup s;
        s.inputDeviceName = inName;
        s.outputDeviceName = outName;
        s.useDefaultInputChannels = false;
        s.inputChannels.setBit (0); // Duet input 1 (SM7B) only
        dm.addAudioCallback (this);
        return dm.initialise (1, 2, nullptr, false, {}, &s);
    }

    String setDevices (const String& inName, const String& outName)
    {
        auto s = dm.getAudioDeviceSetup();
        s.inputDeviceName = inName;
        s.outputDeviceName = outName;
        return dm.setAudioDeviceSetup (s, true);
    }

    // Message thread. After sleep / USB hiccups WASAPI can stall: no callbacks, or exact digital zero from the Duet
    // (a live mic never reads exactly 0). Reopen the same devices, at most every 10 s.
    // ponytail: a deliberately muted input also triggers a (harmless) reopen every 10 s
    void watchdog()
    {
        const auto now = Time::getMillisecondCounter();
        if (now - lastSignalMs < 3000 || now - lastReopenMs < 10000) return;
        lastReopenMs = now;
        auto setup = dm.getAudioDeviceSetup();
        dm.closeAudioDevice();
        dm.setAudioDeviceSetup (setup, true);
        if (monitor.on) monitor.setOn (true);
        Logger::writeToLog ("watchdog: reopened audio devices");
    }

    StringArray deviceNames (bool input)
    {
        for (auto* t : dm.getAvailableDeviceTypes())
            if (t->getTypeName() == "Windows Audio")
            {
                t->scanForDevices();
                return t->getDeviceNames (input);
            }
        return {};
    }

    //== presets ===============================================================
    void savePreset (const File& f)
    {
        XmlElement xml ("VoiceRackPreset");
        for (int i = 0; i < numSlots; ++i)
        {
            auto& s = slots[(size_t) i];
            auto* e = xml.createNewChildElement ("Slot");
            e->setAttribute ("index", i);
            e->setAttribute ("label", s.label);
            e->setAttribute ("enabled", s.enabled.load());
            if (s.plugin != nullptr)
            {
                MemoryBlock mb;
                s.plugin->getStateInformation (mb);
                e->addTextElement (mb.toBase64Encoding());
            }
        }
        f.getParentDirectory().createDirectory();
        xml.writeTo (f);
    }

    bool loadPreset (const File& f)
    {
        auto xml = parseXML (f);
        if (xml == nullptr) return false;

        const ScopedLock sl (lock); // audio thread passes dry signal while states load
        for (auto& s : slots) s.enabled = false; // slots the preset predates stay off
        for (auto* e : xml->getChildWithTagNameIterator ("Slot"))
        {
            // match by label: slot indexes shift when slots are added
            int i = e->getIntAttribute ("index", -1);
            for (int j = 0; j < numSlots; ++j)
                if (slots[(size_t) j].label == e->getStringAttribute ("label")) i = j;
            if (! isPositiveAndBelow (i, numSlots)) continue;
            auto& s = slots[(size_t) i];
            s.enabled = e->getBoolAttribute ("enabled", true);
            MemoryBlock mb;
            if (s.plugin != nullptr && mb.fromBase64Encoding (e->getAllSubText().trim()) && mb.getSize() > 0)
                s.plugin->setStateInformation (mb.getData(), (int) mb.getSize());
        }
        return true;
    }

    //== audio =================================================================
    void audioDeviceAboutToStart (AudioIODevice* d) override
    {
        prepare (d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples());
    }

    // Message thread: the compressor reports its gains only as text, so cache them for the GR maths.
    void refreshCompGain()
    {
        float db = 0;
        if (auto& p = slots[(size_t) compSlot].plugin)
            for (auto* x : p->getParameters())
                if (auto n = x->getName (64); n == "Makeup" || n == "Out Gain")
                    db += x->getCurrentValueAsText().replace (String::fromUTF8 ("\xe2\x88\x92"), "-").getFloatValue();
        compStaticGainDb = db;
    }

    void prepare (double rate, int blockSize)
    {
        refreshCompGain();
        const ScopedLock sl (lock);
        sampleRate = rate;
        maxBlock = jmax (blockSize * 2, 2048);
        int maxCh = 2;
        for (auto& s : slots)
            if (s.plugin != nullptr)
            {
                s.plugin->releaseResources();
                s.plugin->prepareToPlay (rate, maxBlock);
                maxCh = jmax (maxCh, s.plugin->getTotalNumInputChannels(), s.plugin->getTotalNumOutputChannels());
            }
        stereo.setSize (2, maxBlock);
        scratch.setSize (maxCh, maxBlock);
    }

    void audioDeviceStopped() override
    {
        const ScopedLock sl (lock);
        for (auto& s : slots)
            if (s.plugin != nullptr)
                s.plugin->releaseResources();
    }

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                           int numSamples, const AudioIODeviceCallbackContext&) override
    {
        for (int start = 0; start < numSamples; start += maxBlock)
        {
            const int n = jmin (maxBlock, numSamples - start);

            // 1. Mono: duplicate input 1 to both channels
            for (int c = 0; c < 2; ++c)
                if (numIn > 0 && in[0] != nullptr) stereo.copyFrom (c, 0, in[0] + start, n);
                else                               stereo.clear (c, 0, n);

            scopeIn.pushBuffer (stereo.getArrayOfReadPointers(), 1, n);
            const auto inMag = stereo.getMagnitude (0, 0, n);
            inPeak = jmax (inPeak.load(), inMag);
            apiIn  = jmax (apiIn.load(), inMag);
            if (inMag > 0.0f) lastSignalMs = Time::getMillisecondCounter();
            if (capturing)
            {
                const int m = jmin (n, (int) capture.size() - captured.load());
                FloatVectorOperations::copy (capture.data() + captured.load(), stereo.getReadPointer (0), m);
                captured += m;
                if (captured.load() >= (int) capture.size()) capturing = false;
            }

            if (paused) stereo.clear();
            else if (! bypassAll)
            {
                const ScopedTryLock sl (lock);
                if (sl.isLocked())
                {
                    float pre = 0, post = 0;
                    for (int i = 0; i < numSlots; ++i)
                    {
                        auto& s = slots[(size_t) i];
                        const bool active = s.plugin != nullptr && s.enabled;
                        if (i == compSlot && active) pre = stereo.getMagnitude (0, 0, n);
                        if (active) runPlugin (*s.plugin, n);
                        if (i == compSlot && active) post = stereo.getMagnitude (0, 0, n);
                    }
                    if (pre > Decibels::decibelsToGain (-60.0f)) // ignore noise floor
                    {
                        const auto gr = jmin (0.0f, toDb (post) - toDb (pre) - compStaticGainDb.load());
                        grDb  = jmin (grDb.load(), gr);
                        apiGr = jmin (apiGr.load(), gr);
                    }
                }
            }
            // safety ceiling at -1 dBFS: kHs Limiter lets a few samples through on sharp pitch-shifted transients
            for (int c = 0; c < 2; ++c)
                FloatVectorOperations::clip (stereo.getWritePointer (c), stereo.getReadPointer (c), -0.891f, 0.891f, n);

            if (const SpinLock::ScopedTryLockType sl (soundLock); sl.isLocked() && sound != nullptr && soundPos < sound->getNumSamples())
            {
                const int m = jmin (n, sound->getNumSamples() - soundPos);
                for (int c = 0; c < 2; ++c)
                {
                    stereo.addFrom (c, 0, *sound, 0, soundPos, m);
                    FloatVectorOperations::clip (stereo.getWritePointer (c), stereo.getReadPointer (c), -1.0f, 1.0f, m);
                }
                soundPos += m;
            }
            measureLoudness (stereo.getReadPointer (0), n);

            for (int c = 0; c < numOut; ++c)
                if (out[c] != nullptr)
                {
                    if (c < 2) FloatVectorOperations::copy (out[c] + start, stereo.getReadPointer (c), n);
                    else       FloatVectorOperations::clear (out[c] + start, n);
                }

            monitor.push (stereo.getReadPointer (0), n);
            scopeOut.pushBuffer (stereo.getArrayOfReadPointers(), 1, n);
            const auto outMag = stereo.getMagnitude (0, n);
            outPeak = jmax (outPeak.load(), outMag);
            apiOut  = jmax (apiOut.load(), outMag);
        }
    }

private:
    AudioPluginFormatManager formats;
    CriticalSection lock;
    AudioBuffer<float> stereo, scratch;
    MidiBuffer midi;
    int maxBlock = 2048;
    uint32 lastReopenMs = 0;
    SpinLock soundLock;
    std::unique_ptr<AudioBuffer<float>> sound;
    int soundPos = 0;

    // BS.1770 K-weighting, then mean square over 3 s (30 x 100 ms) = short-term LUFS.
    // ponytail: 48 kHz coefficients (the app runs at 48k); compute them per rate if that ever changes
    struct Biquad
    {
        double b0, b1, b2, a1, a2, z1 = 0, z2 = 0;
        double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    };
    Biquad kShelf { 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585 },
           kHigh  { 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621 };
    std::array<double, 30> lufsBlocks {};
    double lufsAcc = 0;
    int lufsCount = 0, lufsIdx = 0;

    void measureLoudness (const float* x, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const auto k = kHigh.run (kShelf.run (x[i]));
            lufsAcc += k * k;
            if (++lufsCount < 4800) continue;
            lufsBlocks[(size_t) lufsIdx] = lufsAcc / lufsCount;
            lufsIdx = (lufsIdx + 1) % (int) lufsBlocks.size();
            lufsAcc = 0;
            lufsCount = 0;
            double sum = 0;
            for (auto v : lufsBlocks) sum += v;
            lufs = sum > 0 ? (float) (-0.691 + 10.0 * std::log10 (sum / (double) lufsBlocks.size())) : -100.0f;
        }
    }

    static void forceStereo (AudioPluginInstance& p)
    {
        auto l = p.getBusesLayout();
        for (auto& b : l.inputBuses)  b = AudioChannelSet::disabled();
        for (auto& b : l.outputBuses) b = AudioChannelSet::disabled();
        if (! l.inputBuses.isEmpty())  l.inputBuses.getReference (0)  = AudioChannelSet::stereo();
        if (! l.outputBuses.isEmpty()) l.outputBuses.getReference (0) = AudioChannelSet::stereo();
        p.setBusesLayout (l); // on failure keep the plugin's default; scratch buffer covers any channel count
    }

    void runPlugin (AudioPluginInstance& p, int n)
    {
        const int ch = jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels());
        AudioBuffer<float> view (scratch.getArrayOfWritePointers(), ch, n);
        view.copyFrom (0, 0, stereo, 0, 0, n);
        view.copyFrom (1, 0, stereo, 1, 0, n);
        for (int c = 2; c < ch; ++c) view.clear (c, 0, n);

        midi.clear();
        p.processBlock (view, midi);

        stereo.copyFrom (0, 0, view, 0, 0, n);
        stereo.copyFrom (1, 0, view, p.getTotalNumOutputChannels() == 1 ? 0 : 1, 0, n);
    }
};

//==============================================================================
struct Meter : Component
{
    String name;
    bool isGR = false;
    float db = -100.0f;

    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (Theme::muted);
        g.setFont (Theme::caps (9.5f));
        g.drawText (name, r.removeFromLeft (34), Justification::centredLeft);
        g.setColour (Theme::ink);
        g.setFont (FontOptions (11.0f));
        g.drawText (db <= -99 ? String ("-inf") : String (db, 1) + " dB", r.removeFromRight (54), Justification::centredRight);

        auto track = r.withSizeKeepingCentre (r.getWidth(), 4);
        g.setColour (Theme::line);
        g.fillRoundedRectangle (track, 2);
        if (isGR)
        {
            auto w = track.getWidth() * jlimit (0.0f, 1.0f, -db / 20.0f); // 0..-20 dB, grows from right
            g.setGradientFill (ColourGradient (Theme::pink, track.getX(), 0, Theme::orange, track.getRight(), 0, false));
            g.fillRoundedRectangle (track.withLeft (track.getRight() - w), 2);
        }
        else
        {
            auto w = track.getWidth() * jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); // -60..0 dBFS; colour = level
            g.setGradientFill (Theme::spectrum (track));
            g.fillRoundedRectangle (track.withWidth (w), 2);
        }
    }

    void setDb (float newDb, bool fallsTowardZero)
    {
        // fast attack, ~20 dB/s release
        db = fallsTowardZero ? (newDb < db ? newDb : jmin (0.0f, db + 0.7f))
                             : (newDb > db ? newDb : jmax (-100.0f, db - 0.7f));
        repaint();
    }
};

//==============================================================================
// Chain card: number, name, plugin, power switch. Click the card to open the plugin window.
struct SlotCard : Component
{
    Slot& slot;
    const int number;
    ToggleButton power;
    std::function<void()> onEdit;

    SlotCard (Slot& s, int n) : slot (s), number (n)
    {
        addAndMakeVisible (power);
        power.onClick = [this] { slot.enabled = power.getToggleState(); repaint(); };
        setMouseCursor (s.plugin != nullptr ? MouseCursor::PointingHandCursor : MouseCursor::NormalCursor);
        setRepaintsOnMouseActivity (true);
    }

    void sync() { power.setToggleState (slot.enabled, dontSendNotification); repaint(); }
    void resized() override { power.setBounds (getWidth() - 40, 8, 34, 18); }

    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = slot.enabled, missing = slot.plugin == nullptr, hot = isMouseOver (true) && ! missing;
        g.setColour (Colours::white.withAlpha (on ? 0.95f : 0.5f));
        g.fillRoundedRectangle (r, 10);
        g.setColour (hot ? Theme::violet.withAlpha (0.45f) : Colours::white);
        g.drawRoundedRectangle (r, 10, 1.0f);
        if (on)
        {
            g.setGradientFill (Theme::spectrum (r));
            g.fillRoundedRectangle (r.withHeight (3).reduced (12, 0), 1.5f);
        }
        auto c = r.reduced (12, 9);
        g.setColour (Theme::muted);
        g.setFont (Theme::caps (9.5f));
        g.drawText (String (number).paddedLeft ('0', 2), c.removeFromTop (18), Justification::centredLeft);
        c.removeFromTop (6);
        g.setColour (on ? Theme::ink : Theme::muted);
        g.setFont (FontOptions (14.5f, on ? Font::bold : Font::plain));
        g.drawText (slot.label, c.removeFromTop (20), Justification::centredLeft);
        g.setColour (missing ? Theme::coral : Theme::muted);
        g.setFont (missing ? Theme::caps (9.5f) : Font (FontOptions (10.5f)));
        g.drawText (missing ? String ("MISSING") : slot.file.startsWith ("builtin:") ? String ("built in") : slot.file.upToLastOccurrenceOf (".vst3", false, false), c, Justification::centredLeft, true);
    }

    void mouseUp (const MouseEvent& e) override
    {
        if (slot.plugin != nullptr && e.mouseWasClicked() && onEdit) onEdit();
    }
};

// Round icon button; the icon is drawn by a lambda.
struct IconButton : Button
{
    std::function<void (Graphics&, Rectangle<float>)> icon;
    IconButton (const String& name, decltype (icon) i) : Button (name), icon (std::move (i)) { setTooltip (name); }
    void paintButton (Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (Colours::white.withAlpha (down ? 1.0f : 0.8f));
        g.fillEllipse (r);
        g.setColour (over ? Theme::violet.withAlpha (0.5f) : Theme::line);
        g.drawEllipse (r, 1.0f);
        g.setColour (over ? Theme::violet : Theme::muted);
        icon (g, r.reduced (r.getWidth() * 0.28f));
    }
};

// Modal card over a dimmed window; click outside it to close.
struct Sheet : Component
{
    Rectangle<int> card;
    String title;
    std::function<void()> onDismiss;
    void paint (Graphics& g) override
    {
        g.fillAll (Theme::ink.withAlpha (0.22f));
        DropShadow (Colours::black.withAlpha (0.15f), 30, { 0, 10 }).drawForRectangle (g, card);
        g.setColour (Theme::bg);
        g.fillRoundedRectangle (card.toFloat(), 14);
        g.setColour (Theme::muted);
        g.setFont (Theme::caps (10.5f));
        g.drawText (title, card.reduced (24, 20).removeFromTop (16), Justification::centredLeft);
    }
    void mouseUp (const MouseEvent& e) override { if (! card.contains (e.getPosition()) && onDismiss) onDismiss(); }
};

//==============================================================================
// Tune: 4 s of room, then talking. The gate opens just above the room's loudest noise (but below your soft syllables);
// the Leveler targets your typical speech level, which is what the presets were designed around.
struct TuneResult { bool ok = false; String why; float roomPeak = 0, speech = 0, gate = 0, target = 0, freeze = 0; };
static constexpr double tuneQuietSeconds = 4, tuneSeconds = 18;

static TuneResult analyseTune (const std::vector<float>& x, double sr)
{
    const int blk = (int) (sr / 100), quietEnd = (int) (tuneQuietSeconds * sr); // 10 ms blocks, like the Leveler
    std::vector<float> roomPk, roomRms, talkPk, talkRms;
    for (int i = (int) (sr / 2); i + blk <= (int) x.size(); i += blk) // skip the first 0.5 s (click of the button)
    {
        const auto mm = FloatVectorOperations::findMinAndMax (x.data() + i, blk);
        double ss = 0;
        for (int k = 0; k < blk; ++k) ss += (double) x[(size_t) (i + k)] * x[(size_t) (i + k)];
        (i < quietEnd ? roomPk : talkPk).push_back (toDb (jmax (-mm.getStart(), mm.getEnd())));
        (i < quietEnd ? roomRms : talkRms).push_back (toDb ((float) std::sqrt (ss / blk)));
    }
    auto pct = [] (std::vector<float> v, double q) { if (v.empty()) return -100.0f; std::sort (v.begin(), v.end()); return v[(size_t) ((double) (v.size() - 1) * q)]; };

    TuneResult t;
    t.roomPeak = pct (roomPk, 0.95);
    const float roomLevel = pct (roomRms, 0.9);
    std::vector<float> speechRms, speechPk;
    for (size_t i = 0; i < talkRms.size(); ++i)
        if (talkRms[i] > roomLevel + 10) { speechRms.push_back (talkRms[i]); speechPk.push_back (talkPk[i]); }
    if (speechRms.size() < 200) // 2 s of speech
    {
        t.why = "I didn't hear enough talking. Press Again and keep talking until the bar fills.";
        return t;
    }
    t.freeze = jlimit (-70.0f, -30.0f, std::round (roomLevel + 6));
    t.gate   = jlimit (-60.0f, -30.0f, std::round (jmin (t.roomPeak + 4, pct (speechPk, 0.1) - 3)));
    // speech level measured the way the Leveler does: mean dB of the 10 ms blocks above Freeze
    double sum = 0; int count = 0;
    for (auto v : talkRms) if (v > t.freeze) { sum += v; ++count; }
    t.speech = (float) (sum / jmax (1, count));
    t.target = jlimit (-50.0f, -16.0f, std::round (t.speech));
    t.ok = true;
    return t;
}

//==============================================================================
class MainComponent : public Component, private Timer, private ChangeListener
{
public:
    MainComponent (Engine& e, PropertiesFile& p) : engine (e), props (p)
    {
        // header icons
        for (auto* b : { &guideBtn, &gearBtn, &tuneBtn, &soundBtn, &matchBtn }) addAndMakeVisible (b);
        tuneBtn.onClick = [this] { showTune (true); };
        matchBtn.onClick = [this] { showMatch (true); };
        soundBtn.onClick = [this] { showSoundMenu(); };
        guideBtn.onClick = [this] { showGuide (! guide.isVisible()); };
        gearBtn.onClick = [this] { showSettings (true); };

        // presets: chips for the voice presets, a menu chip for the FX ones (and any that don't fit); save is a header icon
        moreChip.getProperties().set ("pill", true);
        moreChip.onClick = [this] { showPresetMenu(); };
        addAndMakeVisible (moreChip);
        addAndMakeVisible (saveBtn);
        saveBtn.onClick = [this] { askSavePreset(); };

        // hero: meters, A/B, waveforms
        bypassBtn.setClickingTogglesState (true);
        bypassBtn.getProperties().set ("pill", true);
        bypassBtn.setColour (TextButton::buttonOnColourId, Theme::coral);
        bypassBtn.onClick = [this] { engine.bypassAll = bypassBtn.getToggleState(); };
        addAndMakeVisible (bypassBtn);
        pauseBtn.setClickingTogglesState (true);
        pauseBtn.getProperties().set ("pill", true);
        pauseBtn.setColour (TextButton::buttonOnColourId, Theme::orange);
        pauseBtn.onClick = [this] { engine.paused = pauseBtn.getToggleState(); };
        addAndMakeVisible (pauseBtn);
        listenBtn.setClickingTogglesState (true);
        listenBtn.getProperties().set ("pill", true);
        listenBtn.setColour (TextButton::buttonOnColourId, Theme::blue);
        listenBtn.setTooltip ("Hear yourself (what Teams hears) on headphones. Pick the device under the gear icon.");
        listenBtn.onClick = [this] { setListen (listenBtn.getToggleState()); };
        addAndMakeVisible (listenBtn);
        inMeter.name = "IN"; outMeter.name = "OUT"; grMeter.name = "GR"; grMeter.isGR = true; grMeter.db = 0;
        for (auto* m : { &inMeter, &grMeter, &outMeter })
            addAndMakeVisible (m);
        addAndMakeVisible (engine.scopeIn);
        addAndMakeVisible (engine.scopeOut);

        // signal chain
        for (int i = 0; i < numSlots; ++i)
        {
            auto& s = engine.slots[(size_t) i];
            auto* c = cards.add (new SlotCard (s, i + 1));
            c->onEdit = [&s] { openEditor (s); };
            addAndMakeVisible (c);
        }

        addAndMakeVisible (status);
        status.setColour (Label::textColourId, Theme::muted);
        status.setFont (FontOptions (11.0f));

        // settings sheet: devices + start with Windows
        sheet.title = "AUDIO SETTINGS";
        sheet.onDismiss = [this] { showSettings (false); };
        for (auto* l : { &inLabel, &outLabel, &listenLabel })
        {
            l->setColour (Label::textColourId, Theme::muted);
            l->setFont (Theme::caps (9.5f));
            sheet.addAndMakeVisible (l);
        }
        sheet.addAndMakeVisible (inBox);
        sheet.addAndMakeVisible (outBox);
        inBox.onChange = outBox.onChange = [this] { applyDevices(); };
        sheet.addAndMakeVisible (listenBox);
        engine.monitor.device = props.getValue ("listenDevice");
        listenBox.onChange = [this]
        {
            if (updatingDevices) return;
            engine.monitor.device = listenBox.getSelectedId() == 1 ? String() : listenBox.getText();
            props.setValue ("listenDevice", engine.monitor.device);
            if (engine.monitor.on) setListen (true); // reopen on the new device
        };
        sheet.addAndMakeVisible (startupBtn);
        startupBtn.setToggleState (startupLink().existsAsFile(), dontSendNotification);
        startupBtn.onClick = [this] { setStartWithWindows (startupBtn.getToggleState()); };
        sheet.addAndMakeVisible (sheetDone);
        sheetDone.onClick = [this] { showSettings (false); };
        addChildComponent (sheet);

        // tune sheet
        tuneSheet.title = "TUNE TO YOUR VOICE";
        tuneSheet.onDismiss = [this] { if (! tuning) showTune (false); };
        tuneText.setColour (Label::textColourId, Theme::ink);
        tuneText.setFont (FontOptions (13.5f));
        tuneText.setJustificationType (Justification::topLeft);
        tuneBar.setPercentageDisplay (false);
        tuneBar.setColour (ProgressBar::foregroundColourId, Theme::violet);
        tuneBar.setColour (ProgressBar::backgroundColourId, Theme::line);
        for (auto* c : std::initializer_list<Component*> { &tuneText, &tuneBar, &tuneGo, &tuneApply, &tuneClose })
            tuneSheet.addAndMakeVisible (c);
        tuneGo.onClick = [this] { startTune(); };
        tuneApply.onClick = [this] { applyTune(); };
        tuneClose.onClick = [this] { showTune (false); };
        addChildComponent (tuneSheet);

        // voice match sheet: same look as Tune
        matchSheet.title = "VOICE MATCH";
        matchSheet.onDismiss = [this] { if (! matching) showMatch (false); };
        matchText.setColour (Label::textColourId, Theme::ink);
        matchText.setFont (FontOptions (13.5f));
        matchText.setJustificationType (Justification::topLeft);
        matchName.setTextToShowWhenEmpty ("Name, e.g. Alex", Theme::muted);
        matchBar.setPercentageDisplay (false);
        matchBar.setColour (ProgressBar::foregroundColourId, Theme::violet);
        matchBar.setColour (ProgressBar::backgroundColourId, Theme::line);
        for (auto* c : std::initializer_list<Component*> { &matchName, &matchText, &matchBar, &matchGo, &matchUse, &matchClose })
            matchSheet.addAndMakeVisible (c);
        matchGo.onClick = [this] { startMatch(); };
        matchUse.onClick = [this] { selectPreset (matchPreset); showMatch (false); };
        matchClose.onClick = [this] { showMatch (false); };
        addChildComponent (matchSheet);

        guide.setMultiLine (true);
        guide.setReadOnly (true);
        guide.setFont (FontOptions (Font::getDefaultMonospacedFontName(), 13.0f, Font::plain));
        guide.setText (guideText);
        guide.setColour (TextEditor::backgroundColourId, Colours::white.withAlpha (0.97f));
        guide.setColour (TextEditor::textColourId, Theme::ink);
        guide.setColour (TextEditor::outlineColourId, Theme::line);
        addChildComponent (guide);
        addChildComponent (guideClose);
        guideClose.onClick = [this] { showGuide (false); };

        refreshDevices();
        refreshPresets();
        engine.dm.addChangeListener (this);

        auto last = props.getValue ("lastPreset");
        if (presetsDir().getChildFile (last + ".xml").existsAsFile())
            selectPreset (last);
        else
            showGuide (true); // first run

        syncToggles();
        setSize (800, 640);
        startTimerHz (30);
    }

    ~MainComponent() override { engine.dm.removeChangeListener (this); }

    void paint (Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setGradientFill (ColourGradient (Theme::bg, 0, 0, Theme::bg2, 0, b.getBottom(), false));
        g.fillAll();
        g.drawImageAt (splash, 0, 0);
        Theme::drawHeader (g, b.reduced (24, 0).removeFromTop (headerH));
        Theme::drawPanel (g, heroPanel);
        g.setColour (Theme::muted);
        g.setFont (Theme::caps (10.0f));
        g.drawText ("SIGNAL CHAIN", chainLabel, Justification::centredLeft);
        g.setFont (FontOptions (11.0f));
        g.drawText ("click a card to open its plugin", chainLabel, Justification::centredRight);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (24, 0);
        auto header = r.removeFromTop (headerH);
        gearBtn.setBounds (header.getRight() - 34, 26, 34, 34);
        guideBtn.setBounds (gearBtn.getX() - 44, 26, 34, 34);
        saveBtn.setBounds (guideBtn.getX() - 44, 26, 34, 34);
        tuneBtn.setBounds (saveBtn.getX() - 44, 26, 34, 34);
        soundBtn.setBounds (tuneBtn.getX() - 44, 26, 34, 34);
        matchBtn.setBounds (soundBtn.getX() - 44, 26, 34, 34);

        r.removeFromTop (4);
        layoutChips (r.removeFromTop (30));
        r.removeFromTop (16);

        heroPanel = r.removeFromTop (240).toFloat();
        auto h = heroPanel.toNearestInt().reduced (18, 16);
        auto top = h.removeFromTop (26);
        bypassBtn.setBounds (top.removeFromRight (110));
        top.removeFromRight (8);
        pauseBtn.setBounds (top.removeFromRight (90));
        top.removeFromRight (8);
        listenBtn.setBounds (top.removeFromRight (90));
        top.removeFromRight (18);
        const int mw = (top.getWidth() - 2 * 18) / 3;
        inMeter.setBounds (top.removeFromLeft (mw)); top.removeFromLeft (18);
        grMeter.setBounds (top.removeFromLeft (mw)); top.removeFromLeft (18);
        outMeter.setBounds (top);
        h.removeFromTop (12);
        const int sh = (h.getHeight() - 8) / 2;
        engine.scopeIn.setBounds (h.removeFromTop (sh));
        h.removeFromTop (8);
        engine.scopeOut.setBounds (h);

        r.removeFromTop (22);
        chainLabel = r.removeFromTop (16).toFloat();
        r.removeFromTop (10);
        constexpr int cols = 7, gap = 10, ch = 84;
        const int cw = (r.getWidth() - (cols - 1) * gap) / cols;
        for (int i = 0; i < cards.size(); ++i)
            cards[i]->setBounds (r.getX() + (i % cols) * (cw + gap), r.getY() + (i / cols) * (ch + gap), cw, ch);

        status.setBounds (getLocalBounds().removeFromBottom (34).reduced (22, 0));

        sheet.setBounds (getLocalBounds());
        sheet.card = Rectangle<int> (560, 276).withCentre (getLocalBounds().getCentre());
        auto c = sheet.card.reduced (24, 20);
        c.removeFromTop (28);
        auto row = [&] { auto l = c.removeFromTop (30); c.removeFromTop (10); return l; };
        auto l = row(); inLabel.setBounds (l.removeFromLeft (70)); inBox.setBounds (l);
        l = row(); outLabel.setBounds (l.removeFromLeft (70)); outBox.setBounds (l);
        l = row(); listenLabel.setBounds (l.removeFromLeft (70)); listenBox.setBounds (l);
        l = row(); startupBtn.setBounds (l.removeFromLeft (220)); sheetDone.setBounds (l.removeFromRight (90));

        tuneSheet.setBounds (getLocalBounds());
        tuneSheet.card = Rectangle<int> (560, 310).withCentre (getLocalBounds().getCentre());
        auto t = tuneSheet.card.reduced (24, 20);
        t.removeFromTop (30);
        auto buttons = t.removeFromBottom (30);
        tuneClose.setBounds (buttons.removeFromRight (90)); buttons.removeFromRight (8);
        tuneApply.setBounds (buttons.removeFromRight (90)); buttons.removeFromRight (8);
        tuneGo.setBounds (buttons.removeFromRight (90));
        t.removeFromBottom (14);
        tuneBar.setBounds (t.removeFromBottom (6));
        t.removeFromBottom (10);
        tuneText.setBounds (t);

        matchSheet.setBounds (getLocalBounds());
        matchSheet.card = Rectangle<int> (560, 340).withCentre (getLocalBounds().getCentre());
        t = matchSheet.card.reduced (24, 20);
        t.removeFromTop (30);
        buttons = t.removeFromBottom (30);
        matchClose.setBounds (buttons.removeFromRight (90)); buttons.removeFromRight (8);
        matchUse.setBounds (buttons.removeFromRight (90)); buttons.removeFromRight (8);
        matchGo.setBounds (buttons.removeFromRight (90));
        t.removeFromBottom (14);
        matchBar.setBounds (t.removeFromBottom (6));
        t.removeFromBottom (10);
        matchName.setBounds (t.removeFromTop (28).withWidth (240));
        t.removeFromTop (12);
        matchText.setBounds (t);

        guide.setBounds (getLocalBounds().reduced (24, 0).withTrimmedTop (headerH).withTrimmedBottom (24));
        guideClose.setBounds (guide.getBounds().removeFromBottom (44).removeFromRight (110).reduced (8));

        if (getWidth() > 0) splash = Theme::makeSplash (getWidth(), (int) heroPanel.getBottom() + 40);
    }

    void syncToggles()
    {
        for (auto* c : cards) c->sync();
    }

    //== control API (runs on the message thread) =================================
    var handleApi (const String& path, const StringPairArray& a)
    {
        auto obj = [] { return new DynamicObject(); };
        auto error = [&] (const String& msg) { auto* o = obj(); o->setProperty ("error", msg); return var (o); };
        auto slotInfo = [] (int i, Slot& s)
        {
            auto* o = new DynamicObject();
            o->setProperty ("slot", i);
            o->setProperty ("label", s.label);
            o->setProperty ("plugin", s.plugin ? s.plugin->getName() : String());
            o->setProperty ("loaded", s.plugin != nullptr);
            o->setProperty ("enabled", s.enabled.load());
            return var (o);
        };

        // slot = index or label ("gate", "eq", "compressor", "de-esser", "bus comp", "pitch" ... "reverb", "limiter")
        int slotIndex = -1;
        for (int i = 0; i < numSlots; ++i)
            if (a["slot"].equalsIgnoreCase (engine.slots[(size_t) i].label)
                || (a["slot"].containsOnly ("0123456789") && a["slot"].isNotEmpty() && a["slot"].getIntValue() == i))
                slotIndex = i;
        auto* slot = slotIndex >= 0 ? &engine.slots[(size_t) slotIndex] : nullptr;
        auto needPlugin = [&] { return slot == nullptr ? "unknown slot: use 0-13 or denoise|gate|leveler|eq|compressor|de-esser|bus comp|pitch|chorus|phaser|flanger|delay|reverb|limiter"
                                     : slot->plugin == nullptr ? "plugin missing in this slot" : ""; };
        auto isOn = [&] { return a["on"] == "1" || a["on"].equalsIgnoreCase ("true"); };

        if (path == "status")
        {
            auto* o = obj();
            auto setup = engine.dm.getAudioDeviceSetup();
            auto* d = engine.dm.getCurrentAudioDevice();
            o->setProperty ("input", setup.inputDeviceName);
            o->setProperty ("output", setup.outputDeviceName);
            o->setProperty ("sampleRate", d ? d->getCurrentSampleRate() : 0.0);
            o->setProperty ("bypassAll", engine.bypassAll.load());
            o->setProperty ("paused", engine.paused.load());
            o->setProperty ("listening", engine.monitor.on.load());
            o->setProperty ("listenDevice", engine.monitor.device.isEmpty() ? "Windows default" : engine.monitor.device);
            o->setProperty ("preset", currentPreset);
            o->setProperty ("inPeakDb", toDb (engine.apiIn.exchange (0)));   // peaks since the previous status call
            o->setProperty ("outPeakDb", toDb (engine.apiOut.exchange (0)));
            o->setProperty ("gainReductionDb", engine.apiGr.exchange (0));
            o->setProperty ("loudnessLufs", engine.lufs.load());
            Array<var> slots;
            for (int i = 0; i < numSlots; ++i) slots.add (slotInfo (i, engine.slots[(size_t) i]));
            o->setProperty ("slots", slots);
            return var (o);
        }
        if (path == "listen")
        {
            if (a.containsKey ("device")) engine.monitor.device = a["device"];
            auto err = setListen (isOn());
            return err.isNotEmpty() ? error (err) : handleApi ("status", {});
        }
        if (path == "sounds")
        {
            Array<var> names;
            for (auto& f : soundFiles()) names.add (f.getFileNameWithoutExtension());
            return names;
        }
        if (path == "sound")
        {
            if (a["stop"] == "1") { engine.playSound (nullptr); return handleApi ("sounds", {}); }
            for (auto& f : soundFiles())
                if (f.getFileNameWithoutExtension().equalsIgnoreCase (a["name"]))
                {
                    auto err = playSoundFile (f);
                    return err.isNotEmpty() ? error (err) : handleApi ("sounds", {});
                }
            return error ("no sound '" + a["name"] + "' (see sounds)");
        }
        if (path == "match") // name=X starts Voice Match (same as the button); without it, reports progress
        {
            if (a.containsKey ("name")) { matchName.setText (a["name"]); showMatch (true); startMatch(); }
            auto* o = obj();
            o->setProperty ("matching", matching);
            o->setProperty ("text", matchText.getText());
            return var (o);
        }
        if (path == "tune") // calibration applied after every preset load; set with gate=&target=&freeze=, clear=1 removes it
        {
            if (a["clear"] == "1") for (auto* k : { "tuneGate", "tuneTarget", "tuneFreeze" }) props.removeValue (k);
            if (a.containsKey ("gate")) props.setValue ("tuneGate", a["gate"].getFloatValue());
            if (a.containsKey ("target")) props.setValue ("tuneTarget", a["target"].getFloatValue());
            if (a.containsKey ("freeze")) props.setValue ("tuneFreeze", a["freeze"].getFloatValue());
            applyCalibration();
            auto* o = obj();
            for (auto* k : { "tuneGate", "tuneTarget", "tuneFreeze" })
                o->setProperty (k, props.containsKey (k) ? var (props.getDoubleValue (k)) : var());
            o->setProperty ("recording", appDir().getChildFile ("tune/last-tune.wav").getFullPathName());
            return var (o);
        }
        if (path == "bypass" || path == "pause")
        {
            (path == "bypass" ? engine.bypassAll : engine.paused) = isOn();
            return handleApi ("status", {});
        }
        if (path == "slot")
        {
            if (slot == nullptr) return error (needPlugin());
            slot->enabled = isOn();
            syncToggles();
            return slotInfo (slotIndex, *slot);
        }
        if (path == "editor")
        {
            if (String e = needPlugin(); e.isNotEmpty()) return error (e);
            openEditor (*slot);
            return slotInfo (slotIndex, *slot);
        }
        if (path == "params")
        {
            if (String e = needPlugin(); e.isNotEmpty()) return error (e);
            Array<var> list;
            for (auto* p : slot->plugin->getParameters())
            {
                auto name = p->getName (256);
                if (a["q"].isNotEmpty() && ! name.containsIgnoreCase (a["q"])) continue;
                if (a["all"] != "1" && (name == "MIDI" || name.startsWith ("MIDI CC "))) continue; // kHs/Melda placeholder slots
                auto* o = obj();
                o->setProperty ("index", p->getParameterIndex());
                o->setProperty ("name", name);
                o->setProperty ("text", p->getCurrentValueAsText());
                o->setProperty ("norm", p->getValue());
                list.add (var (o));
            }
            return list;
        }
        if (path == "set")
        {
            if (String e = needPlugin(); e.isNotEmpty()) return error (e);
            auto& params = slot->plugin->getParameters();
            auto want = a["param"];
            AudioProcessorParameter* p = nullptr;
            for (auto* x : params) if (p == nullptr && x->getName (256).equalsIgnoreCase (want)) p = x;
            for (auto* x : params) if (p == nullptr && x->getName (256).containsIgnoreCase (want)) p = x;
            if (p == nullptr && want.containsOnly ("0123456789") && want.isNotEmpty()) p = params[want.getIntValue()];
            if (p == nullptr) return error ("no parameter matching '" + want + "' (see params)");
            if (! a.containsKey ("value") && ! a.containsKey ("norm")) return error ("pass value=<text> or norm=<0..1>");

            auto v = a.containsKey ("norm") ? a["norm"].getFloatValue() : p->getValueForText (a["value"]);
            p->beginChangeGesture();
            p->setValueNotifyingHost (jlimit (0.0f, 1.0f, v));
            p->endChangeGesture();
            auto* o = obj();
            o->setProperty ("param", p->getName (256));
            o->setProperty ("text", p->getCurrentValueAsText()); // read back: check it landed where intended
            o->setProperty ("norm", p->getValue());
            return var (o);
        }
        if (path == "presets")
        {
            refreshPresets();
            Array<var> names;
            for (auto& n : presetNames) names.add (n);
            return names;
        }
        if (path == "preset/load")
        {
            if (! presetsDir().getChildFile (a["name"] + ".xml").existsAsFile()) return error ("no preset '" + a["name"] + "'");
            selectPreset (a["name"]);
            return handleApi ("status", {});
        }
        if (path == "preset/save")
        {
            auto name = savePreset (a["name"]);
            if (name.isEmpty()) return error ("pass name=<preset name>");
            return handleApi ("presets", {});
        }
        return error ("unknown endpoint: status, bypass, pause, listen, sounds, sound, tune, slot, editor, params, set, presets, preset/load, preset/save");
    }

private:
    Engine& engine;
    PropertiesFile& props;
    Label inLabel { {}, "INPUT" }, outLabel { {}, "OUTPUT" }, listenLabel { {}, "LISTEN" }, status;
    ComboBox inBox, outBox, listenBox;
    TextButton bypassBtn { "A/B BYPASS" }, pauseBtn { "PAUSE" }, listenBtn { "LISTEN" }, moreChip { "FX" }, sheetDone { "DONE" };
    IconButton saveBtn { "Save preset", [] (Graphics& g, Rectangle<float> r)
    {
        Path plus;
        plus.addRectangle (r.withSizeKeepingCentre (r.getWidth(), 1.8f));
        plus.addRectangle (r.withSizeKeepingCentre (1.8f, r.getHeight()));
        g.fillPath (plus);
    } };
    IconButton tuneBtn { "Tune to your voice", [] (Graphics& g, Rectangle<float> r)
    {
        for (int i = 0; i < 3; ++i) // three faders
        {
            const float x = r.getX() + r.getWidth() * (0.12f + 0.38f * (float) i);
            g.fillRect (x - 0.8f, r.getY(), 1.6f, r.getHeight());
            g.fillEllipse (x - 2.8f, r.getY() + r.getHeight() * (i == 1 ? 0.7f : 0.3f) - 2.8f, 5.6f, 5.6f);
        }
    } };
    IconButton soundBtn { "Soundboard", [] (Graphics& g, Rectangle<float> r)
    {
        const float stem = r.getX() + r.getWidth() * 0.45f;
        g.fillEllipse (r.getX(), r.getBottom() - r.getHeight() * 0.36f, r.getWidth() * 0.5f, r.getHeight() * 0.36f);
        g.fillRect (stem, r.getY(), 1.8f, r.getHeight() * 0.82f);
        Path flag;
        flag.addTriangle (stem, r.getY(), r.getRight(), r.getY() + r.getHeight() * 0.25f, stem, r.getY() + r.getHeight() * 0.42f);
        g.fillPath (flag);
    } };
    IconButton matchBtn { "Voice Match", [] (Graphics& g, Rectangle<float> r)
    {
        const float d = r.getWidth() * 0.62f; // two overlapping heads
        g.drawEllipse (r.getX(), r.getCentreY() - d / 2, d, d, 1.6f);
        g.fillEllipse (r.getRight() - d, r.getCentreY() - d / 2, d, d);
    } };
    IconButton guideBtn { "Guide", [] (Graphics& g, Rectangle<float> r)
    {
        g.setFont (FontOptions (r.getHeight() * 1.25f, Font::bold));
        g.drawText ("?", r.expanded (4), Justification::centred);
    } };
    IconButton gearBtn { "Audio settings", [] (Graphics& g, Rectangle<float> r)
    {
        Path gear;
        gear.addStar (r.getCentre(), 8, r.getWidth() * 0.36f, r.getWidth() * 0.5f, 0.2f);
        gear.addEllipse (r.withSizeKeepingCentre (r.getWidth() * 0.34f, r.getWidth() * 0.34f));
        gear.setUsingNonZeroWinding (false); // hole in the middle
        g.fillPath (gear);
    } };
    Meter inMeter, grMeter, outMeter;
    OwnedArray<SlotCard> cards;
    OwnedArray<TextButton> chips;
    StringArray presetNames;
    String currentPreset;
    static constexpr int headerH = 80;
    Rectangle<float> heroPanel, chainLabel;
    Image splash;
    ToggleButton startupBtn { "Start with Windows" };
    Sheet sheet, tuneSheet;
    Label tuneText;
    double tuneProgress = 0;
    ProgressBar tuneBar { tuneProgress };
    TextButton tuneGo { "START" }, tuneApply { "APPLY" }, tuneClose { "CLOSE" };
    bool tuning = false;
    TuneResult tuneResult;
    Sheet matchSheet;
    Label matchText;
    TextEditor matchName;
    double matchProgress = 0, matchStart = 0;
    ProgressBar matchBar { matchProgress };
    TextButton matchGo { "START" }, matchUse { "USE IT" }, matchClose { "CLOSE" };
    bool matching = false, matchWasListening = false;
    String matchPreset;
    static constexpr int matchSeconds = 45;
    float lastLufs = -100;
    TextEditor guide;
    TextButton guideClose { "GOT IT" };
    bool updatingDevices = false;

    void showSettings (bool show)
    {
        sheet.setVisible (show);
        if (show) { refreshDevices(); sheet.toFront (true); }
    }

    void showGuide (bool show)
    {
        guide.setVisible (show);
        guideClose.setVisible (show);
        guide.toFront (false);
        guideClose.toFront (false);
    }

    void timerCallback() override
    {
        engine.refreshCompGain();
        engine.watchdog();
        if (! isShowing()) return; // in tray: leave the peaks alone (self-test reads them)
        inMeter.setDb (toDb (engine.inPeak.exchange (0)), false);
        outMeter.setDb (toDb (engine.outPeak.exchange (0)), false);
        grMeter.setDb (engine.grDb.exchange (0), true);
        bypassBtn.setToggleState (engine.bypassAll, dontSendNotification); // tray may change it
        pauseBtn.setToggleState (engine.paused, dontSendNotification);
        pauseBtn.setButtonText (engine.paused ? "PAUSED" : "PAUSE");
        listenBtn.setToggleState (engine.monitor.on, dontSendNotification);

        // Loudness of what Teams gets; held through pauses so it reads as "how loud am I when I talk"
        if (const auto l = engine.lufs.load(); l > -40) lastLufs = l;
        const bool quiet = lastLufs < -24, loud = lastLufs > -14;
        engine.scopeOut.badge = lastLufs < -90 ? String() : String (roundToInt (lastLufs)) + " LUFS   "
                              + (quiet ? "QUIET" : loud ? "LOUD" : "GOOD");
        engine.scopeOut.badgeColour = quiet ? Theme::blue : loud ? Theme::coral : Theme::violet;

        if (tuning)
        {
            const double secs = engine.captured.load() / engine.sampleRate;
            tuneProgress = secs / tuneSeconds;
            tuneText.setText (secs < tuneQuietSeconds
                                ? "Stay quiet so I can hear the room...   " + String ((int) (tuneQuietSeconds - secs) + 1)
                                : "Read this at your normal call volume (or just talk)...   "
                                      + String ((int) (tuneSeconds - secs) + 1) + " s\n\n" + tuneScript,
                              dontSendNotification);
            if (! engine.capturing) finishTune();
        }

        if (matching)
        {
            const double secs = (Time::getMillisecondCounterHiRes() - matchStart) / 1000.0;
            matchProgress = secs < matchSeconds ? secs / matchSeconds : -1.0; // -1 = busy animation
            matchText.setText (secs < matchSeconds
                                 ? "Listening to what's playing on this PC. Play their voice now (only them talking is best)...   "
                                       + String ((int) (matchSeconds - secs) + 1) + " s"
                                 : "Working out pitch, formants and EQ against your Tune take. About a minute...",
                               dontSendNotification);
        }
    }

public:
    String setListen (bool on)
    {
        auto err = engine.monitor.setOn (on);
        listenBtn.setToggleState (engine.monitor.on, dontSendNotification);
        if (err.isNotEmpty()) status.setText ("Listen: " + err, dontSendNotification);
        return err;
    }
private:

    void changeListenerCallback (ChangeBroadcaster*) override { refreshDevices(); }

    static void fill (ComboBox& box, const StringArray& names, const String& current)
    {
        box.clear (dontSendNotification);
        box.addItemList (names, 1);
        box.setText (current, dontSendNotification);
    }

    void refreshDevices()
    {
        const ScopedValueSetter<bool> svs (updatingDevices, true);
        auto setup = engine.dm.getAudioDeviceSetup();
        fill (inBox, engine.deviceNames (true), setup.inputDeviceName);
        fill (outBox, engine.deviceNames (false), setup.outputDeviceName);
        listenBox.clear (dontSendNotification);
        listenBox.addItem ("Windows default", 1);
        listenBox.addItemList (engine.deviceNames (false), 2);
        listenBox.setText (engine.monitor.device.isEmpty() ? "Windows default" : engine.monitor.device, dontSendNotification);

        auto* d = engine.dm.getCurrentAudioDevice();
        if (! engine.deviceNames (false).joinIntoString ("|").contains ("VB-Audio Virtual Cable"))
            status.setText ("VB-Cable not found: run setup.ps1 and reboot", dontSendNotification);
        else if (d != nullptr)
            status.setText (String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz, "
                            + String (d->getCurrentBufferSizeSamples()) + " smp, WASAPI", dontSendNotification);
        else
            status.setText ("No audio device open", dontSendNotification);
    }

    void applyDevices()
    {
        if (updatingDevices) return;
        auto err = engine.setDevices (inBox.getText(), outBox.getText());
        props.setValue ("inputDevice", inBox.getText());
        props.setValue ("outputDevice", outBox.getText());
        refreshDevices();
        if (err.isNotEmpty()) status.setText (err, dontSendNotification);
    }

    void refreshPresets()
    {
        presetNames.clear();
        for (auto& f : presetsDir().findChildFiles (File::findFiles, false, "*.xml"))
            presetNames.add (f.getFileNameWithoutExtension());
        presetNames.sort (true);

        chips.clear();
        // voice presets most-used first, then your own (alphabetical)
        StringArray voice;
        for (auto& n : { "Radio", "Natural", "Broadcast", "Podcast Warm", "Clarity", "Quiet Talk", "Late Night" })
            if (presetNames.contains (n)) voice.add (n);
        for (auto& n : presetNames)
            if (! n.startsWith ("FX - ")) voice.addIfNotAlreadyThere (n);
        for (auto& n : voice)
            {
                auto* b = chips.add (new TextButton (n.toUpperCase()));
                b->setName (n);
                b->getProperties().set ("pill", true);
                b->onClick = [this, n] { selectPreset (n); };
                addAndMakeVisible (b);
            }
        resized();
    }

    // Chips left to right; the ones that don't fit move into the FX menu.
    void layoutChips (Rectangle<int> row)
    {
        moreChip.setBounds (row.removeFromRight (120));
        row.removeFromRight (8);
        for (auto* b : chips)
        {
            const int w = (int) GlyphArrangement::getStringWidth (Theme::caps (10.0f), b->getButtonText()) + 26;
            b->setVisible (w <= row.getWidth());
            if (b->isVisible()) { b->setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); }
        }
        syncChips(); // visibility decides whether the current preset shows on a chip or on the menu chip
    }

    void syncChips()
    {
        bool onChip = false;
        for (auto* b : chips)
        {
            b->setToggleState (b->getName() == currentPreset, dontSendNotification);
            onChip = onChip || (b->isVisible() && b->getToggleState());
        }
        const bool inMenu = currentPreset.isNotEmpty() && ! onChip;
        moreChip.setToggleState (inMenu, dontSendNotification);
        moreChip.setButtonText (inMenu ? currentPreset.replace ("FX - ", "").toUpperCase()
                                       : String ("FX + MORE"));
    }

    void showPresetMenu()
    {
        PopupMenu m;
        int id = 1;
        for (auto& n : presetNames)
            if (n.startsWith ("FX - "))
                m.addItem (id + presetNames.indexOf (n), n.substring (5), true, n == currentPreset);
        bool first = true;
        for (auto* b : chips)
            if (! b->isVisible())
            {
                if (std::exchange (first, false)) m.addSeparator();
                m.addItem (id + presetNames.indexOf (b->getName()), b->getName(), true, b->getName() == currentPreset);
            }
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (moreChip), [this] (int r)
        {
            if (r > 0) selectPreset (presetNames[r - 1]);
        });
    }

    void selectPreset (const String& name)
    {
        if (name.isEmpty() || ! engine.loadPreset (presetsDir().getChildFile (name + ".xml"))) return;
        currentPreset = name;
        props.setValue ("lastPreset", name);
        applyCalibration();
        syncToggles();
        syncChips();
    }

    String paramText (const String& slot, const String& param)
    {
        StringPairArray a;
        a.set ("slot", slot);
        a.set ("q", param);
        auto list = handleApi ("params", a);
        return list.size() > 0 ? list[0]["text"].toString() : String();
    }

    void setParam (const String& slot, const String& param, float value)
    {
        StringPairArray a;
        a.set ("slot", slot);
        a.set ("param", param);
        a.set ("value", String (value));
        handleApi ("set", a);
    }

    // Tune results are calibration, not a preset: they're re-applied after every preset load.
    void applyCalibration()
    {
        if (props.containsKey ("tuneGate"))   setParam ("gate", "Threshold", (float) props.getDoubleValue ("tuneGate"));
        if (props.containsKey ("tuneTarget")) setParam ("leveler", "Target", (float) props.getDoubleValue ("tuneTarget"));
        if (props.containsKey ("tuneFreeze")) setParam ("leveler", "Freeze below", (float) props.getDoubleValue ("tuneFreeze"));
    }

    // Rainbow Passage (speech-lab standard): covers nearly every English sound, so Tune and Voice Match see all vowels + s/sh
    static constexpr const char* tuneScript =
        "\"When the sunlight strikes raindrops in the air, they act as a prism and form a rainbow. The rainbow is a "
        "division of white light into many beautiful colors. These take the shape of a long round arch, with its path "
        "high above, and its two ends apparently beyond the horizon. There is, according to legend, a boiling pot of "
        "gold at one end.\"";

    void showTune (bool show)
    {
        if (show && ! tuning)
        {
            tuneProgress = 0;
            tuneText.setText ("Measures your room and your voice in 18 seconds, then sets the gate and the Leveler for "
                              "every preset.\n\nPress Start, stay quiet for 4 seconds, then read the passage that appears "
                              "(or just talk) until the bar fills.",
                              dontSendNotification);
            tuneGo.setButtonText ("START");
            tuneApply.setEnabled (false);
        }
        tuneSheet.setVisible (show);
        if (show) tuneSheet.toFront (true);
    }

    void startTune()
    {
        if (tuning) return;
        tuning = true;
        tuneGo.setEnabled (false);
        tuneApply.setEnabled (false);
        engine.startCapture (tuneSeconds);
    }

    void finishTune()
    {
        tuning = false;
        tuneProgress = 1;
        tuneGo.setEnabled (true);
        tuneGo.setButtonText ("AGAIN");

        // keep the take for Claude: it can render it through the chain offline and fine-tune the presets
        auto f = appDir().getChildFile ("tune/last-tune.wav");
        f.getParentDirectory().createDirectory();
        f.deleteFile();
        std::unique_ptr<OutputStream> os = f.createOutputStream();
        if (auto w = WavAudioFormat().createWriterFor (os, AudioFormatWriterOptions{}.withSampleRate (engine.sampleRate)
                                                                                    .withNumChannels (1)
                                                                                    .withBitsPerSample (24)))
        {
            const float* ch[] = { engine.capture.data() };
            w->writeFromFloatArrays (ch, 1, (int) engine.capture.size());
        }

        tuneResult = analyseTune (engine.capture, engine.sampleRate);
        tuneApply.setEnabled (tuneResult.ok);
        if (! tuneResult.ok) { tuneText.setText (tuneResult.why, dontSendNotification); return; }
        auto db = [] (float v) { return String (roundToInt (v)) + " dB"; };
        tuneText.setText ("Room noise peaks at " + db (tuneResult.roomPeak) + ". Your normal speech sits around "
                          + db (tuneResult.speech) + ".\n\n"
                          + "Gate:  opens at " + db (tuneResult.gate) + "   (now " + paramText ("gate", "Threshold") + ")\n"
                          + "Leveler:  holds you at " + db (tuneResult.target) + "   (now " + paramText ("leveler", "Target") + ")\n\n"
                          + "Apply sets these for every preset. Ask Claude to fine-tune from this take for more.",
                          dontSendNotification);
    }

    void applyTune()
    {
        props.setValue ("tuneGate", tuneResult.gate);
        props.setValue ("tuneTarget", tuneResult.target);
        props.setValue ("tuneFreeze", tuneResult.freeze);
        applyCalibration();
        showTune (false);
        status.setText ("Tuned: gate " + String (roundToInt (tuneResult.gate)) + " dB, Leveler target "
                        + String (roundToInt (tuneResult.target)) + " dB", dontSendNotification);
    }

    // Voice Match: tools/voice_match.py records what the PC plays (loopback) and fits Graillon + EQ to it.
    void showMatch (bool show)
    {
        if (show && ! matching)
        {
            matchProgress = 0;
            matchText.setText ("Copies another voice's tone (pitch, depth, EQ) onto yours with the chain's own effects, "
                               "and saves it as a preset. It won't copy accent or delivery.\n\nName it, press Start, then play "
                               + String (matchSeconds) + " seconds of them talking: a clip, or a call (ask them first). "
                               "Uses your Tune take as your side.",
                               dontSendNotification);
            matchGo.setButtonText ("START");
            matchUse.setEnabled (false);
        }
        matchSheet.setVisible (show);
        if (show) matchSheet.toFront (true);
    }

    void startMatch()
    {
        if (matching) return;
        auto fail = [this] (const String& why) { matchText.setText (why, dontSendNotification); };
        const auto name = File::createLegalFileName (matchName.getText().trim());
        if (name.isEmpty()) return fail ("Give it a name first.");
        if (! appDir().getChildFile ("tune/last-tune.wav").existsAsFile())
            return fail ("Run Tune first (sliders icon): Voice Match compares their voice with your Tune take.");
        auto root = File::getSpecialLocation (File::currentExecutableFile).getParentDirectory();
        while (! root.getChildFile ("tools/voice_match.py").existsAsFile() && root != root.getParentDirectory())
            root = root.getParentDirectory();
        const auto script = root.getChildFile ("tools/voice_match.py"), py = root.getChildFile ("tools/.venv/Scripts/python.exe");
        if (! script.existsAsFile() || ! py.existsAsFile())
            return fail ("Can't find tools\\voice_match.py and its venv next to the app. See the README to set it up.");

        matching = true;
        matchPreset = "Match - " + name;
        matchWasListening = engine.monitor.on;
        if (matchWasListening) setListen (false); // or your own voice ends up in the recording
        matchStart = Time::getMillisecondCounterHiRes();
        matchGo.setEnabled (false);
        matchUse.setEnabled (false);
        const auto ref = appDir().getChildFile ("match/ref.wav").getFullPathName();
        // ponytail: plain thread, no cancel; closing the app mid-run just leaves python to fail on its own
        Thread::launch ([sp = Component::SafePointer<MainComponent> (this), py, script, ref, name]
        {
            auto run = [&] (StringArray args, String& out)
            {
                ChildProcess p;
                StringArray cmd { py.getFullPathName(), "-u", script.getFullPathName() };
                cmd.addArray (args);
                if (! p.start (cmd)) { out = "couldn't start python"; return false; }
                out = p.readAllProcessOutput();
                return p.getExitCode() == 0;
            };
            String out;
            bool ok = run ({ "record", "--seconds", String (matchSeconds), "--out", ref }, out)
                   && run ({ "match", "--ref", ref, "--name", name }, out);
            MessageManager::callAsync ([sp, ok, out] { if (sp != nullptr) sp->finishMatch (ok, out); });
        });
    }

    void finishMatch (bool ok, const String& out)
    {
        matching = false;
        matchProgress = 1;
        if (matchWasListening) setListen (true);
        matchGo.setEnabled (true);
        matchGo.setButtonText ("AGAIN");
        refreshPresets();
        StringArray lines, keep;
        lines.addLines (out.trim());
        if (! ok)
        {
            lines.removeRange (0, lines.size() - 6);
            matchText.setText ("Didn't work:\n" + lines.joinIntoString ("\n"), dontSendNotification);
            return;
        }
        for (auto& l : lines)
            if (l.startsWith ("ref:") || l.startsWith ("you:") || l.startsWith ("->") || l.startsWith ("EQ:") || l.startsWith ("tone gap"))
                keep.add (l.replace (" (mean |dB| over 100 Hz-6.4 kHz)", ""));
        matchUse.setEnabled (true);
        matchText.setText (keep.joinIntoString ("\n") + "\n\nSaved as \"" + matchPreset + "\". Press Use it to switch to it.",
                           dontSendNotification);
    }

    static Array<File> soundFiles()
    {
        auto files = soundsDir().findChildFiles (File::findFiles, false, "*.wav;*.mp3;*.flac;*.ogg;*.aif;*.aiff;*.wma;*.m4a");
        files.sort();
        return files;
    }

    // Decode, mix to mono, resample to the device rate and normalise to -6 dBFS peaks, then hand it to the audio thread.
    String playSoundFile (const File& f)
    {
        AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr) return "can't read " + f.getFileName();
        const int len = (int) jmin<int64> (r->lengthInSamples, (int64) (r->sampleRate * 30)); // ponytail: clips capped at 30 s
        AudioBuffer<float> raw ((int) r->numChannels, len);
        r->read (&raw, 0, len, 0, true, true);
        for (int c = 1; c < raw.getNumChannels(); ++c) raw.addFrom (0, 0, raw, c, 0, len);
        const double ratio = r->sampleRate / engine.sampleRate;
        auto clip = std::make_unique<AudioBuffer<float>> (1, (int) ((len - 1) / ratio));
        LagrangeInterpolator().process (ratio, raw.getReadPointer (0), clip->getWritePointer (0), clip->getNumSamples());
        if (auto pk = clip->getMagnitude (0, 0, clip->getNumSamples()); pk > 0) clip->applyGain (0.5f / pk);
        engine.playSound (std::move (clip));
        return {};
    }

    void showSoundMenu()
    {
        PopupMenu m;
        auto files = soundFiles();
        for (int i = 0; i < files.size(); ++i) m.addItem (i + 1, files[i].getFileNameWithoutExtension());
        if (files.isEmpty()) m.addItem (-1, "No sounds yet", false);
        m.addSeparator();
        m.addItem (1000, "Stop");
        m.addItem (1001, "Open sounds folder");
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (soundBtn), [this, files] (int r)
        {
            if (r == 1000) engine.playSound (nullptr);
            if (r == 1001) { soundsDir().createDirectory(); soundsDir().startAsProcess(); }
            if (r > 0 && r <= files.size())
                if (auto err = playSoundFile (files[r - 1]); err.isNotEmpty()) status.setText (err, dontSendNotification);
        });
    }

    void askSavePreset()
    {
        auto* w = new AlertWindow ("Save preset", "Saves every plugin state and toggle.", MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", currentPreset.isNotEmpty() ? currentPreset : String ("Radio"));
        w->addButton ("Save", 1, KeyPress (KeyPress::returnKey));
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        w->enterModalState (true, ModalCallbackFunction::create ([this, w] (int result)
        {
            if (result == 1) savePreset (w->getTextEditorContents ("name"));
        }), true);
    }

    String savePreset (const String& rawName)
    {
        auto name = File::createLegalFileName (rawName.trim());
        if (name.isEmpty()) return {};
        engine.savePreset (presetsDir().getChildFile (name + ".xml"));
        props.setValue ("lastPreset", name);
        currentPreset = name;
        refreshPresets();
        showGuide (false);
        return name;
    }

    static void openEditor (Slot& s)
    {
        if (s.editor == nullptr)
            if (auto* ed = s.plugin->createEditorAndMakeActive())
                s.editor = std::make_unique<EditorWindow> (s.label + " - " + s.plugin->getName(), ed);
        if (s.editor != nullptr)
        {
            s.editor->setVisible (true);
            s.editor->toFront (true);
        }
    }

    static void setStartWithWindows (bool on)
    {
        auto lnk = startupLink();
        if (! on) { lnk.deleteFile(); return; }
        auto exe = File::getSpecialLocation (File::currentExecutableFile);
        ChildProcess ps;
        ps.start (StringArray { "powershell", "-NoProfile", "-NonInteractive", "-Command",
            "$s=(New-Object -ComObject WScript.Shell).CreateShortcut('" + lnk.getFullPathName() + "');"
            "$s.TargetPath='" + exe.getFullPathName() + "';$s.Arguments='--minimized';$s.Save()" });
        ps.waitForProcessToFinish (10000);
    }
};

//==============================================================================
class MainWindow : public DocumentWindow
{
public:
    MainWindow (Engine& e, PropertiesFile& p)
        : DocumentWindow ("Voice Rack", Theme::bg, minimiseButton | closeButton)
    {
        setUsingNativeTitleBar (true);
        Theme::tintTitleBar (*this);
        setContentOwned (new MainComponent (e, p), true);
        centreWithSize (getWidth(), getHeight());
    }
    // Both hide to tray: closing must not cut the mic mid-call. Quit lives in the tray menu.
    void minimiseButtonPressed() override { setVisible (false); }
    void closeButtonPressed() override    { setVisible (false); }
    void showFront() { setVisible (true); setMinimised (false); toFront (true); }
    void visibilityChanged() override // Windows resets the caption colour while first showing the window, so tint after
    {
        DocumentWindow::visibilityChanged();
        Timer::callAfterDelay (300, [w = SafePointer<Component> (this)] { if (w != nullptr) Theme::tintTitleBar (*w); });
    }
};

class TrayIcon : public SystemTrayIconComponent
{
public:
    TrayIcon (Engine& e, MainWindow& w) : engine (e), window (w)
    {
        Image img (Image::ARGB, 32, 32, true);
        Graphics g (img);
        g.setGradientFill (Theme::spectrum ({ 4, 0, 24, 1 })); // colour ring
        g.fillEllipse (3, 3, 26, 26);
        g.setColour (Colours::white);
        g.fillEllipse (7, 7, 18, 18);
        g.setColour (Theme::ink);
        g.fillRoundedRectangle (13, 9, 6, 11, 3); // mic capsule
        setIconImage (img, img);
        setIconTooltip ("Voice Rack");
    }

    void mouseDown (const MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu()) { window.showFront(); return; }
        Process::makeForegroundProcess();
        PopupMenu m;
        m.addItem (4, "Pause", true, engine.paused);
        m.addItem (1, "Bypass", true, engine.bypassAll);
        m.addItem (2, "Open");
        m.addSeparator();
        m.addItem (3, "Quit");
        m.showMenuAsync (PopupMenu::Options(), [this] (int r)
        {
            if (r == 1) engine.bypassAll = ! engine.bypassAll;
            if (r == 4) engine.paused = ! engine.paused;
            if (r == 2) window.showFront();
            if (r == 3) JUCEApplication::getInstance()->systemRequestedQuit();
        });
    }

private:
    Engine& engine;
    MainWindow& window;
};

//==============================================================================
// Control API for AI agents and scripts: GET http://127.0.0.1:47321/<endpoint>?args, JSON back.
// Listens on loopback only. Requires header "X-VoiceRack: 1" (a web page can't send it cross-origin) and a
// localhost Host header (blocks DNS rebinding), so browsing can't flip your mic chain.
class ControlServer : private Thread
{
public:
    static constexpr int port = 47321;
    std::function<var (const String&, const StringPairArray&)> handler;

    ControlServer() : Thread ("VoiceRack API") {}
    ~ControlServer() override { socket.close(); stopThread (2000); }

    bool start()
    {
        if (! socket.createListener (port, "127.0.0.1")) return false;
        startThread();
        return true;
    }

private:
    StreamingSocket socket;

    void run() override
    {
        while (! threadShouldExit())
            if (std::unique_ptr<StreamingSocket> client { socket.waitForNextConnection() })
                serve (*client);
    }

    void serve (StreamingSocket& c)
    {
        String req;
        char buf[4096];
        while (! req.contains ("\r\n\r\n") && req.length() < 16384 && c.waitUntilReady (true, 2000) == 1)
        {
            auto n = c.read (buf, (int) sizeof (buf), false);
            if (n <= 0) break;
            req += String::fromUTF8 (buf, n);
        }

        auto lines = StringArray::fromLines (req);
        auto target = lines[0].fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
        String host, token;
        for (auto& l : lines)
        {
            auto key = l.upToFirstOccurrenceOf (":", false, false).trim().toLowerCase();
            auto val = l.fromFirstOccurrenceOf (":", false, false).trim();
            if (key == "host") host = val;
            if (key == "x-voicerack") token = val;
        }

        int code = 200;
        var body;
        auto fail = [&] (int status, const String& msg)
        {
            code = status;
            auto* o = new DynamicObject();
            o->setProperty ("error", msg);
            body = var (o);
        };

        if (host != "127.0.0.1:" + String (port) && host != "localhost:" + String (port))
            fail (403, "bad Host header");
        else if (token != "1")
            fail (403, "missing header X-VoiceRack: 1");
        else
        {
            URL url ("http://localhost" + target);
            StringPairArray args;
            for (int i = 0; i < url.getParameterNames().size(); ++i)
                args.set (url.getParameterNames()[i], url.getParameterValues()[i]);

            // Run on the message thread: it owns the UI, and plugin editor windows must be created there.
            struct Job { var result; WaitableEvent done; };
            auto job = std::make_shared<Job>();
            MessageManager::callAsync ([job, h = handler, path = url.getSubPath().trimCharactersAtEnd ("/"), args]
            {
                job->result = h (path, args);
                job->done.signal();
            });
            while (! job->done.wait (100))
                if (threadShouldExit()) return;

            body = job->result;
            if (auto* o = body.getDynamicObject(); o != nullptr && o->hasProperty ("error"))
                code = 400;
        }

        auto json = JSON::toString (body, false).toStdString();
        auto head = "HTTP/1.1 " + String (code) + (code == 200 ? " OK" : " Error")
                  + "\r\nContent-Type: application/json\r\nContent-Length: " + String ((int) json.size())
                  + "\r\nConnection: close\r\n\r\n";
        c.write (head.toRawUTF8(), (int) head.getNumBytesAsUTF8());
        c.write (json.data(), (int) json.size());
    }
};

//==============================================================================
// --selftest: bypass chain, run 4 s, record Duet input peak, chain output peak and what arrives on CABLE Output.
struct PeakTap : AudioIODeviceCallback
{
    std::atomic<float> peak { 0 };
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numIn; ++c)
            if (in[c] != nullptr)
                peak = jmax (peak.load(), FloatVectorOperations::findMaximum (in[c], n),
                             -FloatVectorOperations::findMinimum (in[c], n));
        for (int c = 0; c < numOut; ++c)
            if (out[c] != nullptr) FloatVectorOperations::clear (out[c], n);
    }
    void audioDeviceAboutToStart (AudioIODevice*) override {}
    void audioDeviceStopped() override {}
};

class VoiceRackApp : public JUCEApplication
{
public:
    const String getApplicationName() override    { return "Voice Rack"; }
    const String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override    { return isRender(); } // offline renders run beside the live app
    static bool isRender() { return getCommandLineParameterArray().contains ("--render"); }
    void anotherInstanceStarted (const String&) override { if (window) window->showFront(); }

    void initialise (const String& cmd) override
    {
        PropertiesFile::Options o;
        o.applicationName = "VoiceRack";
        o.folderName = "VoiceRack";
        o.filenameSuffix = isRender() ? "render.settings" : "settings"; // renders never touch the live app's settings
        settings.setStorageParameters (o);
        auto& props = *settings.getUserSettings();

        LookAndFeel::setDefaultLookAndFeel (&look);
        engine = std::make_unique<Engine>();
        engine->loadPlugins();

        if (isRender())
        {
            window = std::make_unique<MainWindow> (*engine, props); // never shown; its API handler applies --api steps
            render (*dynamic_cast<MainComponent*> (window->getContentComponent()));
            quit();
            return;
        }

        auto pick = [&] (const String& key, bool input, StringArray matches)
        {
            auto names = engine->deviceNames (input);
            auto saved = props.getValue (key);
            if (names.contains (saved)) return saved;
            for (auto& m : matches) for (auto& n : names) if (n.contains (m)) return n;
            return String();
        };
        auto err = engine->openDevices (pick ("inputDevice", true, { "Apogee Duet" }),
                                   pick ("outputDevice", false, { "CABLE Input", "Speakers (VB-Audio Virtual Cable)" }));

        window = std::make_unique<MainWindow> (*engine, props);
        server.handler = [ui = Component::SafePointer<MainComponent> (dynamic_cast<MainComponent*> (window->getContentComponent()))]
                         (const String& path, const StringPairArray& args)
        {
            return ui != nullptr ? ui->handleApi (path, args) : var();
        };
        server.start();
        tray = std::make_unique<TrayIcon> (*engine, *window);
        if (! cmd.contains ("--minimized") && ! cmd.contains ("--selftest"))
            window->setVisible (true);

        if (cmd.contains ("--selftest"))
            runSelfTest (err);
    }

    void shutdown() override
    {
        tray = nullptr;
        window = nullptr;
        capture = nullptr;
        engine = nullptr;
        LookAndFeel::setDefaultLookAndFeel (nullptr);
        settings.closeFiles();
    }

    void systemRequestedQuit() override { quit(); }

private:
    ApplicationProperties settings;
    Theme::Look look; // declared before the windows so it outlives them
    std::unique_ptr<Engine> engine;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<TrayIcon> tray;
    ControlServer server; // handler holds a SafePointer, so late requests after shutdown get null
    std::unique_ptr<AudioDeviceManager> capture;
    PeakTap tap;

    // --render in.wav out.wav [--api "<endpoint>?<args>"]...
    // Runs a recording through the chain offline (no audio devices, no API server) after applying the --api steps
    // in order, e.g. --api "preset/load?name=Radio" --api "set?slot=compressor&param=Threshold&value=-34".
    // Writes out.wav plus out.txt: each step's result and the compressor GR on speech blocks.
    void render (MainComponent& ui)
    {
        auto args = getCommandLineParameterArray();
        auto i = args.indexOf ("--render");
        File inFile (args[i + 1]), outFile (args[i + 2]);
        String report;

        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (inFile));
        if (reader == nullptr)
        {
            outFile.withFileExtension ("txt").replaceWithText (report + "cannot read " + inFile.getFullPathName());
            return;
        }

        constexpr int block = 480;
        for (auto& s : engine->slots)
            if (s.plugin != nullptr) s.plugin->setNonRealtime (true);
        engine->prepare (reader->sampleRate, block); // before the --api steps: (re)activating a plugin drops queued parameter changes

        for (int k = 0; k + 1 < args.size(); ++k)
            if (args[k] == "--api")
            {
                URL url ("http://localhost/" + args[k + 1]);
                StringPairArray a;
                for (int j = 0; j < url.getParameterNames().size(); ++j)
                    a.set (url.getParameterNames()[j], url.getParameterValues()[j]);
                report << args[k + 1] << " -> " << JSON::toString (ui.handleApi (url.getSubPath(), a), true) << "\n";
            }

        engine->refreshCompGain();

        outFile.deleteFile();
        std::unique_ptr<OutputStream> stream = outFile.createOutputStream();
        WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, AudioFormatWriterOptions{}.withSampleRate (reader->sampleRate)
                                                                             .withNumChannels (2)
                                                                             .withBitsPerSample (24));
        AudioBuffer<float> in (1, block), out (2, block);
        std::vector<float> gr, raw;
        for (int64 pos = 0; pos < reader->lengthInSamples; pos += block)
        {
            const auto n = (int) jmin<int64> (block, reader->lengthInSamples - pos);
            reader->read (&in, 0, n, pos, true, false); // Duet input 1 = left
            if (pos < (int64) (tuneSeconds * reader->sampleRate)) raw.insert (raw.end(), in.getReadPointer (0), in.getReadPointer (0) + n);
            engine->grDb = 0;
            engine->audioDeviceIOCallbackWithContext (in.getArrayOfReadPointers(), 1, out.getArrayOfWritePointers(), 2, n, {});
            if (in.getMagnitude (0, 0, n) > Decibels::decibelsToGain (-45.0f)) // speech, not room noise
                gr.push_back (engine->grDb.load());
            writer->writeFromAudioSampleBuffer (out, 0, n);
        }
        writer.reset();

        std::sort (gr.begin(), gr.end()); // most reduction first
        auto pct = [&] (double q) { return gr.empty() ? 0.0f : gr[(size_t) ((double) (gr.size() - 1) * q)]; };
        report << "speech blocks: " << (int) gr.size() << "\n"
               << "compressor GR dB: median " << pct (0.5) << ", heaviest 10% " << pct (0.1) << ", max " << pct (0.0) << "\n";
        auto t = analyseTune (raw, reader->sampleRate);
        report << "tune (first " << tuneSeconds << " s): " << (t.ok ? "room peak " + String (t.roomPeak) + ", speech " + String (t.speech)
                   + " -> gate " + String (t.gate) + ", target " + String (t.target) + ", freeze " + String (t.freeze) : t.why) << "\n";
        outFile.withFileExtension ("txt").replaceWithText (report);
    }

    void runSelfTest (const String& openError)
    {
        engine->bypassAll = true; // flow test: gate would mute a quiet room
        auto openTap = [this] (std::unique_ptr<AudioDeviceManager>& m, PeakTap& t, const String& match)
        {
            for (auto& n : engine->deviceNames (true))
                if (n.contains (match))
                {
                    AudioDeviceManager::AudioDeviceSetup s;
                    s.inputDeviceName = n;
                    m = std::make_unique<AudioDeviceManager>();
                    m->addAudioCallback (&t);
                    return m->initialise (2, 0, nullptr, false, {}, &s);
                }
            return match + " not found";
        };
        auto capErr = openTap (capture, tap, "CABLE Output");
        Timer::callAfterDelay (500, [this] { engine->inPeak = engine->outPeak = 0; tap.peak = 0; });
        Timer::callAfterDelay (4500, [this, openError, capErr]
        {
            auto setup = engine->dm.getAudioDeviceSetup();
            auto* d = engine->dm.getCurrentAudioDevice();
            String r;
            r << "input device:  " << setup.inputDeviceName << "\n"
              << "output device: " << setup.outputDeviceName << "\n"
              << "open error:    " << (openError.isEmpty() ? "none" : openError) << "\n"
              << "sample rate:   " << (d ? d->getCurrentSampleRate() : 0.0) << "\n"
              << "input peak:    " << toDb (engine->inPeak) << " dBFS\n"
              << "output peak:   " << toDb (engine->outPeak) << " dBFS\n"
              << "CABLE Output:  " << (capErr.isEmpty() ? String (toDb (tap.peak)) + " dBFS" : "error: " + capErr) << "\n";
            for (auto& s : engine->slots)
                r << "plugin " << s.label.paddedRight (' ', 11) << (s.plugin ? s.plugin->getName() : String ("MISSING")) << "\n";
            appDir().createDirectory();
            appDir().getChildFile ("selftest.txt").replaceWithText (r);
            quit();
        });
    }
};

START_JUCE_APPLICATION (VoiceRackApp)
