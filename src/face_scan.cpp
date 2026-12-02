#include "face_scan.h"

#include "compiled/warning_off.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "compiled/warning_on.h"

namespace
{
// Guide ellipse of the web face capture (face-capture.js): the face is scaled to fill it.
constexpr Float GUIDE_CENTER_V = 0.52f;
constexpr Float GUIDE_RADIUS_V = 0.47f;
constexpr Float GUIDE_RADIUS_U = 0.4f;
constexpr size_t MIN_SKIN_SAMPLES = 40;
// Where the default 0.14 edge feather of the capture mask drops below half opacity.
constexpr Float GUIDE_OPAQUE_FRACTION = 0.93f;
// A typical jaw is narrower than the guide ellipse at the same height.
constexpr Float TYPICAL_JAW_FRACTION = 0.85f;

struct PhotoPixel
{
    Float luma = 0.0f;
    Float blue = 0.0f;
    Float red = 0.0f;
    Float alpha = 0.0f;
};

struct SkinTone
{
    Float luma = 0.0f;
    Float blue = 0.0f;
    Float red = 0.0f;
};

class PhotoScanner final
{
  public:
    explicit PhotoScanner(const FacePhoto &photo) : width(photo.width), height(photo.height)
    {
        pixels.resize(static_cast<size_t>(width) * height);
        for (size_t i = 0; i < pixels.size(); ++i)
        {
            const Float r = photo.rgba[i * 4];
            const Float g = photo.rgba[i * 4 + 1];
            const Float b = photo.rgba[i * 4 + 2];
            PhotoPixel &pixel = pixels[i];
            pixel.luma = 0.299f * r + 0.587f * g + 0.114f * b;
            pixel.blue = 128.0f - 0.1687f * r - 0.3313f * g + 0.5f * b;
            pixel.red = 128.0f + 0.5f * r - 0.4187f * g - 0.0813f * b;
            pixel.alpha = photo.rgba[i * 4 + 3] / 255.0f;
        }
    }

    Int32 ToX(const Float u) const
    {
        return std::clamp(static_cast<Int32>(u * width), 0, width - 1);
    }

    Int32 ToY(const Float v) const
    {
        return std::clamp(static_cast<Int32>(v * height), 0, height - 1);
    }

    Float ToU(const Int32 x) const
    {
        return (static_cast<Float>(x) + 0.5f) / width;
    }

    Float ToV(const Int32 y) const
    {
        return (static_cast<Float>(y) + 0.5f) / height;
    }

    const PhotoPixel &At(const Int32 x, const Int32 y) const
    {
        return pixels[static_cast<size_t>(y) * width + x];
    }

    // Median skin tone of the cheeks and the nose bridge (the forehead is often under hair).
    Bool SampleSkin()
    {
        static const std::vector<std::array<Float, 2>> FRONT_PATCHES = {
            {0.3f, 0.6f}, {0.7f, 0.6f}, {0.5f, 0.52f}, {0.38f, 0.63f}, {0.62f, 0.63f}
        };
        return SampleSkin(FRONT_PATCHES);
    }

    // Median skin tone of 13x13 pixel patches centred on the given (u, v) points.
    Bool SampleSkin(const std::vector<std::array<Float, 2>> &patches)
    {
        std::vector<Float> lumas;
        std::vector<Float> blues;
        std::vector<Float> reds;
        for (const auto &patch : patches)
        {
            const Int32 cx = ToX(patch[0]);
            const Int32 cy = ToY(patch[1]);
            for (Int32 y = cy - 6; y <= cy + 6; ++y)
            {
                for (Int32 x = cx - 6; x <= cx + 6; ++x)
                {
                    if (x < 0 || y < 0 || x >= width || y >= height || At(x, y).alpha < 0.8f)
                    {
                        continue;
                    }
                    lumas.push_back(At(x, y).luma);
                    blues.push_back(At(x, y).blue);
                    reds.push_back(At(x, y).red);
                }
            }
        }
        if (lumas.size() < MIN_SKIN_SAMPLES)
        {
            return false;
        }
        auto median = [](std::vector<Float> &values)
        {
            const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
            std::nth_element(values.begin(), middle, values.end());
            return *middle;
        };
        skin.luma = median(lumas);
        skin.blue = median(blues);
        skin.red = median(reds);
        return skin.luma > 20.0f;
    }

