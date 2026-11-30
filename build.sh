#!/usr/bin/env bash
# Builds the SRB2Kart Android APKs from the files in overlay/.
# Used by .github/workflows/build.yml, and works locally too (Linux, or Git Bash on Windows).
#
# Settings (environment variables, all optional):
#   WORK=<dir>             where everything is built (default: ./work); APKs end up in $WORK/out
#   VARIANTS="soft gl oneview"   which APKs to build (default: all three)
#                            soft    = software renderer (SRB2Kart-debug.apk + SRB2Kart-fast.apk)
#                            gl      = OpenGL ES 1.1 (SRB2Kart-GL-fast.apk)
#                            oneview = OpenGL ES 1.1, local players share one view (SRB2Kart-GL-OneView-fast.apk)
#   ABIS="arm64-v8a"       ABIs of the OpenGL APKs (default arm64-v8a; "x86_64" for the emulator)
#   SKIP_CURL=1            do not build libcurl (no online server list)
#   PYTHON=python3         the Python 3 to use
#   NDK_VERSION=...        override the NDK version pinned in overlay/app_build.gradle
#   COMPILE_SDK=...        override compileSdk / targetSdk (for SDKs without android-34)
#   GITHUB_STEP_SUMMARY    set by GitHub Actions; the summary is skipped when unset
set -ex

REPO="$(cd "$(dirname "$0")" && pwd)"
export WORK="${WORK:-$REPO/work}"
VARIANTS="${VARIANTS:-soft gl oneview}"
ABIS="${ABIS:-arm64-v8a}"
PYTHON="${PYTHON:-python3}"
GITHUB_STEP_SUMMARY="${GITHUB_STEP_SUMMARY:-/dev/null}"
want() { case " $VARIANTS " in *" $1 "*) return 0;; *) return 1;; esac; }

mkdir -p "$WORK"
cd "$WORK"
rm -rf overlay proj proj-gl proj-gloneview out
cp -r "$REPO/overlay" overlay
mkdir -p out

# ---------- 1. Get the sources (pinned versions; kept between local runs) ----------
if [ ! -d kart/.git ]; then
  git clone -c core.autocrlf=false https://github.com/STJr/Kart-Public.git kart
fi
git -C kart checkout -f -q 44b4a6852858eebba5f9f50da2ac9f4b2889ad1a
git -C kart clean -fdq
"$PYTHON" overlay/apply_android_changes.py kart/src
cp overlay/i_touch.c overlay/i_touch.h overlay/i_crash.c overlay/i_dualscreen.c kart/src/sdl/

[ -f sdl2.tgz ] || curl -fsSL -o sdl2.tgz https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
[ -f mixer.tgz ] || curl -fsSL -o mixer.tgz https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.0/SDL2_mixer-2.8.0.tar.gz
rm -rf SDL2-2.30.9 SDL2_mixer-2.8.0
tar xzf sdl2.tgz --exclude="*/Xcode"   # the Xcode folders hold symlinks that Windows cannot make
tar xzf mixer.tgz --exclude="*/Xcode"

# ---------- 2. Assemble the Android project ----------
cp -r SDL2-2.30.9/android-project proj
J=proj/app/jni
mkdir -p $J/SDL $J/SDL_mixer $J/src/kart
cp -r SDL2-2.30.9/include SDL2-2.30.9/src SDL2-2.30.9/Android.mk $J/SDL/
cp -r SDL2_mixer-2.8.0/include SDL2_mixer-2.8.0/src SDL2_mixer-2.8.0/Android.mk $J/SDL_mixer/
sed -i 's/SUPPORT_WAVPACK ?= true/SUPPORT_WAVPACK ?= false/' $J/SDL_mixer/Android.mk
cp -r kart/src/. $J/src/kart/
rm -rf $J/src/kart/Android.mk $J/src/kart/android $J/src/CMakeLists.txt $J/CMakeLists.txt
cp overlay/Android.src.mk $J/src/Android.mk
cp overlay/Application.mk $J/Application.mk
cp overlay/app_build.gradle proj/app/build.gradle
cp overlay/AndroidManifest.xml proj/app/src/main/AndroidManifest.xml
cp overlay/KartActivity.java overlay/PermissionActivity.java proj/app/src/main/java/org/libsdl/app/
sed -i 's|<string name="app_name">Game</string>|<string name="app_name">SRB2Kart</string>|' proj/app/src/main/res/values/strings.xml
echo "org.gradle.jvmargs=-Xmx3g" >> proj/gradle.properties
if [ -n "$NDK_VERSION" ]; then
  sed -i "s/ndkVersion \".*\"/ndkVersion \"$NDK_VERSION\"/" proj/app/build.gradle
