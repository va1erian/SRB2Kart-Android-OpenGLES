// Second screen support (Retroid Pocket Duo and other dual-screen Android devices).
//
// KartActivity shows an Android Presentation on the second display with a SurfaceView in it and
// hands its Surface to this file. Once per game tic the panel is drawn here, in plain C, straight
// into that window's pixels: it does not touch the main renderer, so it works the same in the
// software and the OpenGL builds.
//
// Two views (tap the second screen to switch):
//   0 = track:  the level's own minimap picture with every racer's head on it
//   1 = radar:  a zoomed bird's-eye view that follows you, turns with you, and shows walls,
//               item boxes and items lying on the track
// A side panel shows the current item (with the roulette), its amount, the position and the lap.
//
// Graphics come from the game's own lumps, decoded here from the raw patch format
// (W_CachePatchName returns OpenGL patches in the OpenGL build, so it cannot be used).

#ifdef __ANDROID__

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

// the game's headers first: jni.h brings stdbool.h, whose true/false would break doomtype.h's boolean
#include "../doomdef.h"
#include "../doomstat.h"
#include "../d_player.h"
#include "../g_game.h"
#include "../p_local.h"
#include "../p_mobj.h"
#include "../r_defs.h"
#include "../r_state.h"
#include "../r_things.h"
#include "../r_draw.h"
#include "../w_wad.h"
#include "../k_kart.h"
#include "../d_netcmd.h"
#include "../hu_stuff.h"

#include <jni.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/log.h>

#define DS_LOG(...) __android_log_print(ANDROID_LOG_INFO, "SRB2Kart-2ndScreen", __VA_ARGS__)

void I_DualScreenUpdate(void);

// ------------------------------------------------------------------ window (shared with the UI thread)

static pthread_mutex_t ds_lock = PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow *ds_window = NULL;
static int ds_bufw, ds_bufh;           // size of the pixel buffer (the compositor scales it up)
static volatile int ds_mode = 0;       // 0 = track, 1 = radar
static volatile int ds_dirty = 1;      // redraw even if no tic passed (new surface, new mode)

JNIEXPORT void JNICALL Java_org_libsdl_app_KartActivity_nativeSetSecondSurface(JNIEnv *env, jclass cls, jobject surface)
{
	(void)cls;
	pthread_mutex_lock(&ds_lock);
	if (ds_window)
	{
		ANativeWindow_release(ds_window);
		ds_window = NULL;
	}
	if (surface)
	{
		ds_window = ANativeWindow_fromSurface(env, surface);
		if (ds_window)
		{
			int w = ANativeWindow_getWidth(ds_window), h = ANativeWindow_getHeight(ds_window);
			int div = (h + 300) / 480;   // about 480 pixels tall: chunky like the game, cheap to draw
			if (div < 1)
				div = 1;
			ds_bufw = w / div;
			ds_bufh = h / div;
			if (ds_bufw < 64 || ds_bufh < 64)
			{
				ds_bufw = w;
				ds_bufh = h;
			}
			ANativeWindow_setBuffersGeometry(ds_window, ds_bufw, ds_bufh, WINDOW_FORMAT_RGBX_8888);
			DS_LOG("second screen %dx%d, drawing at %dx%d", w, h, ds_bufw, ds_bufh);
		}
	}
	ds_dirty = 1;
	pthread_mutex_unlock(&ds_lock);
}

JNIEXPORT void JNICALL Java_org_libsdl_app_KartActivity_nativeSetSecondMode(JNIEnv *env, jclass cls, jint mode)
{
	(void)env; (void)cls;
	ds_mode = mode ? 1 : 0;
	ds_dirty = 1;
}

// ------------------------------------------------------------------ palette and pictures

static UINT32 ds_pal[256];
static boolean ds_palok = false;

#define RGBX(r, g, b) (0xFF000000u | ((UINT32)(b) << 16) | ((UINT32)(g) << 8) | (UINT32)(r))

static void DS_LoadPalette(void)
{
	lumpnum_t l = W_CheckNumForName("PLAYPAL");
	UINT8 *buf;
	INT32 i;
	if (l == LUMPERROR || W_LumpLength(l) < 768)
		return;
	buf = malloc(W_LumpLength(l));
	if (!buf)
		return;
	W_ReadLump(l, buf);
	for (i = 0; i < 256; i++)
		ds_pal[i] = RGBX(buf[i*3], buf[i*3+1], buf[i*3+2]);
	free(buf);
	ds_palok = true;
}

typedef struct
{
	lumpnum_t lump;
	const UINT8 *cmap;
	INT32 w, h, lo, to;   // size and offsets, as in patch_t
	UINT32 *px;           // w*h pixels, 0 = transparent
} dspic_t;

#define DS_MAXPICS 192
static dspic_t ds_pics[DS_MAXPICS];
static INT32 ds_numpics = 0;
static UINT16 ds_lastnumwads = 0;

