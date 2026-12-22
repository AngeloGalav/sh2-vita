// Vectors and matrices. A Mat4 is its four rows, and vectors go on its right: p' = m p. The world is
// the game's own, Y down, the camera looking along its -z.
#pragma once
#include <math.h>

typedef union {
	struct { float x, y, z, w; };
	float c[4];
} Vec4;
typedef Vec4 Vec3;                            // w is 0
typedef struct { Vec4 r[4]; } Mat4;

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define DEG(d) ((float)(d) * (float)M_PI / 180.0f)

static inline Vec4 vec4(float x, float y, float z, float w) { return (Vec4){ { x, y, z, w } }; }
static inline Vec3 vec3(float x, float y, float z) { return vec4(x, y, z, 0.0f); }
static inline float vec3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline Vec3 vec3_sub(Vec3 a, Vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline Vec3 vec3_cross(Vec3 a, Vec3 b)
{
	return vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline Vec3 vec3_norm(Vec3 v)
{
	float l = sqrtf(vec3_dot(v, v));
	return l > 0.0f ? vec3(v.x / l, v.y / l, v.z / l) : v;
}

void mat4_identity(Mat4* m);
void mat4_mul(Mat4* out, const Mat4* a, const Mat4* b);        // out = a b; out may be a or b
Vec4 mat4_apply(const Mat4* m, Vec4 v);
Vec3 mat4_apply3(const Mat4* m, Vec3 v);                        // the 3 x 3 part
// m = m times the move, turn or scale
void mat4_translate(Mat4* m, float x, float y, float z);
void mat4_rotate_x(Mat4* m, float angle);
void mat4_rotate_y(Mat4* m, float angle);
void mat4_rotate_z(Mat4* m, float angle);
void mat4_scale(Mat4* m, float x, float y, float z);
// The projections: clip x and y as GL's, w the distance in front of the camera; the depth's row is
// for gfx_projection, which turns it over (near 1, far 0)
void mat4_persp(Mat4* m, float fovy, float aspect, float near, float far);
void mat4_ortho(Mat4* m, float left, float right, float bottom, float top);
void mat4_look_at(Mat4* m, Vec3 eye, Vec3 target, Vec3 up);
