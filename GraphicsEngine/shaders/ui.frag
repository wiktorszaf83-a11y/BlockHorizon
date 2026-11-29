#version 450

layout(set = 0, binding = 0) uniform sampler2D fontAtlas;
layout(location = 0) in vec2 fragmentTextureCoordinate;
layout(location = 1) in vec4 fragmentColor;
layout(location = 0) out vec4 outputColor;

void main() {
    float coverage = texture(fontAtlas, fragmentTextureCoordinate).r;
    outputColor = vec4(fragmentColor.rgb, fragmentColor.a * coverage);
}
