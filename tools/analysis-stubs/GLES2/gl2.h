#ifndef SOLAR_ANALYSIS_GLES2_GL2_STUB_H
#define SOLAR_ANALYSIS_GLES2_GL2_STUB_H

/* Native stand-in used only so static analysis (CodeQL) can compile
 * src/render/render_resources.c under -DPLATFORM_WEB with the host compiler.
 * The real header comes from the Emscripten SDK. */
typedef unsigned int GLenum;
typedef int GLint;

#define GL_MAX_TEXTURE_SIZE 0x0D33u

extern void glGetIntegerv(GLenum pname, GLint *params);

#endif
