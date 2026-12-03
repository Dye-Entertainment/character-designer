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
    Float SkinHalfWidth(const Float v, const Float start_offset, const Float center_u = 0.5f) const
    {
        Float total = 0.0f;
        Int32 rows = 0;
        for (Int32 y = ToY(v - 0.02f); y <= ToY(v + 0.02f); ++y)
        {
            Float extents[2] = {-1.0f, -1.0f};
            for (Int32 side = 0; side < 2; ++side)
            {
                const Int32 direction = side == 0 ? 1 : -1;
                Int32 x = ToX(center_u + direction * start_offset);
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
                extents[side] = std::fabs(ToU(last_skin) - center_u);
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

Bool IsValidPhoto(const FacePhoto &photo)
{
    return photo.width >= 32 && photo.height >= 32 &&
           photo.rgba.size() >= static_cast<size_t>(photo.width) * photo.height * 4;
}

// A photo point in the face frame of `shape`: x across the face (u units), y down along it
// from the point between the eyes.
DotPoint ToFaceFrame(const FaceShape &shape, const Float u, const Float v)
{
    const Float c = std::cos(shape.eyeTilt);
    const Float s = std::sin(shape.eyeTilt);
    const Float du = u - shape.centerU;
    const Float dv = v - shape.eyeV;
    return DotPoint{c * du + s * dv, -s * du + c * dv};
}

// Typical ratio of the width of the face at the outside of the ears to the eye spacing.
constexpr Float TYPICAL_EAR_TO_EYE = 2.45f;

// The landmarks of a front photo from the dots placed in the face scan dialog.
void ApplyFrontDots(FaceShape &shape, const FrontDots &dots)
{
    const Float du = dots.rightEye.u - dots.leftEye.u;
    const Float dv = dots.rightEye.v - dots.leftEye.v;
    const Float half = std::clamp(0.5f * std::sqrt(du * du + dv * dv), 0.03f, 0.45f);
    shape.manualDots = true;
    shape.centerU = (dots.leftEye.u + dots.rightEye.u) * 0.5f;
    shape.eyeV = (dots.leftEye.v + dots.rightEye.v) * 0.5f;
    // A photo held upside down is not a tilt; past 35 degrees the dots are taken as level.
    const Float tilt = std::atan2(dv, std::fabs(du) > 1e-4f ? std::fabs(du) : 1e-4f);
    shape.eyeTilt = std::fabs(tilt) < 0.6f ? tilt : 0.0f;
    shape.eyeHalfSpacing = half;

    const Float scale = half / FaceShape{}.eyeHalfSpacing;
    const Float nose = ToFaceFrame(shape, dots.nose.u, dots.nose.v).v;
    const Float mouth = ToFaceFrame(shape, dots.mouth.u, dots.mouth.v).v;
    const Float chin = ToFaceFrame(shape, dots.chin.u, dots.chin.v).v;
    shape.noseV = shape.eyeV + std::max(nose, 0.15f * half);
    shape.mouthV = std::max(shape.eyeV + mouth, shape.noseV + 0.1f * half);
    shape.chinV = std::max(shape.eyeV + chin, shape.mouthV + 0.2f * half);
    shape.browV = shape.eyeV - 0.11f * scale;
    shape.noseHalfWidth = 0.065f * scale;
    shape.mouthHalfWidth = 0.1f * scale;

    const Float left = ToFaceFrame(shape, dots.leftEar.u, dots.leftEar.v).u;
    const Float right = ToFaceFrame(shape, dots.rightEar.u, dots.rightEar.v).u;
    shape.faceHalfWidth = std::clamp(std::fabs(right - left) * 0.5f, half * 1.2f, half * 4.0f);
    shape.cheekWidth = std::clamp(shape.faceHalfWidth / half / TYPICAL_EAR_TO_EYE, 0.86f, 1.08f);
}

// Finds the eyes, brows, mouth, nose and chin in a photo that follows the capture guide.
void DetectLandmarks(const PhotoScanner &scanner, FaceShape &shape)
{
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
        shape.centerU = std::clamp((left_u + right_u) * 0.5f, 0.45f, 0.55f);
    }
    const Float center = shape.centerU;
    const Float eye_left = center - shape.eyeHalfSpacing;
    const Float eye_right = center + shape.eyeHalfSpacing;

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
            [&](const Int32 y) { return scanner.RowMean(y, center - 0.08f, center + 0.08f, lip); },
            shape.mouthV
        ))
    {
        const Int32 row = scanner.ToY(shape.mouthV);
        const Float peak = scanner.RowMean(row, center - 0.05f, center + 0.05f, lip);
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
            [&](const Int32 y)
            { return scanner.RowMean(y, center - 0.05f, center + 0.05f, darkness); },
            shape.noseV
        ))
    {
        const Int32 row = scanner.ToY(shape.noseV);
        const Float peak = scanner.RowMean(row, center - 0.05f, center + 0.05f, darkness);
        shape.noseHalfWidth = std::clamp(
            scanner.FeatureHalfWidth(row, 0.13f, std::max(0.08f, peak * 0.6f), darkness) + 0.012f,
            0.045f, 0.095f
        );
    }
    shape.noseV = std::clamp(shape.noseV, shape.eyeV + 0.07f, shape.eyeV + 0.19f);
    shape.mouthV = std::max(shape.mouthV, shape.noseV + 0.05f);

    // Chin: walk down the centre line until the skin ends or falls into the shadow under the jaw.
    shape.chinV = std::min(0.96f, shape.mouthV + 0.22f);
    for (Int32 y = scanner.ToY(shape.mouthV + 0.08f); y < scanner.height; ++y)
    {
        Int32 skin = 0;
        Float luma = 0.0f;
        Int32 count = 0;
        for (Int32 x = scanner.ToX(center - 0.03f); x <= scanner.ToX(center + 0.03f); ++x)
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
}

