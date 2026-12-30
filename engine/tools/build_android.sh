#!/bin/zsh
# Build native arm64 Android OpenXR + Vulkan APKs for Warlok Chess XR.
# Usage:
#   engine/tools/build_android.sh [universal|galaxyxr|pico|all]
set -euo pipefail

REPO=${0:A:h:h:h}
FLAVOR=${1:-all}

export JAVA_HOME="${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}"
export ANDROID_HOME="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
export ANDROID_NDK_HOME="${ANDROID_NDK_HOME:-$ANDROID_HOME/ndk/28.2.13676358}"

if [ ! -d "$REPO/engine/android/app/src/main/assets/meshes" ]; then
  echo "Staging Android ASTC/GLB/Opus assets first..."
  python3 "$REPO/engine/tools/stage_android_assets.py"
fi

cd "$REPO/engine/android"
case "$FLAVOR" in
  universal) ./gradlew assembleUniversalRelease ;;
  galaxyxr)  ./gradlew assembleGalaxyxrRelease ;;
  pico)      ./gradlew assemblePicoRelease ;;
  all)       ./gradlew assembleUniversalRelease assembleGalaxyxrRelease assemblePicoRelease ;;
  *) echo "Unknown flavor: $FLAVOR (expected universal|galaxyxr|pico|all)"; exit 1 ;;
esac

echo ""
echo "Built APKs:"
find "$REPO/engine/android/app/build/outputs/apk" -name '*.apk' -exec ls -lh {} +
