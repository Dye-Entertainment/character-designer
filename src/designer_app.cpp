#include "designer_app.h"
#include "character_config_utils.h"
#include "base_model.h"
#include "character_generator.h"
#include "face_scan.h"
#include "head_scan.h"
#include "glb_writer.h"
#include "mesh_builder_utils.h"
#include "texture_atlas_utils.h"
#include "core/scene.h"
#include "core/scene_manager.h"
#include "graphics/renderer.h"
#include "graphics/transform.h"
#include "graphics/vertex_layout.h"
#include "math/evogine_math.h"
#include "resource/asset_manager.h"
#include "resource/material.h"
#include "resource/mesh.h"
#include "resource/shader_program.h"
#include "utils/logger.h"

#include "compiled/warning_off.h"
#include <glad/glad.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "compiled/warning_on.h"

namespace
{
DesignerApp *designerInstance = nullptr;
constexpr Float PI = 3.14159265358979f;

class DesignerScene final : public core::Scene
{
  public:
    void Update(const double) override
    {
    }

    void Render() override
    {
        DesignerApp::GetInstance()->RenderScene();
    }
};

VertexLayout CharacterLayout()
{
    return VertexLayout{
        {VertexAttribute{VertexAttribute::Semantic::Position, VertexAttribute::Type::Float3},
         VertexAttribute{VertexAttribute::Semantic::Normal, VertexAttribute::Type::Float3},
         VertexAttribute{VertexAttribute::Semantic::UV, VertexAttribute::Type::Float2}}
    };
}

VertexLayout PositionLayout()
{
    return VertexLayout{
        {VertexAttribute{VertexAttribute::Semantic::Position, VertexAttribute::Type::Float3}}
    };
}

Mat4 PerspectiveRightHanded(const Float fov_y_radians, const Float aspect, const Float near_plane,
                            const Float far_plane)
{
    const Float f = 1.0f / std::tan(fov_y_radians * 0.5f);
    Mat4 matrix = Mat4::GetIdentity();
    matrix[0][0] = f / aspect;
    matrix[1][1] = f;
    matrix[2][2] = (far_plane + near_plane) / (near_plane - far_plane);
    matrix[2][3] = -1.0f;
    matrix[3][2] = 2.0f * far_plane * near_plane / (near_plane - far_plane);
    matrix[3][3] = 0.0f;
    return matrix;
}

Mat4 LookAtRightHanded(const FVec3 &eye, const FVec3 &center, const FVec3 &up)
{
    const FVec3 f = math::GetNormalized(center - eye);
    const FVec3 s = math::GetNormalized(math::GetCrossProduct(f, up));
    const FVec3 u = math::GetCrossProduct(s, f);
    Mat4 matrix = Mat4::GetIdentity();
    matrix[0][0] = s.x;
    matrix[1][0] = s.y;
    matrix[2][0] = s.z;
    matrix[0][1] = u.x;
    matrix[1][1] = u.y;
    matrix[2][1] = u.z;
    matrix[0][2] = -f.x;
    matrix[1][2] = -f.y;
    matrix[2][2] = -f.z;
    matrix[3][0] = -math::GetDotProduct(s, eye);
    matrix[3][1] = -math::GetDotProduct(u, eye);
    matrix[3][2] = math::GetDotProduct(f, eye);
    return matrix;
}
} // namespace

DesignerApp *DesignerApp::GetInstance()
{
    return designerInstance;
}

