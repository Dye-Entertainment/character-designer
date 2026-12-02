layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoord;

#include "engine://shaders/camera_data.glsl"

uniform mat4 uModel;
uniform float uRetro;
uniform vec2 uSnapResolution;

out vec3 vNormal;
out vec2 vTexCoord;
out vec3 vWorldPosition;

void main()
{
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorldPosition = world.xyz;
    vNormal = mat3(uModel) * aNormal;
    vTexCoord = aTexCoord;
    vec4 clip = uProjection * uView * world;
    if (uRetro > 0.5 && clip.w > 0.0)
    {
        // PS1 style vertex snapping: vertices land on whole pixels of the low resolution screen.
        vec2 grid = max(uSnapResolution, vec2(1.0)) * 0.5;
        clip.xy = floor(clip.xy / clip.w * grid + 0.5) / grid * clip.w;
    }
    gl_Position = clip;
}
