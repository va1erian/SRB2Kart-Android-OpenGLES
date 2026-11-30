#!/usr/bin/env python3
# Adds the OpenGL (ES 1.1) renderer and 3D model support to the Android build.
# Usage: apply_gl_changes.py <path to proj/app/jni> <path to the overlay folder> [es1] [oneview]
import os
import shutil
import sys

J = sys.argv[1]
OV = sys.argv[2]
ONEVIEW = "oneview" in sys.argv[4:]   # one-view build: 2+ local players share one full-screen view
SRC = os.path.join(J, "src", "kart")
failed = []


def rd(path):
    with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:
        return f.read()


def wr(path, text):
    with open(path, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write(text)


def sub(path, old, new, what):
    s = rd(path)
    n = s.count(old)
    if n != 1:
        print("PATCH FAILED (%s): expected 1 match, found %d" % (what, n))
        failed.append(what)
        return
    wr(path, s.replace(old, new))


def ksub(rel, old, new, what):
    sub(os.path.join(SRC, rel), old, new, what)


# ---------------------------------------------------------------- new files
for name in ("ogl_gles1.c", "i_touchgl.c", "i_touchgl.h"):
    shutil.copy(os.path.join(OV, name), os.path.join(SRC, "sdl", name))

# ------------------------------------------------- 3D model textures are PNGs
ksub("hardware/hw_md2.c",
     '#include "../v_video.h"\n#ifdef HAVE_PNG\n',
     '#include "../v_video.h"\n#ifndef HAVE_PNG\n#define HAVE_PNG // model textures are PNG files; libpng is built into the app\n#endif\n#ifdef HAVE_PNG\n',
     "hw_md2.c: enable PNG model textures")

# --------------------------------------------- OpenGL ES set-up (ogl_sdl.c)
ksub("sdl/ogl_sdl.c",
     '#include "../m_argv.h"\n',
     '#include "../m_argv.h"\n'
     '#ifdef __ANDROID__\n'
     'void *Gles1_GetProcAddress(const char *proc);   // ogl_gles1.c\n'
     'int Gles1_SetAttributes(void);\n'
     'void Gles_PostContext(void);\n'
     '#ifdef TOUCH_UI\n'
     '#include "i_touch.h"\n'
     '#include "i_touchgl.h"\n'
     '#endif\n'
     '#endif\n',
     "ogl_sdl.c: declarations")

ksub("sdl/ogl_sdl.c",
     '\treturn SDL_GL_GetProcAddress(proc);\n}\n',
     '#ifdef __ANDROID__\n\treturn Gles1_GetProcAddress(proc);\n#else\n\treturn SDL_GL_GetProcAddress(proc);\n#endif\n}\n',
     "ogl_sdl.c: GetGLFunc")

ksub("sdl/ogl_sdl.c",
     '\tif (SDL_GL_LoadLibrary(OGLLibname) != 0)\n',
     '#ifdef __ANDROID__\n\tif (!Gles1_SetAttributes())   // ask for an OpenGL ES context\n\t\treturn 0;\n#endif\n\tif (SDL_GL_LoadLibrary(OGLLibname) != 0)\n',
     "ogl_sdl.c: request an OpenGL ES context")

ksub("sdl/ogl_sdl.c",
     '\telse\n\t{\n\t\tCONS_Alert(CONS_ERROR, "Could not load GLU Library\\n");\n'
     '\t\tCONS_Printf("If you know what is the GLU library\'s name, use -GLUlib\\n");\n\t}\n',
     '#ifndef __ANDROID__ // Android has no GLU; the renderer works without it\n'
     '\telse\n\t{\n\t\tCONS_Alert(CONS_ERROR, "Could not load GLU Library\\n");\n'
     '\t\tCONS_Printf("If you know what is the GLU library\'s name, use -GLUlib\\n");\n\t}\n'
     '#endif\n',
     "ogl_sdl.c: no GLU on Android")

ksub("sdl/ogl_sdl.c",
     '\tHWR_DrawScreenFinalTexture(sdlw, sdlh);\n\tSDL_GL_SwapWindow(window);\n',
     '\tHWR_DrawScreenFinalTexture(sdlw, sdlh);\n'
     '#if defined (__ANDROID__) && defined (TOUCH_UI)\n'
     '\tTouch_Draw(Touch_GLRenderer());   // on-screen buttons, drawn over the finished picture\n'
     '\tSetStates();                      // put the renderer\'s cached GL state back in order\n'
     '#endif\n'
     '\tSDL_GL_SwapWindow(window);\n',
     "ogl_sdl.c: draw touch buttons")

# ------------------------------------------------------------- i_video.c
ksub("sdl/i_video.c",
     '#include "i_touch.h"\n',
     '#include "i_touch.h"\n#include "i_touchgl.h"\n#ifdef __ANDROID__\nvoid Gles_PostContext(void);   // ogl_gles1.c\n#endif\n',
     "i_video.c: include")

ksub("sdl/i_video.c",
     'Touch_HandleFingerEvent(renderer, &evt.tfinger, evt.type);',
     'Touch_HandleFingerEvent(rendermode == render_opengl ? Touch_GLRenderer() : renderer, &evt.tfinger, evt.type);',
     "i_video.c: finger events in OpenGL mode")

ksub("sdl/i_video.c",
     '\t\t\trendermode = render_soft;\n\t\t\tCONS_Printf("Using default software renderer.\\n");\n',
     '#ifdef __ANDROID__\n'
     '\t\t\trendermode = render_opengl;   // falls back to software by itself if OpenGL ES cannot start\n'
     '\t\t\tCONS_Printf("Using default OpenGL renderer.\\n");\n'
     '#else\n'
     '\t\t\trendermode = render_soft;\n\t\t\tCONS_Printf("Using default software renderer.\\n");\n'
     '#endif\n',
     "i_video.c: OpenGL is the default")

ksub("sdl/i_video.c",
     '\t\tif (sdlglcontext == NULL)\n\t\t{\n\t\t\tSDL_DestroyWindow(window);\n\t\t\tI_Error("Failed to create a GL context: %s\\n", SDL_GetError());\n\t\t}\n',
     '\t\tif (sdlglcontext == NULL)\n\t\t{\n'
     '#ifdef __ANDROID__\n'
     '\t\t\tCONS_Printf("Could not create an OpenGL ES context (%s). Using the software renderer.\\n", SDL_GetError());\n'
     '\t\t\tSDL_DestroyWindow(window);\n\t\t\twindow = NULL;\n\t\t\tSDL_GL_UnloadLibrary();\n\t\t\tSDL_GL_ResetAttributes();\n\t\t\trendermode = render_soft;\n'
     '\t\t\treturn Impl_CreateWindow(fullscreen);\n'
     '#else\n'
     '\t\t\tSDL_DestroyWindow(window);\n\t\t\tI_Error("Failed to create a GL context: %s\\n", SDL_GetError());\n'
     '#endif\n\t\t}\n',
     "i_video.c: fall back to software if there is no GL context")


ksub("sdl/i_video.c",
     '\t\tSDL_GL_MakeCurrent(window, sdlglcontext);\n',
     '\t\tSDL_GL_MakeCurrent(window, sdlglcontext);\n#ifdef __ANDROID__\n\t\tGles_PostContext();   // hook for GL start-up work (nothing to do in the ES 1.1 build)\n#endif\n',
     "i_video.c: start the GL layer once the context exists")

# ---------------------------------------- the ES 1.1 build cannot batch (32-bit indices)
ksub("hardware/hw_main.c",
     'consvar_t cv_grbatching = {"gr_batching", "On", 0, CV_OnOff, NULL, 0, NULL, NULL, 0, 0, NULL};\n',
     '#ifdef __ANDROID__\n'
     'consvar_t cv_grbatching = {"gr_batching", "Off", 0, CV_OnOff, NULL, 0, NULL, NULL, 0, 0, NULL};\n'
     '#else\n'
     'consvar_t cv_grbatching = {"gr_batching", "On", 0, CV_OnOff, NULL, 0, NULL, NULL, 0, 0, NULL};\n'
     '#endif\n',
     "hw_main.c: batching off on Android")


# ------------------------------------------------ touch buttons in OpenGL mode
ksub("sdl/i_touch.c",
     '#include "i_touch.h"\n',
     '#include "i_touch.h"\n#define TOUCH_GL_REDIRECT\n#include "i_touchgl.h"\n',
     "i_touch.c: include")

ksub("sdl/i_touch.c",
     '\tSDL_RenderGetLogicalSize(renderer, &lw, &lh);\n',
     '\tTouch_R_Begin(renderer, w, h);\n\tSDL_RenderGetLogicalSize(renderer, &lw, &lh);\n',
     "i_touch.c: begin")

ksub("sdl/i_touch.c",
     '\tSDL_RenderSetLogicalSize(renderer, lw, lh);\n',
     '\tTouch_R_End(renderer);\n\tSDL_RenderSetLogicalSize(renderer, lw, lh);\n',
     "i_touch.c: end")

# ------------------------------------------- tell the log about the model files
ksub("sdl/i_main.c",
     '\t\tfprintf(logstream, "  srb2.srb readable by the game: %s\\n", access("/sdcard/SRB2Kart/srb2.srb", R_OK) == 0 ? "yes" : "NO");\n',
     '\t\tfprintf(logstream, "  srb2.srb readable by the game: %s\\n", access("/sdcard/SRB2Kart/srb2.srb", R_OK) == 0 ? "yes" : "NO");\n'
     '\t\tfprintf(logstream, "  3D models: mdls.dat %s, mdls folder %s\\n",\n'
     '\t\t\taccess("/sdcard/SRB2Kart/mdls.dat", R_OK) == 0 ? "found" : "NOT found",\n'
     '\t\t\taccess("/sdcard/SRB2Kart/mdls", R_OK) == 0 ? "found" : "NOT found");\n',
     "i_main.c: log the model files")


# ------------------- one-view build: 2+ local players are kept, but only player 1's view is drawn
if ONEVIEW:
    # While the frame is drawn, the game believes there is no splitscreen: one full-screen view and one HUD.
    # Everything else (controls, players, sound) still sees the real number of local players.
    ksub("d_main.c",
         'static void D_Display(void)\n{\n',
         'static void D_Display_real(void);\n'
         'static void D_Display(void)\n{\n'
         '\tUINT8 oneview_savedsplit = splitscreen;\n'
         '\tsplitscreen = 0;   // one-view build: draw a single full-screen view\n'
         '\tD_Display_real();\n'
         '\tsplitscreen = oneview_savedsplit;\n'
         '}\n\n'
         'static void D_Display_real(void)\n{\n',
         "d_main.c: draw one view")
    ksub("r_main.c",
         '\tif (rendermode == render_none)\n\t\treturn;\n\n\t// status bar overlay\n',
         '\tif (rendermode == render_none)\n\t\treturn;\n\n'
         '\tUINT8 oneview_savedsplit = splitscreen;\n'
         '\tsplitscreen = 0;   // one-view build: the view always fills the screen\n\n'
         '\t// status bar overlay\n',
         "r_main.c: full-size view (start)")
    ksub("r_main.c",
         '\tam_recalc = true;\n}\n\n//\n// R_Init\n',
         '\tam_recalc = true;\n\n\tsplitscreen = oneview_savedsplit;\n}\n\n//\n// R_Init\n',
         "r_main.c: full-size view (end)")

# --------------------------------------------------------- libpng + makefile
png = os.path.join(J, "src", "libpng")
prebuilt = os.path.join(png, "scripts", "pnglibconf.h.prebuilt")
if not os.path.isfile(os.path.join(png, "png.c")) or not os.path.isfile(prebuilt):
    print("PATCH FAILED (libpng sources are missing in %s)" % png)
    failed.append("libpng")
else:
    shutil.copy(prebuilt, os.path.join(png, "pnglibconf.h"))

mk = os.path.join(J, "src", "Android.mk")
sub(mk, "-DHAVE_THREADS -DHAVE_ZLIB \\\n", "-DHAVE_THREADS -DHAVE_ZLIB -DHWRENDER \\\n", "Android.mk: HWRENDER")
sub(mk, "    $(LOCAL_PATH)/kart/sdl\n\n", "    $(LOCAL_PATH)/kart/sdl \\\n    $(LOCAL_PATH)/libpng\n\n", "Android.mk: libpng include")
sub(mk, "    kart/sdl/ogl_sdl.c \\\n",
    "    kart/sdl/ogl_sdl.c \\\n"
    "    kart/sdl/ogl_gles1.c \\\n"
    "    kart/sdl/i_touchgl.c \\\n"
    "    kart/hardware/hw_bsp.c \\\n"
    "    kart/hardware/hw_cache.c \\\n"
    "    kart/hardware/hw_clip.c \\\n"
    "    kart/hardware/hw_draw.c \\\n"
    "    kart/hardware/hw_light.c \\\n"
    "    kart/hardware/hw_main.c \\\n"
    "    kart/hardware/hw_md2.c \\\n"
    "    kart/hardware/hw_md2load.c \\\n"
    "    kart/hardware/hw_md3load.c \\\n"
    "    kart/hardware/hw_model.c \\\n"
    "    kart/hardware/hw_trick.c \\\n"
    "    kart/hardware/u_list.c \\\n"
    "    kart/hardware/r_opengl/r_opengl.c \\\n",
    "Android.mk: renderer sources")
sub(mk, "LOCAL_SHARED_LIBRARIES := SDL2 SDL2_mixer\n",
    "LOCAL_SHARED_LIBRARIES := SDL2 SDL2_mixer\nLOCAL_STATIC_LIBRARIES := png\n",
    "Android.mk: link libpng")
with open(mk, "a", newline="") as f:
    f.write(
        "\n# libpng (reads the PNG textures of 3D models)\n"
        "include $(CLEAR_VARS)\n"
        "LOCAL_MODULE := png\n"
        "LOCAL_C_INCLUDES := $(LOCAL_PATH)/libpng\n"
        "LOCAL_CFLAGS := -DPNG_ARM_NEON_OPT=0 -w\n"
        "LOCAL_SRC_FILES := \\\n"
        "    libpng/png.c libpng/pngerror.c libpng/pngget.c libpng/pngmem.c libpng/pngpread.c \\\n"
        "    libpng/pngread.c libpng/pngrio.c libpng/pngrtran.c libpng/pngrutil.c libpng/pngset.c \\\n"
        "    libpng/pngtrans.c libpng/pngwio.c libpng/pngwrite.c libpng/pngwtran.c libpng/pngwutil.c\n"
        "include $(BUILD_STATIC_LIBRARY)\n")

if failed:
    print("OpenGL changes: %d patch(es) failed: %s" % (len(failed), ", ".join(failed)))
    sys.exit(1)
print("OpenGL changes applied.")
