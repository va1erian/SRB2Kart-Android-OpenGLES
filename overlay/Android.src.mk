LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := main

SDL_PATH := ../SDL
MIXER_PATH := ../SDL_mixer

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/$(SDL_PATH)/include \
    $(LOCAL_PATH)/$(MIXER_PATH)/include \
    $(LOCAL_PATH)/kart \
    $(LOCAL_PATH)/kart/sdl

# -fsigned-char: the game assumes plain "char" is signed (true on PC, false on ARM)
LOCAL_CFLAGS := \
    -DHAVE_BLUA -DHAVE_MIXER -DHAVE_SDL -DHAVE_THREADS -DHAVE_ZLIB \
    -DLINUX -DUNIXCOMMON -DNONX86 -DNORUSEASM -DNOASM \
    -DHAVE_MEMCPY \
    -DSOUND=SOUND_MIXER \
    -fsigned-char -fno-strict-aliasing -fwrapv -w \
    -fno-stack-protector -U_FORTIFY_SOURCE \
    -Wno-error=implicit-function-declaration \
    -Wno-error=int-conversion \
    -Wno-error=incompatible-pointer-types \
    -Wno-error=implicit-int

LOCAL_SRC_FILES := \
    kart/am_map.c \
    kart/b_bot.c \
    kart/blua/lapi.c \
    kart/blua/lauxlib.c \
    kart/blua/lbaselib.c \
    kart/blua/lcode.c \
    kart/blua/ldebug.c \
    kart/blua/ldo.c \
    kart/blua/ldump.c \
    kart/blua/lfunc.c \
    kart/blua/lgc.c \
    kart/blua/linit.c \
    kart/blua/liolib.c \
    kart/blua/llex.c \
    kart/blua/lmem.c \
    kart/blua/lobject.c \
    kart/blua/lopcodes.c \
    kart/blua/lparser.c \
    kart/blua/lstate.c \
    kart/blua/lstring.c \
    kart/blua/lstrlib.c \
    kart/blua/ltable.c \
    kart/blua/ltablib.c \
    kart/blua/ltm.c \
    kart/blua/lundump.c \
    kart/blua/lvm.c \
    kart/blua/lzio.c \
    kart/command.c \
    kart/comptime.c \
    kart/console.c \
    kart/d_clisrv.c \
    kart/d_main.c \
    kart/d_net.c \
    kart/d_netcmd.c \
    kart/d_netfil.c \
    kart/dehacked.c \
    kart/f_finale.c \
    kart/f_wipe.c \
    kart/filesrch.c \
    kart/g_game.c \
    kart/g_input.c \
    kart/http-mserv.c \
    kart/hu_stuff.c \
    kart/i_tcp.c \
    kart/i_time.c \
    kart/info.c \
    kart/k_kart.c \
    kart/lua_baselib.c \
    kart/lua_blockmaplib.c \
    kart/lua_consolelib.c \
    kart/lua_hooklib.c \
    kart/lua_hudlib.c \
    kart/lua_hudlib_drawlist.c \
    kart/lua_infolib.c \
    kart/lua_maplib.c \
    kart/lua_mathlib.c \
    kart/lua_mobjlib.c \
    kart/lua_playerlib.c \
    kart/lua_script.c \
    kart/lua_skinlib.c \
    kart/lua_thinkerlib.c \
    kart/lzf.c \
    kart/m_aatree.c \
    kart/m_anigif.c \
    kart/m_argv.c \
    kart/m_bbox.c \
    kart/m_cheat.c \
    kart/m_cond.c \
    kart/m_fixed.c \
    kart/m_menu.c \
    kart/m_misc.c \
    kart/m_queue.c \
    kart/m_random.c \
    kart/md5.c \
    kart/mserv.c \
    kart/p_ceilng.c \
    kart/p_enemy.c \
    kart/p_floor.c \
    kart/p_inter.c \
    kart/p_lights.c \
    kart/p_map.c \
    kart/p_maputl.c \
    kart/p_mobj.c \
    kart/p_polyobj.c \
    kart/p_saveg.c \
    kart/p_setup.c \
    kart/p_sight.c \
    kart/p_slopes.c \
    kart/p_spec.c \
    kart/p_telept.c \
    kart/p_tick.c \
    kart/p_user.c \
    kart/r_bsp.c \
    kart/r_data.c \
    kart/r_draw.c \
    kart/r_fps.c \
    kart/r_main.c \
    kart/r_plane.c \
    kart/r_segs.c \
    kart/r_sky.c \
    kart/r_splats.c \
    kart/r_things.c \
    kart/s_sound.c \
    kart/screen.c \
    kart/sdl/dosstr.c \
    kart/sdl/endtxt.c \
    kart/sdl/hwsym_sdl.c \
    kart/sdl/i_cdmus.c \
    kart/sdl/i_main.c \
    kart/sdl/i_net.c \
    kart/sdl/i_system.c \
    kart/sdl/i_threads.c \
    kart/sdl/i_ttf.c \
    kart/sdl/i_video.c \
    kart/sdl/mixer_sound.c \
    kart/sdl/ogl_sdl.c \
    kart/sounds.c \
    kart/st_stuff.c \
    kart/string.c \
    kart/tables.c \
    kart/v_video.c \
    kart/w_wad.c \
    kart/y_inter.c \
    kart/z_zone.c \
    kart/sdl/i_touch.c \
    kart/sdl/i_crash.c \
    kart/sdl/i_dualscreen.c

LOCAL_SHARED_LIBRARIES := SDL2 SDL2_mixer
LOCAL_LDLIBS := -lz -llog -landroid

# libcurl (HTTPS via mbedTLS) is optional: it enables the online server list.
# The build script writes curl.mk only when libcurl was built successfully.
-include $(LOCAL_PATH)/curl.mk
ifneq ($(CURL_PREFIX),)
LOCAL_CFLAGS += -DHAVE_CURL
LOCAL_C_INCLUDES += $(CURL_PREFIX)/$(TARGET_ARCH_ABI)/include
LOCAL_LDLIBS += -L$(CURL_PREFIX)/$(TARGET_ARCH_ABI)/lib -lcurl -lmbedtls -lmbedx509 -lmbedcrypto
endif

include $(BUILD_SHARED_LIBRARY)