Bool DesignerApp::DerrivedInitialize()
{
    designerInstance = this;
    auto *asset_manager = resource::AssetManager::GetInstance();

    const auto character_shader = asset_manager->Load<resource::ShaderProgram>(
        resource::AssetPath("game://shaders/character.shaderprogram")
    );
    const auto background_shader = asset_manager->Load<resource::ShaderProgram>(
        resource::AssetPath("game://shaders/background.shaderprogram")
    );
    const auto ground_shader = asset_manager->Load<resource::ShaderProgram>(
        resource::AssetPath("game://shaders/ground.shaderprogram")
    );
    if (!character_shader.isValid() || !background_shader.isValid() || !ground_shader.isValid())
    {
        LOGERROR("Failed to load designer shaders");
        return false;
    }

    characterMaterial = std::make_unique<resource::Material>(character_shader);
    backgroundMaterial = std::make_unique<resource::Material>(background_shader);
    groundMaterial = std::make_unique<resource::Material>(ground_shader);

    TextureAtlas atlas = BuildTextureAtlas(config, nullptr, FaceShape{});
    atlasTextureId = graphics::Renderer::GetInstance()->SetupTexture(
        atlas.rgba.data(), IVec2{atlas.width, atlas.height}, graphics::TextureFormat::RGBA8,
        graphics::FilterMode::Nearest, graphics::WrapMode::Clamp
    );
    atlasTexture = asset_manager->AddAsset<resource::Texture>(
        resource::AssetPath("character_atlas"),
        new resource::Texture(atlasTextureId, IVec2{atlas.width, atlas.height}, 4)
    );
    characterMaterial->Set("uAtlas", atlasTexture);
    characterMaterial->Set("uLightDirection", FVec3(-0.45f, -0.8f, -0.55f));
    SetRetro(retro);

    CreateEnvironment();
    RebuildCharacter();

    core::SceneManager::GetInstance()->AddScene("Designer", new DesignerScene());
    return true;
}

void DesignerApp::CreateEnvironment()
{
    Float background_vertices[] = {-1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f, -1.0f, 3.0f, 0.0f};
    UInt32 background_indices[] = {0, 1, 2};
    backgroundMesh = graphics::Renderer::GetInstance()->SetupMesh(
        reinterpret_cast<Byte *>(background_vertices), sizeof(background_vertices),
        reinterpret_cast<Byte *>(background_indices), 3, graphics::IndexType::UnsignedInt,
        PositionLayout()
    );
    backgroundMaterial->Set("uTopColor", FVec3(0.86f, 0.89f, 0.95f));
    backgroundMaterial->Set("uBottomColor", FVec3(0.62f, 0.67f, 0.78f));

    constexpr UInt32 segments = 40;
    std::vector<Float> ground_vertices{0.0f, 0.0f, 0.0f};
    std::vector<UInt32> ground_indices;
    for (UInt32 i = 0; i < segments; ++i)
    {
        const Float angle = 2.0f * PI * static_cast<Float>(i) / segments;
        ground_vertices.push_back(std::cos(angle) * 1.4f);
        ground_vertices.push_back(0.0f);
        ground_vertices.push_back(std::sin(angle) * 1.4f);
        ground_indices.push_back(0);
        ground_indices.push_back(1 + (i + 1) % segments);
        ground_indices.push_back(1 + i);
    }
    groundMesh = graphics::Renderer::GetInstance()->SetupMesh(
        reinterpret_cast<Byte *>(ground_vertices.data()),
        static_cast<UInt32>(ground_vertices.size() * sizeof(Float)),
        reinterpret_cast<Byte *>(ground_indices.data()),
        static_cast<UInt32>(ground_indices.size()), graphics::IndexType::UnsignedInt,
        PositionLayout()
    );
    groundMaterial->Set("uGroundColor", FVec3(0.78f, 0.8f, 0.86f));
}

FaceShape DesignerApp::GetActiveFaceShape() const
{
    const Bool has_view = std::any_of(faceViews.begin(), faceViews.end(),
                                      [](const FacePhoto &view) { return view.width > 0; });
    return config.usePhotoFace && has_view ? photoFaceShape : FaceShape{};
}

