#pragma once
#include "face_shape.h"
#include "texture_atlas.h"

struct CharacterConfig;

// Paints the base character's texture for the config (colours, clothing styles, facial hair)
// with the photo face, aligned by photo_shape's landmarks, and the palette.
TextureAtlas BuildTextureAtlas(const CharacterConfig &config, const FacePhoto *photo,
                               const FaceShape &photo_shape);
std::vector<UInt8> EncodeAtlasPng(const TextureAtlas &atlas);
