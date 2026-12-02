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

class DesignerApp final : public GameApplication
{
  public:
    static DesignerApp *GetInstance();

    Bool DerrivedInitialize() override;
    Bool UpdateLoop(const Double elapsed_seconds) override;

    Bool SetConfig(const std::string &json);
    void SetFacePhoto(const UInt8 *rgba, const Int32 width, const Int32 height);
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
    FacePhoto facePhoto;
    FaceShape photoFaceShape;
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
