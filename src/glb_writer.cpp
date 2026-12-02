#include "glb_writer.h"
#include "skeleton_utils.h"

#include "compiled/warning_off.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstring>
#include <limits>
#include "compiled/warning_on.h"

namespace
{
constexpr UInt32 GLB_MAGIC = 0x46546C67;
constexpr UInt32 GLB_VERSION = 2;
constexpr UInt32 CHUNK_JSON = 0x4E4F534A;
constexpr UInt32 CHUNK_BIN = 0x004E4942;
constexpr Int32 COMPONENT_UNSIGNED_BYTE = 5121;
constexpr Int32 COMPONENT_UNSIGNED_SHORT = 5123;
constexpr Int32 COMPONENT_UNSIGNED_INT = 5125;
constexpr Int32 COMPONENT_FLOAT = 5126;
constexpr Int32 TARGET_ARRAY_BUFFER = 34962;
constexpr Int32 TARGET_ELEMENT_ARRAY_BUFFER = 34963;

class BinaryBuffer final
{
  public:
    size_t Append(const void *data, const size_t size)
    {
        while (bytes.size() % 4 != 0)
        {
            bytes.push_back(0);
        }
        const size_t offset = bytes.size();
        const auto *source = static_cast<const UInt8 *>(data);
        bytes.insert(bytes.end(), source, source + size);
        return offset;
    }

    std::vector<UInt8> bytes;
};

void AppendUInt32(std::vector<UInt8> &output, const UInt32 value)
{
    for (Int32 i = 0; i < 4; ++i)
    {
        output.push_back(static_cast<UInt8>((value >> (i * 8)) & 0xFF));
    }
}

Int32 AddBufferView(
    nlohmann::json &gltf, BinaryBuffer &buffer, const void *data, const size_t size,
    const Int32 target
)
{
    const size_t offset = buffer.Append(data, size);
    nlohmann::json view = {{"buffer", 0}, {"byteOffset", offset}, {"byteLength", size}};
    if (target != 0)
    {
        view["target"] = target;
    }
    gltf["bufferViews"].push_back(view);
    return static_cast<Int32>(gltf["bufferViews"].size() - 1);
}

Int32 AddAccessor(
    nlohmann::json &gltf, const Int32 view, const Int32 component_type, const size_t count,
    const char *type, const nlohmann::json &minimum = nullptr,
    const nlohmann::json &maximum = nullptr
)
{
    nlohmann::json accessor = {
        {"bufferView", view}, {"componentType", component_type}, {"count", count}, {"type", type}
    };
    if (!minimum.is_null())
    {
        accessor["min"] = minimum;
        accessor["max"] = maximum;
    }
    gltf["accessors"].push_back(accessor);
    return static_cast<Int32>(gltf["accessors"].size() - 1);
}
} // namespace

