#include "texture_atlas_utils.h"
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

Rgb Shade(const Rgb &color, const Float factor)
{
    return Rgb{std::clamp(color.r * factor, 0.0f, 255.0f),
               std::clamp(color.g * factor, 0.0f, 255.0f),
               std::clamp(color.b * factor, 0.0f, 255.0f)};
}

class FaceCanvas final
{
  public:
    FaceCanvas(TextureAtlas &atlas) : atlas(atlas)
    {
    }

    void Blend(const Int32 x, const Int32 y, const Rgb &color, const Float alpha)
    {
        if (alpha <= 0.0f || x < 0 || y < 0 || x >= FACE_REGION_SIZE || y >= FACE_REGION_SIZE)
        {
            return;
        }
        const Float a = std::min(alpha, 1.0f);
        UInt8 *pixel = &atlas.rgba[(static_cast<size_t>(y) * atlas.width + x) * 4];
        pixel[0] = static_cast<UInt8>(pixel[0] + (color.r - pixel[0]) * a);
        pixel[1] = static_cast<UInt8>(pixel[1] + (color.g - pixel[1]) * a);
        pixel[2] = static_cast<UInt8>(pixel[2] + (color.b - pixel[2]) * a);
    }

    template <typename TDistance>
    void DrawShape(const Float cu, const Float cv, const Float extent, const Rgb &color,
                   const Float opacity, TDistance distance)
    {
        const Float usable = static_cast<Float>(FACE_REGION_SIZE - FACE_REGION_INSET * 2);
        const Int32 x0 = static_cast<Int32>((cu - extent) * usable) + FACE_REGION_INSET - 2;
        const Int32 x1 = static_cast<Int32>((cu + extent) * usable) + FACE_REGION_INSET + 2;
        const Int32 y0 = static_cast<Int32>((cv - extent) * usable) + FACE_REGION_INSET - 2;
        const Int32 y1 = static_cast<Int32>((cv + extent) * usable) + FACE_REGION_INSET + 2;
        for (Int32 y = y0; y <= y1; ++y)
        {
            for (Int32 x = x0; x <= x1; ++x)
            {
                const Float u = (static_cast<Float>(x - FACE_REGION_INSET) + 0.5f) / usable;
                const Float v = (static_cast<Float>(y - FACE_REGION_INSET) + 0.5f) / usable;
                const Float d = distance(u - cu, v - cv) * usable;
                Blend(x, y, color, std::clamp(0.5f - d, 0.0f, 1.0f) * opacity);
            }
        }
    }

    void Ellipse(const Float cu, const Float cv, const Float rx, const Float ry, const Rgb &color,
                 const Float opacity = 1.0f)
    {
        DrawShape(cu, cv, std::max(rx, ry), color, opacity,
                  [rx, ry](const Float du, const Float dv)
                  {
                      const Float k = std::sqrt((du * du) / (rx * rx) + (dv * dv) / (ry * ry));
                      return (k - 1.0f) * std::min(rx, ry);
                  });
    }

    void Arc(const Float cu, const Float cv, const Float rx, const Float ry, const Float width,
             const Bool lower, const Rgb &color)
    {
        DrawShape(cu, cv, std::max(rx, ry) + width, color, 1.0f,
                  [rx, ry, width, lower](const Float du, const Float dv)
                  {
                      const Float k = std::sqrt((du * du) / (rx * rx) + (dv * dv) / (ry * ry));
                      const Float ring = std::fabs((k - 1.0f) * std::min(rx, ry)) - width * 0.5f;
                      const Bool inside_half = lower ? dv >= 0.0f : dv <= 0.0f;
                      return inside_half ? ring : 1.0f;
                  });
    }

    void Line(const Float u0, const Float v0, const Float u1, const Float v1, const Float width,
              const Rgb &color)
    {
        const Float cu = (u0 + u1) * 0.5f;
        const Float cv = (v0 + v1) * 0.5f;
        const Float extent = std::max(std::fabs(u1 - u0), std::fabs(v1 - v0)) * 0.5f + width;
        DrawShape(cu, cv, extent, color, 1.0f,
                  [=](const Float du, const Float dv)
                  {
                      const Float pu = du + cu - u0;
                      const Float pv = dv + cv - v0;
                      const Float bu = u1 - u0;
                      const Float bv = v1 - v0;
                      const Float t =
                          std::clamp((pu * bu + pv * bv) / (bu * bu + bv * bv), 0.0f, 1.0f);
                      const Float eu = pu - bu * t;
                      const Float ev = pv - bv * t;
                      return std::sqrt(eu * eu + ev * ev) - width * 0.5f;
                  });
    }

  private:
    TextureAtlas &atlas;
};

