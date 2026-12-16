#include "ui/Pss680Look.h"
#include "Pss680FontData.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace pss680ui {

namespace {

struct SharedStore {
    juce::Typeface::Ptr condensedBold;
    juce::Typeface::Ptr semiCondensedBold;
    juce::Typeface::Ptr boldItalic;
    juce::Typeface::Ptr mono;
    juce::Typeface::Ptr displayBrand;
    juce::Image grainTile;
};

std::mutex gStoreMutex;
SharedStore* gStore = nullptr;
int gStoreRefs = 0;

juce::Image buildDeterministicPolystyreneGrain() {
    constexpr int kTile = 128;
    juce::Image img(juce::Image::ARGB, kTile, kTile, true);
    juce::Image::BitmapData bd(img, juce::Image::BitmapData::writeOnly);

    // Deterministic Xorshift32 for fine-pebble molded polystyrene micro-grain.
    uint32_t seed = 0x50535336u;
    auto nextRand = [&seed]() -> uint32_t {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };

    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            const uint32_t v = nextRand() & 0xFFu;
            const bool brightSpeck = (v > 142u);
            const bool darkPore = (v < 98u);
            uint8_t alpha = 0;
            uint8_t lum = 128;
            if (brightSpeck) {
                lum = 235;
                alpha = uint8_t(5 + ((v - 142u) >> 4));
            }
            if (darkPore) {
                lum = 8;
                alpha = uint8_t(7 + ((98u - v) >> 3));
            }
            bd.setPixelColour(x, y, juce::Colour::fromRGBA(lum, lum, uint8_t(std::min<int>(255, int(lum) + 6)), alpha));
        }
    }
    return img;
}

SharedStore* acquireStore() {
    std::lock_guard<std::mutex> lock(gStoreMutex);
    if (gStore == nullptr) {
        gStore = new SharedStore();
        gStore->condensedBold = juce::Typeface::createSystemTypefaceFor(
            Pss680FontData::ArchivoCondensedBold_ttf, Pss680FontData::ArchivoCondensedBold_ttfSize);
        gStore->semiCondensedBold = juce::Typeface::createSystemTypefaceFor(
            Pss680FontData::ArchivoSemiCondensedBold_ttf, Pss680FontData::ArchivoSemiCondensedBold_ttfSize);
        gStore->boldItalic = juce::Typeface::createSystemTypefaceFor(
            Pss680FontData::ArchivoBoldItalic_ttf, Pss680FontData::ArchivoBoldItalic_ttfSize);
        gStore->mono = juce::Typeface::createSystemTypefaceFor(
            Pss680FontData::JetBrainsMonoMedium_ttf, Pss680FontData::JetBrainsMonoMedium_ttfSize);
        gStore->displayBrand = juce::Typeface::createSystemTypefaceFor(
            Pss680FontData::MichromaRegular_ttf, Pss680FontData::MichromaRegular_ttfSize);
        gStore->grainTile = buildDeterministicPolystyreneGrain();
    }
    ++gStoreRefs;
    return gStore;
}

void releaseStore() {
    std::lock_guard<std::mutex> lock(gStoreMutex);
    --gStoreRefs;
    if (gStoreRefs <= 0) {
        delete gStore;
        gStore = nullptr;
        gStoreRefs = 0;
    }
}

juce::Font makeFont(const juce::Typeface::Ptr& tf, float h) {
    if (tf != nullptr)
        return juce::Font(juce::FontOptions(tf).withHeight(h));
    return juce::Font(juce::FontOptions(h));
}

juce::Path makeSlantedSegH(float x, float y, float w, float t, float shear, float refY) {
    const float half = t * 0.5f;
    const float sx = shear * (y - refY);
    juce::Path p;
    p.startNewSubPath(x + sx, y);
    p.lineTo(x + half + sx - shear * half, y - half);
    p.lineTo(x + w - half + sx - shear * half, y - half);
    p.lineTo(x + w + sx, y);
    p.lineTo(x + w - half + sx + shear * half, y + half);
    p.lineTo(x + half + sx + shear * half, y + half);
    p.closeSubPath();
    return p;
}

juce::Path makeSlantedSegV(float x, float y, float h, float t, float shear, float refY) {
    const float half = t * 0.5f;
    const float sxTop = shear * (y - refY);
    const float sxBot = shear * (y + h - refY);
    juce::Path p;
    p.startNewSubPath(x + sxTop, y);
    p.lineTo(x + half + sxTop + shear * half, y + half);
    p.lineTo(x + half + sxBot - shear * half, y + h - half);
    p.lineTo(x + sxBot, y + h);
    p.lineTo(x - half + sxBot - shear * half, y + h - half);
    p.lineTo(x - half + sxTop + shear * half, y + half);
    p.closeSubPath();
    return p;
}

} // namespace

UiResources::UiResources() { (void)acquireStore(); }
UiResources::~UiResources() { releaseStore(); }

juce::Font UiResources::condensedBold(float height) const {
    return makeFont(gStore ? gStore->condensedBold : nullptr, height);
}

juce::Font UiResources::semiCondensedBold(float height) const {
    return makeFont(gStore ? gStore->semiCondensedBold : nullptr, height);
}

juce::Font UiResources::boldItalic(float height) const {
    return makeFont(gStore ? gStore->boldItalic : nullptr, height);
}

juce::Font UiResources::mono(float height) const {
    return makeFont(gStore ? gStore->mono : nullptr, height);
}

juce::Font UiResources::displayBrand(float height) const {
    return makeFont(gStore ? gStore->displayBrand : nullptr, height);
}

const juce::Image& UiResources::polystyreneGrainTile() const {
    static const juce::Image empty;
    return gStore ? gStore->grainTile : empty;
}

Pss680PopupLookAndFeel::Pss680PopupLookAndFeel(const UiResources& res) : res_(res) {
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xFF191C22));
    setColour(juce::PopupMenu::textColourId, pal::kSilkWhite);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xFF335688));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
}

juce::Font Pss680PopupLookAndFeel::getPopupMenuFont() {
    return res_.semiCondensedBold(13.0f);
}

void Pss680PopupLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    const auto r = juce::Rectangle<float>(0.0f, 0.0f, float(width), float(height));
    g.setColour(juce::Colour(0xFF181B21));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0xFF3B4352));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);
}