void DesignerApp::RebuildCharacter()
{
    const GeneratedCharacter character = GenerateCharacter(config, GetActiveFaceShape());
    const std::vector<Float> vertices = GetInterleavedRenderVertices(character.mesh);
    const auto &indices = character.mesh.indices;
    triangleCount = ::GetTriangleCount(character.mesh);
    auto *renderer = graphics::Renderer::GetInstance();
    const UInt32 vertex_bytes = static_cast<UInt32>(vertices.size() * sizeof(Float));

    if (characterMesh == nullptr)
    {
        characterMesh = renderer->SetupMesh(
            reinterpret_cast<const Byte *>(vertices.data()), vertex_bytes,
            reinterpret_cast<const Byte *>(indices.data()), static_cast<UInt32>(indices.size()),
            graphics::IndexType::UnsignedInt, CharacterLayout()
        );
    }
    else
    {
        renderer->UpdateMesh(
            characterMesh, reinterpret_cast<const Byte *>(vertices.data()), vertex_bytes,
            reinterpret_cast<const Byte *>(indices.data()), static_cast<UInt32>(indices.size())
        );
    }

    UploadAtlas(BuildTextureAtlas(config, &facePhoto, GetActiveFaceShape()));
}

void DesignerApp::UploadAtlas(const TextureAtlas &atlas)
{
    glBindTexture(GL_TEXTURE_2D, atlasTextureId);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(
        GL_TEXTURE_2D, 0, 0, 0, atlas.width, atlas.height, GL_RGBA, GL_UNSIGNED_BYTE,
        atlas.rgba.data()
    );
}

void DesignerApp::UpdateCamera()
{
    const Float aspect =
        static_cast<Float>(viewportWidth) / static_cast<Float>(std::max(viewportHeight, 1));
    const FVec3 target(0.0f, orbit.targetY, 0.0f);
    const FVec3 eye = target + FVec3(std::cos(orbit.pitch) * std::sin(orbit.yaw),
                                     std::sin(orbit.pitch),
                                     std::cos(orbit.pitch) * std::cos(orbit.yaw)) *
                                   orbit.distance;
    auto &camera = graphics::Renderer::GetInstance()->GetCamera();
    camera.view = LookAtRightHanded(eye, target, FVec3(0.0f, 1.0f, 0.0f));
    camera.projection = PerspectiveRightHanded(PI / 6.0f, aspect, 0.05f, 50.0f);
    camera.position = FVec4(eye.x, eye.y, eye.z, 1.0f);
}

void DesignerApp::RenderScene()
{
    UpdateCamera();
    auto *renderer = graphics::Renderer::GetInstance();
    // The canvas drawable size comes from JS (smaller in PS1 mode) and can differ from the size
    // SDL reports for the window; the renderer restores this viewport whenever it binds the screen.
    renderer->OnWindowResize(IVec2{viewportWidth, viewportHeight});
    const graphics::Transform identity = graphics::Transform::GetIdentity();
    renderer->SubmitOpaqueMesh(backgroundMesh, backgroundMaterial.get(), identity);
    renderer->SubmitOpaqueMesh(groundMesh, groundMaterial.get(), identity);
    renderer->SubmitOpaqueMesh(characterMesh, characterMaterial.get(), identity);

    if (!readyNotified)
    {
        readyNotified = true;
#ifdef __EMSCRIPTEN__
        EM_ASM({
            if (Module.onEngineReady)
            {
                Module.onEngineReady();
            }
        });
#endif
    }
}

Bool DesignerApp::UpdateLoop(const Double)
{
    return true;
}

Bool DesignerApp::SetConfig(const std::string &json)
{
    CharacterConfig next = config;
    if (!ParseCharacterConfig(json, next))
    {
        return false;
    }
    config = next;
    RebuildCharacter();
    return true;
}

void DesignerApp::SetFacePhoto(const UInt8 *rgba, const Int32 width, const Int32 height)
{
    SetFaceView(static_cast<Int32>(FaceView::FRONT), rgba, width, height);
    UpdateFace();
}

namespace
{
Bool StorePicture(FacePhoto &photo, const UInt8 *rgba, const Int32 width, const Int32 height)
{
    if (rgba == nullptr || width <= 0 || height <= 0)
    {
        photo = FacePhoto{};
        return true;
    }
    if (width > 2048 || height > 2048)
    {
        LOGERROR("Invalid face photo %ix%i", width, height);
        return false;
    }
    photo.width = width;
    photo.height = height;
    photo.rgba.assign(rgba, rgba + static_cast<size_t>(width) * height * 4);
    return true;
}
} // namespace

