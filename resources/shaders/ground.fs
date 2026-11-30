in vec2 vLocal;

out vec4 oFragColor;

uniform vec3 uGroundColor;

void main()
{
    float radius = length(vLocal) / 1.4;
    float shadow = 1.0 - 0.35 * (1.0 - smoothstep(0.0, 0.32, length(vLocal * vec2(1.0, 1.6))));
    float edge = 1.0 - 0.25 * smoothstep(0.6, 1.0, radius);
    oFragColor = vec4(uGroundColor * shadow * edge, 1.0);
}
