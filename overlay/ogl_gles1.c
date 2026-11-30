// OpenGL ES 1.1 compatibility layer for SRB2Kart's OpenGL renderer (Android).
//
// The game's renderer (hardware/r_opengl/r_opengl.c) was written for desktop OpenGL 1.x.
// Android only has OpenGL ES. ES 1.1 is almost the same fixed-function API, except for a few
// functions that do not exist and a few stricter rules. This file fills those gaps.
#include "../doomdef.h"

#if defined (HAVE_SDL) && defined (HWRENDER) && defined (__ANDROID__)

#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>

#include "SDL.h"
#include "SDL_opengl.h"
#include "../console.h"

void *Gles1_GetProcAddress(const char *proc);
int Gles1_SetAttributes(void);   // returns 0 if this GL mode cannot be used
void Gles_PostContext(void);     // called right after the GL context exists

#ifndef APIENTRY
#define APIENTRY
#endif

// ---------------------------------------------------------------------------
//  Finding the real OpenGL ES 1.1 functions
// ---------------------------------------------------------------------------

static void *es1lib = NULL;
static int es1libtried = 0;

static void *Es1_Real(const char *name)
{
	void *p = NULL;
	if (!es1libtried)
	{
		es1libtried = 1;
		es1lib = dlopen("libGLESv1_CM.so", RTLD_NOW | RTLD_LOCAL);
	}
	// Ask the ES 1.1 library itself first: eglGetProcAddress may hand out
	// ES 2.0 entry points, which must not be used on an ES 1.1 context.
	if (es1lib)
		p = dlsym(es1lib, name);
	if (!p)
		p = SDL_GL_GetProcAddress(name);
	return p;
}

// ---------------------------------------------------------------------------
//  Replacements for desktop functions that ES 1.1 does not have, or that need adjusting
// ---------------------------------------------------------------------------

typedef void (APIENTRY *PFN_ClearDepthf)(GLclampf d);
typedef void (APIENTRY *PFN_DepthRangef)(GLclampf n, GLclampf f);
typedef void (APIENTRY *PFN_Color4ub)(GLubyte r, GLubyte g, GLubyte b, GLubyte a);
typedef void (APIENTRY *PFN_TexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h,
	GLint border, GLenum format, GLenum type, const GLvoid *pixels);
typedef void (APIENTRY *PFN_DrawElements)(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices);
typedef void (APIENTRY *PFN_ReadPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *data);
typedef const GLubyte *(APIENTRY *PFN_GetString)(GLenum name);

static PFN_ClearDepthf   real_ClearDepthf;
static PFN_DepthRangef   real_DepthRangef;
static PFN_Color4ub      real_Color4ub;
static PFN_TexImage2D    real_TexImage2D;
static PFN_DrawElements  real_DrawElements;
static PFN_ReadPixels    real_ReadPixels;
static PFN_GetString     real_GetString;

// desktop glClearDepth(double)  ->  ES glClearDepthf(float)
static void APIENTRY Es1_ClearDepth(GLclampd d)
{
	if (!real_ClearDepthf)
		real_ClearDepthf = (PFN_ClearDepthf)Es1_Real("glClearDepthf");
	if (real_ClearDepthf)
		real_ClearDepthf((GLclampf)d);
}

// desktop glDepthRange(double, double)  ->  ES glDepthRangef(float, float)
static void APIENTRY Es1_DepthRange(GLclampd n, GLclampd f)
{
	if (!real_DepthRangef)
		real_DepthRangef = (PFN_DepthRangef)Es1_Real("glDepthRangef");
	if (real_DepthRangef)
		real_DepthRangef((GLclampf)n, (GLclampf)f);
}

// glColor4ubv does not exist in ES
static void APIENTRY Es1_Color4ubv(const GLubyte *v)
{
	if (!real_Color4ub)
		real_Color4ub = (PFN_Color4ub)Es1_Real("glColor4ub");
	if (real_Color4ub && v)
		real_Color4ub(v[0], v[1], v[2], v[3]);
}

// ES wants the internal format to equal the format of the pixels you give it. The game gives RGBA
// pixels and asks for a different internal format (RGB5_A1, luminance+alpha, alpha only).
// Every such texture already stores the right values in its RGBA pixels, so plain RGBA is identical.
static void APIENTRY Es1_TexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h,
	GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
	if (!real_TexImage2D)
		real_TexImage2D = (PFN_TexImage2D)Es1_Real("glTexImage2D");
	if (!real_TexImage2D)
		return;
	if (type == GL_UNSIGNED_BYTE)
	{
		if (format == GL_RGBA)
			internalformat = GL_RGBA;
		else if (format == GL_RGB)
			internalformat = GL_RGB;
	}
	real_TexImage2D(target, level, internalformat, w, h, border, format, type, pixels);
}

