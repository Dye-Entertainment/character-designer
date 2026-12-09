in vec3 vNormal;
in vec2 vTexCoord;
in vec3 vWorldPosition;

out vec4 oFragColor;

#include "engine://shaders/camera_data.glsl"

uniform sampler2D uAtlas;
uniform vec3 uLightDirection;
uniform float uRetro;

const float BAYER_4X4[16] = float[16](
    0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0
);

void main()
{
    vec3 albedo = texture(uAtlas, vTexCoord).rgb;
    vec3 normal = normalize(vNormal);
    vec3 to_light = normalize(-uLightDirection);
    float key = max(dot(normal, to_light), 0.0);
    float fill = max(dot(normal, normalize(vec3(-0.7, 0.25, -0.4))), 0.0) * 0.22;
    float sky = mix(0.42, 0.62, normal.y * 0.5 + 0.5);
    vec3 view = normalize(uViewPosition - vWorldPosition);
    float rim = pow(1.0 - max(dot(normal, view), 0.0), 3.0) * 0.18;
    float light = sky + key * 0.62 + fill;
    // The top half of the base texture (the head and shirt) and everything generated (the right
    // half: palette and hair strands) is lit more evenly, so drawn and photographed faces stay
    // readable on the faceted head, and hair and hats are lit like the head they are on.
    float face = max(step(vTexCoord.y, 0.5), step(0.5, vTexCoord.x));
    light = mix(light, 0.78 + key * 0.3, face * 0.5);
    vec3 color = albedo * light + vec3(rim);
    if (uRetro > 0.5)
    {
        // 15 bit colour with the PS1's 4x4 ordered dither.
        ivec2 cell = ivec2(mod(gl_FragCoord.xy, 4.0));
        float threshold = (BAYER_4X4[cell.y * 4 + cell.x] + 0.5) / 16.0 - 0.5;
        color = clamp(floor(color * 31.0 + 0.5 + threshold) / 31.0, 0.0, 1.0);
    }
    oFragColor = vec4(color, 1.0);
}
