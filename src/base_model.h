#pragma once
#include "face_shape.h"
#include "mesh_builder.h"
#include "skeleton.h"

#include "compiled/warning_off.h"
#include <array>
#include <string>
#include <vector>
#include "compiled/warning_on.h"

struct CharacterConfig;

// The base character: an artist made, textured low poly mesh (resources/models, converted by
// tools/import_base_model.py). The designer deforms it (height, build, head size, face shape),
// rigs it to the skeleton and repaints its texture (skin, hair and clothes colours and styles,
// the photo face).

enum class BasePart : UInt8
{
    HEAD,
    TORSO, // the body mesh: torso, neck base and legs
    LEFT_ARM,
    RIGHT_ARM,
    LEFT_FOOT,
    RIGHT_FOOT,
    COUNT
};

// Region ids of the texture (R channel of base_character_regions.png, low nibble).
enum class TextureRegion : UInt8
{
    NONE,
    SKIN,
    HAIR,
    TOP,
    TOP_TRIM,
    BOTTOM,
    SHOE,
    DETAIL,
    COUNT
};

struct BaseVertex
{
    FVec3 position{0.0f, 0.0f, 0.0f};
    // Texture coordinates with v pointing down (row 0 at the top of the texture).
    FVec2 uv{0.0f, 0.0f};
};

struct BaseMeshPart
{
    BasePart part = BasePart::TORSO;
    std::vector<BaseVertex> vertices;
    std::vector<UInt32> triangles;
};

// Where the face features are on the texture (0..1, v down) and on the mesh (metres).
struct BaseFaceLandmarks
{
    Float centerU = 0.0f;
    Float eyeHalfSpacing = 0.0f;
    Float browV = 0.0f;
    Float eyeV = 0.0f;
    Float noseV = 0.0f;
    Float mouthV = 0.0f;
    Float chinV = 0.0f;
    Float hairlineV = 0.0f;
    Float leftU = 0.0f;
    Float rightU = 0.0f;

    FVec3 leftEye{0.0f, 0.0f, 0.0f};
    FVec3 rightEye{0.0f, 0.0f, 0.0f};
    FVec3 bridge{0.0f, 0.0f, 0.0f};
    FVec3 brow{0.0f, 0.0f, 0.0f};
    FVec3 nose{0.0f, 0.0f, 0.0f};
    FVec3 mouth{0.0f, 0.0f, 0.0f};
    FVec3 chin{0.0f, 0.0f, 0.0f};
    FVec3 hairline{0.0f, 0.0f, 0.0f};

    // The head's side outline, measured like a side view photo (ScanFaceProfile): rows and
    // depths are in eye-to-mouth heights (profileUnit metres) below the eyes (at profileEyeY).
    Float profileEyeY = 0.0f;
    Float profileUnit = 0.06f;
    ProfileFeatures profile;
    // The outline itself (front and back of each row), and the half width of each row (the
    // head seen from the front), in the same rows and units.
    FaceProfile outline;
    Float halfWidth[PROFILE_ROWS] = {};
    Bool hasHalfWidth[PROFILE_ROWS] = {};
    // Highest point of the head, in eye-to-mouth heights above the eyes.
    Float top = 2.0f;
};

struct BaseTexel
{
    TextureRegion region = TextureRegion::NONE;
    BasePart part = BasePart::TORSO; // only HEAD, TORSO, LEFT_ARM (any arm) or LEFT_FOOT (any foot)
    Float height = 0.0f;             // y of the texel on the base mesh, metres
    Float side = 0.0f;               // |x|
    Float depth = 0.0f;              // z
};

struct BaseModel
{
    Bool loaded = false;
    std::vector<BaseMeshPart> parts;
    std::array<FVec3, static_cast<size_t>(JointId::COUNT)> joints{};
    BaseFaceLandmarks face;

    Int32 textureWidth = 0;
    Int32 textureHeight = 0;
    std::vector<UInt8> texture; // RGBA
    std::vector<UInt8> regions; // RGBA, see BaseTexel
    std::array<std::array<Float, 3>, static_cast<size_t>(TextureRegion::COUNT)> regionMeans{};

    BaseTexel GetTexel(const Int32 x, const Int32 y) const;
};

// Loads the base character from the preloaded resources the first time it is called.
const BaseModel &GetBaseModel();

// Moves a point of the base head to the shape of the scanned face (face widths and depths), in
// the base character's own size. DeformBasePoint is ScaleHeadPoint(FitHeadPoint(...)) for the
// head; the hair built from the pictures is made between the two.
FVec3 FitHeadPoint(const BaseModel &model, const FaceShape &face, const FVec3 &position);
FVec3 ScaleHeadPoint(const BaseModel &model, const CharacterConfig &config, const FVec3 &position);

// Moves a point of the base mesh (or a joint) to where it is for this character's height,
// build and head size, and the face shape of a scanned photo.
FVec3 DeformBasePoint(
    const BaseModel &model, const BasePart part, const FVec3 &position,
    const CharacterConfig &config, const FaceShape &face
);

// Joint weights of a base mesh vertex (position before deformation).
SkinWeights GetBaseSkinWeights(const BaseModel &model, const BasePart part, const FVec3 &position);