void DesignerApp::SetFaceView(const Int32 view, const UInt8 *rgba, const Int32 width,
                              const Int32 height)
{
    if (view < 0 || view >= static_cast<Int32>(FaceView::COUNT))
    {
        LOGERROR("Invalid face view %i", view);
        return;
    }
    StorePicture(faceViews[static_cast<size_t>(view)], rgba, width, height);
}

void DesignerApp::SetHeadView(const Int32 view, const UInt8 *rgba, const Int32 width,
                              const Int32 height)
{
    if (view < 0 || view >= static_cast<Int32>(FaceView::COUNT))
    {
        LOGERROR("Invalid face view %i", view);
        return;
    }
    StorePicture(headViews[static_cast<size_t>(view)], rgba, width, height);
}

void DesignerApp::SetFaceDots(const Int32 view, const Float *values, const Int32 count)
{
    if (view < 0 || view >= static_cast<Int32>(FaceView::COUNT))
    {
        LOGERROR("Invalid face view %i", view);
        return;
    }
    auto point = [values](const Int32 index)
    {
        return DotPoint{std::clamp(values[index * 2], -0.5f, 1.5f),
                        std::clamp(values[index * 2 + 1], -0.5f, 1.5f)};
    };
    if (view == static_cast<Int32>(FaceView::FRONT))
    {
        frontDots = FrontDots{};
        if (values != nullptr && count == 7)
        {
            frontDots = FrontDots{true,     point(0), point(1), point(2),
                                  point(3), point(4), point(5), point(6)};
        }
        return;
    }
    SideDots &dots = sideDots[static_cast<size_t>(view)];
    dots = SideDots{};
    if (values != nullptr && count == 4)
    {
        dots = SideDots{true, point(0), point(1), point(2), point(3)};
    }
}

void DesignerApp::UpdateFace()
{
    const FacePhoto &front = faceViews[static_cast<size_t>(FaceView::FRONT)];
    facePhoto = front;
    photoFaceShape = front.width > 0 ? ScanFacePhoto(front, frontDots) : FaceShape{};
    if (front.width > 0)
    {
        ClipPhotoToFace(facePhoto, photoFaceShape);
    }

    std::vector<ProfileFeatures> sides;
    std::vector<HeadSideView> head_sides;
    Bool has_view = front.width > 0;
    for (const FaceView view : {FaceView::RIGHT_SIDE, FaceView::LEFT_SIDE})
    {
        const size_t index = static_cast<size_t>(view);
        const FacePhoto &photo = faceViews[index];
        sideProfiles[index] = FaceProfile{};
        sideFeatures[index] = ProfileFeatures{};
        if (photo.width == 0)
        {
            continue;
        }
        has_view = true;
        if (ScanFaceProfile(photo, sideProfiles[index], sideDots[index]))
        {
            sideFeatures[index] = ExtractProfileFeatures(sideProfiles[index]);
            sides.push_back(sideFeatures[index]);
            head_sides.push_back(
                HeadSideView{&headViews[index], sideProfiles[index], sideFeatures[index]}
            );
        }
    }
    ApplySideViews(photoFaceShape, sides, GetBaseModel().face.profile);
    // The head outline and the hair, from the head pictures.
    const FacePhoto &front_head = headViews[static_cast<size_t>(FaceView::FRONT)];
    photoFaceShape.head = BuildHeadScan(GetBaseModel(), photoFaceShape,
                                        front.width > 0 ? &front_head : nullptr, head_sides);
    config.usePhotoFace = has_view;
    RebuildCharacter();
}

void DesignerApp::ClearFacePhoto()
{
    for (FacePhoto &view : faceViews)
    {
        view = FacePhoto{};
    }
    for (FacePhoto &view : headViews)
    {
        view = FacePhoto{};
    }
    facePhoto = FacePhoto{};
    photoFaceShape = FaceShape{};
    frontDots = FrontDots{};
    sideDots = {};
    sideProfiles = {};
    sideFeatures = {};
    config.usePhotoFace = false;
    RebuildCharacter();
}