static void DS_FlushPics(boolean onlycolormapped)
{
	INT32 i, j = 0;
	for (i = 0; i < ds_numpics; i++)
	{
		if (!onlycolormapped || !ds_pics[i].cmap)
			free(ds_pics[i].px);
		else
			ds_pics[j++] = ds_pics[i];
	}
	ds_numpics = onlycolormapped ? j : 0;
}

static INT32 rd16(const UINT8 *p) { return (INT16)(p[0] | (p[1] << 8)); }
static INT32 rd32(const UINT8 *p) { return (INT32)(p[0] | (p[1] << 8) | (p[2] << 16) | ((UINT32)p[3] << 24)); }

// Decodes a Doom-format patch lump; cmap (optional) is a translation colormap.
static dspic_t *DS_GetPicNum(lumpnum_t lump, const UINT8 *cmap)
{
	INT32 i, x, w, h;
	size_t len;
	UINT8 *buf;
	UINT32 *px;
	dspic_t *pic;

	if (lump == LUMPERROR || !ds_palok)
		return NULL;
	for (i = 0; i < ds_numpics; i++)
		if (ds_pics[i].lump == lump && ds_pics[i].cmap == cmap)
			return ds_pics[i].px ? &ds_pics[i] : NULL;

	if (ds_numpics >= DS_MAXPICS)
		DS_FlushPics(false);
	pic = &ds_pics[ds_numpics++];
	memset(pic, 0, sizeof *pic);
	pic->lump = lump;
	pic->cmap = cmap;   // a failed lump stays in the list with px = NULL, so it is not read again

	len = W_LumpLength(lump);
	if (len < 8 + 4)
		return NULL;
	buf = malloc(len);
	if (!buf)
		return NULL;
	W_ReadLump(lump, buf);
	w = rd16(buf);
	h = rd16(buf + 2);
	if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || (size_t)(8 + 4*w) > len)
	{
		free(buf);
		return NULL;
	}
	px = calloc((size_t)w * h, sizeof *px);
	if (!px)
	{
		free(buf);
		return NULL;
	}
	for (x = 0; x < w; x++)
	{
		size_t ofs = (size_t)rd32(buf + 8 + 4*x);
		INT32 prevdelta = -1;
		while (ofs + 2 <= len && buf[ofs] != 0xFF)
		{
			INT32 top = buf[ofs], n = buf[ofs+1], y;
			const UINT8 *src = buf + ofs + 3;
			if (top <= prevdelta)
				top += prevdelta;   // tall patches
			prevdelta = top;
			if (ofs + 3 + n > len)
				break;
			for (y = 0; y < n && top + y < h; y++)
			{
				UINT8 c = src[y];
				if (cmap)
					c = cmap[c];
				px[(top + y) * w + x] = ds_pal[c];
			}
			ofs += n + 4;
		}
	}
	pic->w = w;
	pic->h = h;
	pic->lo = rd16(buf + 4);
	pic->to = rd16(buf + 6);
	pic->px = px;
	free(buf);
	return pic;
}

static dspic_t *DS_GetPic(const char *name, const UINT8 *cmap)
{
	return DS_GetPicNum(W_CheckNumForName(name), cmap);
}

// ------------------------------------------------------------------ drawing into the buffer

static UINT32 *ds_fb;      // the locked window buffer
static INT32 ds_stride, ds_w, ds_h;
static INT32 ds_clipx0, ds_clipy0, ds_clipx1, ds_clipy1;

static void DS_Clip(INT32 x0, INT32 y0, INT32 x1, INT32 y1)
{
	ds_clipx0 = max(0, x0);
	ds_clipy0 = max(0, y0);
	ds_clipx1 = min(ds_w, x1);
	ds_clipy1 = min(ds_h, y1);
}

static void DS_Fill(INT32 x, INT32 y, INT32 w, INT32 h, UINT32 c)
{
	INT32 x0 = max(x, ds_clipx0), y0 = max(y, ds_clipy0);
	INT32 x1 = min(x + w, ds_clipx1), y1 = min(y + h, ds_clipy1);
	for (; y0 < y1; y0++)
	{
		UINT32 *d = ds_fb + y0 * ds_stride;
		INT32 i;
		for (i = x0; i < x1; i++)
			d[i] = c;
	}
}

static UINT32 DS_Blend(UINT32 dst, UINT32 src, INT32 a)   // a = 0..256
{
	UINT32 rb = ((src & 0xFF00FF) * a + (dst & 0xFF00FF) * (256 - a)) >> 8;
	UINT32 g = ((src & 0x00FF00) * a + (dst & 0x00FF00) * (256 - a)) >> 8;
	return 0xFF000000u | (rb & 0xFF00FF) | (g & 0x00FF00);
}

