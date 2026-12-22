#include "vmath.h"
#include <string.h>

void mat4_identity(Mat4* m)
{
	memset(m, 0, sizeof *m);
	m->r[0].x = m->r[1].y = m->r[2].z = m->r[3].w = 1.0f;
}

void mat4_mul(Mat4* out, const Mat4* a, const Mat4* b)
{
	Mat4 t;
	for (int i = 0; i < 4; i++) {
		Vec4 r = a->r[i];
		for (int j = 0; j < 4; j++)
			t.r[i].c[j] = r.x * b->r[0].c[j] + r.y * b->r[1].c[j] + r.z * b->r[2].c[j] + r.w * b->r[3].c[j];
	}
	*out = t;
}

static inline float dot4(Vec4 a, Vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }

Vec4 mat4_apply(const Mat4* m, Vec4 v) { return vec4(dot4(m->r[0], v), dot4(m->r[1], v), dot4(m->r[2], v), dot4(m->r[3], v)); }
Vec3 mat4_apply3(const Mat4* m, Vec3 v) { return vec3(vec3_dot(m->r[0], v), vec3_dot(m->r[1], v), vec3_dot(m->r[2], v)); }

void mat4_translate(Mat4* m, float x, float y, float z)
{
	for (int i = 0; i < 4; i++)
		m->r[i].w += m->r[i].x * x + m->r[i].y * y + m->r[i].z * z;
}

void mat4_scale(Mat4* m, float x, float y, float z)
{
	for (int i = 0; i < 4; i++)
		m->r[i].x *= x, m->r[i].y *= y, m->r[i].z *= z;
}

// columns a and b of m, turned: a' = a c + b s, b' = b c - a s
static void turn(Mat4* m, int a, int b, float angle)
{
	float s = sinf(angle), c = cosf(angle);
	for (int i = 0; i < 4; i++) {
		float p = m->r[i].c[a], q = m->r[i].c[b];
		m->r[i].c[a] = p * c + q * s;
		m->r[i].c[b] = q * c - p * s;
	}
}

void mat4_rotate_x(Mat4* m, float angle) { turn(m, 1, 2, angle); }
void mat4_rotate_y(Mat4* m, float angle) { turn(m, 2, 0, angle); }
void mat4_rotate_z(Mat4* m, float angle) { turn(m, 0, 1, angle); }

void mat4_persp(Mat4* m, float fovy, float aspect, float near, float far)
{
	float t = tanf(fovy * 0.5f);
	memset(m, 0, sizeof *m);
	m->r[0].x = 1.0f / (aspect * t);
	m->r[1].y = 1.0f / t;
	m->r[2].z = near / (near - far);
	m->r[2].w = far * near / (near - far);
	m->r[3].z = -1.0f;
}

void mat4_ortho(Mat4* m, float left, float right, float bottom, float top)
{
	memset(m, 0, sizeof *m);
	m->r[0].x = 2.0f / (right - left);
	m->r[0].w = (left + right) / (left - right);
	m->r[1].y = 2.0f / (top - bottom);
	m->r[1].w = (bottom + top) / (bottom - top);
	m->r[2].z = 1.0f;
	m->r[2].w = -1.0f;
	m->r[3].w = 1.0f;
}

void mat4_look_at(Mat4* m, Vec3 eye, Vec3 target, Vec3 up)
{
	Vec3 z = vec3_norm(vec3_sub(eye, target));
	Vec3 x = vec3_norm(vec3_cross(up, z));
	Vec3 y = vec3_cross(z, x);
	m->r[0] = vec4(x.x, x.y, x.z, -vec3_dot(x, eye));
	m->r[1] = vec4(y.x, y.y, y.z, -vec3_dot(y, eye));
	m->r[2] = vec4(z.x, z.y, z.z, -vec3_dot(z, eye));
	m->r[3] = vec4(0.0f, 0.0f, 0.0f, 1.0f);
}