    Bool IsSkin(const Int32 x, const Int32 y) const
    {
        const PhotoPixel &pixel = At(x, y);
        return pixel.alpha > 0.5f && std::fabs(pixel.blue - skin.blue) < 13.0f &&
               std::fabs(pixel.red - skin.red) < 13.0f && pixel.luma > skin.luma * 0.55f &&
               pixel.luma < skin.luma * 1.5f;
    }

    // How much darker than the skin a pixel is, 0 (skin or brighter) to 1 (black).
    Float Darkness(const Int32 x, const Int32 y) const
    {
        const PhotoPixel &pixel = At(x, y);
        if (pixel.alpha < 0.5f)
        {
            return 0.0f;
        }
        return std::clamp((skin.luma - pixel.luma) / skin.luma, 0.0f, 1.0f);
    }

    // Lip likelihood: redder and darker than the skin.
    Float LipScore(const Int32 x, const Int32 y) const
    {
        const PhotoPixel &pixel = At(x, y);
        if (pixel.alpha < 0.5f)
        {
            return 0.0f;
        }
        return std::max(0.0f, pixel.red - skin.red) / 20.0f + Darkness(x, y) * 0.5f;
    }

    template <typename TScore>
    Float RowMean(const Int32 y, const Float u0, const Float u1, TScore score) const
    {
        Float total = 0.0f;
        Int32 count = 0;
        for (Int32 x = ToX(u0); x <= ToX(u1); ++x)
        {
            total += score(x, y);
            ++count;
        }
        return count > 0 ? total / count : 0.0f;
    }

    // Row (as v) in [v0, v1] with the highest score; returns false when the peak is below
    // min_peak.
    template <typename TRowScore>
    Bool FindPeakRow(const Float v0, const Float v1, const Float min_peak, TRowScore row_score,
                     Float &peak_v) const
    {
        Float best = -1.0f;
        Int32 best_y = -1;
        for (Int32 y = ToY(v0); y <= ToY(v1); ++y)
        {
            // Smooth over three rows so a single noisy row does not win.
            Float score = 0.0f;
            for (Int32 dy = -1; dy <= 1; ++dy)
            {
                score += row_score(std::clamp(y + dy, 0, height - 1));
            }
            if (score > best)
            {
                best = score;
                best_y = y;
            }
        }
        if (best_y < 0 || best / 3.0f < min_peak)
        {
            return false;
        }
        peak_v = ToV(best_y);
        return true;
    }

    // Average half width (in u) of the skin region around v, scanning outward from u = 0.5 +-
    // start_offset until a run of non skin pixels. Returns a negative value if nothing was found.
    Float SkinHalfWidth(const Float v, const Float start_offset) const
    {
        Float total = 0.0f;
        Int32 rows = 0;
        for (Int32 y = ToY(v - 0.02f); y <= ToY(v + 0.02f); ++y)
        {
            Float extents[2] = {-1.0f, -1.0f};
            for (Int32 side = 0; side < 2; ++side)
            {
                const Int32 direction = side == 0 ? 1 : -1;
                Int32 x = ToX(0.5f + direction * start_offset);
                if (!IsSkin(x, y))
                {
                    break;
                }
                Int32 last_skin = x;
                Int32 misses = 0;
                for (; x >= 0 && x < width && misses < 4; x += direction)
                {
                    if (IsSkin(x, y))
                    {
                        last_skin = x;
                        misses = 0;
                    }
                    else
                    {
                        ++misses;
                    }
                }
                extents[side] = std::fabs(ToU(last_skin) - 0.5f);
            }
            if (extents[0] > 0.0f && extents[1] > 0.0f)
            {
                total += (extents[0] + extents[1]) * 0.5f;
                ++rows;
            }
        }
        return rows > 0 ? total / rows : -1.0f;
    }