static void DS_Plot(INT32 x, INT32 y, UINT32 c, INT32 a)
{
	if (x < ds_clipx0 || y < ds_clipy0 || x >= ds_clipx1 || y >= ds_clipy1)
		return;
	if (a >= 256)
		ds_fb[y * ds_stride + x] = c;
	else
		ds_fb[y * ds_stride + x] = DS_Blend(ds_fb[y * ds_stride + x], c, a);
}

// Draws a picture with its top-left corner at (x, y), scaled (nearest pixel), optionally mirrored.
static void DS_Blit(const dspic_t *pic, float x, float y, float scale, boolean flip, INT32 alpha)
{
	INT32 dx0, dy0, dx1, dy1, dx, dy;
	float inv;
	if (!pic || !pic->px || scale <= 0.0f)
		return;
	inv = 1.0f / scale;
	dx0 = (INT32)floorf(x);
	dy0 = (INT32)floorf(y);
	dx1 = (INT32)floorf(x + pic->w * scale);
	dy1 = (INT32)floorf(y + pic->h * scale);
	for (dy = max(dy0, ds_clipy0); dy < min(dy1, ds_clipy1); dy++)
	{
		INT32 sy = (INT32)((dy - y + 0.5f) * inv);
		UINT32 *d = ds_fb + dy * ds_stride;
		const UINT32 *srow;
		if (sy < 0 || sy >= pic->h)
			continue;
		srow = pic->px + sy * pic->w;
		for (dx = max(dx0, ds_clipx0); dx < min(dx1, ds_clipx1); dx++)
		{
			INT32 sx = (INT32)((dx - x + 0.5f) * inv);
			UINT32 c;
			if (sx < 0 || sx >= pic->w)
				continue;
			if (flip)
				sx = pic->w - 1 - sx;
			c = srow[sx];
			if (!c)
				continue;
			d[dx] = (alpha >= 256) ? c : DS_Blend(d[dx], c, alpha);
		}
	}
}

// Like DS_Blit, but places the picture the way the game does: (x, y) is its origin, offsets applied.
static void DS_BlitOfs(const dspic_t *pic, float x, float y, float scale, INT32 alpha)
{
	if (pic)
		DS_Blit(pic, x - pic->lo * scale, y - pic->to * scale, scale, false, alpha);
}

static void DS_Line(float x0, float y0, float x1, float y1, UINT32 c, INT32 a)
{
	float dx = x1 - x0, dy = y1 - y0;
	INT32 n = (INT32)(fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy)), i;
	// trivial reject: completely outside the clip box
	if ((x0 < ds_clipx0 && x1 < ds_clipx0) || (y0 < ds_clipy0 && y1 < ds_clipy0)
		|| (x0 >= ds_clipx1 && x1 >= ds_clipx1) || (y0 >= ds_clipy1 && y1 >= ds_clipy1))
		return;
	if (n > 4096)
		n = 4096;
	if (n < 1)
	{
		DS_Plot((INT32)x0, (INT32)y0, c, a);
		return;
	}
	for (i = 0; i <= n; i++)
		DS_Plot((INT32)(x0 + dx * i / n), (INT32)(y0 + dy * i / n), c, a);
}

// Text with the game's fonts. big = the kart font (capitals and digits only), else the small HUD font.
static INT32 DS_Text(const char *s, float x, float y, float scale, boolean big, boolean measure)
{
	float x0 = x;
	char name[9];
	for (; *s; s++)
	{
		INT32 ch = (UINT8)*s;
		dspic_t *p = NULL;
		if (big)
		{
			if (ch >= 'a' && ch <= 'z')
				ch -= 'a' - 'A';
			if (ch >= KART_FONTSTART && ch <= KART_FONTEND)
			{
				sprintf(name, "MKFNT%.3d", ch);
				p = DS_GetPic(name, NULL);
			}
		}
		else if (ch >= HU_FONTSTART && ch <= HU_FONTEND)
		{
			sprintf(name, "STCFN%.3d", ch);
			p = DS_GetPic(name, NULL);
		}
		if (!p)
		{
			x += (big ? 12 : 4) * scale;
			continue;
		}
		if (!measure)
			DS_Blit(p, x, y, scale, false, 256);
		x += p->w * scale;
	}
	return (INT32)(x - x0);
}

// ------------------------------------------------------------------ the level

typedef struct
{
	dspic_t *pic;                 // the level's minimap picture (MAPxxR), may be NULL
	float xcenter, ycenter;       // middle of the level, in map units
	float zoom;                   // minimap pixels per map unit
	INT16 map;
	boolean valid;
} dsmap_t;

static dsmap_t ds_map;

