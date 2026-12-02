#!/usr/bin/env python3
"""Converts the base character (a binary FBX plus its texture) into the files the designer loads.

Usage: tools/import_base_model.py MODEL.fbx TEXTURE.png [OUTPUT_DIR]

The source model is assets/base_character/MaleCharacter.fbx with MaleCharacter_Texture.png.

OUTPUT_DIR defaults to resources/models. It writes:

  base_character.json          the mesh parts in T-pose (Y up, metres, facing +Z), the joint
                               positions, the texture's face landmarks and the mean colour of
                               every texture region
  base_character.png           the texture, copied as it is
  base_character_regions.png   one texel per texture texel: R = region id, G = height of the
                               texel on the body, B = distance from the centre line, A = depth
                               (see REGION_* and encode_texel below)

The model must have meshes named Head, Body, Arm_Left, Arm_Right, Boots and Boots.001 and a
rig with the bone names in BONES; the arms may hang down, they are rotated into a T-pose here.
Only the Python standard library is used.
"""

import json
import math
import shutil
import struct
import sys
import zlib
from pathlib import Path

# Region ids (R channel of the regions texture). Keep in sync with TextureRegion in
# src/base_model.h.
REGION_NONE = 0
REGION_SKIN = 1
REGION_HAIR = 2
REGION_TOP = 3
REGION_TOP_TRIM = 4
REGION_BOTTOM = 5
REGION_SHOE = 6
REGION_DETAIL = 7

# Body parts (high nibble of R).
PART_HEAD = 0
PART_TORSO = 1
PART_ARM = 2
PART_FOOT = 3

PART_OF_MESH = {
    "Head": PART_HEAD,
    "Body": PART_TORSO,
    "Arm_Left": PART_ARM,
    "Arm_Right": PART_ARM,
    "Boots": PART_FOOT,
    "Boots.001": PART_FOOT,
}

# Ranges the G, B and A channels of the regions texture cover (metres).
HEIGHT_RANGE = 2.0
SIDE_RANGE = 1.0
DEPTH_MIN = -0.3
DEPTH_RANGE = 0.6

# Face landmarks on the texture, in texels of the 256 x 256 texture (measured by hand).
FACE_LANDMARKS_TEXELS = {
    "centerX": 172.3,
    "eyeHalfSpacing": 10.6,
    "browY": 37.5,
    "eyeY": 42.5,
    "noseY": 58.0,
    "mouthY": 65.6,
    "chinY": 77.5,
    "hairlineY": 24.0,
    "left": 147.0,
    "right": 198.0,
}


# --- FBX -----------------------------------------------------------------------------------

def read_fbx(path):
    data = Path(path).read_bytes()
    if data[:21] != b"Kaydara FBX Binary  \x00":
        raise SystemExit(f"{path} is not a binary FBX file")
    version = struct.unpack_from("<I", data, 23)[0]
    wide = version >= 7500

    def read_property(pos):
        kind = chr(data[pos])
        pos += 1
        scalars = {"Y": ("<h", 2), "C": ("<?", 1), "I": ("<i", 4), "F": ("<f", 4),
                   "D": ("<d", 8), "L": ("<q", 8)}
        if kind in scalars:
            fmt, size = scalars[kind]
            return struct.unpack_from(fmt, data, pos)[0], pos + size
        if kind in "fdlib":
            count, encoding, length = struct.unpack_from("<III", data, pos)
            pos += 12
            raw = data[pos:pos + length]
            pos += length
            if encoding == 1:
                raw = zlib.decompress(raw)
            fmt = {"f": "f", "d": "d", "l": "q", "i": "i", "b": "?"}[kind]
            return list(struct.unpack(f"<{count}{fmt}", raw)), pos
        if kind in "SR":
            length = struct.unpack_from("<I", data, pos)[0]
            pos += 4
            raw = data[pos:pos + length]
            return (raw.decode("utf8", "replace") if kind == "S" else raw), pos + length
        raise SystemExit(f"Unknown FBX property type {kind!r}")

    def read_node(pos):
        if wide:
            end, count, _ = struct.unpack_from("<QQQ", data, pos)
            pos += 24
        else:
            end, count, _ = struct.unpack_from("<III", data, pos)
            pos += 12
        name_length = data[pos]
        pos += 1
        if end == 0:
            return None, pos
        name = data[pos:pos + name_length].decode()
        pos += name_length
        props = []
        for _ in range(count):
            value, pos = read_property(pos)
            props.append(value)
        children = []
        while pos < end:
            child, pos = read_node(pos)
            if child is None:
                break
            children.append(child)
        return {"name": name, "props": props, "children": children}, end

    nodes = []
    pos = 27
    while pos < len(data):
        node, pos = read_node(pos)
        if node is None:
            break
        nodes.append(node)
    return nodes


