// vitaShaRK for the test build: "compiling" rewrites the Cg as GLSL (host.c).
#pragma once
#include <psp2/host.h>
enum { SHARK_VERTEX_SHADER = 0, SHARK_FRAGMENT_SHADER = 1 };
enum { SHARK_OPT_FAST = 3 };
typedef struct { uint32_t lineNumber, columnNumber; } SceShaccCgSourceLocation;
typedef struct { SceShaccCgSourceLocation* location; const char* message; } SceShaccCgDiagnosticMessage;
typedef struct { int diagnosticCount; const SceShaccCgDiagnosticMessage* diagnostics; } SceShaccCgCompileOutput;
SceGxmProgram* shark_compile_shader_extended(const char* src, uint32_t* size, int type, int opt, int fastmath, int fastprecision, int fastint);
const SceShaccCgCompileOutput* shark_get_internal_compile_output(void);
void shark_clear_output(void);
