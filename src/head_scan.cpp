#include "head_scan.h"
#include "base_model.h"
#include "face_scan.h"

#include "compiled/warning_off.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "compiled/warning_on.h"

namespace
{
// Below this many eye-to-mouth heights under the eyes the head pictures show the neck and
// shoulders, which are not traced.
constexpr Float OUTLINE_BOTTOM = 2.4f;
// Limits of what the pictures may change.
constexpr Float MIN_WIDTH_SCALE = 0.8f;
constexpr Float MAX_WIDTH_SCALE = 1.25f;
constexpr Float MAX_PROFILE_SHIFT = 0.35f;
// The front outline is compared from just above the eyes down to the chin.
constexpr Float WIDTH_TOP_T = -0.6f;
constexpr Int32 MIN_WIDTH_ROWS = 25;
// The back of the head is compared from the crown to the neck, where it fades out; where its
// outline is hair, the skull is this far (E) inside it.
constexpr Float BACK_TOP_T = -1.6f;
constexpr Float BACK_FADE_T0 = 1.5f;
constexpr Float BACK_FADE_T1 = 2.2f;
constexpr Float BACK_HAIR = 0.1f;
constexpr Float MIN_BACK_STRETCH = 0.75f;
constexpr Float MAX_BACK_STRETCH = 1.35f;
constexpr Int32 MIN_PROFILE_ROWS = 40;

Float RowT(const Int32 row)
{
    return PROFILE_T0 + static_cast<Float>(row) * PROFILE_DT;
}

// Value of a profile array at row t (linear between rows); false where a row has no value.
Bool SampleRow(const Float values[PROFILE_ROWS], const Bool valid[PROFILE_ROWS], const Float t,
               Float &value)
{
    const Float position = (t - PROFILE_T0) / PROFILE_DT;
    if (position < 0.0f || position > static_cast<Float>(PROFILE_ROWS - 1))
    {
        return false;
    }
    const Int32 i0 = static_cast<Int32>(position);
    const Int32 i1 = std::min(i0 + 1, PROFILE_ROWS - 1);
    if (!valid[i0] || !valid[i1])
    {
        return false;
    }
    const Float k = position - static_cast<Float>(i0);
    value = values[i0] + (values[i1] - values[i0]) * k;
    return true;
}

// Moving average over `radius` rows on each side.
void SmoothRows(Float values[PROFILE_ROWS], const Int32 radius)
{
    Float smoothed[PROFILE_ROWS];
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        Float total = 0.0f;
        Int32 count = 0;
        for (Int32 j = std::max(0, i - radius); j <= std::min(PROFILE_ROWS - 1, i + radius); ++j)
        {
            total += values[j];
            ++count;
        }
        smoothed[i] = total / static_cast<Float>(count);
    }
    std::copy(smoothed, smoothed + PROFILE_ROWS, values);
}

// A piecewise linear map from rows of the base character to rows of a picture through matching
// landmarks (brow, nose, lips, chin), so features are compared with the same features.
class RowWarp final
{
  public:
    void Add(const Float base_t, const Float picture_t)
    {
        keys.push_back({base_t, picture_t});
    }

    // Sorts the keys and drops any that would fold the rows over.
    void Finish()
    {
        std::sort(keys.begin(), keys.end(),
                  [](const Key &a, const Key &b) { return a.base < b.base; });
        std::vector<Key> monotonic;
        for (const Key &key : keys)
        {
            if (monotonic.empty() || (key.base > monotonic.back().base + 0.05f &&
                                      key.picture > monotonic.back().picture + 0.05f))
            {
                monotonic.push_back(key);
            }
        }
        keys = monotonic;
    }

    Float Map(const Float t) const
    {
        if (keys.empty())
        {
            return t;
        }
        if (t <= keys.front().base)
        {
            return keys.front().picture + (t - keys.front().base);
        }
        for (size_t i = 1; i < keys.size(); ++i)
        {
            if (t <= keys[i].base)
            {
                const Float k = (t - keys[i - 1].base) / (keys[i].base - keys[i - 1].base);
                return keys[i - 1].picture + (keys[i].picture - keys[i - 1].picture) * k;
            }
        }
        return keys.back().picture + (t - keys.back().base);
    }

