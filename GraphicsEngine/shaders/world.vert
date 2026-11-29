#version 450

layout(push_constant) uniform PushConstants {
    mat4 viewProjection;
    vec4 chunkOffset;
} pushConstants;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 color;
layout(location = 0) out vec3 vertexColor;

void main() {
    gl_Position = pushConstants.viewProjection * vec4(position + pushConstants.chunkOffset.xyz, 1.0);
    vertexColor = color;
}