    // Weighted centre of the darkest pixels in a window; false if the window has no dark feature.
    Bool FindDarkCenter(const Float u0, const Float u1, const Float v0, const Float v1, Float &u,
                        Float &v) const
    {
        Float peak = 0.0f;
        for (Int32 y = ToY(v0); y <= ToY(v1); ++y)
        {
            for (Int32 x = ToX(u0); x <= ToX(u1); ++x)
            {
                peak = std::max(peak, Darkness(x, y));
            }
        }
        if (peak < 0.15f)
        {
            return false;
        }
        Float total = 0.0f;
        Float sum_u = 0.0f;
        Float sum_v = 0.0f;
        for (Int32 y = ToY(v0); y <= ToY(v1); ++y)
        {
            for (Int32 x = ToX(u0); x <= ToX(u1); ++x)
            {
                const Float weight = std::max(0.0f, Darkness(x, y) - peak * 0.6f);
                total += weight * weight;
                sum_u += ToU(x) * weight * weight;
                sum_v += ToV(y) * weight * weight;
            }
        }
        if (total <= 0.0f)
        {
            return false;
        }
        u = sum_u / total;
        v = sum_v / total;
        return true;
    }

    // Distance from u = 0.5 to the outermost pixel in row y (within +-max_offset) whose score
    // reaches threshold.
    template <typename TScore>
    Float FeatureHalfWidth(const Int32 y, const Float max_offset, const Float threshold,
                           TScore score) const
    {
        Float half = 0.0f;
        for (Int32 x = ToX(0.5f - max_offset); x <= ToX(0.5f + max_offset); ++x)
        {
            if (score(x, y) >= threshold)
            {
                half = std::max(half, std::fabs(ToU(x) - 0.5f));
            }
        }
        return half;
    }

    Int32 width;
    Int32 height;
    std::vector<PhotoPixel> pixels;
    SkinTone skin;
};

Float GuideHalfWidth(const Float v)
{
    const Float t = (v - GUIDE_CENTER_V) / GUIDE_RADIUS_V;
    return GUIDE_RADIUS_U * std::sqrt(std::max(0.05f, 1.0f - t * t));
}
} // namespace

