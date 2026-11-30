in vec3 vNormal;
in vec2 vTexCoord;
in vec3 vWorldPosition;

out vec4 oFragColor;

#include "engine://shaders/camera_data.glsl"

uniform sampler2D uAtlas;
uniform vec3 uLightDirection;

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
    vec3 color = albedo * (sky + key * 0.62 + fill) + vec3(rim);
    oFragColor = vec4(color, 1.0);
}
