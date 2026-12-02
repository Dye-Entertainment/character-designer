# Low Poly Character Designer

A browser-based character creator built on the **evogine** engine and compiled to WebAssembly. You pick a body, clothes, hair, a hat and accessories. You can put your own face on the character with your phone or webcam. You then export a **T-pose, skinned, rigged low poly mesh** (`.glb`) in a PS1 style to use in games.

**Live:** https://dye-entertainment.github.io/character-designer/

## Features

- **Base character:** an artist-made, textured low poly adult man (in `assets/base_character/`), rigged and posed into a T-pose by the designer. Everything below changes this model: its shape, and its texture, which is repainted with your colors while keeping its shading, folds and skin detail.
- **Body:** height, build and head size, plus skin tone.
- **Face:** eye color, painted mustache, goatee or beard, **or your own photo**.
- **Hair:** bald, buzz, short (the model's own hair, recolored), or spiky, bob, long, ponytail, mohawk or afro.
- **Tops:** polo shirt, long sleeve, tank top, hoodie, jacket or none, each with a main and a second color (buttons, hoodie pocket and strings, the shirt under the jacket).
- **Bottoms:** pants, shorts, skirt or underwear.
- **Shoes:** shoes, sneakers, boots or barefoot.
- **Hats:** cap, beanie, top hat, cowboy, wizard, crown, viking or party.
- **Extras:** glasses, sunglasses, backpack, scarf, cape, belt and watch.
- **Camera face capture:** works on desktop and mobile (front or back camera), or upload a photo. The photo is scanned for the eyes, brows, nose, mouth and chin and the forehead, cheek and jaw widths. Only the face itself (no background, hair or neck) is put on the model's face, with the photo's eyes, mouth and chin on the model's eyes, mouth and chin, at twice the resolution of the rest of the texture. Its colors are matched to the skin, and the model's own face is blurred away underneath so it never shows through. The scanned widths make the head's face wider or narrower. You can adjust the photo first:
  - move, zoom and rotate it, using the eye and mouth guide lines
  - change brightness, contrast, saturation and warmth
  - set the edge blend and face width
  - optionally match the body's skin color to the photo
- **PS1 look:** the texture is in 15-bit color with ordered dithering and uses nearest filtering. The **PS1** button in the preview turns on a low resolution render with vertex snapping and dithering (on by default).
- **Randomize**, camera presets, and orbit/pinch-zoom. Your design, photo and PS1 setting are kept in `localStorage`.

## Export format

`character.glb` (glTF 2.0, passes the Khronos glTF validator with no errors or warnings):

- One skinned mesh, flat shaded, about 950 (the base model) to 1,800 triangles, in T-pose.
- Y-up, meters, facing +Z, about 1.73 m tall at 100% height.
- A 21-joint humanoid skeleton: `Hips, Spine, Chest, Neck, Head`, and for each side `Shoulder, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot, Toes`. Unity's Humanoid auto-mapper recognizes these names.
- Up to 4 joint weights per vertex, with blended weights at the shoulders, elbows, wrists, hips, knees and ankles.
- One material and one embedded 1024×512 texture atlas with nearest filtering. The atlas holds the repainted base texture (scaled up 2×) and a color palette for the generated hair, hats and accessories, so the whole character is a single draw call.
- The design settings are stored in the `extras.characterConfig` field of the root node.

## How it is built

| Part | Where |
| --- | --- |
| Rendering (SDL + OpenGL/WebGL2 backend, renderer, materials, asset manager) | evogine |
| Base character: loading, body shape deformation, skin weights | `src/base_model.cpp` |
| Base character import (FBX + texture → `resources/models/`) | `tools/import_base_model.py` |
| Character mesh (base model, generated hair, hats, accessories) and skeleton | `src/character_generator.cpp`, `src/mesh_builder.cpp`, `src/skeleton.cpp` |
| Face photo scan (landmarks, face widths, face outline) | `src/face_scan.cpp`, `src/face_shape.h` |
| Texture atlas (recoloring, clothing styles, photo face, facial hair, palette, PS1 colors) | `src/texture_atlas.cpp` |
| glTF/GLB writer (skin, inverse bind matrices, embedded PNG) | `src/glb_writer.cpp` |
| JS ↔ engine API (`cd_set_config`, `cd_set_face_photo`, `cd_set_retro`, `cd_get_face_shape`, `cd_export_glb`, …) | `src/web_api.cpp` |
| UI, orbit camera, camera capture and photo adjustment | `web/` |
| Shaders | `resources/shaders/` |

## Changing the base character

The source model is `assets/base_character/MaleCharacter.blend`, exported as `MaleCharacter.fbx` with `MaleCharacter_Texture.png`. After editing it, export the FBX again (binary, Y up, meshes `Head`, `Body`, `Arm_Left`, `Arm_Right`, `Boots`, `Boots.001` and the rig, arms may hang down) and convert it:

```sh
python3 tools/import_base_model.py assets/base_character/MaleCharacter.fbx assets/base_character/MaleCharacter_Texture.png
```

This writes `resources/models/`: the mesh in T-pose with the joint positions, a copy of the texture, and a region map that tells the designer which texels are skin, hair, shirt, trousers or shoes. It only needs Python 3. If the face moves on the texture, update `FACE_LANDMARKS_TEXELS` in the tool.

## Building

Requirements: emsdk (in `~/emsdk` or with `EMSDK` set), CMake 3.28 or newer, Ninja (optional), and an evogine checkout next to this repo (`../evogine`), or `EVOGINE_DIR` set to it.

```sh
./scripts/build.sh                  # outputs build-web/web/
cd build-web/web && python3 -m http.server 8000
```

Open http://localhost:8000. The camera needs `localhost` or HTTPS.

## Deploying to GitHub Pages

evogine is private, so GitHub Actions can't build it. The site is built locally and pushed to the `gh-pages` branch:

```sh
./scripts/deploy.sh
```

In the repo settings, under **Pages**, set the source to **Deploy from a branch** → `gh-pages` / `(root)`.
