layout(location = 0) in vec3 aPosition;

uniform mat4 uModel;

out vec2 vScreen;

void main()
{
    float keep = uModel[3][3];
    vScreen = aPosition.xy * 0.5 + 0.5;
    gl_Position = vec4(aPosition.xy * keep, 0.99999 * keep, keep);
}
