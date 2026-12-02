# Low Poly Character Designer

A browser-based character creator built on the **evogine** engine and compiled to WebAssembly. You pick a body, clothes, hair, a hat and accessories. You can put your own face on the character with your phone or webcam. You then export a **T-pose, skinned, rigged low poly mesh** (`.glb`) in a PS1 style to use in games.

**Live:** https://dye-entertainment.github.io/character-designer/

## Features

- **Body:** height, build and head size, plus skin tone. The body has a sculpted chest, shoulders, buttocks, arms and legs, and the head has a brow ridge, eye sockets, a nose, cheekbones, lips, a jaw and a chin.
- **Face:** 5 drawn expressions, eye color, mustache, goatee or beard, **or your own photo**.
- **Hair:** bald, buzz, short, spiky, bob, long, ponytail, mohawk or afro.
- **Tops:** T-shirt, long sleeve, tank top, hoodie or jacket, each with a main and a trim color.
- **Bottoms:** pants, shorts, skirt or underwear.
- **Shoes:** sneakers, boots or barefoot.
- **Hats:** cap, beanie, top hat, cowboy, wizard, crown, viking or party.
- **Extras:** glasses, sunglasses, backpack, scarf, cape, belt and watch.
- **Camera face capture:** works on desktop and mobile (front or back camera), or upload a photo. The photo is scanned: the brow, eye, nose, mouth and chin positions and the forehead, cheek and jaw widths shape the head mesh, and only the face itself (no background, hair or neck) is put on it. You can adjust the photo first:
  - move, zoom and rotate it, using the eye and mouth guide lines
  - change brightness, contrast, saturation and warmth
  - set the edge blend and face width
  - optionally match the body's skin color to the photo
- **PS1 look:** the face texture is 64×64 texels in 15-bit color with ordered dithering, and the texture uses nearest filtering. The **PS1** button in the preview turns on a low resolution render with vertex snapping and dithering (on by default).
- **Randomize**, camera presets, and orbit/pinch-zoom. Your design, photo and PS1 setting are kept in `localStorage`.

## Export format

`character.glb` (glTF 2.0, passes the Khronos glTF validator with no errors or warnings):

- One skinned mesh, flat shaded, about 1,300 to 2,000 triangles, in T-pose.
- Y-up, meters, facing +Z, about 1.75 m tall at 100% height.
- A 21-joint humanoid skeleton: `Hips, Spine, Chest, Neck, Head`, and for each side `Shoulder, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot, Toes`. Unity's Humanoid auto-mapper recognizes these names.
- Up to 4 joint weights per vertex, with blended weights at the shoulders, elbows, wrists, hips, knees and ankles.
- One material and one embedded 512×512 texture atlas with nearest filtering. The atlas holds the pixelated face region and a 15-bit color palette, so the whole character is a single draw call.
- The design settings are stored in the `extras.characterConfig` field of the root node.

## How it is built

| Part | Where |
| --- | --- |
| Rendering (SDL + OpenGL/WebGL2 backend, renderer, materials, asset manager) | evogine |
| Procedural low poly mesh, sculpted head, skeleton and skin weights | `src/character_generator.cpp`, `src/mesh_builder.cpp`, `src/skeleton.cpp` |
| Face photo scan (landmarks, skull widths, face outline) | `src/face_scan.cpp`, `src/face_shape.h` |
| Texture atlas (palette, drawn faces, photo blending, PS1 pixelation) | `src/texture_atlas.cpp` |
| glTF/GLB writer (skin, inverse bind matrices, embedded PNG) | `src/glb_writer.cpp` |
| JS ↔ engine API (`cd_set_config`, `cd_set_face_photo`, `cd_set_retro`, `cd_get_face_shape`, `cd_export_glb`, …) | `src/web_api.cpp` |
| UI, orbit camera, camera capture and photo adjustment | `web/` |
| Shaders | `resources/shaders/` |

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