def children(node, name):
    return [child for child in node["children"] if child["name"] == name]


def child(node, name):
    found = children(node, name)
    return found[0] if found else None


def object_name(node):
    return node["props"][1].split("\x00")[0]


def properties70(node):
    block = child(node, "Properties70")
    return {p["props"][0]: p["props"][4:] for p in block["children"]} if block else {}


def load_fbx(path):
    nodes = read_fbx(path)
    objects = next(n for n in nodes if n["name"] == "Objects")
    connections = next(n for n in nodes if n["name"] == "Connections")
    by_id = {o["props"][0]: o for o in objects["children"]}

    geometry_model = {}
    for connection in connections["children"]:
        source, target = connection["props"][1], connection["props"][2]
        if source in by_id and target in by_id and by_id[source]["name"] == "Geometry" \
                and by_id[target]["name"] == "Model":
            geometry_model[source] = target

    parts = {}
    for geometry_id, model_id in geometry_model.items():
        geometry = by_id[geometry_id]
        model = by_id[model_id]
        props = properties70(model)
        translation = props.get("Lcl Translation", [0.0, 0.0, 0.0])
        scaling = props.get("Lcl Scaling", [1.0, 1.0, 1.0])
        rotation = props.get("Lcl Rotation", [0.0, 0.0, 0.0])
        if any(abs(r) > 1e-3 for r in rotation):
            raise SystemExit(f"Mesh {object_name(model)} is rotated; apply its rotation first")
        raw = child(geometry, "Vertices")["props"][0]
        positions = [
            [(translation[k] + scaling[k] * raw[i * 3 + k]) / 100.0 for k in range(3)]
            for i in range(len(raw) // 3)
        ]
        uv_layer = child(geometry, "LayerElementUV")
        uvs = child(uv_layer, "UV")["props"][0]
        direct = child(uv_layer, "ReferenceInformationType")["props"][0] == "IndexToDirect"
        uv_index = child(uv_layer, "UVIndex")["props"][0] if direct else None
        polygons = []
        corners = []
        for corner, index in enumerate(child(geometry, "PolygonVertexIndex")["props"][0]):
            last = index < 0
            if last:
                index = ~index
            uv = uv_index[corner] if direct else corner
            corners.append((index, (uvs[uv * 2], uvs[uv * 2 + 1])))
            if last:
                polygons.append(corners)
                corners = []
        parts[object_name(model)] = {"positions": positions, "polygons": polygons}

    bones = {}
    for node in objects["children"]:
        if node["name"] == "Deformer" and node["props"][2] == "Cluster":
            matrix = child(node, "TransformLink")["props"][0]
            bones.setdefault(object_name(node), [matrix[12] / 100.0, matrix[13] / 100.0,
                                                 matrix[14] / 100.0])
    return parts, bones


# --- PNG -----------------------------------------------------------------------------------

def read_png(path):
    data = Path(path).read_bytes()
    pos = 8
    idat = b""
    width = height = channels = 0
    while pos < len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color = struct.unpack(">IIBB", chunk[:10])
            if depth != 8 or color not in (2, 6) or chunk[12] != 0:
                raise SystemExit("The texture must be an 8 bit, non interlaced RGB or RGBA PNG")
            channels = 4 if color == 6 else 3
        elif kind == b"IDAT":
            idat += chunk
    raw = zlib.decompress(idat)
    stride = width * channels
    previous = bytearray(stride)
    pixels = bytearray()
    pos = 0
    for _ in range(height):
        filter_type = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = previous[i]
            c = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + a) & 255
            elif filter_type == 2:
                line[i] = (line[i] + b) & 255
            elif filter_type == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif filter_type == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        pixels += line
        previous = line
    if channels == 3:
        pixels = bytearray(b for i in range(0, len(pixels), 3) for b in (*pixels[i:i + 3], 255))
    return width, height, pixels


