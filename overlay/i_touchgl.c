// Draws the touchscreen controls when the game renders with OpenGL ES.
// In software mode everything is passed straight to the normal SDL renderer.
#include "../doomdef.h"

#ifdef TOUCH_UI

#include <stdlib.h>
#include <string.h>
#include "SDL.h"
#include "i_touchgl.h"

#if defined (HWRENDER) && defined (__ANDROID__)
#include "SDL_opengl.h"
#include "sdlmain.h"      // window

extern void *Gles1_GetProcAddress(const char *proc);   // ogl_gles1.c
#define GLPROC(name) Gles1_GetProcAddress(name)

#ifndef APIENTRY
#define APIENTRY
#endif

static int gl_marker;
SDL_Renderer *Touch_GLRenderer(void)
{
	return (SDL_Renderer *)(void *)&gl_marker;
}
#define IS_GL(r) ((r) == (SDL_Renderer *)(void *)&gl_marker)

// ---------- the rectangles collected during one frame ----------

typedef struct { float x, y; } tvert_t;
typedef struct { Uint8 r, g, b, a; } tcol_t;

static tvert_t *verts = NULL;
static tcol_t  *cols = NULL;
static int nverts = 0, capverts = 0;
static Uint8 cur[4] = { 255, 255, 255, 255 };
static int gl_w = 0, gl_h = 0;

static void AddRect(float x0, float y0, float x1, float y1)
{
	tvert_t *v;
	tcol_t *c;
	int i;

	if (nverts + 6 > capverts)
	{
		int newcap = capverts ? capverts * 2 : 6 * 1024;
		tvert_t *nv = (tvert_t *)realloc(verts, (size_t)newcap * sizeof (tvert_t));
		tcol_t *nc;
		if (!nv)
			return;
		verts = nv;
		nc = (tcol_t *)realloc(cols, (size_t)newcap * sizeof (tcol_t));
		if (!nc)
			return;
		cols = nc;
		capverts = newcap;
	}
	v = verts + nverts;
	c = cols + nverts;
	v[0].x = x0; v[0].y = y0;
	v[1].x = x1; v[1].y = y0;
	v[2].x = x1; v[2].y = y1;
	v[3].x = x0; v[3].y = y0;
	v[4].x = x1; v[4].y = y1;
	v[5].x = x0; v[5].y = y1;
	for (i = 0; i < 6; i++)
	{
		c[i].r = cur[0]; c[i].g = cur[1]; c[i].b = cur[2]; c[i].a = cur[3];
	}
	nverts += 6;
}

// ---------- the few OpenGL ES 1.1 functions needed ----------

typedef void (APIENTRY *PFN_Cap)(GLenum);
typedef GLboolean (APIENTRY *PFN_IsEnabled)(GLenum);
typedef void (APIENTRY *PFN_BlendFunc)(GLenum, GLenum);
typedef void (APIENTRY *PFN_MatrixMode)(GLenum);
typedef void (APIENTRY *PFN_Void)(void);
typedef void (APIENTRY *PFN_Orthof)(GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat);
typedef void (APIENTRY *PFN_Ortho)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
typedef void (APIENTRY *PFN_Viewport)(GLint, GLint, GLsizei, GLsizei);
typedef void (APIENTRY *PFN_Pointer)(GLint, GLenum, GLsizei, const GLvoid *);
typedef void (APIENTRY *PFN_DrawArrays)(GLenum, GLint, GLsizei);

static PFN_Cap p_Enable, p_Disable, p_EnableClient, p_DisableClient;
static PFN_IsEnabled p_IsEnabled;
static PFN_BlendFunc p_BlendFunc;
static PFN_MatrixMode p_MatrixMode;
static PFN_Void p_PushMatrix, p_PopMatrix, p_LoadIdentity;
static PFN_Orthof p_Orthof;
static PFN_Ortho p_Ortho;
static PFN_Viewport p_Viewport;
static PFN_Pointer p_VertexPointer, p_ColorPointer;
static PFN_DrawArrays p_DrawArrays;
static int gl_loaded = 0;   // 0 = not tried, 1 = ready, -1 = unavailable

