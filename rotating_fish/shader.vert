#version 450
// GRAPHICS SHADER (vertex stage): no vertex buffers. It reads the positions
// the compute shader already rotated and projected.

struct Vertex { vec4 pos; vec4 color; };
layout(set = 0, binding = 0) readonly buffer Vertices { Vertex v[]; };

layout(location = 0) out vec4 fragColor;

void main() {
    gl_Position = v[gl_VertexIndex].pos;
    fragColor   = v[gl_VertexIndex].color;
}