FaceShape ScanFacePhoto(const FacePhoto &photo)
{
    FaceShape shape;
    if (photo.width < 32 || photo.height < 32 ||
        photo.rgba.size() < static_cast<size_t>(photo.width) * photo.height * 4)
    {
        return shape;
    }
    PhotoScanner scanner(photo);
    if (!scanner.SampleSkin())
    {
        return shape;
    }
    const auto darkness = [&scanner](const Int32 x, const Int32 y)
    { return scanner.Darkness(x, y); };
    const auto lip = [&scanner](const Int32 x, const Int32 y) { return scanner.LipScore(x, y); };

    // Eyes: darkest blob on each side of the eye guide line, inside the face so hair and
    // background beside a narrow face are not mistaken for eyes.
    const Float face_half = scanner.SkinHalfWidth(0.56f, 0.16f);
    const Float eye_reach = face_half > 0.0f ? std::clamp(face_half * 0.85f, 0.2f, 0.38f) : 0.36f;
    Float left_u = 0.0f;
    Float left_v = 0.0f;
    Float right_u = 0.0f;
    Float right_v = 0.0f;
    if (scanner.FindDarkCenter(0.5f - eye_reach, 0.44f, 0.395f, 0.52f, left_u, left_v) &&
        scanner.FindDarkCenter(0.56f, 0.5f + eye_reach, 0.395f, 0.52f, right_u, right_v))
    {
        shape.eyeV = std::clamp((left_v + right_v) * 0.5f, 0.39f, 0.52f);
        shape.eyeHalfSpacing = std::clamp((right_u - left_u) * 0.5f, 0.15f, 0.27f);
    }
    const Float eye_left = 0.5f - shape.eyeHalfSpacing;
    const Float eye_right = 0.5f + shape.eyeHalfSpacing;

    // Brows: darkest band above the eyes.
    shape.browV = shape.eyeV - 0.11f;
    scanner.FindPeakRow(
        shape.eyeV - 0.15f, shape.eyeV - 0.05f, 0.12f,
        [&](const Int32 y)
        {
            return (scanner.RowMean(y, eye_left - 0.06f, eye_left + 0.06f, darkness) +
                    scanner.RowMean(y, eye_right - 0.06f, eye_right + 0.06f, darkness)) *
                   0.5f;
        },
        shape.browV
    );
    shape.browV = std::clamp(shape.browV, shape.eyeV - 0.16f, shape.eyeV - 0.06f);

    // Mouth first: lips are the reddest band below the eyes, which nostrils are not.
    shape.mouthV = std::clamp(shape.eyeV + 0.24f, 0.62f, 0.8f);
    if (scanner.FindPeakRow(
            shape.eyeV + 0.13f, 0.86f, 0.1f,
            [&](const Int32 y) { return scanner.RowMean(y, 0.42f, 0.58f, lip); }, shape.mouthV
        ))
    {
        const Int32 row = scanner.ToY(shape.mouthV);
        const Float peak = scanner.RowMean(row, 0.45f, 0.55f, lip);
        shape.mouthHalfWidth = std::clamp(
            scanner.FeatureHalfWidth(row, 0.18f, std::max(0.1f, peak * 0.45f), lip), 0.06f, 0.16f
        );
    }
    shape.mouthV = std::clamp(shape.mouthV, shape.eyeV + 0.13f, 0.86f);

    // Nose base: the nostril shadow between the eyes and the mouth.
    const Float nose_bottom = std::max(shape.eyeV + 0.08f, shape.mouthV - 0.045f);
    shape.noseV = std::min(shape.eyeV + 0.12f, nose_bottom);
    if (scanner.FindPeakRow(
            shape.eyeV + 0.07f, nose_bottom, 0.08f,
            [&](const Int32 y) { return scanner.RowMean(y, 0.45f, 0.55f, darkness); }, shape.noseV
        ))
    {
        const Int32 row = scanner.ToY(shape.noseV);
        const Float peak = scanner.RowMean(row, 0.45f, 0.55f, darkness);
        shape.noseHalfWidth = std::clamp(
            scanner.FeatureHalfWidth(row, 0.13f, std::max(0.08f, peak * 0.6f), darkness) + 0.012f,
            0.045f, 0.095f
        );
    }
    shape.noseV = std::clamp(shape.noseV, shape.eyeV + 0.07f, shape.eyeV + 0.19f);
    shape.mouthV = std::max(shape.mouthV, shape.noseV + 0.05f);

    // Chin: walk down the centre line until the skin ends or falls into the shadow under the jaw.
    shape.chinV = std::min(0.96f, shape.mouthV + 0.22f);
    for (Int32 y = scanner.ToY(shape.mouthV + 0.08f); y < photo.height; ++y)
    {
        Int32 skin = 0;
        Float luma = 0.0f;
        Int32 count = 0;
        for (Int32 x = scanner.ToX(0.47f); x <= scanner.ToX(0.53f); ++x)
        {
            skin += scanner.IsSkin(x, y) ? 1 : 0;
            luma += scanner.At(x, y).luma;
            ++count;
        }
        if (skin * 2 < count || luma / count < scanner.skin.luma * 0.72f)
        {
            shape.chinV = scanner.ToV(y) - 0.01f;
            break;
        }
    }
    shape.chinV = std::clamp(shape.chinV, shape.mouthV + 0.12f, 0.96f);

    // Skull widths relative to a face that fills the capture guide ellipse.
    const Float forehead_v = shape.browV - 0.08f;
    const Float cheek_v = (shape.eyeV + shape.noseV) * 0.5f + 0.03f;
    const Float jaw_v = (shape.mouthV + shape.chinV) * 0.5f;
    const Float forehead = scanner.SkinHalfWidth(forehead_v, 0.0f);
    const Float cheek = scanner.SkinHalfWidth(cheek_v, 0.16f);
    const Float jaw = scanner.SkinHalfWidth(jaw_v, 0.12f);
    const FaceShape defaults;
    if (forehead > 0.0f)
    {
        const Float ratio = forehead / (GuideHalfWidth(forehead_v) * GUIDE_OPAQUE_FRACTION);
        shape.foreheadWidth =
            std::min(1.0f, defaults.foreheadWidth * std::clamp(ratio, 0.88f, 1.04f));
    }
    if (cheek > 0.0f)
    {
        const Float ratio = cheek / (GuideHalfWidth(cheek_v) * GUIDE_OPAQUE_FRACTION);
        shape.cheekWidth = std::clamp(ratio, 0.85f, 1.02f);
    }
    if (jaw > 0.0f)
    {
        const Float reference =
            GuideHalfWidth(jaw_v) * GUIDE_OPAQUE_FRACTION * TYPICAL_JAW_FRACTION;
        const Float jaw_ratio = std::clamp(jaw / reference, 0.8f, 1.12f);
        shape.jawWidth = defaults.jawWidth * jaw_ratio;
        shape.chinWidth = defaults.chinWidth * std::clamp(jaw_ratio, 0.85f, 1.15f);
    }

    // Depths cannot be seen in a front photo; they come from the side views (ApplySideViews).
    return shape;
}

