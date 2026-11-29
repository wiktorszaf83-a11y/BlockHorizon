#version 450

layout(push_constant) uniform PushConstants {
    mat4 viewProjection;
    vec4 chunkOffset;
    vec4 cameraWater;
} pushConstants;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 color;
layout(location = 0) out vec3 vertexColor;
layout(location = 1) out vec3 worldPosition;

void main() {
    vec3 world = position + pushConstants.chunkOffset.xyz;
    gl_Position = pushConstants.viewProjection * vec4(world, 1.0);
    vertexColor = color;
    worldPosition = world;
}