static void DS_SetupMap(void)
{
	node_t *bsp;
	float minx, maxx, miny, maxy, mapw, maph;

	ds_map.valid = false;
	ds_map.pic = DS_GetPic(va("%sR", G_BuildMapName(gamemap)), NULL);
	if (!numnodes || !nodes)
		return;
	// the same bounds as K_drawKartMinimapHead, so the heads land where they do in the game
	bsp = &nodes[numnodes-1];
	minx = (float)min(bsp->bbox[0][BOXLEFT], bsp->bbox[1][BOXLEFT]) / FRACUNIT;
	maxx = (float)max(bsp->bbox[0][BOXRIGHT], bsp->bbox[1][BOXRIGHT]) / FRACUNIT;
	miny = (float)min(bsp->bbox[0][BOXBOTTOM], bsp->bbox[1][BOXBOTTOM]) / FRACUNIT;
	maxy = (float)max(bsp->bbox[0][BOXTOP], bsp->bbox[1][BOXTOP]) / FRACUNIT;
	mapw = maxx - minx;
	maph = maxy - miny;
	if (mapw <= 0.0f || maph <= 0.0f)
		return;
	ds_map.xcenter = minx + mapw / 2;
	ds_map.ycenter = miny + maph / 2;
	if (ds_map.pic)
	{
		float xs = ds_map.pic->w / mapw, ys = ds_map.pic->h / maph;
		ds_map.zoom = (xs < ys ? xs : ys) * (1.0f - 1.0f/20);
	}
	else
		ds_map.zoom = 1.0f;
	ds_map.map = gamemap;
	ds_map.valid = true;
}

// map position -> position on the minimap picture (in its pixels)
static void DS_MapToPic(float wx, float wy, float *px, float *py)
{
	float ax = (wx - ds_map.xcenter) * ds_map.zoom;
	float ay = -(wy - ds_map.ycenter) * ds_map.zoom;
	if (encoremode)
		ax = -ax;
	*px = ax + (ds_map.pic ? ds_map.pic->w / 2.0f : 0.0f);
	*py = ay + (ds_map.pic ? ds_map.pic->h / 2.0f : 0.0f);
}

// a mobj's minimap head (colored like the racer), or NULL
static dspic_t *DS_HeadPic(mobj_t *mo)
{
	INT32 skin = 0;
	const UINT8 *cmap = NULL;
	if (mo->skin)
		skin = ((skin_t *)mo->skin) - skins;
	if (skin < 0 || skin >= numskins)
		skin = 0;
	if (mo->color)
		cmap = R_GetTranslationColormap(mo->colorized ? TC_RAINBOW : skin, mo->color, GTC_CACHE);
	return DS_GetPic(skins[skin].facemmap, cmap);
}

// Which racers are drawn, following the rules of the game's own minimap (no peeking at hidden racers).
static boolean DS_ShowPlayer(INT32 i, player_t *me)
{
	player_t *p = &players[i];
	if (!playeringame[i] || !p->mo || p->spectator || P_MobjWasRemoved(p->mo))
		return false;
	if (p == me && !splitscreen)
		return true;
	if (G_BattleGametype() && p->kartstuff[k_bumper] <= 0)
		return false;
	if (p->kartstuff[k_hyudorotimer] > 0 && !P_IsDisplayPlayer(p))
	{
		if (!((p->kartstuff[k_hyudorotimer] < 1*TICRATE/2
			|| p->kartstuff[k_hyudorotimer] > hyudorotime-(1*TICRATE/2))
			&& !(leveltime & 1)))
			return false;
	}
	return true;
}

static void DS_DrawHeadAt(mobj_t *mo, float x, float y, float scale, INT32 alpha)
{
	dspic_t *head = DS_HeadPic(mo);
	if (head)
		DS_Blit(head, x - head->w * scale / 2, y - head->h * scale / 2, scale, false, alpha);
	else
		DS_Fill((INT32)x - 3, (INT32)y - 3, 6, 6, RGBX(255, 255, 255));
	if (mo->player && mo->color
		&& ((G_RaceGametype() && mo->player->kartstuff[k_position] == spbplace)
		|| (G_BattleGametype() && K_IsPlayerWanted(mo->player))))
	{
		dspic_t *ret = DS_GetPic("MMAPWANT", NULL);
		if (ret)
			DS_Blit(ret, x - ret->w * scale / 2, y - ret->h * scale / 2, scale, false, alpha);
	}
}

// ---- view 0: the whole track