void DesignerApp::SetCamera(const OrbitCamera &camera)
{
    orbit = camera;
}

void DesignerApp::Resize(const Int32 width, const Int32 height)
{
    viewportWidth = std::max(width, 1);
    viewportHeight = std::max(height, 1);
    characterMaterial->Set(
        "uSnapResolution",
        FVec2{static_cast<Float>(viewportWidth), static_cast<Float>(viewportHeight)}
    );
}

void DesignerApp::SetRetro(const Bool enabled)
{
    retro = enabled;
    characterMaterial->Set("uRetro", retro ? 1.0f : 0.0f);
    characterMaterial->Set(
        "uSnapResolution",
        FVec2{static_cast<Float>(viewportWidth), static_cast<Float>(viewportHeight)}
    );
}

UInt32 DesignerApp::ExportGlb()
{
    const GeneratedCharacter character = GenerateCharacter(config, GetActiveFaceShape());
    const std::vector<UInt8> png =
        EncodeAtlasPng(BuildTextureAtlas(config, &facePhoto, GetActiveFaceShape()));
    exportBuffer = WriteCharacterGlb(character, png, SerializeCharacterConfig(config));
    return static_cast<UInt32>(exportBuffer.size());
}

UInt32 DesignerApp::ExportAtlasPng()
{
    exportBuffer = EncodeAtlasPng(BuildTextureAtlas(config, &facePhoto, GetActiveFaceShape()));
    return static_cast<UInt32>(exportBuffer.size());
}

const UInt8 *DesignerApp::GetExportData() const
{
    return exportBuffer.data();
}

UInt32 DesignerApp::GetTriangleCount() const
{
    return triangleCount;
}

namespace
{
std::string DotsJson(const std::vector<DotPoint> &points)
{
    std::string json = "[";
    char buffer[48];
    for (size_t i = 0; i < points.size(); ++i)
    {
        std::snprintf(buffer, sizeof(buffer), "%s%.4f,%.4f", i > 0 ? "," : "", points[i].u,
                      points[i].v);
        json += buffer;
    }
    return json + "]";
}

// The front landmarks as dots: the ones placed by hand, or where the scan found them.
std::vector<DotPoint> FrontDotsOf(const FaceShape &shape, const FrontDots &dots)
{
    if (dots.set)
    {
        return {dots.leftEye, dots.rightEye, dots.nose,    dots.mouth,
                dots.chin,    dots.leftEar,  dots.rightEar};
    }
    const Float c = std::cos(shape.eyeTilt);
    const Float s = std::sin(shape.eyeTilt);
    auto at = [&](const Float x, const Float y)
    { return DotPoint{shape.centerU + c * x - s * y, shape.eyeV + s * x + c * y}; };
    const Float h = shape.eyeHalfSpacing;
    const Float ear_y = (shape.noseV - shape.eyeV) * 0.5f;
    return {at(-h, 0.0f),
            at(h, 0.0f),
            at(0.0f, shape.noseV - shape.eyeV),
            at(0.0f, shape.mouthV - shape.eyeV),
            at(0.0f, shape.chinV - shape.eyeV),
            at(-shape.faceHalfWidth, ear_y),
            at(shape.faceHalfWidth, ear_y)};
}

// A side view's dots: the ones placed by hand, where the scan found the features, or none.
std::vector<DotPoint> SideDotsOf(const SideDots &dots, const FaceProfile &profile,
                                 const ProfileFeatures &features)
{
    if (dots.set)
    {
        return {dots.eye, dots.nose, dots.mouth, dots.chin};
    }
    if (!features.valid)
    {
        return {};
    }
    auto at = [&profile](const Float forward, const Float t)
    { return DotPoint{0.5f + forward * profile.unitU, profile.eyeV + t * profile.unitV}; };
    // The eye is about a third of the eye-to-mouth height behind the top of the nose.
    return {at(features.sellion - 0.35f, 0.0f), at(features.noseTip, features.noseT),
            at(features.lips, 1.0f), at(features.chin, features.chinT)};
}
// What the head pictures gave: "head" (outlines found: front, sides), whether the widths and
// the profile come from them, and the hair (colour, and how far it reaches above the base
// character's head, in eye-to-mouth heights).
std::string HeadJson(const FaceShape &shape)
{
    const HeadScan *head = shape.head.get();
    if (head == nullptr)
    {
        return "\"head\":null,";
    }
    char buffer[256];
    std::snprintf(
        buffer, sizeof(buffer),
        "\"head\":{\"front\":%s,\"sides\":%i,\"widths\":%s,\"profile\":%s,\"hair\":%s,"
        "\"hairColor\":\"#%02x%02x%02x\",\"hairHeight\":%.3f},",
        head->front.valid ? "true" : "false", static_cast<Int32>(head->sides.size()),
        head->hasWidths ? "true" : "false", head->hasProfile ? "true" : "false",
        head->hasHair ? "true" : "false", head->hairColor[0], head->hairColor[1],
        head->hairColor[2], head->hairHeight
    );
    return buffer;
}
} // namespace