void Pss680PopupLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                               bool isSeparator, bool isActive, bool isHighlighted,
                                               bool isTicked, bool hasSubMenu,
                                               const juce::String& text, const juce::String& shortcutKeyText,
                                               const juce::Drawable* icon, const juce::Colour* textColour) {
    (void)icon;
    if (isSeparator) {
        g.setColour(juce::Colour(0xFF2D333E));
        g.fillRect(area.reduced(8, 0).withHeight(1).withY(area.getCentreY()));
        return;
    }

    auto r = area.reduced(3, 1);
    if (isHighlighted && isActive) {
        g.setColour(juce::Colour(0xFF345A8E));
        g.fillRoundedRectangle(r.toFloat(), 3.0f);
    }

    const juce::Colour fg = textColour ? *textColour
                          : !isActive  ? pal::kSilkMuted.withAlpha(0.45f)
                          : isHighlighted ? juce::Colours::white : pal::kSilkWhite;

    auto content = r.reduced(8, 0);
    auto tickBox = content.removeFromLeft(16);
    if (isTicked) {
        g.setColour(pal::kSilkGold);
        const float cx = float(tickBox.getCentreX());
        const float cy = float(tickBox.getCentreY());
        juce::Path ck;
        ck.startNewSubPath(cx - 4.0f, cy);
        ck.lineTo(cx - 1.0f, cy + 3.5f);
        ck.lineTo(cx + 5.0f, cy - 3.5f);
        g.strokePath(ck, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (hasSubMenu) {
        auto arrow = content.removeFromRight(12);
        g.setColour(fg.withAlpha(0.8f));
        juce::Path tri;
        const float ax = float(arrow.getCentreX());
        const float ay = float(arrow.getCentreY());
        tri.addTriangle(ax - 2.5f, ay - 3.5f, ax - 2.5f, ay + 3.5f, ax + 3.0f, ay);
        g.fillPath(tri);
    }

    g.setColour(fg);
    g.setFont(res_.semiCondensedBold(13.0f));
    g.drawText(text, content, juce::Justification::centredLeft, true);
    if (shortcutKeyText.isNotEmpty()) {
        g.setColour(pal::kSilkMuted);
        g.drawText(shortcutKeyText, content, juce::Justification::centredRight, false);
    }
}

void fillPolystyreneChassis(juce::Graphics& g, juce::Rectangle<float> r, const UiResources& res, float cornerR) {
    // Grounded outer shadow under chassis
    g.setColour(juce::Colour(0x88000000));
    g.fillRoundedRectangle(r.translated(2.5f, 3.5f), cornerR + 1.0f);

    // Unified top-left 11 o'clock directional falloff across dark matte-charcoal molded polystyrene
    juce::ColourGradient grad(
        pal::kChassisLit, r.getX() + r.getWidth() * 0.14f, r.getY(),
        pal::kChassisDark, r.getRight() - r.getWidth() * 0.10f, r.getBottom(), false);
    grad.addColour(0.45, pal::kChassisBase);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(r, cornerR);

    // Fine-pebble polystyrene micro-grain tiled strictly inside rounded body
    const auto& tile = res.polystyreneGrainTile();
    if (tile.isValid()) {
        juce::Graphics::ScopedSaveState ss(g);
        juce::Path clip;
        clip.addRoundedRectangle(r, cornerR);
        g.reduceClipRegion(clip);
        g.setTiledImageFill(tile, int(r.getX()), int(r.getY()), 1.0f);
        g.fillRect(r);
    }

    // Crisp molded top-left highlight bevel and bottom-right dark rim
    g.setColour(juce::Colour(0x36FFFFFF));
    g.drawRoundedRectangle(r.reduced(0.6f), cornerR, 1.0f);
    g.setColour(juce::Colour(0x90000000));
    g.drawRoundedRectangle(r.reduced(1.5f), cornerR - 0.5f, 1.0f);
}

void drawSteppedSpeakerGrille(juce::Graphics& g, juce::Rectangle<float> r, int numSlats) {
    // Deep recessed acoustic speaker cavity behind the 8 broad flat-topped horizontal louvers.
    g.setColour(juce::Colour(0xFF0A0B0E));
    g.fillRoundedRectangle(r, 4.0f);

    // Subtle matte acoustic backing weave inside cavity
    g.setColour(juce::Colour(0x16FFFFFF));
    for (float y = r.getY() + 3.0f; y < r.getBottom() - 2.0f; y += 3.0f)
        g.fillRect(r.getX() + 3.0f, y, r.getWidth() - 6.0f, 1.0f);

    const float pitch = r.getHeight() / float(std::max(1, numSlats));
    const float slatH = pitch * 0.68f;
    const float slotGap = pitch - slatH;

    for (int i = 0; i < numSlats; ++i) {
        const float sy = r.getY() + float(i) * pitch + slotGap * 0.45f;
        const juce::Rectangle<float> slat(r.getX() + 2.0f, sy, r.getWidth() - 4.0f, slatH);

        // Deep vent cast shadow under each broad louver
        g.setColour(juce::Colour(0xCC030406));
        g.fillRect(slat.getX(), slat.getBottom(), slat.getWidth(), std::max(2.0f, slotGap * 0.55f));

        // Broad flat-topped matte-charcoal stepped slat shaded from top-left 11 o'clock
        juce::ColourGradient sg(
            juce::Colour(0xFF2D3139), slat.getX(), slat.getY(),
            juce::Colour(0xFF1A1D23), slat.getX(), slat.getBottom(), false);
        sg.addColour(0.22, juce::Colour(0xFF242830));
        sg.addColour(0.84, juce::Colour(0xFF1E2128));
        g.setGradientFill(sg);
        g.fillRoundedRectangle(slat, 1.8f);

        // Specular catchlight on upper front bevel edge of slat
        g.setColour(juce::Colour(0x28FFFFFF));
        g.fillRect(slat.getX() + 1.5f, slat.getY() + 0.5f, slat.getWidth() - 3.0f, 1.2f);

        // Lower chamfer edge shadow
        g.setColour(juce::Colour(0x66000000));
        g.fillRect(slat.getX() + 1.0f, slat.getBottom() - 1.5f, slat.getWidth() - 2.0f, 1.5f);
    }

    // Recessed molded frame lip around the speaker bay
    g.setColour(juce::Colour(0xAA000000));
    g.drawRoundedRectangle(r, 4.0f, 1.4f);
    g.setColour(juce::Colour(0x1EFFFFFF));
    g.drawRoundedRectangle(r.expanded(0.8f), 4.5f, 0.8f);
}

void drawRedBloomLed(juce::Graphics& g, juce::Point<float> c, float radius, bool lit, float intensity) {
    // Recessed dark collar around circular panel LED
    g.setColour(juce::Colour(0xFF0A0B0E));
    g.fillEllipse(c.x - radius - 1.1f, c.y - radius - 1.1f, (radius + 1.1f) * 2.0f, (radius + 1.1f) * 2.0f);

    if (!lit || intensity <= 0.01f) {
        // Dark ruby unlit GaAsP dome with crisp 11 o'clock specular pinpoint
        juce::ColourGradient offG(
            juce::Colour(0xFF5A161B), c.x - radius * 0.35f, c.y - radius * 0.35f,
            pal::kLedRedOff, c.x + radius * 0.6f, c.y + radius * 0.6f, true);
        g.setGradientFill(offG);
        g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        g.setColour(juce::Colour(0x55FFFFFF));
        g.fillEllipse(c.x - radius * 0.48f, c.y - radius * 0.52f, radius * 0.46f, radius * 0.38f);
        return;
    }

    const float k = std::clamp(intensity, 0.2f, 1.0f);

    // Tier 3: Atmospheric ruby surface spill (14-18 px soft feathered glow on matte charcoal)
    const float spillR = radius * 4.8f;
    juce::ColourGradient spill(
        pal::kLedRedHalo.withAlpha(0.18f * k), c.x, c.y,
        pal::kLedRedHalo.withAlpha(0.0f), c.x + spillR, c.y, true);
    g.setGradientFill(spill);
    g.fillEllipse(c.x - spillR, c.y - spillR, spillR * 2.0f, spillR * 2.0f);

    // Tier 2: Tight vivid crimson optical halo (4-6 px)
    const float haloR = radius * 2.35f;
    juce::ColourGradient halo(
        pal::kLedRedLit.withAlpha(0.56f * k), c.x, c.y,
        pal::kLedRedLit.withAlpha(0.0f), c.x + haloR, c.y, true);
    g.setGradientFill(halo);
    g.fillEllipse(c.x - haloR, c.y - haloR, haloR * 2.0f, haloR * 2.0f);

    // Tier 1: Saturated GaAsP dome + hot coral-white incandescent core
    juce::ColourGradient dome(
        pal::kLedRedCore.withAlpha(0.95f), c.x - radius * 0.2f, c.y - radius * 0.25f,
        pal::kLedRedLit, c.x + radius * 0.8f, c.y + radius * 0.8f, true);
    g.setGradientFill(dome);
    g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);

    g.setColour(juce::Colour(0xFFD8D0).withAlpha(0.75f * k));
    g.fillEllipse(c.x - radius * 0.42f, c.y - radius * 0.44f, radius * 0.72f, radius * 0.56f);
}

void drawRedDecimalDot(juce::Graphics& g, juce::Point<float> c, float radius, bool lit) {
    if (!lit) {
        g.setColour(pal::kDisplayGhost);
        g.fillEllipse(c.x - radius, c.y - radius, radius * 2.0f, radius * 2.0f);
        return;
    }
    drawRedBloomLed(g, c, radius, true, 0.95f);
}

void draw7SegDigitWithBloom(juce::Graphics& g, juce::Rectangle<float> r, uint8_t segMask, bool includeBloom) {
    // Classic slanted 7-segment display geometry (bits 0..6 = a,b,c,d,e,f,g), sheared around local vertical center.
    const float padX = r.getWidth() * 0.16f;
    const float padY = r.getHeight() * 0.09f;
    const float w = r.getWidth() - padX * 2.0f;
    const float h = r.getHeight() - padY * 2.0f;
    const float halfH = h * 0.5f;
    const float t = std::max(2.6f, std::min(w, h) * 0.17f);
    const float gap = t * 0.24f;
    const float shear = -0.105f;
    const float baseX = r.getX() + padX;
    const float baseY = r.getY() + padY;
    const float refY = baseY + halfH;

    const juce::Path segs[7] = {
        makeSlantedSegH(baseX + gap, baseY, w - gap * 2.0f, t, shear, refY),
        makeSlantedSegV(baseX + w, baseY + gap, halfH - gap * 1.5f, t, shear, refY),
        makeSlantedSegV(baseX + w, baseY + halfH + gap * 0.5f, halfH - gap * 1.5f, t, shear, refY),
        makeSlantedSegH(baseX + gap, baseY + h, w - gap * 2.0f, t, shear, refY),
        makeSlantedSegV(baseX, baseY + halfH + gap * 0.5f, halfH - gap * 1.5f, t, shear, refY),
        makeSlantedSegV(baseX, baseY + gap, halfH - gap * 1.5f, t, shear, refY),
        makeSlantedSegH(baseX + gap, baseY + halfH, w - gap * 2.0f, t, shear, refY),
    };

    const float coreT = std::max(1.2f, t * 0.42f);
    const juce::Path cores[7] = {
        makeSlantedSegH(baseX + gap + 0.6f, baseY, w - gap * 2.0f - 1.2f, coreT, shear, refY),
        makeSlantedSegV(baseX + w, baseY + gap + 0.6f, halfH - gap * 1.5f - 1.2f, coreT, shear, refY),
        makeSlantedSegV(baseX + w, baseY + halfH + gap * 0.5f + 0.6f, halfH - gap * 1.5f - 1.2f, coreT, shear, refY),
        makeSlantedSegH(baseX + gap + 0.6f, baseY + h, w - gap * 2.0f - 1.2f, coreT, shear, refY),
        makeSlantedSegV(baseX, baseY + halfH + gap * 0.5f + 0.6f, halfH - gap * 1.5f - 1.2f, coreT, shear, refY),
        makeSlantedSegV(baseX, baseY + gap + 0.6f, halfH - gap * 1.5f - 1.2f, coreT, shear, refY),
        makeSlantedSegH(baseX + gap + 0.6f, baseY + halfH, w - gap * 2.0f - 1.2f, coreT, shear, refY),
    };

    // Unlit ghost segments always faintly visible behind smoked red acrylic
    g.setColour(pal::kDisplayGhost);
    for (int i = 0; i < 7; ++i) {
        if ((segMask & (1u << i)) == 0)
            g.fillPath(segs[i]);
    }

    if ((segMask & 0x7Fu) == 0)
        return;

    // Tier 3: Atmospheric ruby cavity spill centered on active digit
    if (includeBloom) {
        const auto c = r.getCentre();
        const float spillR = std::max(r.getWidth(), r.getHeight()) * 0.95f;
        juce::ColourGradient spill(
            pal::kLedRedHalo.withAlpha(0.20f), c.x, c.y,
            pal::kLedRedHalo.withAlpha(0.0f), c.x + spillR, c.y, true);
        g.setGradientFill(spill);
        g.fillEllipse(c.x - spillR, c.y - spillR, spillR * 2.0f, spillR * 2.0f);
    }

    // Tier 2: Tight vivid crimson optical halo wrapping each lit segment
    if (includeBloom) {
        g.setColour(pal::kLedRedLit.withAlpha(0.36f));
        for (int i = 0; i < 7; ++i) {
            if ((segMask & (1u << i)) != 0)
                g.strokePath(segs[i], juce::PathStrokeType(t * 1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // Tier 1: Saturated GaAsP red segment body + inner incandescent coral-white filament
    for (int i = 0; i < 7; ++i) {
        if ((segMask & (1u << i)) == 0)
            continue;
        g.setColour(pal::kLedRedLit);
        g.fillPath(segs[i]);
        g.setColour(pal::kLedRedCore.withAlpha(0.84f));
        g.fillPath(cores[i]);
    }
}

void drawElastomerButton(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour baseCol,
                         bool pressed, bool hovered, float cornerR) {
    // Recessed cutout well
    g.setColour(juce::Colour(0xFF0A0C10));
    g.fillRoundedRectangle(r.expanded(1.0f), cornerR + 0.8f);

    // Grounded cast shadow (reduces when depressed)
    const float travel = pressed ? 1.2f : 0.0f;
    if (!pressed) {
        g.setColour(juce::Colour(0xAA000000));
        g.fillRoundedRectangle(r.translated(1.0f, 1.8f), cornerR);
    }

    const auto cap = r.translated(travel * 0.35f, travel);
    const juce::Colour topCol = hovered ? baseCol.brighter(0.24f) : baseCol.brighter(0.14f);
    const juce::Colour botCol = pressed ? baseCol.darker(0.22f) : baseCol.darker(0.16f);

    juce::ColourGradient bg(topCol, cap.getX(), cap.getY(), botCol, cap.getRight(), cap.getBottom(), false);
    g.setGradientFill(bg);
    g.fillRoundedRectangle(cap, cornerR);

    // Subtle 11 o'clock top highlight lip and lower shadow lip
    g.setColour(juce::Colour(pressed ? 0x22FFFFFF : 0x52FFFFFF));
    g.drawHorizontalLine(int(cap.getY() + 0.5f), cap.getX() + cornerR * 0.6f, cap.getRight() - cornerR * 0.6f);
    g.setColour(juce::Colour(0x55000000));
    g.drawRoundedRectangle(cap, cornerR, 0.8f);
}

void drawPowderBluePad(juce::Graphics& g, juce::Rectangle<float> r, bool pressed, bool hovered,
                       float hitGlow, bool hasCenterDot, juce::Colour dotCol) {
    // Deep recessed charcoal pad bezel
    g.setColour(pal::kPadWell);
    g.fillRoundedRectangle(r.expanded(2.0f), 6.0f);

    const float travel = pressed ? 1.8f : 0.0f;
    if (!pressed) {
        g.setColour(juce::Colour(0xCC04060A));
        g.fillRoundedRectangle(r.translated(1.5f, 2.8f), 5.0f);
    }

    const auto pad = r.translated(travel * 0.35f, travel);
    const float glow = std::clamp(hitGlow, 0.0f, 1.0f);

    // Outer beveled silicone rubber skirt
    juce::ColourGradient skirt(
        pal::kPadBlueTop.interpolatedWith(juce::Colours::white, glow * 0.22f + (hovered ? 0.08f : 0.0f)),
        pad.getX(), pad.getY(),
        pal::kPadBlueDeep,
        pad.getRight(), pad.getBottom(), false);
    g.setGradientFill(skirt);
    g.fillRoundedRectangle(pad, 4.8f);

    // Softly dished cushion top surface (signature tactile rubber pad geometry)
    const auto cushion = pad.reduced(3.5f);
    juce::ColourGradient dish(
        pal::kPadBlueBase.darker(0.10f).interpolatedWith(juce::Colours::white, glow * 0.28f),
        cushion.getX(), cushion.getY(),
        pal::kPadBlueTop.interpolatedWith(juce::Colours::white, glow * 0.24f + (hovered ? 0.07f : 0.0f)),
        cushion.getRight(), cushion.getBottom(), false);
    g.setGradientFill(dish);
    g.fillRoundedRectangle(cushion, 3.2f);

    // Subtle matte silicone rubber micro-stipple inside cushion top
    g.setColour(juce::Colour(0x10FFFFFF));
    for (float sy = cushion.getY() + 4.0f; sy < cushion.getBottom() - 3.0f; sy += 4.5f) {
        const float offset = (int(sy) & 1) ? 2.0f : 0.0f;
        for (float sx = cushion.getX() + 4.0f + offset; sx < cushion.getRight() - 3.0f; sx += 5.5f)
            g.fillRect(sx, sy, 1.0f, 1.0f);
    }

    // Crisp 11 o'clock top-left edge catchlight on silicone lip
    g.setColour(juce::Colour(pressed ? 0x26FFFFFF : 0x62FFFFFF));
    g.drawRoundedRectangle(pad.reduced(0.6f), 4.5f, 1.0f);
    g.setColour(juce::Colour(0x4E000000));
    g.drawRoundedRectangle(cushion, 3.2f, 0.85f);

    if (glow > 0.05f) {
        g.setColour(juce::Colour(0xFFD6EAFF).withAlpha(0.32f * glow));
        g.fillRoundedRectangle(cushion, 3.2f);
    }

    if (hasCenterDot) {
        const float dr = std::max(3.4f, std::min(pad.getWidth(), pad.getHeight()) * 0.090f);
        const auto c = pad.getCentre().translated(0.0f, -2.5f);
        g.setColour(juce::Colour(0x40102038));
        g.drawEllipse(c.x - dr - 2.0f, c.y - dr - 2.0f, (dr + 2.0f) * 2.0f, (dr + 2.0f) * 2.0f, 1.0f);
        g.setColour(juce::Colour(0x55000000));
        g.fillEllipse(c.x - dr + 0.6f, c.y - dr + 0.8f, dr * 2.0f, dr * 2.0f);
        g.setColour(dotCol);
        g.fillEllipse(c.x - dr, c.y - dr, dr * 2.0f, dr * 2.0f);
        g.setColour(juce::Colour(0x70FFFFFF));
        g.fillEllipse(c.x - dr * 0.45f, c.y - dr * 0.50f, dr * 0.55f, dr * 0.40f);
    }
}

void drawVerticalSlider(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                        juce::Colour barCol, bool hovered) {
    const float v = std::clamp(norm01, 0.0f, 1.0f);
    // Recessed vertical trough
    const float slotW = 7.0f;
    const juce::Rectangle<float> slot(r.getCentreX() - slotW * 0.5f, r.getY() + 4.0f, slotW, r.getHeight() - 8.0f);
    g.setColour(juce::Colour(0xFF07080B));
    g.fillRoundedRectangle(slot, 2.0f);
    g.setColour(juce::Colour(0x28FFFFFF));
    g.drawRoundedRectangle(slot.expanded(0.6f), 2.4f, 0.7f);

    // Ribbed dark charcoal slider cap
    const float capH = 18.0f;
    const float capW = std::min(r.getWidth() - 2.0f, 20.0f);
    const float travelY = slot.getHeight() - capH;
    const float capY = slot.getBottom() - capH - v * travelY;
    const juce::Rectangle<float> cap(r.getCentreX() - capW * 0.5f, capY, capW, capH);

    // Cast shadow into trough
    g.setColour(juce::Colour(0xBB000000));
    g.fillRoundedRectangle(cap.translated(1.5f, 2.8f), 2.2f);

    juce::ColourGradient cg(
        hovered ? juce::Colour(0xFF474D59) : juce::Colour(0xFF3A3F4A), cap.getX(), cap.getY(),
        juce::Colour(0xFF1D2026), cap.getX(), cap.getBottom(), false);
    g.setGradientFill(cg);
    g.fillRoundedRectangle(cap, 2.2f);

    // Fine grip ridges above and below center indicator bar
    g.setColour(juce::Colour(0x44000000));
    g.fillRect(cap.getX() + 2.0f, cap.getY() + 3.5f, cap.getWidth() - 4.0f, 1.2f);
    g.fillRect(cap.getX() + 2.0f, cap.getBottom() - 4.7f, cap.getWidth() - 4.0f, 1.2f);

    // Crisp horizontal indicator bar
    g.setColour(barCol);
    g.fillRect(cap.getX() + 1.5f, cap.getCentreY() - 1.3f, cap.getWidth() - 3.0f, 2.6f);
    g.setColour(juce::Colour(0x36FFFFFF));
    g.drawRoundedRectangle(cap, 2.2f, 0.8f);
}

void drawSerratedWheel(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                       bool bipolarCenter, juce::Colour barCol, bool hovered) {
    const float v = std::clamp(norm01, 0.0f, 1.0f);

    // Deep recessed cheek slot
    g.setColour(juce::Colour(0xFF07080B));
    g.fillRoundedRectangle(r, 4.5f);
    g.setColour(juce::Colour(0x28FFFFFF));
    g.drawRoundedRectangle(r.expanded(0.8f), 5.0f, 0.9f);

    const auto wheel = r.reduced(3.5f, 4.5f);
    {
        juce::Graphics::ScopedSaveState ss(g);
        juce::Path clip;
        clip.addRoundedRectangle(wheel, 3.0f);
        g.reduceClipRegion(clip);

        // Cylindrical curvature shading along Y-axis under 11 o'clock studio light
        juce::ColourGradient cyl(
            juce::Colour(0xFF111317), wheel.getX(), wheel.getY(),
            juce::Colour(0xFF0D0F13), wheel.getX(), wheel.getBottom(), false);
        cyl.addColour(0.28, hovered ? juce::Colour(0xFF424854) : juce::Colour(0xFF353A44));
        cyl.addColour(0.45, hovered ? juce::Colour(0xFF353B45) : juce::Colour(0xFF2B2F38));
        cyl.addColour(0.75, juce::Colour(0xFF1A1D23));
        g.setGradientFill(cyl);
        g.fillRect(wheel);

        // Subtle cylindrical left-to-right specular roll-off
        juce::ColourGradient side(
            juce::Colour(0x22FFFFFF), wheel.getX(), wheel.getY(),
            juce::Colour(0x44000000), wheel.getRight(), wheel.getY(), false);
        g.setGradientFill(side);
        g.fillRect(wheel);

        // Cosine-foreshortened finely serrated ribs rotating with wheel angle (-42 deg..+42 deg)
        const float angleOffset = (0.5f - v) * 1.15f;
        const float cy = wheel.getCentreY();
        const float halfH = wheel.getHeight() * 0.5f;
        constexpr int kRibs = 17;
        for (int i = -kRibs; i <= kRibs; ++i) {
            const float a = float(i) * 0.145f + angleOffset;
            if (std::abs(a) > 1.48f)
                continue;
            const float y = cy + std::sin(a) * halfH * 1.02f;
            const float foreshorten = std::cos(a);
            if (foreshorten <= 0.08f)
                continue;
            const float alpha = std::clamp(foreshorten * 0.65f, 0.08f, 0.65f);
            g.setColour(juce::Colour(0xFF07080B).withAlpha(alpha));
            g.fillRect(wheel.getX() + 1.0f, y, wheel.getWidth() - 2.0f, 1.3f);
            g.setColour(juce::Colour(0xFFFFFFFF).withAlpha(alpha * 0.16f));
            g.fillRect(wheel.getX() + 1.0f, y - 1.0f, wheel.getWidth() - 2.0f, 0.9f);
        }

        // Shallow center finger notch + crisp contrasting horizontal indicator bar
        const float barAngle = bipolarCenter ? ((0.5f - v) * 0.92f) : ((0.5f - v) * 1.02f);
        const float barY = cy + std::sin(barAngle) * halfH * 0.84f;
        const float notchH = 9.5f * std::max(0.45f, std::cos(barAngle));
        g.setColour(juce::Colour(0xAA050609));
        g.fillRect(wheel.getX() + 1.5f, barY - notchH * 0.5f, wheel.getWidth() - 3.0f, notchH);
        g.setColour(juce::Colour(0x28FFFFFF));
        g.fillRect(wheel.getX() + 1.5f, barY + notchH * 0.5f, wheel.getWidth() - 3.0f, 1.0f);
        g.setColour(barCol);
        g.fillRoundedRectangle(wheel.getX() + 2.5f, barY - 1.8f, wheel.getWidth() - 5.0f, 3.6f, 1.0f);
        g.setColour(juce::Colour(0x55FFFFFF));
        g.fillRect(wheel.getX() + 3.5f, barY - 1.4f, wheel.getWidth() - 7.0f, 1.0f);

        // Deep concave slot occlusion at top and bottom of rotating cylinder
        juce::ColourGradient topOcc(
            juce::Colour(0xDD040507), wheel.getX(), wheel.getY(),
            juce::Colour(0x00040507), wheel.getX(), wheel.getY() + wheel.getHeight() * 0.20f, false);
        g.setGradientFill(topOcc);
        g.fillRect(wheel.withHeight(wheel.getHeight() * 0.22f));
        juce::ColourGradient botOcc(
            juce::Colour(0x00040507), wheel.getX(), wheel.getBottom() - wheel.getHeight() * 0.20f,
            juce::Colour(0xDD040507), wheel.getX(), wheel.getBottom(), false);
        g.setGradientFill(botOcc);
        g.fillRect(wheel.withTrimmedTop(wheel.getHeight() * 0.78f));
    }

    g.setColour(juce::Colour(0xCC000000));
    g.drawRoundedRectangle(wheel, 3.0f, 1.1f);
}

void drawRotaryKnob(juce::Graphics& g, juce::Rectangle<float> r, float norm01,
                    bool bipolar, juce::Colour accentCol, bool hovered, bool locked) {
    (void)locked; // Strict policy: zero padlock icons or lock badges on knobs!
    const float v = std::clamp(norm01, 0.0f, 1.0f);
    const float size = std::min(r.getWidth(), r.getHeight());
    const float rad = size * 0.42f;
    const auto c = r.getCentre();

    constexpr float kStartAng = -2.3561945f; // -135 deg
    constexpr float kEndAng   =  2.3561945f; // +135 deg
    const float valAng = kStartAng + v * (kEndAng - kStartAng);

    // Radial dial scale tick dots around knob perimeter
    const float tickR = rad + 6.5f;
    for (int i = 0; i <= 10; ++i) {
        const float a = kStartAng + (float(i) / 10.0f) * (kEndAng - kStartAng);
        const float tx = c.x + std::sin(a) * tickR;
        const float ty = c.y - std::cos(a) * tickR;
        const bool major = (i == 0 || i == 5 || i == 10);
        g.setColour(major ? pal::kSilkMuted.withAlpha(0.75f) : pal::kSilkMuted.withAlpha(0.35f));
        const float tr = major ? 1.15f : 0.75f;
        g.fillEllipse(tx - tr, ty - tr, tr * 2.0f, tr * 2.0f);
    }

    // Outer recessed track arc
    const float arcR = rad + 3.4f;
    juce::Path bgArc;
    bgArc.addCentredArc(c.x, c.y, arcR, arcR, 0.0f, kStartAng, kEndAng, true);
    g.setColour(juce::Colour(0xFF101318));
    g.strokePath(bgArc, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Active value arc (from center if bipolar, else from start)
    const float fromAng = bipolar ? 0.0f : kStartAng;
    juce::Path valArc;
    valArc.addCentredArc(c.x, c.y, arcR, arcR, 0.0f, std::min(fromAng, valAng), std::max(fromAng, valAng), true);
    g.setColour(accentCol);
    g.strokePath(valArc, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Grounded 11 o'clock cast shadow
    g.setColour(juce::Colour(0xAA000000));
    g.fillEllipse(c.x - rad + 1.8f, c.y - rad + 2.6f, rad * 2.0f, rad * 2.0f);

    // Molded dark-charcoal cylindrical knob skirt + satin cap
    juce::ColourGradient skirt(
        hovered ? juce::Colour(0xFF474E5B) : juce::Colour(0xFF393F4A), c.x - rad * 0.5f, c.y - rad * 0.6f,
        juce::Colour(0xFF16191F), c.x + rad * 0.6f, c.y + rad * 0.6f, true);
    g.setGradientFill(skirt);
    g.fillEllipse(c.x - rad, c.y - rad, rad * 2.0f, rad * 2.0f);

    const float capR = rad * 0.78f;
    juce::ColourGradient cap(
        hovered ? juce::Colour(0xFF363C47) : juce::Colour(0xFF2A2F38), c.x - capR * 0.4f, c.y - capR * 0.4f,
        juce::Colour(0xFF1C2027), c.x + capR * 0.5f, c.y + capR * 0.5f, true);
    g.setGradientFill(cap);
    g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);

    g.setColour(juce::Colour(0x36FFFFFF));
    g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 0.8f);

    // Crisp pointer line
    const float px0 = c.x + std::sin(valAng) * (capR * 0.25f);
    const float py0 = c.y - std::cos(valAng) * (capR * 0.25f);
    const float px1 = c.x + std::sin(valAng) * (capR * 0.90f);
    const float py1 = c.y - std::cos(valAng) * (capR * 0.90f);
    g.setColour(pal::kSilkWhite);
    g.drawLine(px0, py0, px1, py1, 2.0f);
}

void drawSinTblGlyph(juce::Graphics& g, juce::Rectangle<float> r, int sinTbl, juce::Colour col) {
    const auto b = r.reduced(3.0f, 2.5f);
    const float cy = b.getCentreY();
    const float amp = b.getHeight() * 0.44f;

    g.setColour(col.withAlpha(0.28f));
    g.drawHorizontalLine(int(cy), b.getX(), b.getRight());

    juce::Path p;
    constexpr int kSteps = 28;
    for (int i = 0; i <= kSteps; ++i) {
        const float t = float(i) / float(kSteps);
        const float ph = t * 6.2831853f;
        float s = std::sin(ph);
        if ((sinTbl & 2) != 0 && s < 0.0f)
            s = 0.0f;
        if ((sinTbl & 1) != 0)
            s = (s >= 0.0f) ? (s * s) : -(s * s);
        const float x = b.getX() + t * b.getWidth();
        const float y = cy - s * amp;
        if (i == 0)
            p.startNewSubPath(x, y);
        if (i > 0)
            p.lineTo(x, y);
    }
    g.setColour(col);
    g.strokePath(p, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawRedIndexBadge(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& txt, const UiResources& res) {
    // Opaque charcoal fill keeps circuit lines from striking through the red index numeral.
    g.setColour(pal::kChassisBase);
    g.fillRoundedRectangle(r, 1.5f);
    g.setColour(pal::kSilkRedBox);
    g.drawRoundedRectangle(r, 1.5f, 1.0f);
    g.setFont(res.condensedBold(std::max(8.5f, r.getHeight() - 1.0f)));
    g.drawText(txt, r.toNearestInt(), juce::Justification::centred, false);
}

void drawTopUtilityPill(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& txt,
                        bool active, bool hovered, juce::Colour accentCol, const UiResources& res) {
    const juce::Colour bg = active  ? accentCol.withAlpha(0.26f)
                          : hovered ? juce::Colour(0xFF282E38)
                                    : juce::Colour(0xFF1D2129);
    const juce::Colour br = active  ? accentCol.withAlpha(0.90f)
                          : hovered ? juce::Colour(0xFF4A5466)
                                    : juce::Colour(0xFF303744);
    g.setColour(bg);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(br);
    g.drawRoundedRectangle(r, 4.0f, 1.0f);
    if (txt.isNotEmpty()) {
        g.setColour(active ? juce::Colours::white : pal::kSilkWhite);
        g.setFont(res.semiCondensedBold(11.5f));
        g.drawText(txt, r.reduced(3.0f, 0.0f).toNearestInt(), juce::Justification::centred, true);
    }
}

void drawDrumPictogram(juce::Graphics& g, juce::Rectangle<float> r, int set0to3, int pad0to7, juce::Colour col) {
    // Minimalist 1988 Yamaha PortaSound geometric percussion glyphs scaled cleanly inside each blue pad.
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = std::min(r.getWidth(), r.getHeight()) * 0.42f;
    g.setColour(col);

    // Sets A & B share tom/snare/cymbal layout, with distinct Rim/Brush glyphs for Set A.
    if (set0to3 <= 1) {
        if (pad0to7 == 0 && set0to3 == 0) {
            // Set A Pad 1: Rim shot (drum hoop + angled stick striking rim edge)
            g.drawEllipse(cx - rad * 0.92f, cy - rad * 0.44f, rad * 1.84f, rad * 0.92f, 1.5f);
            g.drawLine(cx - rad * 0.85f, cy + rad * 0.72f, cx + rad * 0.72f, cy - rad * 0.58f, 1.6f);
            g.fillEllipse(cx + rad * 0.60f, cy - rad * 0.68f, 3.2f, 3.2f);
            return;
        }
        if (pad0to7 == 0) {
            // Set B Pad 1: Bass drum shell + kick pedal
            g.drawEllipse(cx - rad, cy - rad, rad * 2.0f, rad * 2.0f, 1.6f);
            g.drawEllipse(cx - rad * 0.56f, cy - rad * 0.56f, rad * 1.12f, rad * 1.12f, 1.0f);
            g.drawLine(cx, cy + rad * 0.25f, cx, cy + rad * 1.05f, 1.4f);
            g.fillEllipse(cx - 2.2f, cy - 1.2f, 4.4f, 4.4f);
            return;
        }
        if (pad0to7 == 1) {
            // Snare drum shell + crossed sticks
            g.drawEllipse(cx - rad, cy - rad * 0.48f, rad * 2.0f, rad * 0.62f, 1.4f);
            g.drawLine(cx - rad, cy - rad * 0.17f, cx - rad, cy + rad * 0.45f, 1.4f);
            g.drawLine(cx + rad, cy - rad * 0.17f, cx + rad, cy + rad * 0.45f, 1.4f);
            g.drawLine(cx - rad, cy + rad * 0.45f, cx + rad, cy + rad * 0.45f, 1.4f);
            g.drawLine(cx - rad * 0.85f, cy - rad * 0.85f, cx + rad * 0.30f, cy - rad * 0.10f, 1.3f);
            g.drawLine(cx + rad * 0.85f, cy - rad * 0.85f, cx - rad * 0.30f, cy - rad * 0.10f, 1.3f);
            return;
        }
        if (pad0to7 >= 2 && pad0to7 <= 4) {
            // Low / Mid / High tom scaled cylinder shells
            const float scale = 1.0f - float(pad0to7 - 2) * 0.14f;
            const float rx = rad * scale;
            const float ry = rad * 0.42f * scale;
            const float h = rad * (1.05f - float(pad0to7 - 2) * 0.18f);
            g.drawEllipse(cx - rx, cy - h * 0.55f, rx * 2.0f, ry * 1.3f, 1.4f);
            g.drawLine(cx - rx, cy - h * 0.55f + ry * 0.65f, cx - rx, cy + h * 0.45f, 1.4f);
            g.drawLine(cx + rx, cy - h * 0.55f + ry * 0.65f, cx + rx, cy + h * 0.45f, 1.4f);
            g.drawLine(cx - rx, cy + h * 0.45f, cx + rx, cy + h * 0.45f, 1.4f);
            return;
        }
        if ((pad0to7 == 5 || pad0to7 == 6) && set0to3 == 0) {
            // Set A Pads 6-7: Jazz wire brush / brush hit fan
            g.drawLine(cx - rad * 0.72f, cy + rad * 0.82f, cx - rad * 0.10f, cy + rad * 0.10f, 1.8f);
            for (int f = -2; f <= 2; ++f) {
                const float ang = -0.78f + float(f) * 0.22f;
                g.drawLine(cx - rad * 0.10f, cy + rad * 0.10f,
                           cx - rad * 0.10f + std::cos(ang) * rad * 1.05f,
                           cy + rad * 0.10f + std::sin(ang) * rad * 1.05f, 1.15f);
            }
            if (pad0to7 == 6)
                g.drawEllipse(cx + rad * 0.20f, cy - rad * 0.55f, rad * 0.65f, rad * 0.65f, 1.1f);
            return;
        }
        if (pad0to7 == 5 || pad0to7 == 6) {
            // Set B Pads 6-7: Closed / Open Hi-Hat paired cymbals on stand
            const float sep = (pad0to7 == 6) ? 4.2f : 1.6f;
            g.drawLine(cx, cy - rad * 0.95f, cx, cy + rad * 0.95f, 1.3f);
            g.drawEllipse(cx - rad * 0.95f, cy - sep - 2.2f, rad * 1.90f, 4.4f, 1.4f);
            g.drawEllipse(cx - rad * 0.95f, cy + sep - 2.2f, rad * 1.90f, 4.4f, 1.4f);
            return;
        }
        // Crash / Ride cymbal + sonic accent rays
        g.drawLine(cx, cy - rad * 0.25f, cx, cy + rad * 0.95f, 1.3f);
        g.drawEllipse(cx - rad * 1.05f, cy - rad * 0.38f, rad * 2.10f, rad * 0.56f, 1.5f);
        g.drawLine(cx - rad * 0.9f, cy - rad * 0.65f, cx - rad * 0.55f, cy - rad * 0.85f, 1.2f);
        g.drawLine(cx + rad * 0.9f, cy - rad * 0.65f, cx + rad * 0.55f, cy - rad * 0.85f, 1.2f);
        return;
    }

    if (set0to3 == 2) {
        // Latin percussion (congas, timbales, agogo, cowbell, claves)
        if (pad0to7 <= 3) {
            const float wTop = rad * 0.72f;
            const float wBot = rad * 0.44f;
            g.drawEllipse(cx - wTop, cy - rad * 0.82f, wTop * 2.0f, rad * 0.45f, 1.4f);
            g.drawLine(cx - wTop, cy - rad * 0.60f, cx - wBot, cy + rad * 0.82f, 1.4f);
            g.drawLine(cx + wTop, cy - rad * 0.60f, cx + wBot, cy + rad * 0.82f, 1.4f);
            g.drawLine(cx - wBot, cy + rad * 0.82f, cx + wBot, cy + rad * 0.82f, 1.4f);
            return;
        }
        if (pad0to7 == 4 || pad0to7 == 5) {
            // Cowbell / Agogo trapezoid bell
            juce::Path bell;
            bell.startNewSubPath(cx - rad * 0.42f, cy - rad * 0.78f);
            bell.lineTo(cx + rad * 0.42f, cy - rad * 0.78f);
            bell.lineTo(cx + rad * 0.78f, cy + rad * 0.72f);
            bell.lineTo(cx - rad * 0.78f, cy + rad * 0.72f);
            bell.closeSubPath();
            g.strokePath(bell, juce::PathStrokeType(1.4f));
            return;
        }
        // Claves / Maracas crossed rods
        g.drawLine(cx - rad * 0.85f, cy + rad * 0.65f, cx + rad * 0.85f, cy - rad * 0.65f, 2.0f);
        g.drawLine(cx - rad * 0.85f, cy - rad * 0.65f, cx + rad * 0.85f, cy + rad * 0.65f, 2.0f);
        return;
    }

    // Set D auxiliary percussion (triangle, handclap, whistle, cuica, bells)
    if (pad0to7 == 6 || pad0to7 == 7) {
        juce::Path tri;
        tri.startNewSubPath(cx, cy - rad * 0.82f);
        tri.lineTo(cx + rad * 0.86f, cy + rad * 0.68f);
        tri.lineTo(cx - rad * 0.86f, cy + rad * 0.68f);
        tri.closeSubPath();
        g.strokePath(tri, juce::PathStrokeType(1.5f));
        return;
    }
    g.drawEllipse(cx - rad * 0.82f, cy - rad * 0.62f, rad * 1.64f, rad * 1.24f, 1.4f);
    g.drawLine(cx - rad * 0.55f, cy, cx + rad * 0.55f, cy, 1.3f);
    g.drawLine(cx, cy - rad * 0.35f, cx, cy + rad * 0.35f, 1.3f);
}

void drawChevronIcon(juce::Graphics& g, juce::Point<float> center, float size, bool pointUp, juce::Colour col) {
    juce::Path p;
    const float dy = pointUp ? -size * 0.35f : size * 0.35f;
    p.startNewSubPath(center.x - size * 0.55f, center.y - dy);
    p.lineTo(center.x, center.y + dy);
    p.lineTo(center.x + size * 0.55f, center.y - dy);
    g.setColour(col);
    g.strokePath(p, juce::PathStrokeType(1.5f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

void drawUndoRedoIcon(juce::Graphics& g, juce::Rectangle<float> r, bool isRedo, juce::Colour col) {
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float dir = isRedo ? 1.0f : -1.0f;
    juce::Path arc;
    arc.startNewSubPath(cx - dir * 5.0f, cy + 3.5f);
    arc.quadraticTo(cx - dir * 5.5f, cy - 3.5f, cx + dir * 4.5f, cy - 3.0f);
    g.setColour(col);
    g.strokePath(arc, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    juce::Path head;
    head.startNewSubPath(cx + dir * 1.6f, cy - 5.8f);
    head.lineTo(cx + dir * 5.2f, cy - 3.0f);
    head.lineTo(cx + dir * 1.6f, cy - 0.1f);
    g.strokePath(head, juce::PathStrokeType(1.5f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

} // namespace pss680ui
