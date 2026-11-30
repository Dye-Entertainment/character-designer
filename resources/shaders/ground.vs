layout(location = 0) in vec3 aPosition;

#include "engine://shaders/camera_data.glsl"

uniform mat4 uModel;

out vec2 vLocal;

void main()
{
    vLocal = aPosition.xz;
    gl_Position = uProjection * uView * uModel * vec4(aPosition, 1.0);
}
