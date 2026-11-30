#pragma once
#include "texture_atlas.h"

struct CharacterConfig;

TextureAtlas BuildTextureAtlas(const CharacterConfig &config, const FacePhoto *photo);
std::vector<UInt8> EncodeAtlasPng(const TextureAtlas &atlas);