  private:
    struct Key
    {
        Float base;
        Float picture;
    };
    std::vector<Key> keys;
};

// Where an aligned view's point (u, v) is on its head picture.
Float HeadU(const Float u)
{
    return 0.5f + (u - 0.5f) * HEAD_VIEW_SCALE;
}

Float HeadV(const Float v, const Float anchor)
{
    return anchor + (v - anchor) * HEAD_VIEW_SCALE;
}

// Width of the front outline at height `up` (E above the eyes): the run of head pixels through
// the middle of the face. False where the outline is hair (hair hides the width of the head) or
// not found.
Bool OutlineHalfWidth(const HeadSilhouette &front, const Float up, Float &half_width)
{
    const Int32 y = static_cast<Int32>(front.originY - up * front.pixelsPerUnit);
    const Int32 center = static_cast<Int32>(front.originX);
    if (y < 0 || y >= front.height || center < 0 || center >= front.width)
    {
        return false;
    }
    auto at = [&front, y](const Int32 x)
    { return x >= 0 && x < front.width ? front.mask[static_cast<size_t>(y) * front.width + x] : 0; };
    Int32 edges[2] = {center, center};
    for (Int32 side = 0; side < 2; ++side)
    {
        const Int32 direction = side == 0 ? -1 : 1;
        Int32 gap = 0;
        for (Int32 x = center; x >= 0 && x < front.width && gap <= 2; x += direction)
        {
            if (at(x) != 0)
            {
                edges[side] = x;
                gap = 0;
            }
            else
            {
                ++gap;
            }
        }
        if (at(edges[side] - direction * 2) == 2)
        {
            return false;
        }
    }
    half_width = static_cast<Float>(edges[1] - edges[0] + 1) * 0.5f / front.pixelsPerUnit;
    return edges[1] - edges[0] > 4;
}

void MeasureWidths(const BaseModel &model, const FaceShape &shape, HeadScan &scan)
{
    const BaseFaceLandmarks &lm = model.face;
    const Float base_chin = (lm.profileEyeY - lm.chin.y) / lm.profileUnit;
    const Float picture_chin =
        (shape.chinV - shape.eyeV) / std::max(shape.mouthV - shape.eyeV, 0.02f);
    RowWarp warp;
    warp.Add(1.0f, 1.0f);
    warp.Add(base_chin, picture_chin);
    warp.Finish();

    Float ratio[PROFILE_ROWS] = {};
    Bool valid[PROFILE_ROWS] = {};
    Int32 first = -1;
    Int32 last = -1;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float t = RowT(i);
        Float half = 0.0f;
        if (t < WIDTH_TOP_T || t > base_chin || !lm.hasHalfWidth[i] || lm.halfWidth[i] < 0.1f ||
            !OutlineHalfWidth(scan.front, -warp.Map(t), half))
        {
            continue;
        }
        ratio[i] = std::clamp(half / lm.halfWidth[i], MIN_WIDTH_SCALE, MAX_WIDTH_SCALE);
        valid[i] = true;
        first = first < 0 ? i : first;
        last = i;
    }
    Int32 valid_rows = 0;
    for (const Bool row : valid)
    {
        valid_rows += row ? 1 : 0;
    }
    if (valid_rows < MIN_WIDTH_ROWS)
    {
        return;
    }
    // Gaps are bridged; the skull above keeps the width of the top row and the neck below the
    // chin goes back to the base character's.
    Float previous = ratio[first];
    Int32 previous_row = first;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        if (i < first)
        {
            scan.widthScale[i] = ratio[first];
        }
        else if (i > last)
        {
            const Float t = RowT(i);
            const Float fade = std::clamp((t - RowT(last)) / 0.4f, 0.0f, 1.0f);
            scan.widthScale[i] = ratio[last] + (1.0f - ratio[last]) * fade;
        }
        else if (valid[i])
        {
            scan.widthScale[i] = ratio[i];
            previous = ratio[i];
            previous_row = i;
        }
        else
        {
            Int32 next = i + 1;
            while (next < last && !valid[next])
            {
                ++next;
            }
            const Float k = static_cast<Float>(i - previous_row) / static_cast<Float>(next - previous_row);
            scan.widthScale[i] = previous + (ratio[next] - previous) * k;
        }
    }
    SmoothRows(scan.widthScale, 6);
    scan.hasWidths = true;
}