void ClipPhotoToFace(FacePhoto &photo, const FaceShape &shape)
{
    if (photo.width < 32 || photo.height < 32 ||
        photo.rgba.size() < static_cast<size_t>(photo.width) * photo.height * 4)
    {
        return;
    }
    PhotoScanner scanner(photo);
    if (!scanner.SampleSkin())
    {
        return;
    }

    // Face edge per row, found by walking in from the sides to the first run of skin, so the
    // eyes, brows and mouth inside the face never cut it short.
    constexpr Int32 SKIN_RUN = 3;
    std::vector<Float> half_widths(static_cast<size_t>(photo.height), 0.0f);
    Int32 face_rows = 0;
    const Int32 top = scanner.ToY(0.06f);
    const Int32 bottom = scanner.ToY(shape.chinV + 0.015f);
    for (Int32 y = top; y <= bottom; ++y)
    {
        Float extents[2] = {-1.0f, -1.0f};
        for (Int32 side = 0; side < 2; ++side)
        {
            const Int32 direction = side == 0 ? 1 : -1;
            Int32 run = 0;
            for (Int32 x = side == 0 ? 0 : photo.width - 1; x >= 0 && x < photo.width;
                 x += direction)
            {
                if (std::fabs(scanner.ToU(x) - 0.5f) < 0.02f)
                {
                    break;
                }
                run = scanner.IsSkin(x, y) ? run + 1 : 0;
                if (run == SKIN_RUN)
                {
                    extents[side] = std::fabs(scanner.ToU(x - direction * (SKIN_RUN - 1)) - 0.5f);
                    break;
                }
            }
        }
        if (extents[0] > 0.0f && extents[1] > 0.0f)
        {
            half_widths[static_cast<size_t>(y)] = (extents[0] + extents[1]) * 0.5f;
            ++face_rows;
        }
    }
    if (face_rows < (bottom - top) / 3)
    {
        return;
    }

    // Median over five rows removes single row noise from the outline.
    std::vector<Float> smoothed(half_widths.size(), 0.0f);
    for (Int32 y = 0; y < photo.height; ++y)
    {
        std::array<Float, 5> window{};
        for (Int32 i = 0; i < 5; ++i)
        {
            window[static_cast<size_t>(i)] =
                half_widths[static_cast<size_t>(std::clamp(y + i - 2, 0, photo.height - 1))];
        }
        std::nth_element(window.begin(), window.begin() + 2, window.end());
        smoothed[static_cast<size_t>(y)] = window[2];
    }

    constexpr Float FEATHER = 0.025f;
    for (Int32 y = 0; y < photo.height; ++y)
    {
        const Float half = smoothed[static_cast<size_t>(y)];
        for (Int32 x = 0; x < photo.width; ++x)
        {
            const Float inside = (half - std::fabs(scanner.ToU(x) - 0.5f)) / FEATHER + 0.5f;
            const Float t = half > 0.0f ? std::clamp(inside, 0.0f, 1.0f) : 0.0f;
            UInt8 &alpha = photo.rgba[(static_cast<size_t>(y) * photo.width + x) * 4 + 3];
            alpha = static_cast<UInt8>(std::lround(alpha * t * t * (3.0f - 2.0f * t)));
        }
    }
}