def write_png(path, width, height, rgba):
    raw = b"".join(b"\x00" + bytes(rgba[y * width * 4:(y + 1) * width * 4]) for y in range(height))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + \
            struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    Path(path).write_bytes(
        b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    )


# --- Math ----------------------------------------------------------------------------------

def sub(a, b):
    return [a[0] - b[0], a[1] - b[1], a[2] - b[2]]


def add(a, b):
    return [a[0] + b[0], a[1] + b[1], a[2] + b[2]]


def scale(a, s):
    return [a[0] * s, a[1] * s, a[2] * s]


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def length(a):
    return math.sqrt(dot(a, a))


def normalize(a):
    n = length(a)
    return [a[0] / n, a[1] / n, a[2] / n]


def rotation_between(a, b):
    """Row-major 3x3 matrix of the shortest rotation that turns unit vector a into b."""
    v = cross(a, b)
    c = dot(a, b)
    k = 1.0 / (1.0 + c)
    return [
        [v[0] * v[0] * k + c, v[0] * v[1] * k - v[2], v[0] * v[2] * k + v[1]],
        [v[1] * v[0] * k + v[2], v[1] * v[1] * k + c, v[1] * v[2] * k - v[0]],
        [v[2] * v[0] * k - v[1], v[2] * v[1] * k + v[0], v[2] * v[2] * k + c],
    ]


def rotate(matrix, a):
    return [dot(matrix[0], a), dot(matrix[1], a), dot(matrix[2], a)]


def smoothstep(edge0, edge1, x):
    t = min(max((x - edge0) / (edge1 - edge0), 0.0), 1.0)
    return t * t * (3.0 - 2.0 * t)


# --- T-pose --------------------------------------------------------------------------------

def tpose_arm(positions, side, bones):
    """Rotates a hanging arm about the shoulder and elbow so it points along side * X."""
    suffix = "left" if side > 0 else "right"
    shoulder = bones[f"upper_arm_{suffix}"]
    elbow = bones[f"forearm_{suffix}"]
    wrist = bones[f"hand_{suffix}"]
    target = [side, 0.0, 0.0]
    upper_axis = normalize(sub(elbow, shoulder))
    upper_rotation = rotation_between(upper_axis, target)
    lower_rotation = rotation_between(normalize(sub(wrist, elbow)), target)
    new_elbow = add(shoulder, rotate(upper_rotation, sub(elbow, shoulder)))
    new_wrist = add(new_elbow, scale(target, length(sub(wrist, elbow))))
    upper_length = length(sub(elbow, shoulder))

    posed = []
    for p in positions:
        along = dot(sub(p, shoulder), upper_axis)
        lower_weight = smoothstep(upper_length - 0.035, upper_length + 0.035, along)
        upper = add(shoulder, rotate(upper_rotation, sub(p, shoulder)))
        lower = add(new_elbow, rotate(lower_rotation, sub(p, elbow)))
        posed.append(add(scale(upper, 1.0 - lower_weight), scale(lower, lower_weight)))
    return posed, new_elbow, new_wrist


# --- Texture regions -----------------------------------------------------------------------

def classify(part, color, position, texel):
    """Region of a texel; texel is its position in 256 x 256 texture coordinates."""
    r, g, b = color
    brightest = max(r, g, b)
    darkest = min(r, g, b)
    saturation = (brightest - darkest) / brightest if brightest else 0.0
    red = r > 70 and r > g * 1.7 and r > b * 1.5
    skin = r > 80 and r >= g >= b * 0.9 and saturation > 0.18 and not red
    if part == PART_FOOT:
        return REGION_SHOE
    if part == PART_HEAD:
        # Texture space zones of the face (eyes, brows, nostrils, lips) and of the ears.
        lm = FACE_LANDMARKS_TEXELS
        face = lm["left"] <= texel[0] <= lm["right"] and lm["browY"] - 4 <= texel[1] <= lm["chinY"] + 3
        # The ear itself (its dark folds are detail); the dark hair around it is hair.
        ear = ((texel[0] - 222) / 6.5) ** 2 + ((texel[1] - 54) / 7.5) ** 2 <= 1.0
        if face or ear:
            return REGION_DETAIL if brightest < 75 else REGION_SKIN
        if skin and brightest > 95:
            return REGION_SKIN
        return REGION_HAIR
    if red:
        return REGION_TOP
    if part == PART_ARM:
        return REGION_SKIN if skin or brightest > 90 else REGION_DETAIL
    # Torso and legs.
    if brightest > 150 and saturation < 0.25:
        return REGION_TOP_TRIM
    if skin and position[1] > 1.3:
        return REGION_SKIN
    if position[1] > 1.3:
        return REGION_TOP
    return REGION_BOTTOM


