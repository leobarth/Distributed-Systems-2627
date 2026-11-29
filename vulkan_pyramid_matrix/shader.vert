#version 450
// VERTEX SHADER: applies the model-view-projection matrix to each vertex.
// The matrix is computed on the CPU once per frame and passed as a push constant.

layout(push_constant) uniform Push {
    mat4 mvp;
} pc;

layout(location = 0) out vec4 fragColor;

// Pyramid: corner 0 is the apex, corners 1..4 form the square base.
const vec3 CORNER[5] = vec3[](
    vec3( 0.0,  1.0,  0.0),
    vec3(-1.0, -1.0, -1.0),
    vec3( 1.0, -1.0, -1.0),
    vec3( 1.0, -1.0,  1.0),
    vec3(-1.0, -1.0,  1.0));

// 6 faces x 3 vertices = 18 vertices (4 sides + 2 triangles for the base).
const int INDEX[18] = int[](
    0, 1, 2,   0, 2, 3,   0, 3, 4,   0, 4, 1,
    1, 4, 3,   1, 3, 2);

const vec3 FACE_COLOR[6] = vec3[](
    vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, 1),
    vec3(1, 1, 0), vec3(1, 0, 1), vec3(0, 1, 1));

void main() {
    uint i = gl_VertexIndex;

    // Homogeneous coordinates: a point is (x, y, z, 1). The matrix does the rest,
    // including the perspective divide that the hardware performs afterwards.
    gl_Position = pc.mvp * vec4(CORNER[INDEX[i]], 1.0);
    fragColor   = vec4(FACE_COLOR[i / 3], 1.0);
}