static void DS_DrawTrack(INT32 rx, INT32 ry, INT32 rw, INT32 rh, player_t *me)
{
	float scale, ox, oy, hs;
	INT32 i;
	dspic_t *pic = ds_map.pic;

	if (!pic)
	{
		DS_Text("NO MINIMAP", rx + 8, ry + rh/2 - 8, 1.0f, true, false);
		return;
	}
	scale = (float)rw / pic->w;
	if ((float)rh / pic->h < scale)
		scale = (float)rh / pic->h;
	ox = rx + (rw - pic->w * scale) / 2;
	oy = ry + (rh - pic->h * scale) / 2;
	DS_Blit(pic, ox, oy, scale, encoremode, 256);

	hs = scale * 0.6f;
	if (hs < 1.0f)
		hs = 1.0f;
	// others first, half see-through, then the local racers on top
	for (i = MAXPLAYERS-1; i >= 0; i--)
	{
		float px, py;
		if (!DS_ShowPlayer(i, me) || P_IsDisplayPlayer(&players[i]))
			continue;
		DS_MapToPic(FIXED_TO_FLOAT(players[i].mo->x), FIXED_TO_FLOAT(players[i].mo->y), &px, &py);
		DS_DrawHeadAt(players[i].mo, ox + px * scale, oy + py * scale, hs, 180);
	}
	for (i = MAXPLAYERS-1; i >= 0; i--)
	{
		float px, py;
		if (!DS_ShowPlayer(i, me) || !P_IsDisplayPlayer(&players[i]))
			continue;
		DS_MapToPic(FIXED_TO_FLOAT(players[i].mo->x), FIXED_TO_FLOAT(players[i].mo->y), &px, &py);
		DS_DrawHeadAt(players[i].mo, ox + px * scale, oy + py * scale, hs * 1.25f, 256);
	}
}

// ---- view 1: bird's-eye radar that follows the player and turns with them

typedef struct
{
	float px, py;     // centre, in map units
	float fx, fy;     // forward vector
	float rx, ry;     // right vector
	float scale;      // screen pixels per map unit
	float cx, cy;     // screen centre
} dsview_t;

static void DS_WorldToScreen(const dsview_t *v, float wx, float wy, float *sx, float *sy)
{
	float dx = wx - v->px, dy = wy - v->py;
	float r = dx * v->rx + dy * v->ry;
	float f = dx * v->fx + dy * v->fy;
	if (encoremode)
		r = -r;
	*sx = v->cx + r * v->scale;
	*sy = v->cy - f * v->scale;
}

