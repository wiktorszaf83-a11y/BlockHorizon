#version 450

layout(push_constant) uniform UiPushConstants {
    vec2 screenSize;
} pushConstants;

layout(location = 0) in vec2 position;
layout(location = 1) in vec2 textureCoordinate;
layout(location = 2) in vec4 color;
layout(location = 0) out vec2 fragmentTextureCoordinate;
layout(location = 1) out vec4 fragmentColor;

void main() {
    gl_Position = vec4(
        position.x / pushConstants.screenSize.x * 2.0 - 1.0,
        position.y / pushConstants.screenSize.y * 2.0 - 1.0,
        0.0,
        1.0);
    fragmentTextureCoordinate = textureCoordinate;
    fragmentColor = color;
}