fi
if [ -n "$COMPILE_SDK" ]; then
  sed -i "s/compileSdk 34/compileSdk $COMPILE_SDK/; s/targetSdkVersion 34/targetSdkVersion $COMPILE_SDK/" proj/app/build.gradle
fi

# app icon (replaces the default SDL logo)
RES=proj/app/src/main/res
rm -f $RES/mipmap-*/ic_launcher.png
mkdir -p $RES/mipmap-xhdpi $RES/mipmap-xxxhdpi
cp overlay/res/ic_launcher_xhdpi.png $RES/mipmap-xhdpi/ic_launcher.png
cp overlay/res/ic_launcher_xxxhdpi.png $RES/mipmap-xxxhdpi/ic_launcher.png

# ---------- 2b. Optional: libcurl for the online server list ----------
if [ -n "$SKIP_CURL" ]; then
  echo "SKIP_CURL is set: building without the online server list"
elif bash -e "$WORK/overlay/build_curl.sh" > "$WORK/curl-build.log" 2>&1; then
  printf 'CURL_PREFIX := %s\n' "$WORK/curl-prebuilt" > "$J/src/curl.mk"
  echo "libcurl built: online server list ENABLED"
  echo "### Online server list: ENABLED (libcurl built)" >> "$GITHUB_STEP_SUMMARY"
else
  echo "::warning::libcurl build failed - building the APK WITHOUT the online server list"
  tail -n 40 "$WORK/curl-build.log" || true
  {
    echo "### Online server list: DISABLED (libcurl failed to build)"
    echo "The APK is still built. To get the server list, send this to Claude:"
    echo '```'
    grep -n -E "error|Error|CMake Error" "$WORK/curl-build.log" | head -25 || true
    echo '```'
  } >> "$GITHUB_STEP_SUMMARY"
fi

# ---------- 2c. Keep copies of the project for the two OpenGL variants (built after the normal APKs) ----------
cp -r proj proj-gl
cp -r proj proj-gloneview

# ---------- 3. Software renderer (64-bit + 32-bit; falls back to 64-bit only) ----------
STATUS=0
if want soft; then
  cd proj
  chmod +x gradlew
  set +e
  ./gradlew --no-daemon --stacktrace assembleDebug 2>&1 | tee "$WORK/build-both.log"
  STATUS=${PIPESTATUS[0]}
  if [ "$STATUS" -eq 0 ]; then
    cp "$WORK/build-both.log" "$WORK/build.log"
    echo "### APK built for 64-bit AND 32-bit phones" >> "$GITHUB_STEP_SUMMARY"
  else
    echo "::warning::64+32-bit build failed - retrying with 64-bit only"
    {
      echo "### 32-bit support FAILED - retrying 64-bit only. Errors from the first try:"
      echo '```'
      grep -n -E "error:|FAILED|What went wrong|undefined reference|fatal" "$WORK/build-both.log" | head -40
      echo '```'
    } >> "$GITHUB_STEP_SUMMARY"
    sed -i 's/arm64-v8a armeabi-v7a/arm64-v8a/' app/jni/Application.mk
    sed -i "s/abiFilters 'arm64-v8a', 'armeabi-v7a'/abiFilters 'arm64-v8a'/" app/build.gradle
    ./gradlew --no-daemon --stacktrace clean assembleDebug 2>&1 | tee "$WORK/build.log"
    STATUS=${PIPESTATUS[0]}
  fi
  set -e
  if [ "$STATUS" -eq 0 ]; then
    cp app/build/outputs/apk/debug/app-debug.apk "$WORK/out/SRB2Kart-debug.apk"

    # Optional: an optimized ("fast") APK. The normal one is compiled without optimization.
    set +e
    ./gradlew --no-daemon assembleRelease 2>&1 | tee "$WORK/build-release.log"
    RSTATUS=${PIPESTATUS[0]}
    set -e
    if [ "$RSTATUS" -eq 0 ] && [ -f app/build/outputs/apk/release/app-release.apk ]; then
      cp app/build/outputs/apk/release/app-release.apk "$WORK/out/SRB2Kart-fast.apk"
      echo "### Optimized FAST APK built too" >> "$GITHUB_STEP_SUMMARY"
    else
      {
        echo "### The optimized FAST APK failed (the normal APK is fine). Errors:"
        echo '```'
        grep -n -E "error:|FAILED|What went wrong" "$WORK/build-release.log" | head -20
        echo '```'
      } >> "$GITHUB_STEP_SUMMARY"
    fi
  fi
  cd "$WORK"
fi

