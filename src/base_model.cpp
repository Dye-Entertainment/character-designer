#include "base_model.h"
#include "character_config.h"
#include "face_scan.h"
#include "utils/logger.h"

#include "compiled/warning_off.h"
#include <nlohmann/json.hpp>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string_view>
#include "compiled/warning_on.h"

namespace
{
constexpr const char *MODEL_DIRECTORY = "/game/models/";
constexpr const char *MODEL_FILE = "base_character.json";

// Joint names as written by tools/import_base_model.py, in JointId order.
constexpr std::array<std::string_view, static_cast<size_t>(JointId::COUNT)> JOINT_NAMES{
    "Hips",          "Spine",          "Chest",         "Neck",           "Head",
    "LeftShoulder",  "LeftUpperArm",   "LeftLowerArm",  "LeftHand",       "RightShoulder",
    "RightUpperArm", "RightLowerArm",  "RightHand",     "LeftUpperLeg",   "LeftLowerLeg",
    "LeftFoot",      "LeftToes",       "RightUpperLeg", "RightLowerLeg",  "RightFoot",
    "RightToes"
};

struct RegionRanges
{
    Float height = 2.0f;
    Float side = 1.0f;
    Float depthMin = -0.3f;
    Float depth = 0.6f;
};

RegionRanges regionRanges;

Float SmoothStep(const Float edge0, const Float edge1, const Float x)
{
    const Float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

FVec3 Lerp(const FVec3 &a, const FVec3 &b, const Float t)
{
    return a + (b - a) * t;
}

FVec3 ToVec3(const nlohmann::json &json)
{
    return FVec3(json[0].get<Float>(), json[1].get<Float>(), json[2].get<Float>());
}

BasePart PartFromName(const std::string &name)
{
    if (name == "Head")
    {
        return BasePart::HEAD;
    }
    if (name == "Arm_Left")
    {
        return BasePart::LEFT_ARM;
    }
    if (name == "Arm_Right")
    {
        return BasePart::RIGHT_ARM;
    }
    if (name == "Boots.001")
    {
        return BasePart::LEFT_FOOT;
    }
    if (name == "Boots")
    {
        return BasePart::RIGHT_FOOT;
    }
    return BasePart::TORSO;
}

Bool LoadImage(const std::string &path, std::vector<UInt8> &pixels, Int32 &width, Int32 &height)
{
    int w = 0;
    int h = 0;
    int channels = 0;
    UInt8 *data = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (data == nullptr)
    {
        LOGERROR("Could not load %s", path.c_str());
        return false;
    }
    pixels.assign(data, data + static_cast<size_t>(w) * h * 4);
    stbi_image_free(data);
    width = w;
    height = h;
    return true;
}

// The point of the head mesh that shows texture coordinate (u, v); the head's centre front if
// no head triangle covers it.
FVec3 FindHeadPoint(const BaseModel &model, const Float u, const Float v)
{
    for (const BaseMeshPart &part : model.parts)
    {
        if (part.part != BasePart::HEAD)
        {
            continue;
        }
        for (size_t i = 0; i + 2 < part.triangles.size(); i += 3)
        {
            const BaseVertex &a = part.vertices[part.triangles[i]];
            const BaseVertex &b = part.vertices[part.triangles[i + 1]];
            const BaseVertex &c = part.vertices[part.triangles[i + 2]];
            const Float den = (b.uv.y - c.uv.y) * (a.uv.x - c.uv.x) +
                              (c.uv.x - b.uv.x) * (a.uv.y - c.uv.y);
            if (std::fabs(den) < 1e-12f)
            {
                continue;
            }
            const Float w0 = ((b.uv.y - c.uv.y) * (u - c.uv.x) + (c.uv.x - b.uv.x) * (v - c.uv.y)) / den;
            const Float w1 = ((c.uv.y - a.uv.y) * (u - c.uv.x) + (a.uv.x - c.uv.x) * (v - c.uv.y)) / den;
            const Float w2 = 1.0f - w0 - w1;
            if (w0 >= -1e-4f && w1 >= -1e-4f && w2 >= -1e-4f)
            {
                return a.position * w0 + b.position * w1 + c.position * w2;
            }
        }
    }
    return model.joints[static_cast<size_t>(JointId::HEAD)] + FVec3(0.0f, 0.08f, 0.1f);
}

// Side outline of the head mesh: per row the front-most and back-most point of the slice
// through the head at that height, the way a side view photo shows it, and the half width of
// the slice, the way a front photo shows it.
FaceProfile MeasureHeadProfile(const BaseModel &model, const Float eye_y, const Float unit,
                               Float half_width[PROFILE_ROWS], Bool has_half_width[PROFILE_ROWS])
{
    FaceProfile profile;
    for (Int32 row = 0; row < PROFILE_ROWS; ++row)
    {
        const Float y = eye_y - (PROFILE_T0 + static_cast<Float>(row) * PROFILE_DT) * unit;
        const size_t r = static_cast<size_t>(row);
        half_width[r] = 0.0f;
        has_half_width[r] = false;
        for (const BaseMeshPart &part : model.parts)
        {
            if (part.part != BasePart::HEAD)
            {
                continue;
            }
            for (size_t i = 0; i + 2 < part.triangles.size(); i += 3)
            {
                for (size_t edge = 0; edge < 3; ++edge)
                {
                    const FVec3 &a = part.vertices[part.triangles[i + edge]].position;
                    const FVec3 &b = part.vertices[part.triangles[i + (edge + 1) % 3]].position;
                    if ((a.y - y) * (b.y - y) > 0.0f || std::fabs(a.y - b.y) < 1e-6f)
                    {
                        continue;
                    }
                    const Float k = (y - a.y) / (b.y - a.y);
                    const Float z = (a.z + (b.z - a.z) * k) / unit;
                    const Float x = std::fabs(a.x + (b.x - a.x) * k) / unit;
                    profile.front[r] = profile.hasFront[r] ? std::max(profile.front[r], z) : z;
                    profile.back[r] = profile.hasBack[r] ? std::min(profile.back[r], z) : z;
                    profile.hasFront[r] = true;
                    profile.hasBack[r] = true;
                    half_width[r] = std::max(half_width[r], x);
                    has_half_width[r] = true;
                }
            }
        }
    }
    return profile;
}

Bool LoadBaseModel(BaseModel &model)
{
    const std::string directory = MODEL_DIRECTORY;
    std::ifstream file(directory + MODEL_FILE);
    if (!file)
    {
        LOGERROR("Could not open %s%s", MODEL_DIRECTORY, MODEL_FILE);
        return false;
    }
    std::stringstream text;
    text << file.rdbuf();
    const nlohmann::json json = nlohmann::json::parse(text.str(), nullptr, false);
    if (json.is_discarded() || !json.contains("parts") || !json.contains("joints"))
    {
        LOGERROR("%s is not a valid base model", MODEL_FILE);
        return false;
    }

    for (const auto &entry : json["parts"])
    {
        BaseMeshPart part;
        part.part = PartFromName(entry["name"].get<std::string>());
        const auto &vertices = entry["vertices"];
        for (size_t i = 0; i + 4 < vertices.size(); i += 5)
        {
            BaseVertex vertex;
            vertex.position = FVec3(vertices[i].get<Float>(), vertices[i + 1].get<Float>(),
                                    vertices[i + 2].get<Float>());
            vertex.uv = FVec2{vertices[i + 3].get<Float>(), 1.0f - vertices[i + 4].get<Float>()};
            part.vertices.push_back(vertex);
        }
        for (const auto &index : entry["triangles"])
        {
            part.triangles.push_back(index.get<UInt32>());
        }
        model.parts.push_back(std::move(part));
    }

    const auto &joints = json["joints"];
    for (size_t i = 0; i < JOINT_NAMES.size(); ++i)
    {
        const std::string name(JOINT_NAMES[i]);
        if (!joints.contains(name))
        {
            LOGERROR("Base model has no joint %s", name.c_str());
            return false;
        }
        model.joints[i] = ToVec3(joints[name]);
    }

    if (json.contains("regionRanges"))
    {
        const auto &ranges = json["regionRanges"];
        regionRanges.height = ranges.value("height", regionRanges.height);
        regionRanges.side = ranges.value("side", regionRanges.side);
        regionRanges.depthMin = ranges.value("depthMin", regionRanges.depthMin);
        regionRanges.depth = ranges.value("depth", regionRanges.depth);
    }

    constexpr std::array<std::pair<TextureRegion, const char *>, 7> REGION_NAMES{{
        {TextureRegion::SKIN, "skin"},
        {TextureRegion::HAIR, "hair"},
        {TextureRegion::TOP, "top"},
        {TextureRegion::TOP_TRIM, "topTrim"},
        {TextureRegion::BOTTOM, "bottom"},
        {TextureRegion::SHOE, "shoe"},
        {TextureRegion::DETAIL, "detail"},
    }};
    for (auto &mean : model.regionMeans)
    {
        mean = {128.0f, 128.0f, 128.0f};
    }
    if (json.contains("regionMeans"))
    {
        for (const auto &[region, name] : REGION_NAMES)
        {
            if (json["regionMeans"].contains(name))
            {
                const auto &color = json["regionMeans"][name];
                model.regionMeans[static_cast<size_t>(region)] = {
                    color[0].get<Float>(), color[1].get<Float>(), color[2].get<Float>()
                };
            }
        }
    }

    const auto &landmarks = json["faceLandmarks"];
    BaseFaceLandmarks &face = model.face;
    face.centerU = landmarks.value("centerX", 0.5f);
    face.eyeHalfSpacing = landmarks.value("eyeHalfSpacing", 0.04f);
    face.browV = landmarks.value("browY", 0.15f);
    face.eyeV = landmarks.value("eyeY", 0.17f);
    face.noseV = landmarks.value("noseY", 0.23f);
    face.mouthV = landmarks.value("mouthY", 0.26f);
    face.chinV = landmarks.value("chinY", 0.3f);
    face.hairlineV = landmarks.value("hairlineY", 0.09f);
    face.leftU = landmarks.value("left", face.centerU - 0.1f);
    face.rightU = landmarks.value("right", face.centerU + 0.1f);

    // The character's left eye is on the right of the face texture (+x on the mesh).
    face.leftEye = FindHeadPoint(model, face.centerU + face.eyeHalfSpacing, face.eyeV);
    face.rightEye = FindHeadPoint(model, face.centerU - face.eyeHalfSpacing, face.eyeV);
    face.bridge = FindHeadPoint(model, face.centerU, face.eyeV);
    face.brow = FindHeadPoint(model, face.centerU, face.browV);
    face.nose = FindHeadPoint(model, face.centerU, face.noseV);
    face.mouth = FindHeadPoint(model, face.centerU, face.mouthV);
    face.chin = FindHeadPoint(model, face.centerU, face.chinV);
    face.hairline = FindHeadPoint(model, face.centerU, face.hairlineV);
    face.profileEyeY = (face.leftEye.y + face.rightEye.y) * 0.5f;
    face.profileUnit = std::max(face.profileEyeY - face.mouth.y, 0.02f);
    face.outline = MeasureHeadProfile(model, face.profileEyeY, face.profileUnit, face.halfWidth,
                                      face.hasHalfWidth);
    face.profile = ExtractProfileFeatures(face.outline);
    Float top_y = face.profileEyeY;
    for (const BaseMeshPart &part : model.parts)
    {
        for (const BaseVertex &vertex : part.vertices)
        {
            top_y = part.part == BasePart::HEAD ? std::max(top_y, vertex.position.y) : top_y;
        }
    }
    face.top = (top_y - face.profileEyeY) / face.profileUnit;
    if (!face.profile.valid)
    {
        LOGERROR("The base model's face profile could not be measured; side views are ignored");
    }

    Int32 regions_width = 0;
    Int32 regions_height = 0;
    if (!LoadImage(directory + json.value("texture", std::string("base_character.png")),
                   model.texture, model.textureWidth, model.textureHeight) ||
        !LoadImage(directory + json.value("regions", std::string("base_character_regions.png")),
                   model.regions, regions_width, regions_height))
    {
        return false;
    }
    if (regions_width != model.textureWidth || regions_height != model.textureHeight)
    {
        LOGERROR("The base model's region map and texture have different sizes");
        return false;
    }
    return true;
}

struct WeightAccumulator
{
    std::array<Float, static_cast<size_t>(JointId::COUNT)> weights{};

    void Add(const JointId joint, const Float weight)
    {
        weights[static_cast<size_t>(joint)] += weight;
    }

    // Splits weight between two joints: t = 0 is all `from`, t = 1 all `to`.
    void Blend(const JointId from, const JointId to, const Float t, const Float weight = 1.0f)
    {
        Add(from, weight * (1.0f - t));
        Add(to, weight * t);
    }

    SkinWeights Finish() const
    {
        std::array<size_t, static_cast<size_t>(JointId::COUNT)> order{};
        for (size_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }
        std::sort(order.begin(), order.end(),
                  [this](const size_t a, const size_t b) { return weights[a] > weights[b]; });
        SkinWeights skin;
        Float total = 0.0f;
        for (size_t i = 0; i < 4; ++i)
        {
            const Float weight = weights[order[i]] > 0.01f ? weights[order[i]] : 0.0f;
            skin.joints[i] = static_cast<UInt8>(weight > 0.0f ? order[i] : 0);
            skin.weights[i] = weight;
            total += weight;
        }
        if (total <= 0.0f)
        {
            skin.joints = {static_cast<UInt8>(JointId::HIPS), 0, 0, 0};
            skin.weights = {1.0f, 0.0f, 0.0f, 0.0f};
            return skin;
        }
        for (Float &weight : skin.weights)
        {
            weight /= total;
        }
        return skin;
    }
};

FVec3 BaseJoint(const BaseModel &model, const JointId id)
{
    return model.joints[static_cast<size_t>(id)];
}

// Centre of the leg at height y (follows the leg bones from hip to ankle).
FVec3 LegAxis(const BaseModel &model, const Bool left, const Float y)
{
    const FVec3 hip = BaseJoint(model, left ? JointId::LEFT_UPPER_LEG : JointId::RIGHT_UPPER_LEG);
    const FVec3 knee = BaseJoint(model, left ? JointId::LEFT_LOWER_LEG : JointId::RIGHT_LOWER_LEG);
    const FVec3 ankle = BaseJoint(model, left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT);
    if (y >= knee.y)
    {
        return Lerp(knee, hip, std::clamp((y - knee.y) / (hip.y - knee.y), 0.0f, 1.0f));
    }
    return Lerp(ankle, knee, std::clamp((y - ankle.y) / (knee.y - ankle.y), 0.0f, 1.0f));
}

Float CrotchHeight(const BaseModel &model)
{
    return BaseJoint(model, JointId::HIPS).y - 0.08f;
}

// Smooth bump: 1 at center, 0 at center +- half_width and beyond.
Float Bump(const Float t, const Float center, const Float half_width)
{
    const Float d = (t - center) / half_width;
    const Float k = std::max(0.0f, 1.0f - d * d);
    return k * k;
}

// Value of a per row array (PROFILE_T0 + i * PROFILE_DT) at row t, linear between rows and
// held at the ends; `fallback` where a row has no value.
Float RowValue(const Float values[PROFILE_ROWS], const Bool *valid, const Float t,
               const Float fallback)
{
    const Float position = std::clamp((t - PROFILE_T0) / PROFILE_DT, 0.0f,
                                      static_cast<Float>(PROFILE_ROWS - 1));
    const Int32 i0 = static_cast<Int32>(position);
    const Int32 i1 = std::min(i0 + 1, PROFILE_ROWS - 1);
    if (valid != nullptr && (!valid[i0] || !valid[i1]))
    {
        return fallback;
    }
    const Float k = position - static_cast<Float>(i0);
    return values[i0] + (values[i1] - values[i0]) * k;
}

// Moves the face forward or back where the side views differ from the base character's
// profile: the nose tip out or in, and the brow, lips and chin forward or back. A longer or
// shorter head stretches the back of the skull.
FVec3 ApplyFaceDepth(const BaseModel &model, const FaceShape &face, const FVec3 &position)
{
    if ((face.sideViews == 0 && (face.head == nullptr || !face.head->hasBack)) ||
        !model.face.profile.valid)
    {
        return position;
    }
    const BaseFaceLandmarks &lm = model.face;
    const ProfileFeatures &base = lm.profile;
    const Float unit = lm.profileUnit;
    FVec3 p = position;
    const Float t = (lm.profileEyeY - p.y) / unit;
    const Float x = std::fabs(p.x);
    const FVec3 head = BaseJoint(model, JointId::HEAD);
    const Float neck_y = BaseJoint(model, JointId::NECK).y;
    const Float above_neck = SmoothStep(neck_y, neck_y + 0.015f, p.y);
    const Float front = SmoothStep(head.z + 0.04f, head.z + 0.08f, p.z) * above_neck;

    Float dz = 0.0f;
    if (face.head != nullptr && face.head->hasProfile)
    {
        // The whole profile of the pictures: each row of the face moves by how much further
        // forward the pictures' outline is there, most on the outline itself and fading out
        // behind it, so the nose moves but not the cheeks beside it.
        const Float outline = RowValue(lm.outline.front, lm.outline.hasFront, t, p.z / unit) * unit;
        const Float behind = std::max(0.0f, outline - p.z);
        const Float weight = (1.0f - SmoothStep(0.0f, 0.45f * unit, behind)) * front;
        dz = RowValue(face.head->profileShift, nullptr, t, 0.0f) * unit * weight;
    }
    else
    {
        // Nose: scale how far it stands out of the line from the top of the nose to the lips.
        const Float span = std::max(base.lipsT, 0.5f);
        const Float line = (base.sellion + (base.lips - base.sellion) * std::clamp(t / span, 0.0f, 1.0f)) * unit;
        const Float nose_rows =
            SmoothStep(0.05f, 0.3f, t) * (1.0f - SmoothStep(base.noseT + 0.08f, base.noseT + 0.2f, t));
        const Float nose = nose_rows * (1.0f - SmoothStep(0.012f, 0.03f, x)) * front;
        dz = std::max(0.0f, p.z - line) * (face.noseDepth - 1.0f) * nose;

        dz += face.browForward * unit * Bump(t, base.browT, 0.35f) * (1.0f - SmoothStep(0.05f, 0.08f, x)) * front;
        dz += face.lipForward * unit * Bump(t, base.lipsT, 0.3f) * (1.0f - SmoothStep(0.03f, 0.05f, x)) * front;
        dz += face.chinForward * unit * Bump(t, base.chinT, 0.45f) * (1.0f - SmoothStep(0.035f, 0.07f, x)) * front;
    }
    p.z += dz;

    if (p.z < head.z)
    {
        // The back of the head: row by row from the side outlines, or as a whole from the
        // head length.
        const Float length = face.head != nullptr && face.head->hasBack
                                 ? RowValue(face.head->backStretch, nullptr, t, 1.0f)
                                 : face.headLength;
        const Float stretch = 1.0f + (length - 1.0f) * above_neck;
        p.z = head.z + (p.z - head.z) * stretch;
    }
    return p;
}

// Face width multiplier (scanned photo against the default face) at height y of the head.
Float FaceWidthAt(const BaseModel &model, const FaceShape &face, const Float y)
{
    const FaceShape defaults;
    auto ratio = [](const Float value, const Float base)
    { return std::clamp(value / base, 0.85f, 1.18f); };
    const BaseFaceLandmarks &lm = model.face;
    struct Row
    {
        Float y;
        Float width;
    };
    const Row rows[] = {
        {lm.hairline.y + 0.03f, 1.0f},
        {lm.brow.y + 0.025f, ratio(face.foreheadWidth, defaults.foreheadWidth)},
        {(lm.bridge.y + lm.nose.y) * 0.5f, ratio(face.cheekWidth, defaults.cheekWidth)},
        {lm.mouth.y, ratio(face.jawWidth, defaults.jawWidth)},
        {lm.chin.y, ratio(face.chinWidth, defaults.chinWidth)},
        {lm.chin.y - 0.04f, 1.0f},
    };
    constexpr size_t count = sizeof(rows) / sizeof(rows[0]);
    if (y >= rows[0].y || y <= rows[count - 1].y)
    {
        return 1.0f;
    }
    for (size_t i = 0; i + 1 < count; ++i)
    {
        if (y <= rows[i].y && y >= rows[i + 1].y)
        {
            const Float t = (rows[i].y - y) / std::max(rows[i].y - rows[i + 1].y, 1e-4f);
            return rows[i].width + (rows[i + 1].width - rows[i].width) * t;
        }
    }
    return 1.0f;
}
} // namespace

BaseTexel BaseModel::GetTexel(const Int32 x, const Int32 y) const
{
    BaseTexel texel;
    if (x < 0 || y < 0 || x >= textureWidth || y >= textureHeight)
    {
        return texel;
    }
    const UInt8 *pixel = &regions[(static_cast<size_t>(y) * textureWidth + x) * 4];
    const UInt8 region = pixel[0] & 15;
    texel.region = region < static_cast<UInt8>(TextureRegion::COUNT) ? static_cast<TextureRegion>(region)
                                                                       : TextureRegion::NONE;
    switch (pixel[0] >> 4)
    {
    case 0:
        texel.part = BasePart::HEAD;
        break;
    case 2:
        texel.part = BasePart::LEFT_ARM;
        break;
    case 3:
        texel.part = BasePart::LEFT_FOOT;
        break;
    default:
        texel.part = BasePart::TORSO;
        break;
    }
    texel.height = pixel[1] / 255.0f * regionRanges.height;
    texel.side = pixel[2] / 255.0f * regionRanges.side;
    texel.depth = regionRanges.depthMin + pixel[3] / 255.0f * regionRanges.depth;
    return texel;
}

const BaseModel &GetBaseModel()
{
    static const BaseModel model = []
    {
        BaseModel loaded_model;
        loaded_model.loaded = LoadBaseModel(loaded_model);
        if (!loaded_model.loaded)
        {
            LOGERROR("The base character could not be loaded");
        }
        return loaded_model;
    }();
    return model;
}

FVec3 FitHeadPoint(const BaseModel &model, const FaceShape &face, const FVec3 &position)
{
    const BaseFaceLandmarks &lm = model.face;
    FVec3 p = position;
    if (face.head != nullptr && face.head->craniumScale != 1.0f)
    {
        // The skull above the forehead, as high as the pictures' (HeadScan::craniumScale).
        const Float up = (p.y - lm.profileEyeY) / lm.profileUnit;
        if (up > CRANIUM_BASE)
        {
            p.y = lm.profileEyeY +
                  (CRANIUM_BASE + (up - CRANIUM_BASE) * face.head->craniumScale) * lm.profileUnit;
        }
    }
    // Face shape: the depths from the side views, then widen or narrow the head rows.
    p = ApplyFaceDepth(model, face, p);
    if (face.head != nullptr && face.head->hasWidths)
    {
        // The width of each row of the front outline, over the whole head.
        const Float t = (lm.profileEyeY - p.y) / lm.profileUnit;
        const Float neck_y = BaseJoint(model, JointId::NECK).y;
        const Float above_neck = SmoothStep(neck_y, neck_y + 0.015f, position.y);
        p.x *= 1.0f + (RowValue(face.head->widthScale, nullptr, t, 1.0f) - 1.0f) * above_neck;
        return p;
    }
    // Most at the front of the face.
    const Float frontness = SmoothStep(-0.04f, 0.06f, p.z);
    p.x *= 1.0f + (FaceWidthAt(model, face, p.y) - 1.0f) * frontness;
    return p;
}

FVec3 ScaleHeadPoint(const BaseModel &model, const CharacterConfig &config, const FVec3 &position)
{
    const FVec3 pivot = BaseJoint(model, JointId::HEAD);
    return (pivot + (position - pivot) * config.headSize) * config.height;
}

FVec3 DeformBasePoint(
    const BaseModel &model, const BasePart part, const FVec3 &position,
    const CharacterConfig &config, const FaceShape &face
)
{
    const Float b = config.build;
    const Float limb = std::sqrt(b);
    FVec3 p = position;

    switch (part)
    {
    case BasePart::HEAD:
        return ScaleHeadPoint(model, config, FitHeadPoint(model, face, p));
    case BasePart::TORSO:
    {
        const Float center_z = BaseJoint(model, JointId::SPINE).z;
        const Float neck_y = BaseJoint(model, JointId::NECK).y;
        const Float radius = std::sqrt(p.x * p.x + (p.z - center_z) * (p.z - center_z));
        // The collar around the neck keeps its size, so the neck always fits through it.
        const Float neck = SmoothStep(neck_y - 0.08f, neck_y - 0.01f, p.y) *
                           (1.0f - SmoothStep(0.07f, 0.12f, radius));
        const Float torso_build = b + (1.0f - b) * neck;
        const FVec3 torso(p.x * torso_build, p.y, center_z + (p.z - center_z) * torso_build);

        const FVec3 axis = LegAxis(model, p.x >= 0.0f, p.y);
        const FVec3 leg(axis.x * b + (p.x - axis.x) * limb, p.y, axis.z + (p.z - axis.z) * limb);
        const Float crotch = CrotchHeight(model);
        const Float leg_weight =
            1.0f - SmoothStep(crotch - 0.04f, BaseJoint(model, JointId::HIPS).y + 0.03f, p.y);
        p = Lerp(torso, leg, leg_weight);
        break;
    }
    case BasePart::LEFT_ARM:
    case BasePart::RIGHT_ARM:
    {
        const Float side = part == BasePart::LEFT_ARM ? 1.0f : -1.0f;
        const FVec3 shoulder =
            BaseJoint(model, side > 0.0f ? JointId::LEFT_UPPER_ARM : JointId::RIGHT_UPPER_ARM);
        p.x += shoulder.x * (b - 1.0f);
        p.y = shoulder.y + (p.y - shoulder.y) * limb;
        p.z = shoulder.z + (p.z - shoulder.z) * limb;
        break;
    }
    case BasePart::LEFT_FOOT:
    case BasePart::RIGHT_FOOT:
    {
        const FVec3 ankle =
            BaseJoint(model, part == BasePart::LEFT_FOOT ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT);
        p.x += ankle.x * (b - 1.0f);
        break;
    }
    case BasePart::COUNT:
        break;
    }
    return p * config.height;
}

SkinWeights GetBaseSkinWeights(const BaseModel &model, const BasePart part, const FVec3 &p)
{
    WeightAccumulator weights;
    switch (part)
    {
    case BasePart::HEAD:
    {
        const Float head_y = BaseJoint(model, JointId::HEAD).y;
        const Float neck_y = BaseJoint(model, JointId::NECK).y;
        const Float t = SmoothStep(neck_y - 0.01f, head_y + 0.01f, p.y);
        weights.Blend(JointId::NECK, JointId::HEAD, t);
        break;
    }
    case BasePart::LEFT_ARM:
    case BasePart::RIGHT_ARM:
    {
        const Bool left = part == BasePart::LEFT_ARM;
        const JointId shoulder = left ? JointId::LEFT_SHOULDER : JointId::RIGHT_SHOULDER;
        const JointId upper = left ? JointId::LEFT_UPPER_ARM : JointId::RIGHT_UPPER_ARM;
        const JointId lower = left ? JointId::LEFT_LOWER_ARM : JointId::RIGHT_LOWER_ARM;
        const JointId hand = left ? JointId::LEFT_HAND : JointId::RIGHT_HAND;
        const Float x = std::fabs(p.x);
        const Float upper_x = std::fabs(BaseJoint(model, upper).x);
        const Float elbow_x = std::fabs(BaseJoint(model, lower).x);
        const Float wrist_x = std::fabs(BaseJoint(model, hand).x);
        if (x < (upper_x + elbow_x) * 0.5f)
        {
            weights.Blend(shoulder, upper, SmoothStep(upper_x - 0.05f, upper_x + 0.03f, x));
        }
        else if (x < (elbow_x + wrist_x) * 0.5f)
        {
            weights.Blend(upper, lower, SmoothStep(elbow_x - 0.03f, elbow_x + 0.03f, x));
        }
        else
        {
            weights.Blend(lower, hand, SmoothStep(wrist_x - 0.025f, wrist_x + 0.02f, x));
        }
        break;
    }
    case BasePart::LEFT_FOOT:
    case BasePart::RIGHT_FOOT:
    {
        const Bool left = part == BasePart::LEFT_FOOT;
        const FVec3 toes = BaseJoint(model, left ? JointId::LEFT_TOES : JointId::RIGHT_TOES);
        const JointId foot = left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT;
        const JointId toe = left ? JointId::LEFT_TOES : JointId::RIGHT_TOES;
        weights.Blend(foot, toe, SmoothStep(toes.z - 0.03f, toes.z + 0.015f, p.z));
        break;
    }
    case BasePart::TORSO:
    {
        const Float crotch = CrotchHeight(model);
        const Float hips_y = BaseJoint(model, JointId::HIPS).y;
        const Float spine_y = BaseJoint(model, JointId::SPINE).y;
        const Float chest_y = BaseJoint(model, JointId::CHEST).y;
        const Float neck_y = BaseJoint(model, JointId::NECK).y;
        const Float leg_weight = 1.0f - SmoothStep(crotch - 0.02f, hips_y + 0.02f, p.y);
        const Float torso_weight = 1.0f - leg_weight;

        if (leg_weight > 0.0f)
        {
            const Bool left = p.x >= 0.0f;
            const FVec3 knee = BaseJoint(model, left ? JointId::LEFT_LOWER_LEG : JointId::RIGHT_LOWER_LEG);
            const FVec3 ankle = BaseJoint(model, left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT);
            const JointId upper = left ? JointId::LEFT_UPPER_LEG : JointId::RIGHT_UPPER_LEG;
            const JointId lower = left ? JointId::LEFT_LOWER_LEG : JointId::RIGHT_LOWER_LEG;
            const JointId foot = left ? JointId::LEFT_FOOT : JointId::RIGHT_FOOT;
            if (p.y > (knee.y + ankle.y) * 0.5f)
            {
                weights.Blend(lower, upper, SmoothStep(knee.y - 0.04f, knee.y + 0.04f, p.y), leg_weight);
            }
            else
            {
                weights.Blend(foot, lower, SmoothStep(ankle.y - 0.01f, ankle.y + 0.05f, p.y), leg_weight);
            }
        }
        if (torso_weight > 0.0f)
        {
            Float hips = 0.0f;
            Float spine = 0.0f;
            Float chest = 0.0f;
            Float neck = 0.0f;
            if (p.y < (hips_y + spine_y) * 0.5f + 0.03f)
            {
                const Float t = SmoothStep(hips_y, hips_y + 0.1f, p.y);
                hips = 1.0f - t;
                spine = t;
            }
            else if (p.y < chest_y)
            {
                const Float t = SmoothStep(chest_y - 0.1f, chest_y, p.y);
                spine = 1.0f - t;
                chest = t;
            }
            else
            {
                const Float t = SmoothStep(neck_y - 0.05f, neck_y + 0.01f, p.y);
                chest = 1.0f - t;
                neck = t;
            }
            // The shoulders follow the shoulder joints.
            const Float shoulder = SmoothStep(0.11f, 0.18f, std::fabs(p.x)) *
                                   SmoothStep(chest_y + 0.08f, chest_y + 0.16f, p.y) * 0.8f;
            const JointId shoulder_joint = p.x >= 0.0f ? JointId::LEFT_SHOULDER : JointId::RIGHT_SHOULDER;
            const Float body = torso_weight * (1.0f - shoulder);
            weights.Add(JointId::HIPS, hips * body);
            weights.Add(JointId::SPINE, spine * body);
            weights.Add(JointId::CHEST, chest * body);
            weights.Add(JointId::NECK, neck * body);
            weights.Add(shoulder_joint, torso_weight * shoulder);
        }
        break;
    }
    case BasePart::COUNT:
        break;
    }
    return weights.Finish();
}