def encode_texel(region, part, position):
    x, y, z = position
    return [
        region | (part << 4),
        max(0, min(255, round(y / HEIGHT_RANGE * 255))),
        max(0, min(255, round(abs(x) / SIDE_RANGE * 255))),
        max(0, min(255, round((z - DEPTH_MIN) / DEPTH_RANGE * 255))),
    ]


def build_regions(parts, width, height, texture):
    """Rasterises every triangle into texture space and classifies the texels it covers."""
    regions = bytearray(width * height * 4)
    covered = [False] * (width * height)
    for part in parts:
        part_id = PART_OF_MESH[part["name"]]
        vertices = part["vertices"]
        for a, b, c in part["triangles"]:
            corners = [vertices[a], vertices[b], vertices[c]]
            xs = [v[3] * width for v in corners]
            ys = [(1.0 - v[4]) * height for v in corners]
            den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
            if abs(den) < 1e-9:
                continue
            for ty in range(max(0, int(min(ys)) - 1), min(height, int(max(ys)) + 2)):
                for tx in range(max(0, int(min(xs)) - 1), min(width, int(max(xs)) + 2)):
                    px, py = tx + 0.5, ty + 0.5
                    w0 = ((ys[1] - ys[2]) * (px - xs[2]) + (xs[2] - xs[1]) * (py - ys[2])) / den
                    w1 = ((ys[2] - ys[0]) * (px - xs[2]) + (xs[0] - xs[2]) * (py - ys[2])) / den
                    w2 = 1.0 - w0 - w1
                    if min(w0, w1, w2) < -0.02:
                        continue
                    index = ty * width + tx
                    if covered[index] and min(w0, w1, w2) < 0.0:
                        continue
                    position = [w0 * corners[0][k] + w1 * corners[1][k] + w2 * corners[2][k]
                                for k in range(3)]
                    color = texture[index * 4:index * 4 + 3]
                    texel = encode_texel(
                        classify(part_id, color, position,
                                 (px * 256.0 / width, py * 256.0 / height)),
                        part_id, position,
                    )
                    regions[index * 4:index * 4 + 4] = bytes(texel)
                    covered[index] = True

    # Grow the regions two texels into the unused texels around them, so nearest filtering at
    # a triangle edge never picks up an unclassified texel.
    for _ in range(2):
        grown = bytearray(regions)
        for ty in range(height):
            for tx in range(width):
                index = ty * width + tx
                if regions[index * 4] & 15:
                    continue
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                    nx, ny = tx + dx, ty + dy
                    if 0 <= nx < width and 0 <= ny < height and regions[(ny * width + nx) * 4] & 15:
                        grown[index * 4:index * 4 + 4] = regions[(ny * width + nx) * 4:
                                                                 (ny * width + nx) * 4 + 4]
                        break
        regions = grown
    return regions


def region_means(regions, texture):
    sums = {}
    for i in range(0, len(regions), 4):
        region = regions[i] & 15
        if region == REGION_NONE:
            continue
        entry = sums.setdefault(region, [0, 0, 0, 0])
        for k in range(3):
            entry[k] += texture[i + k]
        entry[3] += 1
    names = {REGION_SKIN: "skin", REGION_HAIR: "hair", REGION_TOP: "top",
             REGION_TOP_TRIM: "topTrim", REGION_BOTTOM: "bottom", REGION_SHOE: "shoe",
             REGION_DETAIL: "detail"}
    return {names[r]: [round(s[k] / s[3], 1) for k in range(3)] for r, s in sorted(sums.items())}