void FillRect(TextureAtlas &atlas, const Int32 x0, const Int32 y0, const Int32 size_x,
              const Int32 size_y, const Rgb &color)
{
    for (Int32 y = y0; y < y0 + size_y; ++y)
    {
        for (Int32 x = x0; x < x0 + size_x; ++x)
        {
            UInt8 *pixel = &atlas.rgba[(static_cast<size_t>(y) * atlas.width + x) * 4];
            pixel[0] = static_cast<UInt8>(color.r);
            pixel[1] = static_cast<UInt8>(color.g);
            pixel[2] = static_cast<UInt8>(color.b);
            pixel[3] = 255;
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
    set(ColorSlot::LENS, Rgb{28.0f, 30.0f, 38.0f});
    set(ColorSlot::WHITE, Rgb{240.0f, 234.0f, 220.0f});
    set(ColorSlot::DARK, Rgb{38.0f, 38.0f, 44.0f});
    set(ColorSlot::GOLD, Rgb{232.0f, 182.0f, 52.0f});
    set(ColorSlot::LEATHER, Rgb{96.0f, 62.0f, 38.0f});
    set(ColorSlot::EYE, ToRgb(config.eyeColor));
    return colors;
}

void DrawEye(FaceCanvas &canvas, const Float cu, const Float cv, const Rgb &iris,
             const Bool closed, const Rgb &line)
{
    if (closed)
    {
        canvas.Arc(cu, cv - 0.01f, 0.055f, 0.03f, 0.016f, true, line);
        return;
    }
    canvas.Ellipse(cu, cv, 0.068f, 0.08f, Rgb{250.0f, 250.0f, 248.0f});
    canvas.Ellipse(cu, cv + 0.008f, 0.046f, 0.054f, iris);
    canvas.Ellipse(cu, cv + 0.01f, 0.024f, 0.028f, Rgb{20.0f, 20.0f, 24.0f});
    canvas.Ellipse(cu + 0.016f, cv - 0.014f, 0.012f, 0.012f, Rgb{255.0f, 255.0f, 255.0f});
}

void DrawDefaultFace(TextureAtlas &atlas, const CharacterConfig &config)
{
    FaceCanvas canvas(atlas);
    const Rgb skin = ToRgb(config.skinColor);
    const Rgb brow = Shade(ToRgb(config.hairColor), 0.85f);
    const Rgb iris = ToRgb(config.eyeColor);
    const Rgb line = Shade(skin, 0.35f);
    const Rgb mouth = Rgb{120.0f, 40.0f, 45.0f};
    const Bool sleepy = config.face == FaceStyle::SLEEPY;
    const Bool surprised = config.face == FaceStyle::SURPRISED;

    for (const Float side : {-1.0f, 1.0f})
    {
        const Float eye_u = 0.5f + side * 0.21f;
        DrawEye(canvas, eye_u, 0.45f, iris, sleepy, line);
        const Float brow_v = surprised ? 0.3f : 0.34f;
        canvas.Line(eye_u - side * 0.06f, brow_v + 0.006f, eye_u + side * 0.06f, brow_v - 0.004f,
                    0.024f, brow);
        canvas.Ellipse(0.5f + side * 0.3f, 0.6f, 0.06f, 0.035f, Rgb{235.0f, 110.0f, 110.0f}, 0.22f);
    }
    canvas.Ellipse(0.5f, 0.57f, 0.022f, 0.014f, Shade(skin, 0.82f), 0.8f);

    switch (config.face)
    {
    case FaceStyle::HAPPY:
        canvas.Arc(0.5f, 0.64f, 0.1f, 0.075f, 0.022f, true, mouth);
        break;
    case FaceStyle::NEUTRAL:
        canvas.Line(0.43f, 0.71f, 0.57f, 0.71f, 0.022f, mouth);
        break;
    case FaceStyle::GRIN:
        canvas.DrawShape(0.5f, 0.68f, 0.14f, mouth, 1.0f,
                         [](const Float du, const Float dv)
                         {
                             const Float k = std::sqrt((du * du) / (0.12f * 0.12f) +
                                                       (dv * dv) / (0.09f * 0.09f));
                             const Float ellipse = (k - 1.0f) * 0.09f;
                             return std::max(ellipse, -dv);
                         });
        canvas.DrawShape(0.5f, 0.69f, 0.12f, Rgb{250.0f, 250.0f, 245.0f}, 1.0f,
                         [](const Float du, const Float dv)
                         {
                             const Float k = std::sqrt((du * du) / (0.1f * 0.1f) +
                                                       ((dv + 0.01f) * (dv + 0.01f)) / (0.06f * 0.06f));
                             return std::max((k - 1.0f) * 0.06f, std::max(-dv - 0.01f, dv - 0.012f));
                         });
        break;
    case FaceStyle::SURPRISED:
        canvas.Ellipse(0.5f, 0.71f, 0.045f, 0.055f, mouth);
        break;
    case FaceStyle::SLEEPY:
        canvas.Arc(0.5f, 0.68f, 0.05f, 0.03f, 0.02f, true, mouth);
        break;
    }
}

void BlendPhoto(TextureAtlas &atlas, const FacePhoto &photo)
{
    const Int32 usable = FACE_REGION_SIZE - FACE_REGION_INSET * 2;
    for (Int32 y = 0; y < usable; ++y)
    {
        for (Int32 x = 0; x < usable; ++x)
        {
            const Float fx = (static_cast<Float>(x) + 0.5f) / usable * photo.width - 0.5f;
            const Float fy = (static_cast<Float>(y) + 0.5f) / usable * photo.height - 0.5f;
            const Int32 x0 = std::clamp(static_cast<Int32>(std::floor(fx)), 0, photo.width - 1);
            const Int32 y0 = std::clamp(static_cast<Int32>(std::floor(fy)), 0, photo.height - 1);
            const Int32 x1 = std::min(x0 + 1, photo.width - 1);
            const Int32 y1 = std::min(y0 + 1, photo.height - 1);
            const Float tx = std::clamp(fx - static_cast<Float>(x0), 0.0f, 1.0f);
            const Float ty = std::clamp(fy - static_cast<Float>(y0), 0.0f, 1.0f);
            Float sample[4];
            for (Int32 c = 0; c < 4; ++c)
            {
                auto at = [&photo, c](const Int32 px, const Int32 py)
                { return static_cast<Float>(photo.rgba[(static_cast<size_t>(py) * photo.width + px) * 4 + c]); };
                const Float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
                const Float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
                sample[c] = top + (bottom - top) * ty;
            }
            const Float alpha = sample[3] / 255.0f;
            UInt8 *pixel = &atlas.rgba[(static_cast<size_t>(y + FACE_REGION_INSET) * atlas.width +
                                        x + FACE_REGION_INSET) * 4];
            for (Int32 c = 0; c < 3; ++c)
            {
                pixel[c] = static_cast<UInt8>(
                    std::clamp(pixel[c] + (sample[c] - pixel[c]) * alpha, 0.0f, 255.0f)
                );
            }
        }
    }
}

// Turns the face region into a low resolution, 15 bit, ordered dithered texture.
void PixelateFaceRegion(TextureAtlas &atlas)
{
    for (Int32 block_y = 0; block_y < FACE_REGION_SIZE; block_y += FACE_PIXEL_SIZE)
    {
        for (Int32 block_x = 0; block_x < FACE_REGION_SIZE; block_x += FACE_PIXEL_SIZE)
        {
            Rgb sum{0.0f, 0.0f, 0.0f};
            for (Int32 y = block_y; y < block_y + FACE_PIXEL_SIZE; ++y)
            {
                for (Int32 x = block_x; x < block_x + FACE_PIXEL_SIZE; ++x)
                {
                    const UInt8 *pixel =
                        &atlas.rgba[(static_cast<size_t>(y) * atlas.width + x) * 4];
                    sum.r += pixel[0];
                    sum.g += pixel[1];
                    sum.b += pixel[2];
                }
            }
            const Float count = static_cast<Float>(FACE_PIXEL_SIZE * FACE_PIXEL_SIZE);
            const Int32 dither_x = (block_x / FACE_PIXEL_SIZE) % 4;
            const Int32 dither_y = (block_y / FACE_PIXEL_SIZE) % 4;
            const Float threshold = (BAYER_4X4[dither_y][dither_x] + 0.5f) / 16.0f - 0.5f;
            const Rgb color =
                QuantizeColor(Rgb{sum.r / count, sum.g / count, sum.b / count}, threshold);
            FillRect(atlas, block_x, block_y, FACE_PIXEL_SIZE, FACE_PIXEL_SIZE, color);
        }
    }
}
} // namespace

TextureAtlas BuildTextureAtlas(const CharacterConfig &config, const FacePhoto *photo)
{
    TextureAtlas atlas;
    atlas.rgba.assign(static_cast<size_t>(atlas.width) * atlas.height * 4, 255);
    FillRect(atlas, 0, 0, atlas.width, atlas.height, Rgb{128.0f, 128.0f, 128.0f});

    const auto colors = GetSlotColors(config);
    for (size_t slot = 0; slot < colors.size(); ++slot)
    {
        const Int32 column = static_cast<Int32>(slot) % PALETTE_COLUMNS;
        const Int32 row = static_cast<Int32>(slot) / PALETTE_COLUMNS;
        FillRect(atlas, PALETTE_ORIGIN_X + column * PALETTE_CELL_SIZE, row * PALETTE_CELL_SIZE,
                 PALETTE_CELL_SIZE, PALETTE_CELL_SIZE, QuantizeColor(colors[slot]));
    }

    FillRect(atlas, 0, 0, FACE_REGION_SIZE, FACE_REGION_SIZE, ToRgb(config.skinColor));
    const Bool use_photo = config.usePhotoFace && photo != nullptr && photo->width > 0 &&
                           photo->height > 0 &&
                           photo->rgba.size() >= static_cast<size_t>(photo->width) * photo->height * 4;
    if (use_photo)
    {
        BlendPhoto(atlas, *photo);
    }
    else
    {
        DrawDefaultFace(atlas, config);
    }
    PixelateFaceRegion(atlas);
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
