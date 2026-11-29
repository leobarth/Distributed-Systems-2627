#version 450
// GRAPHICS SHADER (fragment stage): outputs the flat per-face color.

layout(location = 0) in vec4 fragColor;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = fragColor;
}