namespace
{
constexpr Float PROFILE_UNIT_V = PROFILE_MOUTH_V - PROFILE_EYE_V;
// Pixels in front of the face (the right edge of a side view) show the background.
constexpr Float BACKGROUND_STRIP_U = 0.93f;
// A background whose colour varies less than this (per channel standard deviation) is plain
// enough to trace the whole head outline against it.
constexpr Float PLAIN_BACKGROUND_DEVIATION = 18.0f;
constexpr Int32 OUTLINE_RUN = 3;

Float ProfileRowT(const Int32 row)
{
    return PROFILE_T0 + static_cast<Float>(row) * PROFILE_DT;
}

Int32 ProfileRow(const Float t)
{
    return std::clamp(static_cast<Int32>(std::lround((t - PROFILE_T0) / PROFILE_DT)), 0,
                      PROFILE_ROWS - 1);
}

// Tells the head (face, hair, ears) apart from the background of a side view.
class ProfileSegmenter final
{
  public:
    explicit ProfileSegmenter(const FacePhoto &photo) : photo(photo), scanner(photo)
    {
        Float sum[3] = {};
        Float sum_sq[3] = {};
        Int32 count = 0;
        for (Int32 y = 0; y < photo.height; ++y)
        {
            for (Int32 x = scanner.ToX(BACKGROUND_STRIP_U); x < photo.width; ++x)
            {
                const UInt8 *pixel = Pixel(x, y);
                if (pixel[3] < 128)
                {
                    continue;
                }
                for (Int32 c = 0; c < 3; ++c)
                {
                    sum[c] += pixel[c];
                    sum_sq[c] += static_cast<Float>(pixel[c]) * pixel[c];
                }
                ++count;
            }
        }
        if (count > photo.height)
        {
            Float deviation = 0.0f;
            for (Int32 c = 0; c < 3; ++c)
            {
                background[c] = sum[c] / count;
                deviation += std::sqrt(std::max(0.0f, sum_sq[c] / count - background[c] * background[c]));
            }
            deviation /= 3.0f;
            plain = deviation < PLAIN_BACKGROUND_DEVIATION;
            threshold = std::max(40.0f, deviation * 4.0f);
        }
        // Cheek patches between the ear and the nose, for photos on a busy background.
        hasSkin = scanner.SampleSkin({{0.55f, 0.58f}, {0.6f, 0.62f}, {0.5f, 0.62f}, {0.58f, 0.52f}});
    }

    Bool IsHead(const Int32 x, const Int32 y) const
    {
        const UInt8 *pixel = Pixel(x, y);
        if (pixel[3] < 128)
        {
            return false;
        }
        if (plain)
        {
            Float distance = 0.0f;
            for (Int32 c = 0; c < 3; ++c)
            {
                const Float d = pixel[c] - background[c];
                distance += d * d;
            }
            return std::sqrt(distance) > threshold;
        }
        return hasSkin && (scanner.IsSkin(x, y) || scanner.LipScore(x, y) > 0.6f);
    }

    // Outermost head pixel of row y, walking in from the right (front) or the left (back) to
    // the first run of head pixels. Returns -1 when the row has none.
    Int32 Edge(const Int32 y, const Bool from_front) const
    {
        const Int32 direction = from_front ? -1 : 1;
        Int32 run = 0;
        for (Int32 x = from_front ? photo.width - 1 : 0; x >= 0 && x < photo.width; x += direction)
        {
            run = IsHead(x, y) ? run + 1 : 0;
            if (run == OUTLINE_RUN)
            {
                return x - direction * (OUTLINE_RUN - 1);
            }
        }
        return -1;
    }

    Bool CanUse() const
    {
        return plain || hasSkin;
    }

    Bool IsPlain() const
    {
        return plain;
    }

