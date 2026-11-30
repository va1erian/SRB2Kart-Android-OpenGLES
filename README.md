# SRB2Kart-Android-OpenGLES
Made for phones, very optimized for Mali GPUs. Adreno still works, but at 60 fps, Mali ran 120. Software options are available with the apks not labeled "GL". GL2 is experimental and discontinued. 1P build from build 4 is bugged and a mistake,so OneView is replacing 1P.

## Second screen (Retroid Pocket Duo)
On devices with a second display (Retroid Pocket Duo, or any display Android offers for presentations) the game shows a live panel there: the level's minimap with every racer, your current item, your position and the lap. Tap the second screen to switch between the whole-track view and a bird's-eye radar that follows you. The choice is remembered.

## Building
Everything the build adds to SRB2Kart lives in `overlay/`; `build.sh` fetches the pinned sources and builds the APKs (the GitHub workflow just runs it). Locally (Linux, or Git Bash on Windows) with JDK 17 and the Android SDK:

    VARIANTS=gl SKIP_CURL=1 bash build.sh          # APKs land in work/out
    VARIANTS=gl ABIS=x86_64 SKIP_CURL=1 bash build.sh   # for the Android emulator

See the top of `build.sh` for the other settings (NDK/SDK version overrides, which Python to use).