static void DS_DrawRadar(INT32 rx, INT32 ry, INT32 rw, INT32 rh, player_t *me)
{
	dsview_t v;
	float ang, inv;
	INT32 sx, sy, i;
	size_t li;
	thinker_t *th;
	mobj_t *center = (me && me->mo && !P_MobjWasRemoved(me->mo)) ? me->mo : NULL;

	if (!center)
	{
		DS_DrawTrack(rx, ry, rw, rh, me);
		return;
	}

	v.px = FIXED_TO_FLOAT(center->x);
	v.py = FIXED_TO_FLOAT(center->y);
	ang = (float)center->angle * (float)(M_PI / 2147483648.0);
	v.fx = cosf(ang);
	v.fy = sinf(ang);
	v.rx = v.fy;
	v.ry = -v.fx;
	v.cx = rx + rw / 2.0f;
	v.cy = ry + rh * 0.62f;               // a bit low: more road ahead than behind
	v.scale = (rh * 0.5f) / 1800.0f;      // about 1800 map units from the centre to the top edge
	inv = 1.0f / v.scale;

	// 1. the minimap picture under everything, turned and zoomed, darkened
	if (ds_map.pic && ds_map.valid)
	{
		dspic_t *pic = ds_map.pic;
		for (sy = max(ry, ds_clipy0); sy < min(ry + rh, ds_clipy1); sy++)
		{
			UINT32 *d = ds_fb + sy * ds_stride;
			float f = -(sy + 0.5f - v.cy) * inv;
			for (sx = max(rx, ds_clipx0); sx < min(rx + rw, ds_clipx1); sx++)
			{
				float r = (sx + 0.5f - v.cx) * inv, wx, wy, pxf, pyf;
				INT32 ix, iy;
				UINT32 c;
				if (encoremode)
					r = -r;
				wx = v.px + r * v.rx + f * v.fx;
				wy = v.py + r * v.ry + f * v.fy;
				DS_MapToPic(wx, wy, &pxf, &pyf);
				ix = (INT32)floorf(pxf);
				iy = (INT32)floorf(pyf);
				if (ix < 0 || iy < 0 || ix >= pic->w || iy >= pic->h)
					continue;
				c = pic->px[iy * pic->w + ix];
				if (c)   // a quarter of the brightness, slightly blue: the walls drawn next stay readable
					d[sx] = 0xFF000000u | ((c >> 2) & 0x3F3F3F) | RGBX(0, 0, 24);
			}
		}
	}

	// 2. walls: one-sided lines bright, steps and blocking lines dimmer
	for (li = 0; li < numlines; li++)
	{
		line_t *l = &lines[li];
		float x0, y0, x1, y1;
		UINT32 col;
		INT32 a = 256;
		if (!l->backsector)
			col = RGBX(235, 235, 255);
		else if (l->flags & ML_IMPASSIBLE)
			col = RGBX(200, 200, 230);
		else
		{
			fixed_t dz = l->frontsector->floorheight - l->backsector->floorheight;
			if (dz < 0)
				dz = -dz;
			if (dz < 24*FRACUNIT)
				continue;      // flat ground: no line
			col = RGBX(150, 150, 190);
			a = 200;
		}
		DS_WorldToScreen(&v, FIXED_TO_FLOAT(l->v1->x), FIXED_TO_FLOAT(l->v1->y), &x0, &y0);
		DS_WorldToScreen(&v, FIXED_TO_FLOAT(l->v2->x), FIXED_TO_FLOAT(l->v2->y), &x1, &y1);
		DS_Line(x0, y0, x1, y1, col, a);
	}

	// 3. item boxes and items on the track
	for (th = thinkercap.next; th && th != &thinkercap; th = th->next)
	{
		mobj_t *mo;
		float x, y;
		UINT32 col;
		INT32 r;
		if (th->function.acp1 != (actionf_p1)P_MobjThinker)
			continue;
		mo = (mobj_t *)th;
		switch (mo->type)
		{
			case MT_RANDOMITEM:  col = RGBX(255, 210, 40);  r = 3; break;
			case MT_EGGMANITEM:  col = RGBX(255, 60, 60);   r = 3; break;
			case MT_BANANA:      col = RGBX(255, 240, 80);  r = 2; break;
			case MT_SSMINE:      col = RGBX(90, 90, 90);    r = 2; break;
			case MT_ORBINAUT:    col = RGBX(120, 200, 255); r = 2; break;
			case MT_JAWZ:
			case MT_JAWZ_DUD:    col = RGBX(80, 140, 255);  r = 2; break;
			case MT_BALLHOG:     col = RGBX(220, 120, 255); r = 2; break;
			case MT_SPB:         col = RGBX(255, 60, 200);  r = 4; break;
			case MT_SINK:        col = RGBX(200, 200, 200); r = 3; break;
			default: continue;
		}
		if (mo->flags2 & MF2_DONTDRAW)
			continue;   // a taken item box waiting to come back
		DS_WorldToScreen(&v, FIXED_TO_FLOAT(mo->x), FIXED_TO_FLOAT(mo->y), &x, &y);
		if (x < rx - 8 || y < ry - 8 || x > rx + rw + 8 || y > ry + rh + 8)
			continue;
		DS_Fill((INT32)x - r - 1, (INT32)y - r - 1, 2*r + 3, 2*r + 3, RGBX(0, 0, 0));
		DS_Fill((INT32)x - r, (INT32)y - r, 2*r + 1, 2*r + 1, col);
	}

	// 4. racers
	for (i = MAXPLAYERS-1; i >= 0; i--)
	{
		float x, y;
		if (!DS_ShowPlayer(i, me) || players[i].mo == center)
			continue;
		DS_WorldToScreen(&v, FIXED_TO_FLOAT(players[i].mo->x), FIXED_TO_FLOAT(players[i].mo->y), &x, &y);
		if (x < rx - 32 || y < ry - 32 || x > rx + rw + 32 || y > ry + rh + 32)
			continue;
		DS_DrawHeadAt(players[i].mo, x, y, 2.0f, 230);
	}
	// you: an arrow (always pointing up) and your head
	for (i = 0; i < 7; i++)
		DS_Fill((INT32)v.cx - i, (INT32)v.cy - 22 + i, 2*i + 1, 1, RGBX(255, 255, 255));
	DS_DrawHeadAt(center, v.cx, v.cy, 2.5f, 256);
}

// ------------------------------------------------------------------ item, position, lap