  private:
    const UInt8 *Pixel(const Int32 x, const Int32 y) const
    {
        return &photo.rgba[(static_cast<size_t>(y) * photo.width + x) * 4];
    }

    const FacePhoto &photo;
    PhotoScanner scanner;
    Float background[3] = {};
    Float threshold = 40.0f;
    Bool plain = false;
    Bool hasSkin = false;
};

// Median over five rows, so a stray row (an eyelash, a hair) does not make a feature.
void SmoothProfile(Float values[PROFILE_ROWS], const Bool valid[PROFILE_ROWS])
{
    Float smoothed[PROFILE_ROWS];
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        smoothed[i] = values[i];
        if (!valid[i])
        {
            continue;
        }
        Float window[5];
        Int32 count = 0;
        for (Int32 j = std::max(0, i - 2); j <= std::min(PROFILE_ROWS - 1, i + 2); ++j)
        {
            if (valid[j])
            {
                window[count++] = values[j];
            }
        }
        std::nth_element(window, window + count / 2, window + count);
        smoothed[i] = window[count / 2];
    }
    std::copy(smoothed, smoothed + PROFILE_ROWS, values);
}

// Row with the largest (or smallest) front position in [t0, t1]; -1 if no row there is known.
Int32 FindExtreme(const FaceProfile &profile, const Float t0, const Float t1, const Bool largest)
{
    Int32 best = -1;
    for (Int32 i = ProfileRow(t0); i <= ProfileRow(t1); ++i)
    {
        if (!profile.hasFront[i])
        {
            continue;
        }
        if (best < 0 || (largest ? profile.front[i] > profile.front[best]
                                 : profile.front[i] < profile.front[best]))
        {
            best = i;
        }
    }
    return best;
}
} // namespace

Bool ScanFaceProfile(const FacePhoto &photo, FaceProfile &profile)
{
    profile = FaceProfile{};
    if (photo.width < 32 || photo.height < 32 ||
        photo.rgba.size() < static_cast<size_t>(photo.width) * photo.height * 4)
    {
        return false;
    }
    const ProfileSegmenter segmenter(photo);
    if (!segmenter.CanUse())
    {
        return false;
    }
    const Float unit_x = PROFILE_UNIT_V * photo.height / photo.width;
    Int32 front_rows = 0;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float v = PROFILE_EYE_V + ProfileRowT(i) * PROFILE_UNIT_V;
        const Int32 y = static_cast<Int32>(v * photo.height);
        if (y < 0 || y >= photo.height)
        {
            continue;
        }
        const Int32 front = segmenter.Edge(y, true);
        // A head that reaches the right edge of the photo is cut off; its outline is unknown.
        if (front > 0 && front < photo.width - 2)
        {
            profile.front[i] = ((front + 0.5f) / photo.width - 0.5f) / unit_x;
            profile.hasFront[i] = true;
            ++front_rows;
        }
        if (segmenter.IsPlain())
        {
            const Int32 back = segmenter.Edge(y, false);
            if (back > 1 && back < front)
            {
                profile.back[i] = ((back + 0.5f) / photo.width - 0.5f) / unit_x;
                profile.hasBack[i] = true;
            }
        }
    }
    if (front_rows < PROFILE_ROWS / 2)
    {
        return false;
    }
    SmoothProfile(profile.front, profile.hasFront);
    SmoothProfile(profile.back, profile.hasBack);
    return true;
}