// How far forward of a side view's outline the base character's is, on average over the brow
// and the mouth and chin (the rows are already matched: both have the eyes at t = 0 and the
// mouth at t = 1). The nose is left out, as it differs the most. False when too few rows can
// be compared.
Bool FacePlaneOffset(const BaseModel &model, const FaceProfile &profile, Float &offset)
{
    const FaceProfile &own = model.face.outline;
    Float total = 0.0f;
    Int32 count = 0;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float t = RowT(i);
        const Bool anchor = (t >= -0.5f && t <= 0.0f) || (t >= 0.95f && t <= 1.3f);
        if (anchor && profile.hasFront[i] && own.hasFront[i])
        {
            total += own.front[i] - profile.front[i];
            ++count;
        }
    }
    if (count < 20)
    {
        return false;
    }
    offset = total / static_cast<Float>(count);
    return true;
}

// The face profile of the side views against the base character's, row by row, after lining
// up their face planes (FacePlaneOffset) and the rows of their nose tips, from above the brows
// to below the chin.
void MeasureProfile(const BaseModel &model, const std::vector<HeadSideView> &sides, HeadScan &scan)
{
    const BaseFaceLandmarks &lm = model.face;
    const Float top_t = -0.6f;
    const Float bottom_t = (lm.profileEyeY - lm.chin.y) / lm.profileUnit + 0.15f;
    Float total[PROFILE_ROWS] = {};
    Int32 counts[PROFILE_ROWS] = {};
    for (const HeadSideView &side : sides)
    {
        Float offset = 0.0f;
        if (!side.features.valid || !FacePlaneOffset(model, side.profile, offset))
        {
            continue;
        }
        // The rows of the nose tips are lined up too, so the nose keeps its shape and only
        // stands out more or less (the eyes and the mouth already line up).
        RowWarp warp;
        warp.Add(0.0f, 0.0f);
        if (lm.profile.valid && lm.profile.noseT > 0.15f && lm.profile.noseT < 0.9f &&
            side.features.noseT > 0.15f && side.features.noseT < 0.9f)
        {
            warp.Add(lm.profile.noseT, side.features.noseT);
        }
        warp.Add(1.0f, 1.0f);
        warp.Finish();
        for (Int32 i = 0; i < PROFILE_ROWS; ++i)
        {
            const Float t = RowT(i);
            Float picture = 0.0f;
            if (t < top_t || t > bottom_t || !lm.outline.hasFront[i] ||
                !SampleRow(side.profile.front, side.profile.hasFront, warp.Map(t), picture))
            {
                continue;
            }
            total[i] += picture + offset - lm.outline.front[i];
            ++counts[i];
        }
    }
    Int32 rows = 0;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float t = RowT(i);
        // Fades in and out at the ends of the compared rows.
        const Float ends = std::min(std::clamp((t - top_t) / 0.25f, 0.0f, 1.0f),
                                    std::clamp((bottom_t - t) / 0.2f, 0.0f, 1.0f));
        scan.profileShift[i] =
            counts[i] > 0 ? std::clamp(total[i] / counts[i], -MAX_PROFILE_SHIFT, MAX_PROFILE_SHIFT) * ends
                          : 0.0f;
        rows += counts[i] > 0 ? 1 : 0;
    }
    SmoothRows(scan.profileShift, 2);
    scan.hasProfile = rows >= MIN_PROFILE_ROWS;
}

