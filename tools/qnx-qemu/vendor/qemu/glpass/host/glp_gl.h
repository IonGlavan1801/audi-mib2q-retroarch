/*
 * Desktop OpenGL headers for the host renderer.
 *
 * macOS exposes legacy GL 2.1 through the OpenGL framework. Elsewhere the same
 * entry points come from GLVND's libOpenGL, whose prototypes above GL 1.1 are
 * only declared when GL_GLEXT_PROTOTYPES is set before the first include.
 */
#ifndef GLPASS_GLP_GL_H
#define GLPASS_GLP_GL_H

#ifdef __APPLE__
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#else
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1
#endif
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#endif /* GLPASS_GLP_GL_H */