static int LoadGLFuncs(void)
{
	if (gl_loaded)
		return gl_loaded > 0;
	p_Enable        = (PFN_Cap)GLPROC("glEnable");
	p_Disable       = (PFN_Cap)GLPROC("glDisable");
	p_EnableClient  = (PFN_Cap)GLPROC("glEnableClientState");
	p_DisableClient = (PFN_Cap)GLPROC("glDisableClientState");
	p_IsEnabled     = (PFN_IsEnabled)GLPROC("glIsEnabled");
	p_BlendFunc     = (PFN_BlendFunc)GLPROC("glBlendFunc");
	p_MatrixMode    = (PFN_MatrixMode)GLPROC("glMatrixMode");
	p_PushMatrix    = (PFN_Void)GLPROC("glPushMatrix");
	p_PopMatrix     = (PFN_Void)GLPROC("glPopMatrix");
	p_LoadIdentity  = (PFN_Void)GLPROC("glLoadIdentity");
	p_Orthof        = (PFN_Orthof)GLPROC("glOrthof");
	p_Ortho         = (PFN_Ortho)GLPROC("glOrtho");
	p_Viewport      = (PFN_Viewport)GLPROC("glViewport");
	p_VertexPointer = (PFN_Pointer)GLPROC("glVertexPointer");
	p_ColorPointer  = (PFN_Pointer)GLPROC("glColorPointer");
	p_DrawArrays    = (PFN_DrawArrays)GLPROC("glDrawArrays");
	gl_loaded = (p_Enable && p_Disable && p_EnableClient && p_DisableClient && p_IsEnabled && p_BlendFunc
		&& p_MatrixMode && p_PushMatrix && p_PopMatrix && p_LoadIdentity && (p_Orthof || p_Ortho) && p_Viewport
		&& p_VertexPointer && p_ColorPointer && p_DrawArrays) ? 1 : -1;
	return gl_loaded > 0;
}

#define NCAPS 7
static const GLenum caps[NCAPS] = {
	GL_TEXTURE_2D, GL_BLEND, GL_DEPTH_TEST, GL_CULL_FACE, GL_ALPHA_TEST, GL_FOG, GL_LIGHTING
};
#define NARRAYS 4
static const GLenum arrays[NARRAYS] = {
	GL_VERTEX_ARRAY, GL_COLOR_ARRAY, GL_TEXTURE_COORD_ARRAY, GL_NORMAL_ARRAY
};

static void FlushGL(void)
{
	GLboolean oldcap[NCAPS], oldarr[NARRAYS];
	int i;

	if (nverts <= 0 || gl_w <= 0 || gl_h <= 0)
		return;
	if (!LoadGLFuncs())
	{
		nverts = 0;
		return;
	}

	for (i = 0; i < NCAPS; i++)
		oldcap[i] = p_IsEnabled(caps[i]);
	for (i = 0; i < NARRAYS; i++)
		oldarr[i] = p_IsEnabled(arrays[i]);

	p_Disable(GL_TEXTURE_2D);
	p_Disable(GL_DEPTH_TEST);
	p_Disable(GL_CULL_FACE);
	p_Disable(GL_ALPHA_TEST);
	p_Disable(GL_FOG);
	p_Disable(GL_LIGHTING);
	p_Enable(GL_BLEND);
	p_BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	p_Viewport(0, 0, gl_w, gl_h);
	p_MatrixMode(GL_PROJECTION);
	p_PushMatrix();
	p_LoadIdentity();
	if (p_Orthof)
		p_Orthof(0.0f, (GLfloat)gl_w, (GLfloat)gl_h, 0.0f, -1.0f, 1.0f);
	else
		p_Ortho(0.0, (double)gl_w, (double)gl_h, 0.0, -1.0, 1.0);
	p_MatrixMode(GL_MODELVIEW);
	p_PushMatrix();
	p_LoadIdentity();

	p_EnableClient(GL_VERTEX_ARRAY);
	p_EnableClient(GL_COLOR_ARRAY);
	p_DisableClient(GL_TEXTURE_COORD_ARRAY);
	p_DisableClient(GL_NORMAL_ARRAY);
	p_VertexPointer(2, GL_FLOAT, 0, verts);
	p_ColorPointer(4, GL_UNSIGNED_BYTE, 0, cols);
	p_DrawArrays(GL_TRIANGLES, 0, nverts);

	p_MatrixMode(GL_MODELVIEW);
	p_PopMatrix();
	p_MatrixMode(GL_PROJECTION);
	p_PopMatrix();
	p_MatrixMode(GL_MODELVIEW);

	for (i = 0; i < NARRAYS; i++)
	{
		if (oldarr[i]) p_EnableClient(arrays[i]);
		else           p_DisableClient(arrays[i]);
	}
	for (i = 0; i < NCAPS; i++)
	{
		if (oldcap[i]) p_Enable(caps[i]);
		else           p_Disable(caps[i]);
	}
	nverts = 0;
}

