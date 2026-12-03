#pragma once
#include "character_config.h"
#include "face_shape.h"
#include "texture_atlas.h"
#include "ecs/core/game_application.h"
#include "primitive/mat4.h"
#include "resource/asset_proxy.h"
#include "resource/texture.h"
#include "resource/material.h"
#include "resource/mesh.h"

#include "compiled/warning_off.h"
#include <array>
#include <memory>
#include <string>
#include <vector>
#include "compiled/warning_on.h"

struct OrbitCamera
{
    Float yaw = 0.35f;
    Float pitch = 0.12f;
    Float distance = 3.2f;
    Float targetY = 0.9f;
};

// The face views the head is built from: the front photo (put on the face texture and giving
// the face widths) and side views from the right and the left (giving the depths). All are
// aligned by the web face capture; side views always look to the right of the image.
enum class FaceView : Int32
{
    FRONT,
    RIGHT_SIDE,
    LEFT_SIDE,
    COUNT
};

class DesignerApp final : public GameApplication
{
  public:
    static DesignerApp *GetInstance();

    Bool DerrivedInitialize() override;
    Bool UpdateLoop(const Double elapsed_seconds) override;

    Bool SetConfig(const std::string &json);
    void SetFacePhoto(const UInt8 *rgba, const Int32 width, const Int32 height);
    // Stores one view of the face (FaceView); null pixels clear it. UpdateFace scans the stored
    // views and rebuilds the head.
    void SetFaceView(const Int32 view, const UInt8 *rgba, const Int32 width, const Int32 height);
    // Stores the head picture of a view (the view zoomed out so the whole head and hair are on
    // it, see HEAD_VIEW_SCALE); null pixels clear it. Used by UpdateFace for the head shape and
    // the hair.
    void SetHeadView(const Int32 view, const UInt8 *rgba, const Int32 width, const Int32 height);
    // Landmark dots placed by hand on a view (u, v pairs on its photo): the front takes 7 (left
    // eye, right eye, nose, mouth, chin, left ear, right ear), a side view 4 (eye, nose tip,
    // mouth, chin). Any other count clears them, so the view's landmarks are detected again.
    void SetFaceDots(const Int32 view, const Float *values, const Int32 count);
    void UpdateFace();
    void ClearFacePhoto();
    void SetCamera(const OrbitCamera &camera);
    void Resize(const Int32 width, const Int32 height);
    void SetRetro(const Bool enabled);
    UInt32 ExportGlb();
    UInt32 ExportAtlasPng();
    const UInt8 *GetExportData() const;
    UInt32 GetTriangleCount() const;
    std::string GetConfigJson() const;
    std::string GetFaceShapeJson() const;

    void RenderScene();

  private:
    void RebuildCharacter();
    FaceShape GetActiveFaceShape() const;
    void UploadAtlas(const TextureAtlas &atlas);
    void UpdateCamera();
    void CreateEnvironment();

    CharacterConfig config;
    std::array<FacePhoto, static_cast<size_t>(FaceView::COUNT)> faceViews;
    std::array<FacePhoto, static_cast<size_t>(FaceView::COUNT)> headViews;
    FacePhoto facePhoto; // the front view, clipped to the face
    FaceShape photoFaceShape;
    FrontDots frontDots;
    std::array<SideDots, static_cast<size_t>(FaceView::COUNT)> sideDots;
    // What the last scan found on each side view, for the dots of the face scan dialog.
    std::array<FaceProfile, static_cast<size_t>(FaceView::COUNT)> sideProfiles;
    std::array<ProfileFeatures, static_cast<size_t>(FaceView::COUNT)> sideFeatures;
    OrbitCamera orbit;
    Int32 viewportWidth = 960;
    Int32 viewportHeight = 720;
    Bool readyNotified = false;
    Bool retro = true;
    UInt32 triangleCount = 0;

    resource::Mesh *characterMesh = nullptr;
    resource::Mesh *backgroundMesh = nullptr;
    resource::Mesh *groundMesh = nullptr;
    std::unique_ptr<resource::Material> characterMaterial;
    std::unique_ptr<resource::Material> backgroundMaterial;
    std::unique_ptr<resource::Material> groundMaterial;
    UInt32 atlasTextureId = 0;
    resource::AssetProxy<resource::Texture> atlasTexture;

    std::vector<UInt8> exportBuffer;
};