// ES 1.1 only has 8 and 16 bit indices (32 bit needs an extension).
static void APIENTRY Es1_DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
	static int haveuint = -1;
	static GLushort *tmp = NULL;
	static GLsizei tmpcount = 0;
	static int warned = 0;
	const GLuint *src;
	GLsizei i;

	if (!real_DrawElements)
		real_DrawElements = (PFN_DrawElements)Es1_Real("glDrawElements");
	if (!real_DrawElements)
		return;

	if (type != GL_UNSIGNED_INT)
	{
		real_DrawElements(mode, count, type, indices);
		return;
	}

	if (haveuint < 0)
	{
		const char *ext = NULL;
		if (!real_GetString)
			real_GetString = (PFN_GetString)Es1_Real("glGetString");
		if (real_GetString)
			ext = (const char *)real_GetString(GL_EXTENSIONS);
		haveuint = (ext && strstr(ext, "GL_OES_element_index_uint")) ? 1 : 0;
	}
	if (haveuint)
	{
		real_DrawElements(mode, count, type, indices);
		return;
	}

	if (count <= 0 || !indices)
		return;
	if (count > tmpcount)
	{
		GLushort *n = (GLushort *)realloc(tmp, (size_t)count * sizeof (GLushort));
		if (!n)
			return;
		tmp = n;
		tmpcount = count;
	}
	src = (const GLuint *)indices;
	for (i = 0; i < count; i++)
	{
		if (src[i] > 65535)
		{
			if (!warned)
			{
				warned = 1;
				CONS_Printf("OpenGL ES 1.1: a batch uses more than 65535 vertices; skipping it.\n");
			}
			return;
		}
		tmp[i] = (GLushort)src[i];
	}
	real_DrawElements(mode, count, GL_UNSIGNED_SHORT, tmp);
}

// ES can only read back RGBA. The game asks for RGB (screenshots, GIFs).
static void APIENTRY Es1_ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *data)
{
	if (!real_ReadPixels)
		real_ReadPixels = (PFN_ReadPixels)Es1_Real("glReadPixels");
	if (!real_ReadPixels)
		return;

	if (format == GL_RGB && type == GL_UNSIGNED_BYTE && data && w > 0 && h > 0)
	{
		GLubyte *rgba = (GLubyte *)malloc((size_t)w * (size_t)h * 4);
		GLubyte *dst = (GLubyte *)data;
		size_t i, n = (size_t)w * (size_t)h;
		if (!rgba)
			return;
		real_ReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		for (i = 0; i < n; i++)
		{
			dst[i*3 + 0] = rgba[i*4 + 0];
			dst[i*3 + 1] = rgba[i*4 + 1];
			dst[i*3 + 2] = rgba[i*4 + 2];
		}
		free(rgba);
		return;
	}
	real_ReadPixels(x, y, w, h, format, type, data);
}

// ---------------------------------------------------------------------------
//  Entry points used by ogl_sdl.c
// ---------------------------------------------------------------------------

// Shader functions are ES 2.0 only. Report them as missing so the game never tries to use
// shaders on this ES 1.1 context (eglGetProcAddress could otherwise hand out ES 2.0 pointers).
static int Es1_IsShaderFunc(const char *p)
{
	static const char *const names[] = {
		"glCreateShader", "glShaderSource", "glCompileShader", "glGetShaderiv", "glGetShaderInfoLog",
		"glDeleteShader", "glCreateProgram", "glAttachShader", "glLinkProgram", "glGetProgramiv",
		"glUseProgram", "glGetUniformLocation", NULL
	};
	int i;
	if (strncmp(p, "glUniform", 9) == 0)
		return 1;
	for (i = 0; names[i]; i++)
		if (strcmp(p, names[i]) == 0)
			return 1;
	return 0;
}

void *Gles1_GetProcAddress(const char *proc)
{
	if (Es1_IsShaderFunc(proc))
		return NULL;
	if (strcmp(proc, "glClearDepth") == 0)   return (void *)Es1_ClearDepth;
	if (strcmp(proc, "glDepthRange") == 0)   return (void *)Es1_DepthRange;
	if (strcmp(proc, "glColor4ubv") == 0)    return (void *)Es1_Color4ubv;
	if (strcmp(proc, "glTexImage2D") == 0)   return (void *)Es1_TexImage2D;
	if (strcmp(proc, "glDrawElements") == 0) return (void *)Es1_DrawElements;
	if (strcmp(proc, "glReadPixels") == 0)   return (void *)Es1_ReadPixels;
	return Es1_Real(proc);
}

// Must be called before SDL_GL_LoadLibrary and before the window is created.
int Gles1_SetAttributes(void)
{
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 1);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	return 1;
}

void Gles_PostContext(void)
{
}


#endif // HAVE_SDL && HWRENDER && __ANDROID__