#else // not an OpenGL build: only the software renderer exists

SDL_Renderer *Touch_GLRenderer(void) { return NULL; }
#define IS_GL(r) (0)
static void AddRect(float x0, float y0, float x1, float y1) { (void)x0; (void)y0; (void)x1; (void)y1; }
static void FlushGL(void) {}
static Uint8 cur[4] = { 255, 255, 255, 255 };
static int gl_w = 0, gl_h = 0;
#endif

// ---------- the functions i_touch.c calls ----------

void Touch_R_Begin(SDL_Renderer *r, int w, int h)
{
	if (!IS_GL(r))
		return;
#if defined (HWRENDER) && defined (__ANDROID__)
	nverts = 0;
#endif
	gl_w = w;
	gl_h = h;
}

void Touch_R_End(SDL_Renderer *r)
{
	if (IS_GL(r))
		FlushGL();
}

int Touch_R_GetOutputSize(SDL_Renderer *r, int *w, int *h)
{
#if defined (HWRENDER) && defined (__ANDROID__)
	if (IS_GL(r))
	{
		int ww = 0, hh = 0;
		SDL_GL_GetDrawableSize(window, &ww, &hh);
		if (w) *w = ww;
		if (h) *h = hh;
		return 0;
	}
#endif
	return SDL_GetRendererOutputSize(r, w, h);
}

int Touch_R_SetColor(SDL_Renderer *r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
	if (IS_GL(r))
	{
		cur[0] = cr; cur[1] = cg; cur[2] = cb; cur[3] = ca;
		return 0;
	}
	return SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
}

int Touch_R_GetColor(SDL_Renderer *r, Uint8 *cr, Uint8 *cg, Uint8 *cb, Uint8 *ca)
{
	if (IS_GL(r))
	{
		if (cr) *cr = cur[0];
		if (cg) *cg = cur[1];
		if (cb) *cb = cur[2];
		if (ca) *ca = cur[3];
		return 0;
	}
	return SDL_GetRenderDrawColor(r, cr, cg, cb, ca);
}

int Touch_R_SetBlendMode(SDL_Renderer *r, SDL_BlendMode mode)
{
	if (IS_GL(r))
		return 0;       // always alpha blending
	return SDL_SetRenderDrawBlendMode(r, mode);
}

int Touch_R_GetBlendMode(SDL_Renderer *r, SDL_BlendMode *mode)
{
	if (IS_GL(r))
	{
		if (mode) *mode = SDL_BLENDMODE_BLEND;
		return 0;
	}
	return SDL_GetRenderDrawBlendMode(r, mode);
}

void Touch_R_GetLogicalSize(SDL_Renderer *r, int *w, int *h)
{
	if (IS_GL(r))
	{
		if (w) *w = 0;
		if (h) *h = 0;
		return;
	}
	SDL_RenderGetLogicalSize(r, w, h);
}

int Touch_R_SetLogicalSize(SDL_Renderer *r, int w, int h)
{
	if (IS_GL(r))
		return 0;
	return SDL_RenderSetLogicalSize(r, w, h);
}

int Touch_R_FillRect(SDL_Renderer *r, const SDL_Rect *rc)
{
	if (IS_GL(r))
	{
		if (rc)
			AddRect((float)rc->x, (float)rc->y, (float)(rc->x + rc->w), (float)(rc->y + rc->h));
		else
			AddRect(0.0f, 0.0f, (float)gl_w, (float)gl_h);
		return 0;
	}
	return SDL_RenderFillRect(r, rc);
}

int Touch_R_DrawRect(SDL_Renderer *r, const SDL_Rect *rc)
{
	if (IS_GL(r))
	{
		float x0, y0, x1, y1;
		if (rc)
		{
			x0 = (float)rc->x; y0 = (float)rc->y;
			x1 = (float)(rc->x + rc->w); y1 = (float)(rc->y + rc->h);
		}
		else
		{
			x0 = 0.0f; y0 = 0.0f; x1 = (float)gl_w; y1 = (float)gl_h;
		}
		AddRect(x0, y0, x1, y0 + 1.0f);              // top
		AddRect(x0, y1 - 1.0f, x1, y1);              // bottom
		AddRect(x0, y0 + 1.0f, x0 + 1.0f, y1 - 1.0f); // left
		AddRect(x1 - 1.0f, y0 + 1.0f, x1, y1 - 1.0f); // right
		return 0;
	}
	return SDL_RenderDrawRect(r, rc);
}

#endif // TOUCH_UI