# ---------- 4. OpenGL variants. Each is its own APK; a failure here never affects the APKs above. ----------
# build_gl <project dir> <app id suffix> <app name suffix> <apk name> <log> [extra apply_gl_changes args]
build_gl() {
  local dir=$1 idsuffix=$2 namesuffix=$3 apk=$4 log=$5
  shift 5
  # bash ignores "set -e" in a subshell whose caller tests its result (if build_gl ...),
  # so every step that can fail ends in "|| exit 1"
  set +e
  (
    set -x
    cd "$WORK" || exit 1
    rm -rf "$dir/app/jni/src/libpng"
    cp -r glwork/libpng-1.6.43 "$dir/app/jni/src/libpng" || exit 1
    "$PYTHON" overlay/apply_gl_changes.py "$dir/app/jni" overlay es1 "$@" || exit 1
    cd "$dir" || exit 1
    # a separate app, so it installs next to the normal one
    sed -i "s/applicationId \"com.srb2kart.mobile\"/applicationId \"com.srb2kart.mobile.$idsuffix\"/" app/build.gradle
    sed -i "s|<string name=\"app_name\">SRB2Kart</string>|<string name=\"app_name\">SRB2Kart $namesuffix</string>|" app/src/main/res/values/strings.xml
    sed -i "s/APP_ABI := .*/APP_ABI := $ABIS/" app/jni/Application.mk
    sed -i "s/abiFilters 'arm64-v8a', 'armeabi-v7a'/abiFilters $(echo "$ABIS" | sed "s/\([^ ]*\)/'\1'/g; s/ /, /g")/" app/build.gradle
    chmod +x gradlew
    ./gradlew --no-daemon --stacktrace assembleRelease || exit 1
    cp app/build/outputs/apk/release/app-release.apk "$WORK/out/$apk" || exit 1
  ) > "$WORK/$log" 2>&1
  local st=$?
  set -e
  return $st
}

if [ "$STATUS" -eq 0 ] && { want gl || want oneview; }; then
  # 4a. libpng (reads the PNG textures of 3D models), shared by both variants
  mkdir -p "$WORK/glwork"
  set +e
  (
    set -ex
    cd "$WORK/glwork"
    if [ ! -f libpng-1.6.43/png.c ]; then
      curl -fsSL -o libpng.tgz https://github.com/pnggroup/libpng/archive/refs/tags/v1.6.43.tar.gz \
        || curl -fsSL -o libpng.tgz https://downloads.sourceforge.net/project/libpng/libpng16/1.6.43/libpng-1.6.43.tar.gz
      tar xzf libpng.tgz
    fi
    test -f libpng-1.6.43/png.c
  ) > "$WORK/png-download.log" 2>&1
  PNGSTATUS=$?
  set -e

  if [ "$PNGSTATUS" -ne 0 ]; then
    echo "### The OpenGL APKs were skipped: libpng could not be downloaded (the normal APKs above are fine)." >> "$GITHUB_STEP_SUMMARY"
  else
    # 4b. OpenGL ES 1.1: the stable one
    if want gl; then
      if build_gl proj-gl gl GL SRB2Kart-GL-fast.apk gl-build.log; then
        echo "### OpenGL + 3D models APK built: SRB2Kart-GL-fast.apk ($ABIS)" >> "$GITHUB_STEP_SUMMARY"
      else
        {
          echo "### The OpenGL APK failed (the normal APKs above are fine). Errors:"
          echo '```'
          grep -n -E "PATCH FAILED|error:|FAILED|What went wrong|undefined reference|fatal" "$WORK/gl-build.log" | head -40
          echo '```'
          echo "Send that text to Claude to fix the OpenGL build."
        } >> "$GITHUB_STEP_SUMMARY"
        [ "$GITHUB_STEP_SUMMARY" = /dev/null ] && tail -n 60 "$WORK/gl-build.log"
      fi
    fi

    # 4c. One-view build: 2 or more local players, but only player 1's view is drawn, full screen.
    if want oneview; then
      if build_gl proj-gloneview gloneview "GL OneView" SRB2Kart-GL-OneView-fast.apk gloneview-build.log oneview; then
        echo "### One-view OpenGL APK built: SRB2Kart-GL-OneView-fast.apk ($ABIS, local players share one full-screen view)" >> "$GITHUB_STEP_SUMMARY"
      else
        {
          echo "### The one-view OpenGL APK failed (the other APKs are fine). Errors:"
          echo '```'
          grep -n -E "PATCH FAILED|error:|FAILED|What went wrong|undefined reference|fatal" "$WORK/gloneview-build.log" | head -40
          echo '```'
          echo "Send that text to Claude to fix the one-view build."
        } >> "$GITHUB_STEP_SUMMARY"
        [ "$GITHUB_STEP_SUMMARY" = /dev/null ] && tail -n 60 "$WORK/gloneview-build.log"
      fi
    fi
  fi
fi
ls -la "$WORK/out"
exit $STATUS