// The item picture the HUD would show (same rules as K_drawKartItem), or NULL; *amount and *bg too.
static const char *DS_ItemName(player_t *p, INT32 *amount, const char **bg)
{
	static char inv[9];
	const INT32 *ks = p->kartstuff;
	*amount = 0;
	*bg = "K_ITBG";
	sprintf(inv, "K_ITINV%d", (int)((leveltime % (7*3)) / 3) + 1);

	if (ks[k_itemroulette])
	{
		static const char *roulette[14] = { "K_ITSHOE", "K_ITBANA", "K_ITORB4", "K_ITMINE", "K_ITGROW",
			"K_ITHYUD", "K_ITRSHE", "K_ITJAWZ", "K_ITSPB", "K_ITSHRK", NULL, "K_ITEGGM", "K_ITBHOG", "K_ITTHNS" };
		INT32 n = (ks[k_itemroulette] % (14*3)) / 3;
		return roulette[n] ? roulette[n] : inv;
	}
	if (ks[k_stolentimer] > 0)
		return (leveltime & 2) ? "K_ITHYUD" : NULL;
	if (ks[k_stealingtimer] > 0 && (leveltime & 2))
		return "K_ITHYUD";
	if (ks[k_eggmanexplode] > 1)
		return (leveltime & 1) ? "K_ITEGGM" : NULL;
	if (ks[k_rocketsneakertimer] > 1)
		return (leveltime & 1) ? "K_ITRSHE" : NULL;
	if (ks[k_growshrinktimer] > 0)
		return (leveltime & 1) ? "K_ITGROW" : NULL;
	if (ks[k_sadtimer] > 0)
		return (leveltime & 2) ? "K_ITSAD" : NULL;
	if (ks[k_itemamount] <= 0)
		return NULL;
	if (ks[k_itemheld] && !(leveltime & 1))
		return NULL;

	*amount = ks[k_itemamount];
	switch (ks[k_itemtype])
	{
		case KITEM_SNEAKER:        return "K_ITSHOE";
		case KITEM_ROCKETSNEAKER:  return "K_ITRSHE";
		case KITEM_INVINCIBILITY:  *bg = "K_ITBGD"; return inv;
		case KITEM_BANANA:         return "K_ITBANA";
		case KITEM_EGGMAN:         return "K_ITEGGM";
		case KITEM_ORBINAUT:
		{
			static char orb[9];
			sprintf(orb, "K_ITORB%d", (int)min(ks[k_itemamount], 4));
			if (ks[k_itemamount] < 5)
				*amount = 1;   // the picture already shows up to 4
			return orb;
		}
		case KITEM_JAWZ:           return "K_ITJAWZ";
		case KITEM_MINE:           return "K_ITMINE";
		case KITEM_BALLHOG:        return "K_ITBHOG";
		case KITEM_SPB:            *bg = "K_ITBGD"; return "K_ITSPB";
		case KITEM_GROW:           return "K_ITGROW";
		case KITEM_SHRINK:         return "K_ITSHRK";
		case KITEM_THUNDERSHIELD:  *bg = "K_ITBGD"; return "K_ITTHNS";
		case KITEM_HYUDORO:        return "K_ITHYUD";
		case KITEM_POGOSPRING:     return "K_ITPOGO";
		case KITEM_KITCHENSINK:    return "K_ITSINK";
		case KITEM_SAD:            return "K_ITSAD";
		default:                   *amount = 0; return NULL;
	}
}

static void DS_DrawPanel(INT32 x, INT32 y, INT32 w, INT32 h, player_t *me)
{
	const char *bgname, *itemname;
	INT32 amount, cy;
	float s;
	dspic_t *bg, *item;
	char buf[32];

	DS_Fill(x, y, w, h, RGBX(16, 16, 28));
	if (!me)
		return;

	// item box, as big as fits
	itemname = DS_ItemName(me, &amount, &bgname);
	bg = DS_GetPic(bgname, NULL);
	s = 2.0f;
	if (bg)
	{
		s = (float)(min(w, h) - 16) / max(bg->w, bg->h);
		if (s > 3.0f)
			s = 3.0f;
		if (s < 1.0f)
			s = 1.0f;
	}
	{
		float boxw = bg ? bg->w * s : 50 * s, boxh = bg ? bg->h * s : 50 * s;
		float bx = x + (w - boxw) / 2, by = y + 8;
		if (bg)
			DS_Blit(bg, bx, by, s, false, 256);
		item = itemname ? DS_GetPic(itemname, NULL) : NULL;
		if (item && bg)   // drawn at the same origin as the background, like the HUD does
			DS_Blit(item, bx - (item->lo - bg->lo) * s, by - (item->to - bg->to) * s, s, false, 256);
		else if (item)
			DS_Blit(item, bx, by, s, false, 256);
		cy = (INT32)(by + boxh + 6);
		if (amount > 1)
		{
			sprintf(buf, "X%d", (int)amount);
			DS_Text(buf, x + (w - DS_Text(buf, 0, 0, s * 0.75f, true, true)) / 2.0f, (float)cy, s * 0.75f, true, false);
			cy += (INT32)(16 * s * 0.75f) + 4;
		}
	}

	// position (big digits from the HUD) and lap / bumpers
	if (G_RaceGametype() || G_BattleGametype())
	{
		INT32 pos = me->kartstuff[k_position], n = 0, digits[3];
		float ps = s * 0.75f, pw = 0, px;
		dspic_t *dp[3];
		if (pos > 0)
		{
			INT32 t = pos, j;
			while (t > 0 && n < 3)
			{
				digits[n++] = t % 10;
				t /= 10;
			}
			for (j = 0; j < n; j++)
			{
				sprintf(buf, "K_POSN%d0", (int)digits[j]);
				dp[j] = DS_GetPic(buf, NULL);
				if (dp[j])
					pw += dp[j]->w * ps;
			}
			px = x + (w - pw) / 2;
			for (j = n - 1; j >= 0; j--)
			{
				if (!dp[j])
					continue;
				if (cy + dp[j]->h * ps <= y + h)
					DS_Blit(dp[j], px, (float)cy, ps, false, 256);
				px += dp[j]->w * ps;
			}
			if (n && dp[0])
				cy += (INT32)(dp[0]->h * ps) + 6;
		}
		if (G_RaceGametype())
			sprintf(buf, "LAP %d/%d", (int)min(me->laps + 1, cv_numlaps.value), (int)cv_numlaps.value);
		else
			sprintf(buf, "%d BUMPER%s", (int)me->kartstuff[k_bumper], me->kartstuff[k_bumper] == 1 ? "" : "S");
		{
			float ts = s * 0.5f, tw = (float)DS_Text(buf, 0, 0, ts, true, true);
			if (tw > w - 4)
			{
				ts *= (w - 4) / tw;
				tw = (float)(w - 4);
			}
			if (cy + 16 * ts <= y + h)
				DS_Text(buf, x + (w - tw) / 2, (float)cy, ts, true, false);
		}
	}

	// hint at the bottom
	{
		const char *hint = ds_mode ? "TAP: TRACK VIEW" : "TAP: RADAR VIEW";
		float ts = 1.0f, tw = (float)DS_Text(hint, 0, 0, ts, false, true);
		if (tw < w - 4)
			DS_Text(hint, x + (w - tw) / 2, (float)(y + h - 12), ts, false, false);
	}
}

