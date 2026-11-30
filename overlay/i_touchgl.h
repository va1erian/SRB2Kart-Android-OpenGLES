// Lets the touchscreen controls (i_touch.c) draw either through an SDL renderer
// (software mode) or straight into OpenGL ES (OpenGL mode).
#ifndef __I_TOUCHGL_H__
#define __I_TOUCHGL_H__

#include "../doomdef.h"

#ifdef TOUCH_UI
#include "SDL.h"

// A stand-in "renderer" handle meaning "draw with OpenGL ES".
SDL_Renderer *Touch_GLRenderer(void);

void Touch_R_Begin(SDL_Renderer *r, int w, int h);   // start collecting this frame's rectangles
void Touch_R_End(SDL_Renderer *r);                   // draw everything collected (OpenGL only)

int  Touch_R_GetOutputSize(SDL_Renderer *r, int *w, int *h);
int  Touch_R_SetColor(SDL_Renderer *r, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca);
int  Touch_R_GetColor(SDL_Renderer *r, Uint8 *cr, Uint8 *cg, Uint8 *cb, Uint8 *ca);
int  Touch_R_SetBlendMode(SDL_Renderer *r, SDL_BlendMode mode);
int  Touch_R_GetBlendMode(SDL_Renderer *r, SDL_BlendMode *mode);
void Touch_R_GetLogicalSize(SDL_Renderer *r, int *w, int *h);
int  Touch_R_SetLogicalSize(SDL_Renderer *r, int w, int h);
int  Touch_R_FillRect(SDL_Renderer *r, const SDL_Rect *rc);
int  Touch_R_DrawRect(SDL_Renderer *r, const SDL_Rect *rc);

#ifdef TOUCH_GL_REDIRECT
// Only i_touch.c turns this on: its SDL drawing calls go through the functions above.
#define SDL_GetRendererOutputSize  Touch_R_GetOutputSize
#define SDL_SetRenderDrawColor     Touch_R_SetColor
#define SDL_GetRenderDrawColor     Touch_R_GetColor
#define SDL_SetRenderDrawBlendMode Touch_R_SetBlendMode
#define SDL_GetRenderDrawBlendMode Touch_R_GetBlendMode
#define SDL_RenderGetLogicalSize   Touch_R_GetLogicalSize
#define SDL_RenderSetLogicalSize   Touch_R_SetLogicalSize
#define SDL_RenderFillRect         Touch_R_FillRect
#define SDL_RenderDrawRect         Touch_R_DrawRect
#endif

#endif // TOUCH_UI
#endif