// Skull widths relative to a typical face: one that fills the capture guide ellipse, or, with
// hand placed dots, one with the same eye spacing.
void MeasureWidths(const PhotoScanner &scanner, FaceShape &shape)
{
    const FaceShape defaults;
    const Float scale = shape.manualDots ? shape.eyeHalfSpacing / defaults.eyeHalfSpacing : 1.0f;
    auto reference = [&shape, &defaults, scale](const Float v)
    {
        const Float guide_v = shape.manualDots ? defaults.eyeV + (v - shape.eyeV) / scale : v;
        return GuideHalfWidth(guide_v) * GUIDE_OPAQUE_FRACTION * scale;
    };
    const Float forehead_v = shape.browV - 0.08f * scale;
    const Float cheek_v = (shape.eyeV + shape.noseV) * 0.5f + 0.03f * scale;
    const Float jaw_v = (shape.mouthV + shape.chinV) * 0.5f;
    const Float forehead = scanner.SkinHalfWidth(forehead_v, 0.0f, shape.centerU);
    const Float cheek = scanner.SkinHalfWidth(cheek_v, 0.16f * scale, shape.centerU);
    const Float jaw = scanner.SkinHalfWidth(jaw_v, 0.12f * scale, shape.centerU);
    if (forehead > 0.0f)
    {
        const Float ratio = forehead / reference(forehead_v);
        shape.foreheadWidth =
            std::min(1.0f, defaults.foreheadWidth * std::clamp(ratio, 0.88f, 1.04f));
    }
    // With dots the ears give the cheek width (ApplyFrontDots).
    if (cheek > 0.0f && !shape.manualDots)
    {
        shape.cheekWidth = std::clamp(cheek / reference(cheek_v), 0.85f, 1.02f);
        shape.faceHalfWidth = cheek;
    }
    if (jaw > 0.0f)
    {
        const Float jaw_ratio =
            std::clamp(jaw / (reference(jaw_v) * TYPICAL_JAW_FRACTION), 0.8f, 1.12f);
        shape.jawWidth = defaults.jawWidth * jaw_ratio;
        shape.chinWidth = defaults.chinWidth * std::clamp(jaw_ratio, 0.85f, 1.15f);
    }
}