std::string DesignerApp::GetFaceShapeJson() const
{
    const FaceShape shape = GetActiveFaceShape();
    std::string dots = "{";
    if (faceViews[static_cast<size_t>(FaceView::FRONT)].width > 0)
    {
        dots += "\"front\":" + DotsJson(FrontDotsOf(photoFaceShape, frontDots)) + ",";
    }
    for (const FaceView view : {FaceView::RIGHT_SIDE, FaceView::LEFT_SIDE})
    {
        const size_t index = static_cast<size_t>(view);
        if (faceViews[index].width > 0)
        {
            const auto points =
                SideDotsOf(sideDots[index], sideProfiles[index], sideFeatures[index]);
            dots += std::string(view == FaceView::RIGHT_SIDE ? "\"right\":" : "\"left\":") +
                    DotsJson(points) + ",";
        }
    }
    if (dots.size() > 1)
    {
        dots.pop_back();
    }
    dots += "}";
    char buffer[1024];
    std::snprintf(
        buffer, sizeof(buffer),
        "{\"browV\":%.3f,\"eyeV\":%.3f,\"eyeHalfSpacing\":%.3f,\"noseV\":%.3f,"
        "\"noseHalfWidth\":%.3f,\"mouthV\":%.3f,\"mouthHalfWidth\":%.3f,\"chinV\":%.3f,"
        "\"foreheadWidth\":%.3f,\"cheekWidth\":%.3f,\"jawWidth\":%.3f,\"chinWidth\":%.3f,"
        "\"noseDepth\":%.3f,\"browForward\":%.3f,\"lipForward\":%.3f,\"chinForward\":%.3f,"
        "\"headLength\":%.3f,\"sideViews\":%i,\"unitMm\":%.2f,\"centerU\":%.3f,"
        "\"eyeTilt\":%.3f,\"faceHalfWidth\":%.3f,\"manualDots\":%s,%s\"dots\":",
        shape.browV, shape.eyeV, shape.eyeHalfSpacing, shape.noseV, shape.noseHalfWidth,
        shape.mouthV, shape.mouthHalfWidth, shape.chinV, shape.foreheadWidth, shape.cheekWidth,
        shape.jawWidth, shape.chinWidth, shape.noseDepth, shape.browForward, shape.lipForward,
        shape.chinForward, shape.headLength, shape.sideViews,
        // Size of the side view offsets (eye-to-mouth heights) on this character, in mm.
        GetBaseModel().face.profileUnit * 1000.0f * config.height * config.headSize,
        shape.centerU, shape.eyeTilt, shape.faceHalfWidth, shape.manualDots ? "true" : "false",
        HeadJson(shape).c_str()
    );
    return buffer + dots + "}";
}

std::string DesignerApp::GetConfigJson() const
{
    return SerializeCharacterConfig(config);
}