ProfileFeatures ExtractProfileFeatures(const FaceProfile &profile)
{
    ProfileFeatures features;
    const Int32 nose = FindExtreme(profile, 0.15f, 1.0f, true);
    const Int32 brow = FindExtreme(profile, -0.8f, -0.05f, true);
    if (nose < 0 || brow < 0)
    {
        return features;
    }
    const Int32 sellion = FindExtreme(profile, ProfileRowT(brow), ProfileRowT(nose), false);
    const Int32 subnasale =
        FindExtreme(profile, ProfileRowT(nose), std::min(ProfileRowT(nose) + 0.5f, 1.2f), false);
    if (sellion < 0 || subnasale < 0)
    {
        return features;
    }
    const Int32 lips = FindExtreme(profile, std::max(ProfileRowT(subnasale), 0.8f), 1.25f, true);

    // Chin: the most forward point below the lips, before the outline turns back under the jaw.
    Int32 chin = -1;
    for (Int32 i = ProfileRow(1.2f); i <= ProfileRow(1.95f); ++i)
    {
        if (!profile.hasFront[i])
        {
            continue;
        }
        if (chin < 0 || profile.front[i] > profile.front[chin])
        {
            chin = i;
        }
        else if (profile.front[i] < profile.front[chin] - 0.3f)
        {
            break;
        }
    }
    if (lips < 0 || chin < 0)
    {
        return features;
    }

    features.browT = ProfileRowT(brow);
    features.brow = profile.front[brow];
    features.sellion = profile.front[sellion];
    features.noseT = ProfileRowT(nose);
    features.noseTip = profile.front[nose];
    features.subnasaleT = ProfileRowT(subnasale);
    features.subnasale = profile.front[subnasale];
    features.lipsT = ProfileRowT(lips);
    features.lips = profile.front[lips];
    features.chinT = ProfileRowT(chin);
    features.chin = profile.front[chin];
    // A nose has to stand out of the face; anything else is not a face outline.
    features.valid = features.noseTip - features.sellion > 0.05f &&
                     features.noseTip - features.subnasale > 0.05f;

    // Head length: from the brow to the back of the skull, above the ears.
    Float back = 0.0f;
    Int32 back_rows = 0;
    for (Int32 i = ProfileRow(-1.0f); i <= ProfileRow(0.0f); ++i)
    {
        if (profile.hasBack[i])
        {
            back = back_rows == 0 ? profile.back[i] : std::min(back, profile.back[i]);
            ++back_rows;
        }
    }
    features.hasBack = back_rows >= 20;
    features.length = features.brow - back;
    return features;
}

namespace
{
// Nose tip forward of the line from the top of the nose to the lips.
Float NoseProjection(const ProfileFeatures &features)
{
    const Float span = std::max(features.lipsT, 0.5f);
    const Float t = std::clamp(features.noseT / span, 0.0f, 1.0f);
    return features.noseTip - (features.sellion + (features.lips - features.sellion) * t);
}
} // namespace

void ApplySideViews(FaceShape &shape, const std::vector<ProfileFeatures> &views,
                    const ProfileFeatures &base)
{
    shape.noseDepth = 1.0f;
    shape.browForward = 0.0f;
    shape.lipForward = 0.0f;
    shape.chinForward = 0.0f;
    shape.headLength = 1.0f;
    shape.sideViews = 0;
    if (!base.valid)
    {
        return;
    }
    Float nose = 0.0f;
    Float brow = 0.0f;
    Float lips = 0.0f;
    Float chin = 0.0f;
    Float length = 0.0f;
    Int32 lengths = 0;
    for (const ProfileFeatures &view : views)
    {
        if (!view.valid)
        {
            continue;
        }
        nose += NoseProjection(view);
        brow += view.brow - view.sellion;
        lips += view.lips - view.sellion;
        chin += view.chin - view.sellion;
        if (view.hasBack && base.hasBack)
        {
            length += view.length;
            ++lengths;
        }
        ++shape.sideViews;
    }
    if (shape.sideViews == 0)
    {
        return;
    }
    const Float n = static_cast<Float>(shape.sideViews);
    shape.noseDepth =
        std::clamp(nose / n / std::max(NoseProjection(base), 0.05f), 0.6f, 1.6f);
    shape.browForward = std::clamp(brow / n - (base.brow - base.sellion), -0.12f, 0.12f);
    shape.lipForward = std::clamp(lips / n - (base.lips - base.sellion), -0.2f, 0.2f);
    shape.chinForward = std::clamp(chin / n - (base.chin - base.sellion), -0.25f, 0.25f);
    if (lengths > 0 && base.length > 0.0f)
    {
        shape.headLength = std::clamp(length / lengths / base.length, 0.9f, 1.12f);
    }
}
