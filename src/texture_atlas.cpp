#include "texture_atlas_utils.h"
#include "base_model.h"
#include "character_config.h"
#include "mesh_builder.h"

#include "compiled/warning_off.h"
#include <stb_image_write.h>
#include <algorithm>
#include <array>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
struct Rgb
{
    Float r;
    Float g;
    Float b;
};

Rgb ToRgb(const ColorRGB &color)
{
    return Rgb{static_cast<Float>(color.r), static_cast<Float>(color.g),
               static_cast<Float>(color.b)};
}

Rgb ToRgb(const std::array<Float, 3> &color)
{
    return Rgb{color[0], color[1], color[2]};
}

Rgb Mix(const Rgb &a, const Rgb &b, const Float t)
{
    return Rgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

Rgb Scale(const Rgb &color, const Float factor)
{
    return Rgb{color.r * factor, color.g * factor, color.b * factor};
}

Rgb Clamp(const Rgb &color)
{
    return Rgb{std::clamp(color.r, 0.0f, 255.0f), std::clamp(color.g, 0.0f, 255.0f),
               std::clamp(color.b, 0.0f, 255.0f)};
}

Float Luminance(const Rgb &color)
{
    return 0.299f * color.r + 0.587f * color.g + 0.114f * color.b;
}

Float SmoothStep(const Float edge0, const Float edge1, const Float x)
{
    const Float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Repeatable 0..1 noise per texel, for stubble and fabric speckle.
Float Hash(const Int32 x, const Int32 y)
{
    UInt32 h = static_cast<UInt32>(x) * 374761393u + static_cast<UInt32>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<Float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

constexpr Float BAYER_4X4[4][4] = {
    {0.0f, 8.0f, 2.0f, 10.0f}, {12.0f, 4.0f, 14.0f, 6.0f}, {3.0f, 11.0f, 1.0f, 9.0f},
    {15.0f, 7.0f, 13.0f, 5.0f}
};

// Rounds a 0..255 channel to the 5 bit colour depth, nudged by an ordered dither threshold in
// -0.5..0.5 of a colour step.
Float QuantizeChannel(const Float value, const Float threshold)
{
    const Float steps = static_cast<Float>(COLOR_LEVELS);
    const Float level = std::floor(value / 255.0f * steps + 0.5f + threshold);
    return std::clamp(level, 0.0f, steps) / steps * 255.0f;
}

Rgb QuantizeColor(const Rgb &color, const Float threshold = 0.0f)
{
    return Rgb{QuantizeChannel(color.r, threshold), QuantizeChannel(color.g, threshold),
               QuantizeChannel(color.b, threshold)};
}

UInt8 *PixelAt(TextureAtlas &atlas, const Int32 x, const Int32 y)
{
    return &atlas.rgba[(static_cast<size_t>(y) * atlas.width + x) * 4];
}

Rgb ReadPixel(TextureAtlas &atlas, const Int32 x, const Int32 y)
{
    const UInt8 *pixel = PixelAt(atlas, x, y);
    return Rgb{static_cast<Float>(pixel[0]), static_cast<Float>(pixel[1]),
               static_cast<Float>(pixel[2])};
}

void WritePixel(TextureAtlas &atlas, const Int32 x, const Int32 y, const Rgb &color)
{
    UInt8 *pixel = PixelAt(atlas, x, y);
    const Rgb clamped = Clamp(color);
    pixel[0] = static_cast<UInt8>(clamped.r + 0.5f);
    pixel[1] = static_cast<UInt8>(clamped.g + 0.5f);
    pixel[2] = static_cast<UInt8>(clamped.b + 0.5f);
    pixel[3] = 255;
}

void FillRect(TextureAtlas &atlas, const Int32 x0, const Int32 y0, const Int32 size_x,
              const Int32 size_y, const Rgb &color)
{
    for (Int32 y = y0; y < y0 + size_y; ++y)
    {
        for (Int32 x = x0; x < x0 + size_x; ++x)
        {
            WritePixel(atlas, x, y, color);
        }
    }
}

std::array<Rgb, static_cast<size_t>(ColorSlot::COUNT)> GetSlotColors(const CharacterConfig &config)
{
    std::array<Rgb, static_cast<size_t>(ColorSlot::COUNT)> colors{};
    auto set = [&colors](const ColorSlot slot, const Rgb &color)
    { colors[static_cast<size_t>(slot)] = color; };
    set(ColorSlot::SKIN, ToRgb(config.skinColor));
    set(ColorSlot::HAIR, ToRgb(config.hairColor));
    set(ColorSlot::TOP, ToRgb(config.topColor));
    set(ColorSlot::TOP_SECONDARY, ToRgb(config.topSecondaryColor));
    set(ColorSlot::BOTTOM, ToRgb(config.bottomColor));
    set(ColorSlot::SHOE, ToRgb(config.shoeColor));
    set(ColorSlot::SOLE, Rgb{238.0f, 236.0f, 230.0f});
    set(ColorSlot::HAT, ToRgb(config.hatColor));
    set(ColorSlot::HAT_SECONDARY, ToRgb(config.hatSecondaryColor));
    set(ColorSlot::ACCESSORY, ToRgb(config.accessoryColor));
    set(ColorSlot::LENS, ToRgb(config.lensColor));
    set(ColorSlot::FRAME, ToRgb(config.glassesColor));
    set(ColorSlot::WHITE, Rgb{240.0f, 234.0f, 220.0f});
    set(ColorSlot::DARK, Rgb{38.0f, 38.0f, 44.0f});
    set(ColorSlot::GOLD, Rgb{232.0f, 182.0f, 52.0f});
    set(ColorSlot::LEATHER, Rgb{96.0f, 62.0f, 38.0f});
    set(ColorSlot::EYE, ToRgb(config.eyeColor));
    return colors;
}

// The grain of a region of the base texture for a palette cell: the brightness of each texel
// against the region's mean, from the square window of the texture with the most texels of the
// region; texels of the window outside it are taken from elsewhere in the region.
std::vector<Float> MakeGrain(const BaseModel &model, const TextureRegion region, const Int32 size)
{
    const Int32 width = model.textureWidth;
    const Int32 height = model.textureHeight;
    std::vector<Int32> integral(static_cast<size_t>(width + 1) * (height + 1), 0);
    std::vector<std::array<Int32, 2>> texels;
    for (Int32 y = 0; y < height; ++y)
    {
        for (Int32 x = 0; x < width; ++x)
        {
            const Bool inside = model.GetTexel(x, y).region == region;
            if (inside)
            {
                texels.push_back({x, y});
            }
            integral[static_cast<size_t>(y + 1) * (width + 1) + x + 1] =
                (inside ? 1 : 0) + integral[static_cast<size_t>(y) * (width + 1) + x + 1] +
                integral[static_cast<size_t>(y + 1) * (width + 1) + x] -
                integral[static_cast<size_t>(y) * (width + 1) + x];
        }
    }
    std::vector<Float> grain(static_cast<size_t>(size) * size, 1.0f);
    if (texels.empty() || size > width || size > height)
    {
        return grain;
    }
    auto count = [&](const Int32 x, const Int32 y)
    {
        const auto at = [&](const Int32 px, const Int32 py)
        { return integral[static_cast<size_t>(py) * (width + 1) + px]; };
        return at(x + size, y + size) - at(x, y + size) - at(x + size, y) + at(x, y);
    };
    Int32 best_x = 0;
    Int32 best_y = 0;
    Int32 best = -1;
    for (Int32 y = 0; y + size <= height; y += 2)
    {
        for (Int32 x = 0; x + size <= width; x += 2)
        {
            const Int32 c = count(x, y);
            if (c > best)
            {
                best = c;
                best_x = x;
                best_y = y;
            }
        }
    }
    const Float reference =
        std::max(Luminance(ToRgb(model.regionMeans[static_cast<size_t>(region)])), 1.0f);
    auto shade = [&](const Int32 x, const Int32 y)
    {
        const UInt8 *source = &model.texture[(static_cast<size_t>(y) * width + x) * 4];
        return Luminance(Rgb{static_cast<Float>(source[0]), static_cast<Float>(source[1]),
                             static_cast<Float>(source[2])}) /
               reference;
    };
    for (Int32 y = 0; y < size; ++y)
    {
        for (Int32 x = 0; x < size; ++x)
        {
            Int32 sx = best_x + x;
            Int32 sy = best_y + y;
            if (model.GetTexel(sx, sy).region != region)
            {
                const auto &texel = texels[static_cast<size_t>(Hash(x + 17, y + 53) *
                                                               static_cast<Float>(texels.size() - 1))];
                sx = texel[0];
                sy = texel[1];
            }
            grain[static_cast<size_t>(y) * size + x] = shade(sx, sy);
        }
    }
    return grain;
}

// Smooth 0..1 noise along one axis, from Hash at whole steps.
Float SmoothNoise(const Float x, const Int32 seed)
{
    const Int32 cell = static_cast<Int32>(std::floor(x));
    const Float t = x - static_cast<Float>(cell);
    const Float s = t * t * (3.0f - 2.0f * t);
    return Hash(cell, seed) * (1.0f - s) + Hash(cell + 1, seed) * s;
}

// Hair strands for the hair tile, `size` texels square, as shades against the base character's
// painted hair (1 = its mean): strands run down the tile (along y), a texel or two wide, in
// clumps that are lighter or darker, with breaks along them. The shades are taken from the
// painted hair itself (by rank), so the strands have exactly its range of tones.
std::vector<Float> MakeHairStrands(const BaseModel &model, const Int32 size)
{
    std::vector<Float> shades;
    const Float reference = std::max(
        Luminance(ToRgb(model.regionMeans[static_cast<size_t>(TextureRegion::HAIR)])), 1.0f
    );
    for (Int32 y = 0; y < model.textureHeight; ++y)
    {
        for (Int32 x = 0; x < model.textureWidth; ++x)
        {
            if (model.GetTexel(x, y).region == TextureRegion::HAIR)
            {
                const UInt8 *source =
                    &model.texture[(static_cast<size_t>(y) * model.textureWidth + x) * 4];
                shades.push_back(Luminance(Rgb{static_cast<Float>(source[0]),
                                               static_cast<Float>(source[1]),
                                               static_cast<Float>(source[2])}) /
                                 reference);
            }
        }
    }
    std::vector<Float> strands(static_cast<size_t>(size) * size, 1.0f);
    if (shades.empty())
    {
        return strands;
    }
    std::sort(shades.begin(), shades.end());

    std::vector<Float> values(strands.size());
    for (Int32 y = 0; y < size; ++y)
    {
        for (Int32 x = 0; x < size; ++x)
        {
            const Float fx = static_cast<Float>(x);
            const Float fy = static_cast<Float>(y);
            // Clumps of strands a few texels wide, each strand its own tone, both changing
            // slowly down the hair, and a little texel noise.
            const Float clump = SmoothNoise(fx / 3.0f + 5.0f * SmoothNoise(fy / 23.0f, 11), 3);
            const Float strand = Hash(x, 101) * 0.6f + SmoothNoise(fy / 5.0f, x + 300) * 0.4f;
            const Float shine = SmoothNoise(fy / 9.0f + Hash(x, 7) * 4.0f, 17);
            values[static_cast<size_t>(y) * size + x] =
                0.2f * clump + 0.4f * strand + 0.2f * shine + 0.2f * Hash(x, y);
        }
    }
    // Ranks to the painted hair's shades.
    std::vector<size_t> order(values.size());
    for (size_t i = 0; i < order.size(); ++i)
    {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(),
              [&values](const size_t a, const size_t b) { return values[a] < values[b]; });
    for (size_t rank = 0; rank < order.size(); ++rank)
    {
        const size_t index = rank * (shades.size() - 1) / std::max<size_t>(order.size() - 1, 1);
        strands[order[rank]] = shades[index];
    }
    return strands;
}

// Where each palette slot takes its grain from, and how strongly.
struct SlotGrain
{
    TextureRegion region;
    Float contrast;
    // How far the shading may go, so single dark texels (seams, buttons) don't become specks.
    Float minimum = 0.72f;
    Float maximum = 1.3f;
};

SlotGrain GetSlotGrain(const ColorSlot slot)
{
    switch (slot)
    {
    case ColorSlot::HAIR:
        return {TextureRegion::HAIR, 0.8f, 0.45f, 1.8f};
    case ColorSlot::SKIN:
        return {TextureRegion::SKIN, 0.5f};
    case ColorSlot::SHOE:
    case ColorSlot::LEATHER:
        return {TextureRegion::SHOE, 0.6f};
    case ColorSlot::TOP:
    case ColorSlot::TOP_SECONDARY:
    case ColorSlot::BOTTOM:
    case ColorSlot::HAT:
    case ColorSlot::HAT_SECONDARY:
    case ColorSlot::ACCESSORY:
        return {TextureRegion::TOP, 0.55f};
    default: // hard materials: lenses, metal, horn
        return {TextureRegion::TOP, 0.18f};
    }
}

// The hair tile of strands (the hair's palette cell keeps the painted hair's grain, for curls).
void PaintHairStrands(TextureAtlas &atlas, const Rgb &hair, const BaseModel &model)
{
    constexpr Int32 TEXELS = HAIR_TILE_SIZE / PALETTE_TEXEL_SIZE;
    const std::vector<Float> strands = MakeHairStrands(model, TEXELS);
    auto paint = [&](const Int32 x0, const Int32 y0, const Int32 texels)
    {
        for (Int32 ty = 0; ty < texels; ++ty)
        {
            for (Int32 tx = 0; tx < texels; ++tx)
            {
                // The same contrast as the painted hair (BasePainter::PaintHair).
                const Float shade =
                    1.0f + (strands[static_cast<size_t>(ty) * TEXELS + tx] - 1.0f) * 0.6f;
                const Rgb color = Clamp(Scale(hair, std::clamp(shade, 0.35f, 1.8f)));
                for (Int32 py = 0; py < PALETTE_TEXEL_SIZE; ++py)
                {
                    for (Int32 px = 0; px < PALETTE_TEXEL_SIZE; ++px)
                    {
                        const Int32 x = x0 + tx * PALETTE_TEXEL_SIZE + px;
                        const Int32 y = y0 + ty * PALETTE_TEXEL_SIZE + py;
                        const Float threshold = (BAYER_4X4[y % 4][x % 4] + 0.5f) / 16.0f - 0.5f;
                        WritePixel(atlas, x, y, QuantizeColor(color, threshold));
                    }
                }
            }
        }
    };
    paint(HAIR_TILE_X, HAIR_TILE_Y, TEXELS);
}

void PaintPalette(TextureAtlas &atlas, const CharacterConfig &config, const BaseModel &model)
{
    constexpr Int32 TEXELS = PALETTE_CELL_SIZE / PALETTE_TEXEL_SIZE;
    const auto colors = GetSlotColors(config);
    std::array<std::vector<Float>, static_cast<size_t>(TextureRegion::COUNT)> grains;
    for (size_t slot = 0; slot < colors.size(); ++slot)
    {
        const Int32 column = static_cast<Int32>(slot) % PALETTE_COLUMNS;
        const Int32 row = static_cast<Int32>(slot) / PALETTE_COLUMNS;
        const Int32 x0 = PALETTE_ORIGIN_X + column * PALETTE_CELL_SIZE;
        const Int32 y0 = row * PALETTE_CELL_SIZE;
        if (!model.loaded)
        {
            FillRect(atlas, x0, y0, PALETTE_CELL_SIZE, PALETTE_CELL_SIZE,
                     QuantizeColor(colors[slot]));
            continue;
        }
        const SlotGrain source = GetSlotGrain(static_cast<ColorSlot>(slot));
        std::vector<Float> &grain = grains[static_cast<size_t>(source.region)];
        if (grain.empty())
        {
            grain = MakeGrain(model, source.region, TEXELS);
        }
        for (Int32 ty = 0; ty < TEXELS; ++ty)
        {
            for (Int32 tx = 0; tx < TEXELS; ++tx)
            {
                const Float shade =
                    1.0f + (grain[static_cast<size_t>(ty) * TEXELS + tx] - 1.0f) * source.contrast;
                const Rgb color =
                    Clamp(Scale(colors[slot], std::clamp(shade, source.minimum, source.maximum)));
                for (Int32 py = 0; py < PALETTE_TEXEL_SIZE; ++py)
                {
                    for (Int32 px = 0; px < PALETTE_TEXEL_SIZE; ++px)
                    {
                        const Int32 x = x0 + tx * PALETTE_TEXEL_SIZE + px;
                        const Int32 y = y0 + ty * PALETTE_TEXEL_SIZE + py;
                        const Float threshold = (BAYER_4X4[y % 4][x % 4] + 0.5f) / 16.0f - 0.5f;
                        WritePixel(atlas, x, y, QuantizeColor(color, threshold));
                    }
                }
            }
        }
    }
}

// Repaints the base texture for the character's colours and clothing styles. Every texel
// keeps its shading (its brightness against the mean of its region), so folds, seams and
// skin detail survive any colour.
class BasePainter final
{
  public:
    BasePainter(const CharacterConfig &config, const BaseModel &model)
        : config(config), model(model), skin(ToRgb(config.skinColor)),
          hair(ToRgb(config.hairColor)), top(ToRgb(config.topColor)),
          trim(ToRgb(config.topSecondaryColor)), bottom(ToRgb(config.bottomColor)),
          shoe(ToRgb(config.shoeColor))
    {
        wristSide = std::fabs(model.joints[static_cast<size_t>(JointId::LEFT_HAND)].x);
        kneeHeight = model.joints[static_cast<size_t>(JointId::LEFT_LOWER_LEG)].y;
        crotchHeight = model.joints[static_cast<size_t>(JointId::HIPS)].y - 0.08f;
        // The visible top of the trousers (below the shirt's hem), where a belt goes.
        for (Int32 y = 0; y < model.textureHeight; ++y)
        {
            for (Int32 x = 0; x < model.textureWidth; ++x)
            {
                const BaseTexel texel = model.GetTexel(x, y);
                if (texel.region == TextureRegion::BOTTOM && texel.part == BasePart::TORSO)
                {
                    pantsTop = std::max(pantsTop, texel.height);
                }
            }
        }
    }

    Rgb Paint(const BaseTexel &texel, const Rgb &color, const Int32 x, const Int32 y) const
    {
        switch (texel.region)
        {
        case TextureRegion::SKIN:
            return PaintSkin(texel, color);
        case TextureRegion::HAIR:
            return PaintHair(color);
        case TextureRegion::TOP:
        case TextureRegion::TOP_TRIM:
            return PaintTop(texel, color);
        case TextureRegion::BOTTOM:
            return PaintBottom(texel, color, x, y);
        case TextureRegion::SHOE:
            return PaintShoe(texel, color);
        case TextureRegion::DETAIL:
        case TextureRegion::NONE:
        case TextureRegion::COUNT:
            break;
        }
        return color;
    }

    // Skin keeps its own colour variation (lips, cheeks, shadows) scaled to the skin colour.
    Rgb SkinTone(const Rgb &color) const
    {
        const Rgb reference = Mean(TextureRegion::SKIN);
        return Clamp(Rgb{color.r * skin.r / std::max(reference.r, 1.0f),
                         color.g * skin.g / std::max(reference.g, 1.0f),
                         color.b * skin.b / std::max(reference.b, 1.0f)});
    }

  private:
    Rgb Mean(const TextureRegion region) const
    {
        return ToRgb(model.regionMeans[static_cast<size_t>(region)]);
    }

    // The target colour, shaded like the texel is against its region's mean. contrast scales
    // the shading: 1 keeps it, 0 gives a flat colour.
    Rgb Recolor(const Rgb &color, const TextureRegion region, const Rgb &target,
                const Float contrast) const
    {
        const Float reference = std::max(Luminance(Mean(region)), 1.0f);
        const Float shade = 1.0f + (Luminance(color) / reference - 1.0f) * contrast;
        return Clamp(Scale(target, std::clamp(shade, 0.35f, 1.8f)));
    }

    Bool LongSleeves() const
    {
        return config.top == TopStyle::LONGSLEEVE || config.top == TopStyle::HOODIE ||
               config.top == TopStyle::JACKET;
    }

    Rgb PaintSkin(const BaseTexel &texel, const Rgb &color) const
    {
        if (texel.part == BasePart::LEFT_ARM && LongSleeves() && texel.side < wristSide - 0.015f)
        {
            return Recolor(color, TextureRegion::SKIN, top, 0.4f);
        }
        return SkinTone(color);
    }

    Rgb PaintHair(const Rgb &color) const
    {
        switch (config.hair)
        {
        case HairStyle::BALD:
            return Scale(Recolor(color, TextureRegion::HAIR, skin, 0.15f), 0.9f);
        case HairStyle::MOHAWK: // shaved sides (stubble); the crest is a mesh
            return Recolor(color, TextureRegion::HAIR, Mix(hair, skin, 0.62f), 0.3f);
        case HairStyle::BUZZ:
            return Recolor(color, TextureRegion::HAIR, Mix(hair, skin, 0.45f), 0.45f);
        default:
            return Recolor(color, TextureRegion::HAIR, hair, 0.8f);
        }
    }

    Rgb BareSkin(const Rgb &color, const TextureRegion region) const
    {
        return Recolor(color, region, skin, 0.15f);
    }

    Rgb PaintTop(const BaseTexel &texel, const Rgb &color) const
    {
        const Bool arm = texel.part == BasePart::LEFT_ARM;
        const Bool front = texel.depth > 0.0f;
        switch (config.top)
        {
        case TopStyle::NONE:
            return BareSkin(color, texel.region);
        case TopStyle::TANKTOP:
            if (arm || (texel.side > 0.115f && texel.height > 1.3f))
            {
                return BareSkin(color, texel.region);
            }
            break;
        case TopStyle::HOODIE:
            if (!arm && front && texel.height > 0.99f && texel.height < 1.11f && texel.side < 0.085f)
            {
                return Recolor(color, texel.region, trim, 0.6f); // pocket
            }
            if (!arm && front && texel.height > 1.27f && texel.height < 1.4f &&
                std::fabs(texel.side - 0.028f) < 0.006f)
            {
                return Recolor(color, texel.region, trim, 0.4f); // drawstrings
            }
            break;
        case TopStyle::JACKET:
            if (!arm && front && texel.side < 0.04f)
            {
                return Recolor(color, texel.region, trim, 0.6f); // shirt underneath
            }
            if (!arm && front && texel.side < 0.05f)
            {
                return Scale(Recolor(color, texel.region, top, 0.6f), 0.7f); // lapel edge
            }
            break;
        case TopStyle::TSHIRT:
            if (texel.region == TextureRegion::TOP_TRIM)
            {
                return Recolor(color, TextureRegion::TOP_TRIM, trim, 0.6f);
            }
            break;
        case TopStyle::LONGSLEEVE:
            break;
        }
        return Recolor(color, texel.region == TextureRegion::TOP_TRIM ? TextureRegion::TOP : texel.region,
                       top, texel.region == TextureRegion::TOP_TRIM ? 0.3f : 1.0f);
    }

    Rgb PaintBottom(const BaseTexel &texel, const Rgb &color, const Int32 x, const Int32 y) const
    {
        if (config.shoes == ShoeStyle::BOOTS && texel.height < 0.3f)
        {
            const Rgb boot = Recolor(color, TextureRegion::BOTTOM, shoe, 0.35f);
            return texel.height > 0.28f ? Scale(boot, 0.75f) : boot;
        }
        Float bare_below = -1.0f;
        switch (config.bottom)
        {
        case BottomStyle::SHORTS:
            bare_below = kneeHeight + 0.1f;
            break;
        case BottomStyle::UNDERWEAR:
            bare_below = crotchHeight - 0.03f;
            break;
        case BottomStyle::SKIRT:
            bare_below = 0.62f;
            break;
        case BottomStyle::PANTS:
            break;
        }
        if (texel.height < bare_below)
        {
            return BareSkin(color, TextureRegion::BOTTOM);
        }
        if (config.accessories.belt && config.bottom != BottomStyle::SKIRT &&
            texel.part == BasePart::TORSO && texel.height > pantsTop - 0.035f)
        {
            const Bool buckle = texel.depth > 0.0f && texel.side < 0.022f;
            const Float grain = 0.9f + 0.2f * Hash(x, y);
            return buckle ? Rgb{232.0f, 182.0f, 52.0f} : Scale(Rgb{96.0f, 62.0f, 38.0f}, grain);
        }
        return Recolor(color, TextureRegion::BOTTOM, bottom, 0.7f);
    }

    Rgb PaintShoe(const BaseTexel &texel, const Rgb &color) const
    {
        switch (config.shoes)
        {
        case ShoeStyle::BAREFOOT:
            return BareSkin(color, TextureRegion::SHOE);
        case ShoeStyle::SNEAKERS:
            if (texel.height < 0.024f)
            {
                return Recolor(color, TextureRegion::SHOE, Rgb{238.0f, 236.0f, 230.0f}, 0.25f);
            }
            return Recolor(color, TextureRegion::SHOE, shoe, 0.5f);
        case ShoeStyle::BOOTS:
            return Recolor(color, TextureRegion::SHOE, shoe, 0.8f);
        case ShoeStyle::SHOES:
            break;
        }
        return Recolor(color, TextureRegion::SHOE, shoe, 0.9f);
    }

    const CharacterConfig &config;
    const BaseModel &model;
    Rgb skin;
    Rgb hair;
    Rgb top;
    Rgb trim;
    Rgb bottom;
    Rgb shoe;
    Float wristSide = 0.7f;
    Float kneeHeight = 0.47f;
    Float crotchHeight = 0.85f;
    Float pantsTop = 0.98f;
};

// Base texture coordinates (texels) of the face landmarks.
struct FaceTexels
{
    Float centerX;
    Float eyeHalfSpacing;
    Float eyeY;
    Float noseY;
    Float mouthY;
    Float chinY;
    Float hairlineY;
    Float left;
    Float right;
};

FaceTexels GetFaceTexels(const BaseModel &model)
{
    const Float w = static_cast<Float>(model.textureWidth);
    const Float h = static_cast<Float>(model.textureHeight);
    const BaseFaceLandmarks &lm = model.face;
    return FaceTexels{lm.centerU * w, lm.eyeHalfSpacing * w, lm.eyeV * h,   lm.noseV * h,
                      lm.mouthV * h,  lm.chinV * h,          lm.hairlineV * h, lm.leftU * w,
                      lm.rightU * w};
}

// Tints the irises of the base face with the eye colour.
Rgb TintEye(const FaceTexels &face, const Float tx, const Float ty, const Rgb &color, const Rgb &eye)
{
    for (const Float side : {-1.0f, 1.0f})
    {
        const Float dx = tx - (face.centerX + side * face.eyeHalfSpacing);
        const Float dy = (ty - face.eyeY) * 1.3f;
        const Float distance = std::sqrt(dx * dx + dy * dy);
        const Float luminance = Luminance(color);
        if (distance < 1.9f && luminance > 30.0f && luminance < 150.0f)
        {
            const Float strength = 0.6f * (1.0f - SmoothStep(1.2f, 1.9f, distance));
            return Mix(color, Scale(eye, std::clamp(luminance / 95.0f, 0.4f, 1.3f)), strength);
        }
    }
    return color;
}

// Coverage (0..1) of facial hair at base texture position (tx, ty) of a head texel.
Float FacialHairCoverage(const FacialHairStyle style, const FaceTexels &face,
                         const BaseTexel &texel, const Float tx, const Float ty)
{
    if (style == FacialHairStyle::NONE || texel.part != BasePart::HEAD ||
        (texel.region != TextureRegion::SKIN && texel.region != TextureRegion::DETAIL))
    {
        return 0.0f;
    }
    const Float dx = std::fabs(tx - face.centerX);
    const Bool on_face = tx >= face.left - 2.0f && tx <= face.right + 2.0f && ty < face.chinY + 8.0f;
    const Float lip_gap = (dx < 7.0f && std::fabs(ty - face.mouthY) < 1.4f) ? 0.0f : 1.0f;

    // Mustache: between the nose and the upper lip, drooping a little at the mouth corners.
    const Float mustache_bottom = face.mouthY - 1.0f + SmoothStep(4.0f, 8.0f, dx) * 2.5f;
    const Float mustache =
        on_face && ty > face.noseY + 1.3f && ty < mustache_bottom && dx < 8.5f ? 1.0f : 0.0f;
    if (style == FacialHairStyle::MUSTACHE)
    {
        return mustache;
    }

    const Float chin_width = 6.5f - (ty - face.mouthY) * 0.12f;
    const Float goatee = on_face && ty > face.mouthY + 1.4f && ty < face.chinY + 1.5f && dx < chin_width
                             ? 1.0f
                             : 0.0f;
    if (style == FacialHairStyle::GOATEE)
    {
        return std::max(mustache, goatee) * lip_gap;
    }

    // Full beard: lower cheeks, jaw, chin and the throat, also on the sides of the head.
    if (on_face)
    {
        const Float start = dx > 12.0f ? face.eyeY + 9.0f : face.noseY + 1.3f;
        const Float beard = ty > start && dx < 30.0f ? 1.0f : 0.0f;
        return std::max(mustache, beard) * lip_gap;
    }
    const Bool side = texel.height > 1.48f && texel.height < 1.585f && texel.depth > -0.035f;
    const Bool throat = texel.height > 1.46f && texel.height <= 1.52f && texel.depth > 0.02f;
    return side || throat ? 1.0f : 0.0f;
}

struct PhotoMapping
{
    const FacePhoto &photo;
    const FaceShape &shape;
    FaceTexels face;
    Rgb gain{1.0f, 1.0f, 1.0f};
};

// Bilinear RGBA sample of the photo at (u, v), 0..1.
std::array<Float, 4> SamplePhoto(const FacePhoto &photo, const Float u, const Float v)
{
    const Float fx = u * photo.width - 0.5f;
    const Float fy = v * photo.height - 0.5f;
    const Int32 x0 = std::clamp(static_cast<Int32>(std::floor(fx)), 0, photo.width - 1);
    const Int32 y0 = std::clamp(static_cast<Int32>(std::floor(fy)), 0, photo.height - 1);
    const Int32 x1 = std::min(x0 + 1, photo.width - 1);
    const Int32 y1 = std::min(y0 + 1, photo.height - 1);
    const Float tx = std::clamp(fx - static_cast<Float>(x0), 0.0f, 1.0f);
    const Float ty = std::clamp(fy - static_cast<Float>(y0), 0.0f, 1.0f);
    std::array<Float, 4> sample{};
    for (Int32 c = 0; c < 4; ++c)
    {
        auto at = [&photo, c](const Int32 px, const Int32 py)
        { return static_cast<Float>(photo.rgba[(static_cast<size_t>(py) * photo.width + px) * 4 + c]); };
        const Float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
        const Float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
        sample[static_cast<size_t>(c)] = top + (bottom - top) * ty;
    }
    return sample;
}

// Where base texture position (tx, ty) of the face is on the photo: the eyes, mouth and chin
// of the photo land on the eyes, mouth and chin of the texture (and so of the mesh). The photo
// face may be off centre and tilted (FaceShape::centerU, eyeTilt).
FVec2 TextureToPhoto(const PhotoMapping &mapping, const Float tx, const Float ty)
{
    const FaceTexels &face = mapping.face;
    const FaceShape &shape = mapping.shape;
    const Float x = (tx - face.centerX) / face.eyeHalfSpacing * shape.eyeHalfSpacing;
    Float y;
    if (ty <= face.mouthY)
    {
        y = (ty - face.eyeY) * (shape.mouthV - shape.eyeV) / (face.mouthY - face.eyeY);
    }
    else
    {
        y = shape.mouthV - shape.eyeV +
            (ty - face.mouthY) * (shape.chinV - shape.mouthV) / (face.chinY - face.mouthY);
    }
    const Float c = std::cos(shape.eyeTilt);
    const Float s = std::sin(shape.eyeTilt);
    return FVec2{shape.centerU + c * x - s * y, shape.eyeV + s * x + c * y};
}

// Colour gain that brings the photo's skin to the character's skin colour, so the face blends
// into the head.
Rgb PhotoSkinGain(const FacePhoto &photo, const FaceShape &shape, const Rgb &skin)
{
    Rgb sum{0.0f, 0.0f, 0.0f};
    Float weight = 0.0f;
    const Float cheek_v = (shape.eyeV + shape.mouthV) * 0.5f;
    const Float u = shape.centerU;
    const FVec2 samples[] = {
        {u - shape.eyeHalfSpacing * 1.1f, cheek_v}, {u + shape.eyeHalfSpacing * 1.1f, cheek_v},
        {u, shape.browV - 0.06f}, {u, (shape.mouthV + shape.chinV) * 0.5f + 0.02f}
    };
    for (const FVec2 &center : samples)
    {
        for (Int32 dy = -4; dy <= 4; ++dy)
        {
            for (Int32 dx = -4; dx <= 4; ++dx)
            {
                const auto sample = SamplePhoto(photo, center.x + dx * 0.006f, center.y + dy * 0.006f);
                const Float alpha = sample[3] / 255.0f;
                sum = Rgb{sum.r + sample[0] * alpha, sum.g + sample[1] * alpha, sum.b + sample[2] * alpha};
                weight += alpha;
            }
        }
    }
    if (weight < 1.0f)
    {
        return Rgb{1.0f, 1.0f, 1.0f};
    }
    auto gain = [](const Float target, const Float mean)
    { return std::clamp(target / std::max(mean, 1.0f), 0.5f, 2.0f); };
    return Rgb{gain(skin.r, sum.r / weight), gain(skin.g, sum.g / weight), gain(skin.b, sum.b / weight)};
}

// The face's skin without the base face's features (blurred skin texels), laid under the
// photo so the base eyes, brows and mouth never show through where the photo fades out.
class CleanFace final
{
  public:
    CleanFace(TextureAtlas &atlas, const BaseModel &model, const FaceTexels &face,
              const Int32 texel_size, const Rgb &fallback)
        : face(face)
    {
        x0 = static_cast<Int32>(face.left) - 8;
        y0 = std::max(static_cast<Int32>(face.hairlineY) - 8, 0);
        width = static_cast<Int32>(face.right - face.left) + 16;
        height = static_cast<Int32>(face.chinY - face.hairlineY) + 16;
        colors.assign(static_cast<size_t>(width) * height, fallback);
        constexpr Int32 radius = 4;
        for (Int32 y = 0; y < height; ++y)
        {
            for (Int32 x = 0; x < width; ++x)
            {
                Rgb sum{0.0f, 0.0f, 0.0f};
                Float count = 0.0f;
                for (Int32 dy = -radius; dy <= radius; ++dy)
                {
                    for (Int32 dx = -radius; dx <= radius; ++dx)
                    {
                        const Int32 tx = x0 + x + dx;
                        const Int32 ty = y0 + y + dy;
                        const BaseTexel texel = model.GetTexel(tx, ty);
                        if (texel.part != BasePart::HEAD || texel.region != TextureRegion::SKIN)
                        {
                            continue;
                        }
                        const Rgb color = ReadPixel(atlas, tx * texel_size, ty * texel_size);
                        sum = Rgb{sum.r + color.r, sum.g + color.g, sum.b + color.b};
                        count += 1.0f;
                    }
                }
                if (count > 0.0f)
                {
                    colors[static_cast<size_t>(y) * width + x] = Scale(sum, 1.0f / count);
                }
            }
        }
    }

    // How much of the clean skin replaces the base face at (tx, ty): all of it inside the
    // face oval, fading out at its edge.
    Float Weight(const Float tx, const Float ty) const
    {
        const Float cx = (face.left + face.right) * 0.5f;
        const Float cy = (face.hairlineY + face.chinY) * 0.5f;
        const Float rx = (face.right - face.left) * 0.5f;
        const Float ry = (face.chinY - face.hairlineY) * 0.5f + 2.0f;
        const Float dx = (tx - cx) / rx;
        const Float dy = (ty - cy) / ry;
        return 1.0f - SmoothStep(0.8f, 1.0f, std::sqrt(dx * dx + dy * dy));
    }

    Rgb At(const Float tx, const Float ty) const
    {
        const Int32 x = std::clamp(static_cast<Int32>(tx) - x0, 0, width - 1);
        const Int32 y = std::clamp(static_cast<Int32>(ty) - y0, 0, height - 1);
        return colors[static_cast<size_t>(y) * width + x];
    }

  private:
    FaceTexels face;
    Int32 x0 = 0;
    Int32 y0 = 0;
    Int32 width = 1;
    Int32 height = 1;
    std::vector<Rgb> colors;
};

Bool HasPhoto(const CharacterConfig &config, const FacePhoto *photo)
{
    return config.usePhotoFace && photo != nullptr && photo->width > 0 && photo->height > 0 &&
           photo->rgba.size() >= static_cast<size_t>(photo->width) * photo->height * 4;
}
} // namespace

TextureAtlas BuildTextureAtlas(const CharacterConfig &config, const FacePhoto *photo,
                               const FaceShape &photo_shape)
{
    TextureAtlas atlas;
    atlas.rgba.assign(static_cast<size_t>(atlas.width) * atlas.height * 4, 255);
    FillRect(atlas, 0, 0, atlas.width, atlas.height, Rgb{128.0f, 128.0f, 128.0f});

    const BaseModel &model = GetBaseModel();
    if (!model.loaded)
    {
        return atlas;
    }

    PaintPalette(atlas, config, model);
    if (model.loaded)
    {
        PaintHairStrands(atlas, ToRgb(config.hairColor), model);
    }

    // The repainted base texture, each texel scaled up to a block of atlas pixels.
    const BasePainter painter(config, model);
    const FaceTexels face = GetFaceTexels(model);
    const Bool use_photo = HasPhoto(config, photo);
    const Rgb eye_color = ToRgb(config.eyeColor);
    const Int32 texel_size = BASE_REGION_SIZE / model.textureWidth;
    for (Int32 ty = 0; ty < model.textureHeight; ++ty)
    {
        for (Int32 tx = 0; tx < model.textureWidth; ++tx)
        {
            const UInt8 *source = &model.texture[(static_cast<size_t>(ty) * model.textureWidth + tx) * 4];
            Rgb color{static_cast<Float>(source[0]), static_cast<Float>(source[1]),
                      static_cast<Float>(source[2])};
            const BaseTexel texel = model.GetTexel(tx, ty);
            color = painter.Paint(texel, color, tx, ty);
            if (!use_photo && texel.part == BasePart::HEAD)
            {
                color = TintEye(face, tx + 0.5f, ty + 0.5f, color, eye_color);
            }
            FillRect(atlas, tx * texel_size, ty * texel_size, texel_size, texel_size, color);
        }
    }

    // The face region at full atlas resolution: the photo, then facial hair over it.
    const Float scale = static_cast<Float>(texel_size);
    const Int32 x0 = static_cast<Int32>((face.left - 6.0f) * scale);
    const Int32 x1 = BASE_REGION_SIZE; // includes the side of the head, for beards
    const Int32 y0 = static_cast<Int32>(std::max(face.hairlineY - 10.0f, 0.0f) * scale);
    const Int32 y1 = std::min(static_cast<Int32>((face.chinY + 50.0f) * scale), BASE_REGION_SIZE);
    PhotoMapping mapping{*photo, photo_shape, face, {1.0f, 1.0f, 1.0f}};
    if (use_photo)
    {
        mapping.gain = PhotoSkinGain(*photo, photo_shape, ToRgb(config.skinColor));
    }
    const Rgb beard_color = Scale(ToRgb(config.hairColor), 0.85f);
    const CleanFace clean_face(atlas, model, face, texel_size, ToRgb(config.skinColor));
    for (Int32 y = y0; y < y1; ++y)
    {
        for (Int32 x = std::max(x0, 0); x < x1; ++x)
        {
            const Float tx = (static_cast<Float>(x) + 0.5f) / scale;
            const Float ty = (static_cast<Float>(y) + 0.5f) / scale;
            const BaseTexel texel = model.GetTexel(static_cast<Int32>(tx), static_cast<Int32>(ty));
            if (texel.part != BasePart::HEAD || texel.region == TextureRegion::NONE)
            {
                continue;
            }
            Rgb color = ReadPixel(atlas, x, y);
            Bool changed = false;
            if (use_photo && tx >= face.left - 6.0f && tx <= face.right + 6.0f)
            {
                const Float clean = clean_face.Weight(tx, ty);
                if (clean > 0.0f)
                {
                    color = Mix(color, clean_face.At(tx, ty), clean);
                    changed = true;
                }
                const FVec2 uv = TextureToPhoto(mapping, tx, ty);
                if (uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)
                {
                    const auto sample = SamplePhoto(*photo, uv.x, uv.y);
                    const Float alpha = sample[3] / 255.0f;
                    const Rgb photo_color{sample[0] * mapping.gain.r, sample[1] * mapping.gain.g,
                                          sample[2] * mapping.gain.b};
                    color = Mix(color, Clamp(photo_color), alpha);
                    changed = changed || alpha > 0.0f;
                }
            }
            const Float coverage = FacialHairCoverage(config.facialHair, face, texel, tx, ty);
            if (coverage > 0.0f)
            {
                const Float noise = Hash(x, y);
                const Float alpha = coverage * (0.4f + 0.5f * noise);
                color = Mix(color, Scale(beard_color, 0.75f + 0.45f * Hash(y, x)), alpha);
                changed = true;
            }
            if (changed)
            {
                WritePixel(atlas, x, y, color);
            }
        }
    }

    // PS1 style 15 bit colour with ordered dithering.
    for (Int32 y = 0; y < BASE_REGION_SIZE; ++y)
    {
        for (Int32 x = 0; x < BASE_REGION_SIZE; ++x)
        {
            const Float threshold = (BAYER_4X4[y % 4][x % 4] + 0.5f) / 16.0f - 0.5f;
            WritePixel(atlas, x, y, QuantizeColor(ReadPixel(atlas, x, y), threshold));
        }
    }
    return atlas;
}

std::vector<UInt8> EncodeAtlasPng(const TextureAtlas &atlas)
{
    std::vector<UInt8> png;
    stbi_write_png_to_func(
        [](void *context, void *data, int size)
        {
            auto *output = static_cast<std::vector<UInt8> *>(context);
            const auto *bytes = static_cast<const UInt8 *>(data);
            output->insert(output->end(), bytes, bytes + size);
        },
        &png, atlas.width, atlas.height, 4, atlas.rgba.data(), atlas.width * 4
    );
    return png;
}