# --- Main ----------------------------------------------------------------------------------

def main():
    if len(sys.argv) not in (3, 4):
        print(__doc__)
        sys.exit(1)
    fbx_path, texture_path = sys.argv[1], sys.argv[2]
    output = Path(sys.argv[3] if len(sys.argv) == 4 else Path(__file__).resolve().parent.parent
                  / "resources" / "models")
    output.mkdir(parents=True, exist_ok=True)

    meshes, bones = load_fbx(fbx_path)
    missing = [name for name in PART_OF_MESH if name not in meshes]
    if missing:
        raise SystemExit(f"Missing meshes: {', '.join(missing)}")

    joints = {
        "Hips": [0.0, bones["thigh_left"][1], bones["pelvis"][2]],
        "Spine": bones["spine"],
        "Chest": bones["chest"],
        "Neck": bones["neck"],
        "Head": bones["head"],
    }
    parts = []
    for name in PART_OF_MESH:
        positions = meshes[name]["positions"]
        if name.startswith("Arm_"):
            side = 1.0 if name == "Arm_Left" else -1.0
            prefix = "Left" if side > 0 else "Right"
            suffix = "left" if side > 0 else "right"
            positions, elbow, wrist = tpose_arm(positions, side, bones)
            joints[f"{prefix}Shoulder"] = bones[f"shoulder_{suffix}"]
            joints[f"{prefix}UpperArm"] = bones[f"upper_arm_{suffix}"]
            joints[f"{prefix}LowerArm"] = elbow
            joints[f"{prefix}Hand"] = wrist

        # One vertex per polygon corner, so UV seams stay sharp; the polygons become fans.
        vertices = []
        triangles = []
        for polygon in meshes[name]["polygons"]:
            base = len(vertices)
            for index, uv in polygon:
                vertices.append([*positions[index], uv[0], uv[1]])
            for k in range(1, len(polygon) - 1):
                triangles.append([base, base + k, base + k + 1])
        parts.append({"name": name, "vertices": vertices, "triangles": triangles})

    for side, prefix, suffix in ((1.0, "Left", "left"), (-1.0, "Right", "right")):
        foot = bones[f"foot_{suffix}"]
        boot = [v for part in parts if part["name"] == ("Boots.001" if side > 0 else "Boots")
                for v in part["vertices"]]
        joints[f"{prefix}UpperLeg"] = bones[f"thigh_{suffix}"]
        joints[f"{prefix}LowerLeg"] = bones[f"shin.{suffix[0].upper()}"]
        joints[f"{prefix}Foot"] = foot
        toes_z = max(v[2] for v in boot) - 0.06
        joints[f"{prefix}Toes"] = [foot[0], 0.025, toes_z]

    width, height, texture = read_png(texture_path)
    regions = build_regions(parts, width, height, texture)
    write_png(output / "base_character_regions.png", width, height, regions)
    shutil.copyfile(texture_path, output / "base_character.png")

    def rounded(values):
        return [round(v, 5) for v in values]

    landmarks = {key: round(value / (width if key in ("centerX", "eyeHalfSpacing", "left",
                                                      "right") else height), 5)
                 for key, value in FACE_LANDMARKS_TEXELS.items()}
    document = {
        "source": Path(fbx_path).name,
        "texture": "base_character.png",
        "regions": "base_character_regions.png",
        "regionRanges": {"height": HEIGHT_RANGE, "side": SIDE_RANGE, "depthMin": DEPTH_MIN,
                         "depth": DEPTH_RANGE},
        "regionMeans": region_means(regions, texture),
        "faceLandmarks": landmarks,
        "joints": {name: rounded(position) for name, position in joints.items()},
        "parts": [
            {
                "name": part["name"],
                "vertices": [v for vertex in part["vertices"] for v in rounded(vertex)],
                "triangles": [i for triangle in part["triangles"] for i in triangle],
            }
            for part in parts
        ],
    }
    (output / "base_character.json").write_text(json.dumps(document, separators=(",", ":")))
    triangles = sum(len(part["triangles"]) for part in parts)
    print(f"Wrote {output}: {len(parts)} parts, {triangles} triangles, "
          f"regions {document['regionMeans']}")


if __name__ == "__main__":
    main()