// ------------------------------------------------------------------ once per frame

static tic_t ds_lasttic = (tic_t)-1;
static INT32 ds_lastgamestate = -1;
static tic_t ds_lastleveltime = 0;

void I_DualScreenUpdate(void)
{
	ANativeWindow_Buffer buffer;
	player_t *me = NULL;
	INT32 mapw, maph, panx, pany, panw, panh;

	if (!ds_window)   // no second screen: nothing to do (read without the lock; checked again below)
		return;
	if (gametic == ds_lasttic && !ds_dirty)
		return;       // the picture only changes once per game tic

	pthread_mutex_lock(&ds_lock);
	if (!ds_window)
	{
		pthread_mutex_unlock(&ds_lock);
		return;
	}
	ds_lasttic = gametic;
	ds_dirty = 0;

	if (!ds_palok || numwadfiles != ds_lastnumwads)
	{
		DS_FlushPics(false);   // new add-ons: lumps may have changed
		DS_LoadPalette();
		ds_lastnumwads = numwadfiles;
		ds_map.valid = false;
	}
	// translation colormaps are freed with the level: drop the heads made with them
	if (gamestate != ds_lastgamestate || leveltime < ds_lastleveltime || (gamestate == GS_LEVEL && gamemap != ds_map.map))
	{
		DS_FlushPics(true);
		ds_map.valid = false;
	}
	ds_lastgamestate = gamestate;
	ds_lastleveltime = leveltime;

	if (ANativeWindow_lock(ds_window, &buffer, NULL) != 0)
	{
		pthread_mutex_unlock(&ds_lock);
		return;
	}
	ds_fb = buffer.bits;
	ds_stride = buffer.stride;
	ds_w = buffer.width;
	ds_h = buffer.height;
	DS_Clip(0, 0, ds_w, ds_h);
	DS_Fill(0, 0, ds_w, ds_h, RGBX(0, 0, 0));

	if (gamestate == GS_LEVEL && ds_palok)
	{
		if (!ds_map.valid)
			DS_SetupMap();
		if (displayplayers[0] >= 0 && displayplayers[0] < MAXPLAYERS && playeringame[displayplayers[0]])
			me = &players[displayplayers[0]];

		// map on the big side, panel on the rest (right in landscape, bottom in portrait)
		if (ds_w >= ds_h)
		{
			panw = max(ds_w - ds_h, ds_w / 4);
			mapw = ds_w - panw;
			maph = ds_h;
			panx = mapw; pany = 0; panh = ds_h;
		}
		else
		{
			panh = max(ds_h - ds_w, ds_h / 4);
			maph = ds_h - panh;
			mapw = ds_w;
			panx = 0; pany = maph; panw = ds_w;
		}

		DS_Clip(0, 0, mapw, maph);
		if (ds_map.valid)
		{
			if (ds_mode == 1)
				DS_DrawRadar(0, 0, mapw, maph, me);
			else
				DS_DrawTrack(0, 0, mapw, maph, me);
		}
		DS_Clip(panx, pany, panx + panw, pany + panh);
		DS_DrawPanel(panx, pany, panw, panh, (me && !me->spectator) ? me : NULL);
	}
	else if (ds_palok)
	{
		const char *t = "SRB2KART";
		float s = (float)ds_h / 160.0f, tw = (float)DS_Text(t, 0, 0, s, true, true);
		DS_Text(t, (ds_w - tw) / 2, ds_h / 2.0f - 8 * s, s, true, false);
	}

	ANativeWindow_unlockAndPost(ds_window);
	pthread_mutex_unlock(&ds_lock);
}

#else
void I_DualScreenUpdate(void) {}
#endif