// The back of the head on the side outlines, row by row, as a stretch of the base character's
// head behind the head joint.
void MeasureBack(const BaseModel &model, HeadScan &scan)
{
    const BaseFaceLandmarks &lm = model.face;
    const Float pivot = model.joints[static_cast<size_t>(JointId::HEAD)].z / lm.profileUnit;
    Float total[PROFILE_ROWS] = {};
    Int32 counts[PROFILE_ROWS] = {};
    for (const HeadSilhouette &side : scan.sides)
    {
        for (Int32 i = 0; i < PROFILE_ROWS; ++i)
        {
            const Float t = RowT(i);
            const Int32 y = static_cast<Int32>(side.originY + t * side.pixelsPerUnit);
            if (t < BACK_TOP_T || t > BACK_FADE_T1 || y < 0 || y >= side.height || !lm.outline.hasBack[i] ||
                lm.outline.back[i] > pivot - 0.2f)
            {
                continue;
            }
            const UInt8 *row = &side.mask[static_cast<size_t>(y) * side.width];
            Int32 x = 0;
            while (x + 1 < side.width && (row[x] == 0 || row[x + 1] == 0))
            {
                ++x;
            }
            if (x + 1 >= side.width || static_cast<Float>(x) > side.originX)
            {
                continue;
            }
            const Bool hair = row[std::min(x + 2, side.width - 1)] == 2;
            const Float back = (static_cast<Float>(x) - side.originX) / side.pixelsPerUnit +
                               lm.profile.sellion + (hair ? BACK_HAIR : 0.0f);
            total[i] += (back - pivot) / (lm.outline.back[i] - pivot);
            ++counts[i];
        }
    }
    Int32 rows = 0;
    Int32 first = -1;
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        if (counts[i] > 0)
        {
            scan.backStretch[i] = std::clamp(total[i] / counts[i], MIN_BACK_STRETCH, MAX_BACK_STRETCH);
            first = first < 0 ? i : first;
            ++rows;
        }
        else
        {
            // Rows without an outline keep the one above (or 1 above the first).
            scan.backStretch[i] = i > 0 && first >= 0 ? scan.backStretch[i - 1] : 1.0f;
        }
    }
    if (rows < MIN_WIDTH_ROWS)
    {
        return;
    }
    for (Int32 i = 0; i < first; ++i)
    {
        scan.backStretch[i] = scan.backStretch[first];
    }
    for (Int32 i = 0; i < PROFILE_ROWS; ++i)
    {
        const Float fade = std::clamp((RowT(i) - BACK_FADE_T0) / (BACK_FADE_T1 - BACK_FADE_T0), 0.0f, 1.0f);
        scan.backStretch[i] += (1.0f - scan.backStretch[i]) * fade;
    }
    SmoothRows(scan.backStretch, 6);
    scan.hasBack = true;
}

// The hair colour (median of the hair pixels above the brows) and how far the outline reaches
// above the base character's head.
void MeasureHair(const BaseModel &model, HeadScan &scan, const FacePhoto *front_picture,
                 const std::vector<const FacePhoto *> &side_pictures)
{
    std::vector<Float> channels[3];
    auto collect = [&channels](const HeadSilhouette &silhouette, const FacePhoto &picture)
    {
        const Int32 brow_row =
            static_cast<Int32>(silhouette.originY - 0.6f * silhouette.pixelsPerUnit);
        for (Int32 y = 0; y < std::min(brow_row, silhouette.height); ++y)
        {
            for (Int32 x = 0; x < silhouette.width; ++x)
            {
                const size_t i = static_cast<size_t>(y) * silhouette.width + x;
                if (silhouette.mask[i] == 2)
                {
                    for (Int32 c = 0; c < 3; ++c)
                    {
                        channels[c].push_back(picture.rgba[i * 4 + static_cast<size_t>(c)]);
                    }
                }
            }
        }
    };
    Float area = 0.0f;
    if (scan.front.valid && front_picture != nullptr)
    {
        collect(scan.front, *front_picture);
        area += scan.front.pixelsPerUnit * scan.front.pixelsPerUnit;
    }
    for (size_t i = 0; i < scan.sides.size() && i < side_pictures.size(); ++i)
    {
        collect(scan.sides[i], *side_pictures[i]);
        area += scan.sides[i].pixelsPerUnit * scan.sides[i].pixelsPerUnit;
    }
    // Hair covering at least a fifth of an eye-to-mouth square per view.
    scan.hasHair = area > 0.0f && static_cast<Float>(channels[0].size()) > area * 0.2f;
    if (scan.hasHair)
    {
        for (Int32 c = 0; c < 3; ++c)
        {
            auto &values = channels[c];
            const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
            std::nth_element(values.begin(), middle, values.end());
            scan.hairColor[c] = static_cast<UInt8>(std::clamp(std::lround(*middle), 0L, 255L));
        }
    }

    const HeadSilhouette &outline = scan.front.valid ? scan.front : scan.sides.front();
    for (Int32 y = 0; y < outline.height; ++y)
    {
        const UInt8 *row = &outline.mask[static_cast<size_t>(y) * outline.width];
        if (std::any_of(row, row + outline.width, [](const UInt8 value) { return value != 0; }))
        {
            scan.hairHeight = (outline.originY - static_cast<Float>(y)) / outline.pixelsPerUnit -
                              model.face.top;
            break;
        }
    }
}
// The height of the skull from the hairline in the middle of the forehead on the front picture
// (where the face turns into hair going up from the brows), within the limits of a head.
void MeasureCranium(const BaseModel &model, HeadScan &scan)
{
    const HeadSilhouette &front = scan.front;
    const Int32 x = static_cast<Int32>(front.originX);
    Int32 run = 0;
    for (Int32 y = static_cast<Int32>(front.originY - 0.3f * front.pixelsPerUnit); y >= 0; --y)
    {
        const UInt8 value = front.mask[static_cast<size_t>(y) * front.width + x];
        if (value == 0)
        {
            return; // the top of the head without hair across the forehead
        }
        run = value == 2 ? run + 1 : 0;
        if (run == 3)
        {
            const Float hairline = (front.originY - static_cast<Float>(y + 2)) / front.pixelsPerUnit;
            const Float own_top = model.face.top;
            const Float top = std::clamp(hairline + CRANIUM_ABOVE_HAIRLINE, std::min(1.4f, own_top),
                                         own_top * 1.1f);
            scan.craniumScale = (top - CRANIUM_BASE) / std::max(own_top - CRANIUM_BASE, 0.1f);
            return;
        }
    }
}
} // namespace