std::vector<UInt8> WriteCharacterGlb(
    const GeneratedCharacter &character, const std::vector<UInt8> &png,
    const std::string &config_json
)
{
    const MeshBuilder &mesh = character.mesh;
    const Skeleton &skeleton = character.skeleton;
    const size_t vertex_count = mesh.vertices.size();

    std::vector<Float> positions;
    std::vector<Float> normals;
    std::vector<Float> uvs;
    std::vector<UInt8> joints;
    std::vector<Float> weights;
    positions.reserve(vertex_count * 3);
    normals.reserve(vertex_count * 3);
    uvs.reserve(vertex_count * 2);
    joints.reserve(vertex_count * 4);
    weights.reserve(vertex_count * 4);

    Float minimum[3] = {std::numeric_limits<Float>::max(), std::numeric_limits<Float>::max(),
                        std::numeric_limits<Float>::max()};
    Float maximum[3] = {std::numeric_limits<Float>::lowest(), std::numeric_limits<Float>::lowest(),
                        std::numeric_limits<Float>::lowest()};

    for (const MeshVertex &vertex : mesh.vertices)
    {
        const Float p[3] = {vertex.position.x, vertex.position.y, vertex.position.z};
        for (Int32 i = 0; i < 3; ++i)
        {
            positions.push_back(p[i]);
            minimum[i] = std::min(minimum[i], p[i]);
            maximum[i] = std::max(maximum[i], p[i]);
        }
        normals.push_back(vertex.normal.x);
        normals.push_back(vertex.normal.y);
        normals.push_back(vertex.normal.z);
        uvs.push_back(vertex.uv.x);
        uvs.push_back(vertex.uv.y);

        Float total = 0.0f;
        for (const Float weight : vertex.skin.weights)
        {
            total += weight;
        }
        for (Int32 i = 0; i < 4; ++i)
        {
            const Float weight = total > 0.0f ? vertex.skin.weights[i] / total : (i == 0 ? 1.0f : 0.0f);
            joints.push_back(weight > 0.0f ? vertex.skin.joints[i] : 0);
            weights.push_back(weight);
        }
    }

    nlohmann::json gltf;
    gltf["asset"] = {{"version", "2.0"}, {"generator", "Evogine Character Designer"}};
    gltf["bufferViews"] = nlohmann::json::array();
    gltf["accessors"] = nlohmann::json::array();
    BinaryBuffer buffer;

    const Int32 position_accessor = AddAccessor(
        gltf,
        AddBufferView(gltf, buffer, positions.data(), positions.size() * sizeof(Float),
                      TARGET_ARRAY_BUFFER),
        COMPONENT_FLOAT, vertex_count, "VEC3", {minimum[0], minimum[1], minimum[2]},
        {maximum[0], maximum[1], maximum[2]}
    );
    const Int32 normal_accessor = AddAccessor(
        gltf,
        AddBufferView(gltf, buffer, normals.data(), normals.size() * sizeof(Float),
                      TARGET_ARRAY_BUFFER),
        COMPONENT_FLOAT, vertex_count, "VEC3"
    );
    const Int32 uv_accessor = AddAccessor(
        gltf,
        AddBufferView(gltf, buffer, uvs.data(), uvs.size() * sizeof(Float), TARGET_ARRAY_BUFFER),
        COMPONENT_FLOAT, vertex_count, "VEC2"
    );
    const Int32 joints_accessor = AddAccessor(
        gltf, AddBufferView(gltf, buffer, joints.data(), joints.size(), TARGET_ARRAY_BUFFER),
        COMPONENT_UNSIGNED_BYTE, vertex_count, "VEC4"
    );
    const Int32 weights_accessor = AddAccessor(
        gltf,
        AddBufferView(gltf, buffer, weights.data(), weights.size() * sizeof(Float),
                      TARGET_ARRAY_BUFFER),
        COMPONENT_FLOAT, vertex_count, "VEC4"
    );

    Int32 index_accessor = 0;
    if (vertex_count <= std::numeric_limits<UInt16>::max())
    {
        std::vector<UInt16> indices(mesh.indices.begin(), mesh.indices.end());
        index_accessor = AddAccessor(
            gltf,
            AddBufferView(gltf, buffer, indices.data(), indices.size() * sizeof(UInt16),
                          TARGET_ELEMENT_ARRAY_BUFFER),
            COMPONENT_UNSIGNED_SHORT, indices.size(), "SCALAR"
        );
    }
    else
    {
        index_accessor = AddAccessor(
            gltf,
            AddBufferView(gltf, buffer, mesh.indices.data(), mesh.indices.size() * sizeof(UInt32),
                          TARGET_ELEMENT_ARRAY_BUFFER),
            COMPONENT_UNSIGNED_INT, mesh.indices.size(), "SCALAR"
        );
    }

    const size_t joint_count = skeleton.joints.size();
    std::vector<Float> inverse_bind_matrices;
    inverse_bind_matrices.reserve(joint_count * 16);
    for (const Joint &joint : skeleton.joints)
    {
        const Float matrix[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                  0.0f, 0.0f, 1.0f, 0.0f, -joint.worldPosition.x,
                                  -joint.worldPosition.y, -joint.worldPosition.z, 1.0f};
        inverse_bind_matrices.insert(inverse_bind_matrices.end(), matrix, matrix + 16);
    }
    const Int32 inverse_bind_accessor = AddAccessor(
        gltf,
        AddBufferView(gltf, buffer, inverse_bind_matrices.data(),
                      inverse_bind_matrices.size() * sizeof(Float), 0),
        COMPONENT_FLOAT, joint_count, "MAT4"
    );

    const Int32 image_view = AddBufferView(gltf, buffer, png.data(), png.size(), 0);

    const Int32 joint_node_offset = 1;
    nlohmann::json nodes = nlohmann::json::array();
    nodes.push_back({{"name", "Character"},
                     {"mesh", 0},
                     {"skin", 0},
                     {"extras", {{"characterConfig", nlohmann::json::parse(config_json, nullptr, false)}}}});

    nlohmann::json skin_joints = nlohmann::json::array();
    for (size_t i = 0; i < joint_count; ++i)
    {
        const FVec3 translation = GetLocalTranslation(skeleton, static_cast<UInt32>(i));
        nlohmann::json node = {
            {"name", skeleton.joints[i].name},
            {"translation", {translation.x, translation.y, translation.z}}
        };
        nlohmann::json children = nlohmann::json::array();
        for (size_t child = 0; child < joint_count; ++child)
        {
            if (skeleton.joints[child].parent == static_cast<Int32>(i))
            {
                children.push_back(static_cast<Int32>(child) + joint_node_offset);
            }
        }
        if (!children.empty())
        {
            node["children"] = children;
        }
        nodes.push_back(node);
        skin_joints.push_back(static_cast<Int32>(i) + joint_node_offset);
    }
    gltf["nodes"] = nodes;
    gltf["scenes"] = {{{"name", "Scene"}, {"nodes", {0, joint_node_offset}}}};
    gltf["scene"] = 0;

    gltf["skins"] = {{{"name", "CharacterSkeleton"},
                      {"inverseBindMatrices", inverse_bind_accessor},
                      {"skeleton", joint_node_offset},
                      {"joints", skin_joints}}};

    gltf["meshes"] = {{{"name", "Character"},
                       {"primitives",
                        {{{"attributes",
                           {{"POSITION", position_accessor},
                            {"NORMAL", normal_accessor},
                            {"TEXCOORD_0", uv_accessor},
                            {"JOINTS_0", joints_accessor},
                            {"WEIGHTS_0", weights_accessor}}},
                          {"indices", index_accessor},
                          {"material", 0},
                          {"mode", 4}}}}}};

    gltf["materials"] = {{{"name", "CharacterMaterial"},
                          {"pbrMetallicRoughness",
                           {{"baseColorTexture", {{"index", 0}}},
                            {"metallicFactor", 0.0},
                            {"roughnessFactor", 0.9}}}}};
    // NEAREST filtering keeps the pixelated PS1 style texels sharp.
    gltf["samplers"] = {
        {{"magFilter", 9728}, {"minFilter", 9728}, {"wrapS", 33071}, {"wrapT", 33071}}
    };
    gltf["images"] = {{{"name", "CharacterAtlas"}, {"bufferView", image_view}, {"mimeType", "image/png"}}};
    gltf["textures"] = {{{"sampler", 0}, {"source", 0}}};

    while (buffer.bytes.size() % 4 != 0)
    {
        buffer.bytes.push_back(0);
    }
    gltf["buffers"] = {{{"byteLength", buffer.bytes.size()}}};

    std::string json_text = gltf.dump();
    while (json_text.size() % 4 != 0)
    {
        json_text.push_back(' ');
    }

    std::vector<UInt8> output;
    const UInt32 total_length =
        12 + 8 + static_cast<UInt32>(json_text.size()) + 8 + static_cast<UInt32>(buffer.bytes.size());
    output.reserve(total_length);
    AppendUInt32(output, GLB_MAGIC);
    AppendUInt32(output, GLB_VERSION);
    AppendUInt32(output, total_length);
    AppendUInt32(output, static_cast<UInt32>(json_text.size()));
    AppendUInt32(output, CHUNK_JSON);
    output.insert(output.end(), json_text.begin(), json_text.end());
    AppendUInt32(output, static_cast<UInt32>(buffer.bytes.size()));
    AppendUInt32(output, CHUNK_BIN);
    output.insert(output.end(), buffer.bytes.begin(), buffer.bytes.end());
    return output;
}
