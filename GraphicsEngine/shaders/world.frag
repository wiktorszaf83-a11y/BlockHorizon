#version 450

layout(location = 0) in vec3 vertexColor;
layout(location = 1) in vec3 worldPosition;
layout(location = 0) out vec4 fragmentColor;

layout(push_constant) uniform PushConstants {
    mat4 viewProjection;
    vec4 chunkOffset;
    vec4 cameraWater;
} pushConstants;

void main() {
    bool underwater = pushConstants.cameraWater.w > 0.5;
    float fogStart = underwater ? 3.0 : 90.0;
    float fogEnd = underwater ? 32.0 : 220.0;
    vec3 fogColor = underwater ? vec3(0.025, 0.14, 0.26) : vec3(0.53, 0.81, 0.92);
    vec3 color = underwater ? vertexColor * vec3(0.42, 0.78, 1.08) : vertexColor;
    float fog = smoothstep(fogStart, fogEnd, distance(worldPosition, pushConstants.cameraWater.xyz));
    fragmentColor = vec4(mix(color, fogColor, fog), 1.0);
}
