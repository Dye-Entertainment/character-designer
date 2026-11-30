in vec2 vScreen;

out vec4 oFragColor;

uniform vec3 uTopColor;
uniform vec3 uBottomColor;

void main()
{
    float t = clamp(vScreen.y, 0.0, 1.0);
    vec3 color = mix(uBottomColor, uTopColor, smoothstep(0.0, 1.0, t));
    float vignette = 1.0 - 0.18 * length(vScreen - vec2(0.5, 0.55));
    oFragColor = vec4(color * vignette, 1.0);
}
