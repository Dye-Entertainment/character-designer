# Low Poly Character Designer

A browser-based character creator built on the **evogine** engine and compiled to WebAssembly. You pick a body, clothes, hair, a hat, glasses and accessories. You can scan your own face onto the character from pictures taken with your phone or webcam, or from a reference sheet. You then export a **T-pose, skinned, rigged low poly mesh** (`.glb`) in a PS1 style to use in games.

**Live:** https://dye-entertainment.github.io/character-designer/

## Features

- **Base character:** an artist-made, textured low poly adult man (in `assets/base_character/`), rigged and posed into a T-pose by the designer. Everything below changes this model: its shape, and its texture, which is repainted with your colors while keeping its shading, folds and skin detail.
- **Body:** height, build and head size, plus skin tone.
- **Face:** eye color, painted mustache, goatee or beard, **or a scan of your own face**.
- **Hair:** bald, buzz, short (the model's own hair, recolored), or spiky, bob, long, ponytail, mohawk or afro. The styles are fitted to the model's own head: the hair follows the shape of the skull, always covers the model's painted hair, and long hair hangs down over the neck, shoulders and back. The hair is textured with strands in the shades of the model's own painted hair (the afro with its curly grain), runs into the scalp at the hairline like the painted hair does, and is lit like the head. Styles have locks, bangs and pointed ends instead of smooth shells. Under a hat, spikes and the mohawk crest are left out.
- **Tops:** polo shirt, long sleeve, tank top, hoodie, jacket or none, each with a main and a second color (buttons, hoodie pocket and strings, the shirt under the jacket).
- **Bottoms:** pants, shorts, skirt or underwear.
- **Shoes:** shoes, sneakers, boots or barefoot.
- **Hats:** cap, beanie, top hat, cowboy, wizard, crown, viking or party, with a **size** from 80% to 140%. Hats are fitted to the head and the hair under them: rays from inside the head measure its outline where the hat sits, the band and dome follow that outline (never narrower than the head or hair above it), and every ring is kept clear of the head. Crowns grow to fit tall hair. At 100% a hat fits snugly; smaller hats sit higher up on the head, bigger ones lower down.
- **Glasses:** square, round, sunglasses, aviator or visor, with a frame and a lens color. The lenses sit just in front of the face under them and the temples follow the side of the head back to the ears.
- **Extras:** backpack, scarf, cape, belt and watch.
- **Face scan:** take or upload pictures of the face from the **front**, the **right side** and the **left side** (the sides are optional). One picture holding several views, such as a character reference sheet, can be used for every view: move and zoom it to the matching head. Works on desktop and mobile (front or back camera). The dialog shows a live **3D head preview** that updates while you change any setting and turns to the side you are working on.
  - **Front:** the picture is scanned for the eyes, brows, nose, mouth and chin and the forehead, cheek and jaw widths. Only the face itself (no background, hair or neck) is put on the model's face, with the picture's eyes, mouth and chin on the model's eyes, mouth and chin, at twice the resolution of the rest of the texture. Its colors are matched to the skin, and the model's own face is blurred away underneath so it never shows through. The scanned widths make the face wider or narrower.
  - **Sides:** the face outline is traced (against the background, or by skin color on a busy background) and compared with the base model's own profile. The head mesh is changed to match: how far the nose, brow, lips and chin stick out, and, on a plain background, the length of the head from front to back. With both sides, the two are averaged. Below the 3D head the dialog shows what was measured, or why a side view could not be read.
  - Each view is lined up on the same eye and mouth guide lines (side views look to the right; **Mirror picture** flips a picture that looks left). You can move, zoom and rotate each picture, and change the front picture's brightness, contrast, saturation, warmth, edge blend and face width, and optionally match the body's skin color to it. **Cancel** puts the previous face back.
  - **Dots:** the picture shows where the scan found the landmarks as dots: on the front the eyes, the bottom of the nose, the mouth, the chin and the ears; on a side view the eye, the tip of the nose, the mouth and the chin. Drag a dot onto the right place and all dots of that view are used instead of what the scan found, so the picture no longer has to follow the guide lines: the front picture is placed on the face by its dots (also when it is tilted or off center), the ears set the face width, and a side view is measured at the scale of its eye and mouth dots. Dots stay on the face when the picture is moved or zoomed afterwards, are kept with the scan, and **Reset dots** goes back to the scan. The middle of the face (brows to chin) is always kept on the head, so the eyes and mouth never fade away where the face outline was not found.
- **PS1 look:** the texture is in 15-bit color with ordered dithering and uses nearest filtering. The **PS1** button in the preview turns on a low resolution render with vertex snapping and dithering (on by default).
- **Randomize**, camera presets, and orbit/pinch-zoom. Your design, face scan pictures and PS1 setting are kept in `localStorage`.

## Export format

`character.glb` (glTF 2.0, passes the Khronos glTF validator with no errors or warnings):

- One skinned mesh, flat shaded, about 950 (the base model) to 2,600 triangles, in T-pose.
- Y-up, meters, facing +Z, about 1.73 m tall at 100% height.
- A 21-joint humanoid skeleton: `Hips, Spine, Chest, Neck, Head`, and for each side `Shoulder, UpperArm, LowerArm, Hand, UpperLeg, LowerLeg, Foot, Toes`. Unity's Humanoid auto-mapper recognizes these names.
- Up to 4 joint weights per vertex, with blended weights at the shoulders, elbows, wrists, hips, knees and ankles.
- One material and one embedded 1024×512 texture atlas with nearest filtering. The atlas holds the repainted base texture (scaled up 2×) and a palette for the generated hair, hats, glasses and accessories, so the whole character is a single draw call. Each palette color has the grain of the matching part of the base texture (hair, cloth, leather, skin) at the same texel size.
- The design settings are stored in the `extras.characterConfig` field of the root node.

## How it is built

| Part | Where |
| --- | --- |
| Rendering (SDL + OpenGL/WebGL2 backend, renderer, materials, asset manager) | evogine |
| Base character: loading, its face profile, body and head shape deformation, skin weights | `src/base_model.cpp` |
| Base character import (FBX + texture → `resources/models/`) | `tools/import_base_model.py` |
| Character mesh (base model, hats, accessories) and skeleton | `src/character_generator.cpp`, `src/mesh_builder.cpp`, `src/skeleton.cpp` |
| Hair fitted to the head (rays from inside the head find its surface and the model's painted hair) | `src/hair_builder.cpp` |
| Hats fitted to the head and hair, resizable; glasses fitted to the face | `src/headgear_builder.cpp` |
| Face scan (front: landmarks or dots, face widths, face outline; sides: profile outline and depths) | `src/face_scan.cpp`, `src/face_shape.h` |
| Texture atlas (recoloring, clothing styles, photo face, facial hair, textured palette, PS1 colors) | `src/texture_atlas.cpp` |
| glTF/GLB writer (skin, inverse bind matrices, embedded PNG) | `src/glb_writer.cpp` |
| JS ↔ engine API (`cd_set_config`, `cd_set_face_view`, `cd_set_face_dots`, `cd_update_face`, `cd_set_retro`, `cd_get_face_shape`, `cd_export_glb`, …) | `src/web_api.cpp` |
| UI, orbit camera, face scan dialog (camera capture, picture adjustment, landmark dots, live head preview) | `web/` |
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