Float SmoothStep01(const Float t)
{
    const Float x = std::clamp(t, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// 1 inside an ellipse of the face frame, fading to 0 over `feather` outside it.
Float FaceEllipse(const FaceShape &shape, const Float u, const Float v, const Float center_y,
                  const Float radius_x, const Float radius_y, const Float feather)
{
    const DotPoint p = ToFaceFrame(shape, u, v);
    const Float x = p.u / radius_x;
    const Float y = (p.v - center_y) / radius_y;
    const Float distance = (std::sqrt(x * x + y * y) - 1.0f) * std::min(radius_x, radius_y);
    return 1.0f - SmoothStep01(distance / feather + 0.5f);
}
} // namespace

FaceShape ScanFacePhoto(const FacePhoto &photo, const FrontDots &dots)
{
    FaceShape shape;
    if (!IsValidPhoto(photo))
    {
        return shape;
    }
    if (dots.set)
    {
        ApplyFrontDots(shape, dots);
    }
    PhotoScanner scanner(photo);
    Bool has_skin = false;
    if (dots.set)
    {
        // The cheeks below the eyes and the bridge of the nose.
        const Float h = shape.eyeHalfSpacing;
        const Float cheek_v = shape.eyeV + (shape.noseV - shape.eyeV) * 0.9f;
        const Float bridge_v = shape.eyeV + (shape.noseV - shape.eyeV) * 0.4f;
        has_skin = scanner.SampleSkin({{shape.centerU - h * 1.2f, cheek_v},
                                       {shape.centerU + h * 1.2f, cheek_v},
                                       {shape.centerU, bridge_v}});
    }
    else
    {
        has_skin = scanner.SampleSkin();
        if (!has_skin)
        {
            return shape;
        }
        DetectLandmarks(scanner, shape);
    }
    if (has_skin)
    {
        MeasureWidths(scanner, shape);
    }
    // Depths cannot be seen in a front photo; they come from the side views (ApplySideViews).
    return shape;
}

void ClipPhotoToFace(FacePhoto &photo, const FaceShape &shape)
{
    if (!IsValidPhoto(photo))
    {
        return;
    }
    PhotoScanner scanner(photo);
    const Bool has_skin = shape.manualDots
                              ? scanner.SampleSkin({{shape.centerU - shape.eyeHalfSpacing * 1.2f,
                                                     (shape.eyeV + shape.noseV) * 0.5f},
                                                    {shape.centerU + shape.eyeHalfSpacing * 1.2f,
                                                     (shape.eyeV + shape.noseV) * 0.5f}})
                              : scanner.SampleSkin();

    // Face edge per row, found by walking in from the sides to the first run of skin, so the
    // eyes, brows and mouth inside the face never cut it short.
    constexpr Int32 SKIN_RUN = 3;
    std::vector<Float> half_widths(static_cast<size_t>(photo.height), 0.0f);
    Int32 face_rows = 0;
    const Int32 top = scanner.ToY(0.06f);
    const Int32 bottom = scanner.ToY(shape.chinV + 0.015f);
    for (Int32 y = top; has_skin && y <= bottom; ++y)
    {
        Float extents[2] = {-1.0f, -1.0f};
        for (Int32 side = 0; side < 2; ++side)
        {
            const Int32 direction = side == 0 ? 1 : -1;
            Int32 run = 0;
            for (Int32 x = side == 0 ? 0 : photo.width - 1; x >= 0 && x < photo.width;
                 x += direction)
            {
                if (std::fabs(scanner.ToU(x) - shape.centerU) < 0.02f)
                {
                    break;
                }
                run = scanner.IsSkin(x, y) ? run + 1 : 0;
                if (run == SKIN_RUN)
                {
                    extents[side] =
                        std::fabs(scanner.ToU(x - direction * (SKIN_RUN - 1)) - shape.centerU);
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
    const Bool traced = has_skin && face_rows >= (bottom - top) / 3;

    // Median over five rows removes single row noise from the outline.
    std::vector<Float> smoothed(half_widths.size(), 0.0f);
    for (Int32 y = 0; traced && y < photo.height; ++y)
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

    // The middle of the face (brows, eyes, nose, mouth, chin) always stays, even where the
    // outline was not found (a beard, glasses, shadows or hair across the cheeks), so the
    // photo's eyes and mouth are always on the head. Without an outline the whole face oval
    // (as wide as the ears) is used instead.
    const Float h = shape.eyeHalfSpacing;
    const Float core_top = shape.browV - shape.eyeV - 0.25f * h;
    const Float core_bottom = shape.chinV - shape.eyeV - 0.05f * h;
    const Float core_rx = std::max(h * 1.55f, shape.mouthHalfWidth * 1.5f);
    const Float face_top = -(shape.mouthV - shape.eyeV) * 1.5f;
    const Float face_bottom = shape.chinV - shape.eyeV;
    const Float face_rx = std::max(shape.faceHalfWidth * 0.95f, core_rx);
    constexpr Float FEATHER = 0.025f;
    for (Int32 y = 0; y < photo.height; ++y)
    {
        const Float half = smoothed[static_cast<size_t>(y)];
        for (Int32 x = 0; x < photo.width; ++x)
        {
            const Float u = scanner.ToU(x);
            const Float v = scanner.ToV(y);
            Float keep = FaceEllipse(shape, u, v, (core_top + core_bottom) * 0.5f, core_rx,
                                     (core_bottom - core_top) * 0.5f, FEATHER * 1.5f);
            if (traced)
            {
                const Float inside = (half - std::fabs(u - shape.centerU)) / FEATHER + 0.5f;
                keep = std::max(keep, half > 0.0f ? SmoothStep01(inside) : 0.0f);
            }
            else
            {
                keep = std::max(keep, FaceEllipse(shape, u, v, (face_top + face_bottom) * 0.5f,
                                                  face_rx, (face_bottom - face_top) * 0.5f,
                                                  FEATHER * 2.0f));
            }
            UInt8 &alpha = photo.rgba[(static_cast<size_t>(y) * photo.width + x) * 4 + 3];
            alpha = static_cast<UInt8>(std::lround(alpha * keep));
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
    ProfileSegmenter(const FacePhoto &photo, const std::vector<std::array<Float, 2>> &cheeks)
        : photo(photo), scanner(photo)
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
        hasSkin = scanner.SampleSkin(cheeks);
        if (plain && !cheeks.empty())
        {
            FindHead(scanner.ToX(cheeks.front()[0]), scanner.ToY(cheeks.front()[1]));
        }
    }

    Bool IsHead(const Int32 x, const Int32 y) const
    {
        if (!head.empty())
        {
            return head[static_cast<size_t>(y) * photo.width + x] != 0;
        }
        return IsHeadColor(x, y);
    }

    Bool IsHeadColor(const Int32 x, const Int32 y) const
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

    // On a plain background the head is only what is joined to the cheek, so things that are
    // not background but not the head either (a picture frame, the border of a reference
    // sheet, a neighbouring head) are not taken for its outline.
    void FindHead(const Int32 seed_x, const Int32 seed_y)
    {
        if (!IsHeadColor(seed_x, seed_y))
        {
            return;
        }
        head.assign(static_cast<size_t>(photo.width) * photo.height, 0);
        std::vector<Int32> stack{seed_y * photo.width + seed_x};
        head[static_cast<size_t>(stack.back())] = 1;
        while (!stack.empty())
        {
            const Int32 i = stack.back();
            stack.pop_back();
            const Int32 x = i % photo.width;
            const Int32 y = i / photo.width;
            const Int32 neighbours[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
            for (const auto &n : neighbours)
            {
                if (n[0] < 0 || n[1] < 0 || n[0] >= photo.width || n[1] >= photo.height)
                {
                    continue;
                }
                const size_t j = static_cast<size_t>(n[1]) * photo.width + n[0];
                if (head[j] == 0 && IsHeadColor(n[0], n[1]))
                {
                    head[j] = 1;
                    stack.push_back(static_cast<Int32>(j));
                }
            }
        }
    }

    const FacePhoto &photo;
    PhotoScanner scanner;
    std::vector<UInt8> head;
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

Bool ScanFaceProfile(const FacePhoto &photo, FaceProfile &profile, const SideDots &dots)
{
    profile = FaceProfile{};
    if (!IsValidPhoto(photo))
    {
        return false;
    }
    // The guide: eyes on PROFILE_EYE_V, mouth on PROFILE_MOUTH_V, nose tip near u = 0.74.
    Float eye_v = PROFILE_EYE_V;
    Float unit_v = PROFILE_UNIT_V;
    Float nose_u = 0.74f;
    if (dots.set && dots.mouth.v - dots.eye.v > 0.03f)
    {
        eye_v = dots.eye.v;
        unit_v = dots.mouth.v - dots.eye.v;
        nose_u = dots.nose.u;
        profile.hasHints = true;
        profile.noseHintT = (dots.nose.v - eye_v) / unit_v;
        profile.chinHintT = (dots.chin.v - eye_v) / unit_v;
    }
    // Cheek patches between the ear and the nose, for photos on a busy background.
    auto cheek = [&](const Float back, const Float down)
    { return std::array<Float, 2>{nose_u - back * unit_v, eye_v + down * unit_v}; };
    const ProfileSegmenter segmenter(
        photo, {cheek(0.76f, 0.52f), cheek(0.56f, 0.68f), cheek(0.96f, 0.68f), cheek(0.64f, 0.28f)}
    );
    if (!segmenter.CanUse())
    {
        return false;
    }
    const Float unit_x = unit_v * photo.height / photo.width;
    profile.eyeV = eye_v;
    profile.unitV = unit_v;
    profile.unitU = unit_x;
    Int32 front_rows = 0;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float v = eye_v + ProfileRowT(i) * unit_v;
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
    // Dots narrow the search to near where the nose tip and the chin were marked.
    const Float nose_t0 = profile.hasHints ? std::max(0.1f, profile.noseHintT - 0.2f) : 0.15f;
    const Float nose_t1 = profile.hasHints ? std::min(1.05f, profile.noseHintT + 0.2f) : 1.0f;
    const Int32 nose = FindExtreme(profile, nose_t0, std::max(nose_t0, nose_t1), true);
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
    const Float chin_t0 =
        profile.hasHints ? std::clamp(profile.chinHintT - 0.3f, 1.15f, 1.7f) : 1.2f;
    for (Int32 i = ProfileRow(chin_t0); i <= ProfileRow(1.95f); ++i)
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
    features.sellionT = ProfileRowT(sellion);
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

namespace
{
// Background of a head picture: colours whose distance to the background colour is below
// max(HEAD_BACKGROUND_MIN, deviation * HEAD_BACKGROUND_DEVIATIONS).
constexpr Float HEAD_BACKGROUND_MIN = 30.0f;
constexpr Float HEAD_BACKGROUND_DEVIATIONS = 3.5f;
// Parts of the head outline thinner than about twice this (E) are spikes and strands of hair.
constexpr Float SOLID_RADIUS = 0.12f;
// Strands of hair darker or lighter than these fractions of the median of the hair are shaded.
constexpr Float HAIR_DARK_SHADE = 0.75f;
constexpr Float HAIR_LIGHT_SHADE = 1.4f;
// Hair is darker than this fraction of the skin's brightness.
constexpr Float HAIR_DARKNESS = 0.62f;

// Erodes (every pixel of the square around is set) or dilates (any is) an image of set (not 0)
// and unset pixels over a square of 2 * radius + 1 pixels, as a pass along the rows and one
// along the columns. Returns 0/1.
std::vector<UInt8> Morph(const std::vector<UInt8> &image, const Int32 width, const Int32 height,
                         const Int32 radius, const Bool dilate)
{
    auto pass = [&](const std::vector<UInt8> &source, const Bool along_rows)
    {
        std::vector<UInt8> result(source.size(), 0);
        for (Int32 y = 0; y < height; ++y)
        {
            for (Int32 x = 0; x < width; ++x)
            {
                const Int32 center = along_rows ? x : y;
                const Int32 size = along_rows ? width : height;
                Bool value = !dilate;
                for (Int32 k = std::max(0, center - radius); k <= std::min(size - 1, center + radius); ++k)
                {
                    const Bool set = source[along_rows ? static_cast<size_t>(y) * width + k
                                                       : static_cast<size_t>(k) * width + x] != 0;
                    if (set == dilate)
                    {
                        value = dilate;
                        break;
                    }
                }
                result[static_cast<size_t>(y) * width + x] = value ? 1 : 0;
            }
        }
        return result;
    };
    return pass(pass(image, true), false);
}

Float Median(std::vector<Float> &values)
{
    if (values.empty())
    {
        return 0.0f;
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}
} // namespace

Bool ScanHeadPicture(const FacePhoto &picture, const Float origin_u, const Float origin_v,
                     const Float unit_v, const std::vector<std::array<Float, 2>> &skin,
                     const Float bottom, HeadSilhouette &silhouette)
{
    silhouette = HeadSilhouette{};
    if (!IsValidPhoto(picture) || unit_v <= 0.0f)
    {
        return false;
    }
    const Int32 width = picture.width;
    const Int32 height = picture.height;
    const size_t count = static_cast<size_t>(width) * height;
    auto pixel = [&picture, width](const Int32 x, const Int32 y)
    { return &picture.rgba[(static_cast<size_t>(y) * width + x) * 4]; };
    silhouette.width = width;
    silhouette.height = height;
    silhouette.originX = origin_u * width;
    silhouette.originY = origin_v * height;
    silhouette.pixelsPerUnit = unit_v * height;
    const Float ppu = silhouette.pixelsPerUnit;

    // Rows below `bottom` (the neck and shoulders) are left out, so the head does not join the
    // picture's edges through the shoulders.
    const Int32 last_row = std::clamp(static_cast<Int32>(silhouette.originY + bottom * ppu), 1, height - 1);

    // Background colour: the most common colour above the shoulders (a plain wall around the
    // head), refined to the median of the colours near it.
    constexpr Int32 BINS = 8;
    std::vector<Int32> histogram(BINS * BINS * BINS, 0);
    auto bin_of = [](const UInt8 *p)
    { return (p[0] * BINS / 256 * BINS + p[1] * BINS / 256) * BINS + p[2] * BINS / 256; };
    for (Int32 y = 0; y <= last_row; ++y)
    {
        for (Int32 x = 0; x < width; ++x)
        {
            const UInt8 *p = pixel(x, y);
            histogram[static_cast<size_t>(p[3] >= 128 ? bin_of(p) : 0)] += p[3] >= 128 ? 1 : 0;
        }
    }
    const Int32 mode = static_cast<Int32>(
        std::max_element(histogram.begin(), histogram.end()) - histogram.begin()
    );
    const Float bin_size = 256.0f / BINS;
    const Float mode_color[3] = {(static_cast<Float>(mode / (BINS * BINS)) + 0.5f) * bin_size,
                                 (static_cast<Float>(mode / BINS % BINS) + 0.5f) * bin_size,
                                 (static_cast<Float>(mode % BINS) + 0.5f) * bin_size};
    std::vector<Float> channels[3];
    for (Int32 y = 0; y <= last_row; ++y)
    {
        for (Int32 x = 0; x < width; ++x)
        {
            const UInt8 *p = pixel(x, y);
            Float distance = 0.0f;
            for (Int32 c = 0; c < 3; ++c)
            {
                distance += (p[c] - mode_color[c]) * (p[c] - mode_color[c]);
            }
            if (p[3] >= 128 && distance < bin_size * bin_size * 2.0f)
            {
                for (Int32 c = 0; c < 3; ++c)
                {
                    channels[c].push_back(p[c]);
                }
            }
        }
    }
    if (channels[0].size() < static_cast<size_t>(width) * 4)
    {
        return false;
    }
    Float background[3];
    Float deviation = 0.0f;
    for (Int32 c = 0; c < 3; ++c)
    {
        background[c] = Median(channels[c]);
        std::vector<Float> spread;
        spread.reserve(channels[c].size());
        for (const Float value : channels[c])
        {
            spread.push_back(std::fabs(value - background[c]));
        }
        deviation += Median(spread) * 1.4826f / 3.0f;
    }
    const Float threshold = std::max(HEAD_BACKGROUND_MIN, deviation * HEAD_BACKGROUND_DEVIATIONS);
    std::vector<UInt8> state(count, 0); // 0 unknown, 1 background, 2 head
    auto is_background = [&](const Int32 x, const Int32 y)
    {
        if (y > last_row)
        {
            return true;
        }
        const UInt8 *p = pixel(x, y);
        if (p[3] < 128)
        {
            return true;
        }
        Float distance = 0.0f;
        for (Int32 c = 0; c < 3; ++c)
        {
            const Float d = p[c] - background[c];
            distance += d * d;
        }
        return std::sqrt(distance) < threshold;
    };

    // Flood fill the background from the borders.
    std::vector<Int32> stack;
    auto push_background = [&](const Int32 x, const Int32 y)
    {
        const size_t i = static_cast<size_t>(y) * width + x;
        if (state[i] == 0 && is_background(x, y))
        {
            state[i] = 1;
            stack.push_back(static_cast<Int32>(i));
        }
    };
    for (Int32 x = 0; x < width; ++x)
    {
        push_background(x, 0);
        push_background(x, height - 1);
    }
    for (Int32 y = 0; y < height; ++y)
    {
        push_background(0, y);
        push_background(width - 1, y);
    }
    while (!stack.empty())
    {
        const Int32 i = stack.back();
        stack.pop_back();
        const Int32 x = i % width;
        const Int32 y = i / width;
        if (x > 0) push_background(x - 1, y);
        if (x + 1 < width) push_background(x + 1, y);
        if (y > 0) push_background(x, y - 1);
        if (y + 1 < height) push_background(x, y + 1);
    }

    // The head: everything else joined to the face (the pixel nearest the origin that is not
    // background).
    Int32 seed = -1;
    Float seed_distance = 1e9f;
    for (Int32 y = std::max(0, static_cast<Int32>(silhouette.originY - ppu));
         y <= std::min(last_row, static_cast<Int32>(silhouette.originY + ppu)); ++y)
    {
        for (Int32 x = std::max(0, static_cast<Int32>(silhouette.originX - ppu));
             x < std::min(width, static_cast<Int32>(silhouette.originX + ppu)); ++x)
        {
            const Float dx = x - silhouette.originX;
            const Float dy = y - silhouette.originY;
            const Float distance = dx * dx + dy * dy;
            if (state[static_cast<size_t>(y) * width + x] == 0 && distance < seed_distance)
            {
                seed_distance = distance;
                seed = y * width + x;
            }
        }
    }
    if (seed < 0)
    {
        return false;
    }
    silhouette.mask.assign(count, 0);
    state[static_cast<size_t>(seed)] = 2;
    stack.push_back(seed);
    Int32 top = height;
    Int32 top_edge_pixels = 0;
    Int32 area = 0;
    while (!stack.empty())
    {
        const Int32 i = stack.back();
        stack.pop_back();
        silhouette.mask[static_cast<size_t>(i)] = 1;
        ++area;
        const Int32 x = i % width;
        const Int32 y = i / width;
        top = std::min(top, y);
        top_edge_pixels += y == 0 ? 1 : 0;
        const Int32 neighbours[4][2] = {{x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
        for (const auto &n : neighbours)
        {
            if (n[0] < 0 || n[1] < 0 || n[0] >= width || n[1] > last_row)
            {
                continue;
            }
            const size_t j = static_cast<size_t>(n[1]) * width + n[0];
            if (state[j] == 0)
            {
                state[j] = 2;
                stack.push_back(static_cast<Int32>(j));
            }
        }
    }
    // A head cut off at the top of the picture has no known top; one that does not reach above
    // the brows is not a head; one that fills most of the picture is the background (not plain
    // enough to tell the head from it).
    if (top_edge_pixels > width / 20 || silhouette.originY - static_cast<Float>(top) < ppu * 0.8f ||
        area * 2 > width * (last_row + 1))
    {
        silhouette.mask.clear();
        return false;
    }

    // Hair: much darker than the skin, as the majority of a 5 x 5 neighbourhood.
    std::vector<Float> lumas;
    for (const auto &point : skin)
    {
        const Int32 cx = static_cast<Int32>(silhouette.originX + point[0] * ppu);
        const Int32 cy = static_cast<Int32>(silhouette.originY - point[1] * ppu);
        for (Int32 y = cy - 3; y <= cy + 3; ++y)
        {
            for (Int32 x = cx - 3; x <= cx + 3; ++x)
            {
                if (x >= 0 && y >= 0 && x < width && y < height &&
                    silhouette.mask[static_cast<size_t>(y) * width + x] != 0)
                {
                    const UInt8 *p = pixel(x, y);
                    lumas.push_back(0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2]);
                }
            }
        }
    }
    const Float skin_luma = lumas.size() >= MIN_SKIN_SAMPLES ? Median(lumas) : 0.0f;
    if (skin_luma > 20.0f)
    {
        std::vector<UInt8> dark(count, 0);
        for (size_t i = 0; i < count; ++i)
        {
            const UInt8 *p = &picture.rgba[i * 4];
            dark[i] = silhouette.mask[i] != 0 &&
                      0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2] < skin_luma * HAIR_DARKNESS;
        }
        for (Int32 y = 0; y < height; ++y)
        {
            for (Int32 x = 0; x < width; ++x)
            {
                const size_t i = static_cast<size_t>(y) * width + x;
                if (silhouette.mask[i] == 0)
                {
                    continue;
                }
                Int32 votes = 0;
                Int32 total = 0;
                for (Int32 dy = -2; dy <= 2; ++dy)
                {
                    for (Int32 dx = -2; dx <= 2; ++dx)
                    {
                        const Int32 nx = x + dx;
                        const Int32 ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= width || ny >= height ||
                            silhouette.mask[static_cast<size_t>(ny) * width + nx] == 0)
                        {
                            continue;
                        }
                        votes += dark[static_cast<size_t>(ny) * width + nx];
                        ++total;
                    }
                }
                if (votes * 2 > total)
                {
                    silhouette.mask[i] = 2;
                }
            }
        }
    }
    // Light and dark strands: against the median brightness of the hair.
    silhouette.shade.assign(count, 1);
    std::vector<Float> hair_lumas;
    auto luma_at = [&picture](const size_t i)
    { return 0.299f * picture.rgba[i * 4] + 0.587f * picture.rgba[i * 4 + 1] + 0.114f * picture.rgba[i * 4 + 2]; };
    for (size_t i = 0; i < count; ++i)
    {
        if (silhouette.mask[i] == 2)
        {
            hair_lumas.push_back(luma_at(i));
        }
    }
    const Float hair_luma = Median(hair_lumas);
    for (size_t i = 0; i < count && hair_luma > 0.0f; ++i)
    {
        if (silhouette.mask[i] == 2)
        {
            const Float luma = luma_at(i);
            silhouette.shade[i] = luma < hair_luma * HAIR_DARK_SHADE ? 0 : luma > hair_luma * HAIR_LIGHT_SHADE ? 2 : 1;
        }
    }

    // The head without the thin parts: an opening (erode, then dilate) of the mask.
    const Int32 radius = std::max(2, static_cast<Int32>(std::lround(SOLID_RADIUS * ppu)));
    silhouette.solid = Morph(Morph(silhouette.mask, width, height, radius, false), width, height,
                             radius, true);
    silhouette.valid = true;
    return true;
}
