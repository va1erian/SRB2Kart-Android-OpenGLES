APP_ABI := arm64-v8a armeabi-v7a
APP_PLATFORM := android-24
# Behave like the PC build: Android's extra hardening aborts the game on old code that
# writes slightly out of bounds (harmless on PC).
APP_CFLAGS += -fno-stack-protector -U_FORTIFY_SOURCE -fwrapv
