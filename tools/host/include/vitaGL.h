// vitaGL's API over the PC's OpenGL (host.c), for the test build.
#pragma once
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <psp2/host.h>
#ifndef GL_ETC1_RGB8_OES
#define GL_ETC1_RGB8_OES 0x8D64
#endif
enum { VGL_MODE_SHADER_PAIR = 1, VGL_MEM_ALL = 0 };
void vglSetVDMBufferSize(uint32_t s);
void vglSetVertexBufferSize(uint32_t s);
void vglSetFragmentBufferSize(uint32_t s);
void vglSetUSSEBufferSize(uint32_t s);
void vglSetupRenderTargetScenesNum(int a, int b);
GLboolean vglInitExtended(int legacy, int w, int h, int ram, int msaa);
void vglSetSemanticBindingMode(GLenum m);
void vglWaitVblankStart(GLboolean on);
size_t vglMemFree(int type);
void vglSwapBuffers(GLboolean dialog);
void vglShaderGxpBinary(GLsizei n, const GLuint* sh, const void* data, GLsizei size);
void vglSetupTexture(GLenum target, void* mem, int fmt, int type, int w, int h, int mips);
void vglTexImageDepthBuffer(GLenum target);
SceGxmTexture* vglGetGxmTexture(GLenum target);
void host_glCompressedTexImage2D(GLenum t, GLint l, GLenum f, GLsizei w, GLsizei h, GLint b, GLsizei n, const void* d);
#define glCompressedTexImage2D host_glCompressedTexImage2D
