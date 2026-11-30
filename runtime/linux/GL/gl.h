/* Linux port: Mesa's <GL/gl.h> also declares OpenGL 1.2 / 1.3 functions, which the runtime loads as pointers of the
 * same names (Windows' gl.h stops at 1.1). Their declarations are renamed out of the way here. */
#ifndef SSBU_LINUX_GL_H
#define SSBU_LINUX_GL_H
#define GL_GLEXT_LEGACY 1
#define glTexSubImage3D sys_glTexSubImage3D
#define glTexImage3D sys_glTexImage3D
#define glCopyTexSubImage3D sys_glCopyTexSubImage3D
#define glDrawRangeElements sys_glDrawRangeElements
#define glCompressedTexSubImage2D sys_glCompressedTexSubImage2D
#define glCompressedTexSubImage3D sys_glCompressedTexSubImage3D
#define glCompressedTexSubImage1D sys_glCompressedTexSubImage1D
#define glCompressedTexImage1D sys_glCompressedTexImage1D
#define glCompressedTexImage2D sys_glCompressedTexImage2D
#define glCompressedTexImage3D sys_glCompressedTexImage3D
#define glGetCompressedTexImage sys_glGetCompressedTexImage
#define glActiveTexture sys_glActiveTexture
#define glSampleCoverage sys_glSampleCoverage
#define glBlendColor sys_glBlendColor
#define glBlendEquation sys_glBlendEquation
#include_next <GL/gl.h>
#undef glTexSubImage3D
#undef glTexImage3D
#undef glCopyTexSubImage3D
#undef glDrawRangeElements
#undef glCompressedTexSubImage2D
#undef glCompressedTexSubImage3D
#undef glCompressedTexSubImage1D
#undef glCompressedTexImage1D
#undef glCompressedTexImage2D
#undef glCompressedTexImage3D
#undef glGetCompressedTexImage
#undef glActiveTexture
#undef glSampleCoverage
#undef glBlendColor
#undef glBlendEquation
#endif
