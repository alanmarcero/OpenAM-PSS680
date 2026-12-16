#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>

namespace pss680ui {

// Unified 11 o'clock studio light vector (consistent across polystyrene, louvers, wheels, pads, and knobs).
inline constexpr float kLightX = -0.354f;
inline constexpr float kLightY = -0.612f;
inline constexpr float kLightZ =  0.707f;

// 1988 Yamaha PortaSound PSS-680 authentic material palette.
namespace pal {
    inline const juce::Colour kStudioBg      { 0xFF0E1014 };
    inline const juce::Colour kTopBarBg      { 0xFF14171D };
    inline const juce::Colour kTopBarBorder  { 0xFF282D37 };
    inline const juce::Colour kChassisDark   { 0xFF1A1C21 };
    inline const juce::Colour kChassisBase   { 0xFF21242A };
    inline const juce::Colour kChassisLit    { 0xFF2A2E36 };
    inline const juce::Colour kRecessDeep    { 0xFF0C0E12 };
    inline const juce::Colour kRecessWall    { 0xFF15181E };

    inline const juce::Colour kSilkWhite     { 0xFFE2E7EF };
    inline const juce::Colour kSilkMuted     { 0xFF9EA7B5 };
    inline const juce::Colour kSilkGold      { 0xFFDEA84B };
    inline const juce::Colour kSilkBlue      { 0xFF6A9CE0 };
    inline const juce::Colour kSilkRedBox    { 0xFFD94A3E };

    inline const juce::Colour kCapGrey       { 0xFF9AA1AC };
    inline const juce::Colour kCapGreyLit    { 0xFFB8BFC9 };
    inline const juce::Colour kCapDark       { 0xFF2F343D };
    inline const juce::Colour kCapDarkLit    { 0xFF3E4450 };
    inline const juce::Colour kCapBlue       { 0xFF709CD9 };
    inline const juce::Colour kCapBlueLit    { 0xFF8CB6EE };
    inline const juce::Colour kCapCoral      { 0xFFDC4138 };
    inline const juce::Colour kCapYellow     { 0xFFE3B330 };

    inline const juce::Colour kPadBlueBase   { 0xFF6D99D6 };
    inline const juce::Colour kPadBlueTop    { 0xFF82ACE6 };
    inline const juce::Colour kPadBlueDeep   { 0xFF4D77B2 };
    inline const juce::Colour kPadWell       { 0xFF101318 };

    inline const juce::Colour kLedRedCore    { 0xFFFFB2A8 };
    inline const juce::Colour kLedRedLit     { 0xFFFF261B };
    inline const juce::Colour kLedRedHalo    { 0xFFE81812 };
    inline const juce::Colour kLedRedOff     { 0xFF3A0C10 };
    inline const juce::Colour kDisplayGlass  { 0xFF150406 };
    inline const juce::Colour kDisplayGhost  { 0xFF270A0D };

    inline const juce::Colour kYamahaGold    { 0xFFE0AD48 };
    inline const juce::Colour kKeyWhiteTop   { 0xFFF3F4F6 };
    inline const juce::Colour kKeyWhiteBot   { 0xFFDCE0E6 };
    inline const juce::Colour kKeyBlackTop   { 0xFF262A30 };
    inline const juce::Colour kKeyBlackBot   { 0xFF101216 };
} // namespace pal

inline bool isMenuTrigger(const juce::MouseEvent& e) noexcept {
    return e.mods.isPopupMenu() || e.mods.isAltDown();
}

// Plain-pointer shared UI font/grain store freed cleanly when the last editor closes.
class UiResources {
public:
    UiResources();
    ~UiResources();

    UiResources(const UiResources&) = delete;
    UiResources& operator=(const UiResources&) = delete;

    juce::Font condensedBold(float height) const;
    juce::Font semiCondensedBold(float height) const;
    juce::Font boldItalic(float height) const;
    juce::Font mono(float height) const;
    juce::Font displayBrand(float height) const;

    // Fine-pebble matte-charcoal polystyrene micro-grain tile (fixed deterministic seed).
    const juce::Image& polystyreneGrainTile() const;
};

// Dedicated dark charcoal + amber-blue PopupMenu LookAndFeel explicitly attached to every PopupMenu.
class Pss680PopupLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    explicit Pss680PopupLookAndFeel(const UiResources& res);

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;
    void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                           bool isSeparator, bool isActive, bool isHighlighted,
                           bool isTicked, bool hasSubMenu,
                           const juce::String& text, const juce::String& shortcutKeyText,
                           const juce::Drawable* icon, const juce::Colour* textColour) override;

private:
    const UiResources& res_;
};

// Shared 1988 PSS-680 hardware rendering primitives with 11 o'clock shading and 3-tier red optical bloom.
void fillPolystyreneChassis(juce::Graphics& g, juce::Rectangle<float> r, const UiResources& res, float cornerR = 10.0f);
void drawSteppedSpeakerGrille(juce::Graphics& g, juce::Rectangle<float> r, int numSlats = 8);
void drawRedBloomLed(juce::Graphics& g, juce::Point<float> center, float radius, bool lit, float intensity = 1.0f);
void drawRedDecimalDot(juce::Graphics& g, juce::Point<float> center, float radius, bool lit);
void draw7SegDigitWithBloom(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool includeBloom = true);
void drawElastomerButton(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour baseCol,
                         bool pressed, bool hovered, float cornerR = 2.5f);
void drawPowderBluePad(juce::Graphics& g, juce::Rectangle<float> r, bool pressed, bool hovered,
                       float hitGlow, bool hasCenterDot, juce::Colour dotCol);
void drawVerticalSlider(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                        juce::Colour barCol, bool hovered);
void drawSerratedWheel(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                       bool bipolarCenter, juce::Colour barCol, bool hovered);
void drawRotaryKnob(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                    bool bipolar, juce::Colour accentCol, bool hovered, bool locked);
void drawSinTblGlyph(juce::Graphics& g, juce::Rectangle<float> r, int sinTbl, juce::Colour col);
void drawRedIndexBadge(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& txt, const UiResources& res);
void drawTopUtilityPill(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& txt,
                        bool active, bool hovered, juce::Colour accentCol, const UiResources& res);
void drawDrumPictogram(juce::Graphics& g, juce::Rectangle<float> r, int set0to3, int pad0to7, juce::Colour col);
void drawChevronIcon(juce::Graphics& g, juce::Point<float> center, float size, bool pointUp, juce::Colour col);
void drawUndoRedoIcon(juce::Graphics& g, juce::Rectangle<float> r, bool isRedo, juce::Colour col);

} // namespace pss680ui