std::shared_ptr<const HeadScan> BuildHeadScan(const BaseModel &model, const FaceShape &front,
                                              const FacePhoto *front_head_picture,
                                              const std::vector<HeadSideView> &sides)
{
    auto scan = std::make_shared<HeadScan>();
    if (front_head_picture != nullptr && front_head_picture->width > 0)
    {
        const Float unit = std::max(front.mouthV - front.eyeV, 0.02f);
        // Cheeks and the bridge of the nose.
        ScanHeadPicture(*front_head_picture, HeadU(front.centerU),
                        HeadV(front.eyeV, FRONT_HEAD_ANCHOR_V), unit * HEAD_VIEW_SCALE,
                        {{-0.9f, -0.55f}, {0.9f, -0.55f}, {0.0f, -0.3f}}, OUTLINE_BOTTOM,
                        scan->front);
    }
    std::vector<const FacePhoto *> side_pictures;
    for (const HeadSideView &side : sides)
    {
        if (side.headPicture == nullptr || side.headPicture->width == 0 || !side.features.valid)
        {
            continue;
        }
        // The origin of the side frame is the base character's sellion, put on the picture
        // through the face planes (FacePlaneOffset), or the picture's own without them.
        Float offset = 0.0f;
        const Float sellion = FacePlaneOffset(model, side.profile, offset)
                                  ? model.face.profile.sellion - offset
                                  : side.features.sellion;
        const Float sellion_u = 0.5f + sellion * side.profile.unitU;
        HeadSilhouette silhouette;
        // The cheek between the ear and the nose.
        if (ScanHeadPicture(*side.headPicture, HeadU(sellion_u),
                            HeadV(side.profile.eyeV, SIDE_HEAD_ANCHOR_V),
                            side.profile.unitV * HEAD_VIEW_SCALE, {{-1.1f, -0.6f}, {-0.8f, -0.9f}},
                            OUTLINE_BOTTOM, silhouette))
        {
            scan->sides.push_back(std::move(silhouette));
            side_pictures.push_back(side.headPicture);
        }
    }
    if (!scan->front.valid && scan->sides.empty())
    {
        return nullptr;
    }
    if (scan->front.valid)
    {
        MeasureWidths(model, front, *scan);
        MeasureCranium(model, *scan);
    }
    MeasureProfile(model, sides, *scan);
    MeasureBack(model, *scan);
    MeasureHair(model, *scan, front_head_picture, side_pictures);
    return scan;
}
