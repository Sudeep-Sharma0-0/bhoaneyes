#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
BUILD_TYPE="${BUILD_TYPE:-RelWithDebInfo}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 2)}"

usage() {
  cat <<'EOF'
Usage: ./build.sh [options]

Options:
  -h, --help            show this help
  --clean               remove the build directory first
  -j, --jobs N          parallel build jobs (default: nproc)
  --debug               CMAKE_BUILD_TYPE=Debug
  --release             CMAKE_BUILD_TYPE=Release
  --build-type TYPE     explicit CMAKE_BUILD_TYPE (default: RelWithDebInfo)

Examples:
  ./build.sh
  ./build.sh --clean
EOF
}

CLEAN=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    -h|--help) usage; exit 0 ;;
    --clean) CLEAN=1 ;;
    -j|--jobs)
      [[ $# -ge 2 ]] || { echo "error: $1 requires a number" >&2; exit 2; }
      JOBS="$2"; shift ;;
    --debug) BUILD_TYPE="Debug" ;;
    --release) BUILD_TYPE="Release" ;;
    --build-type)
      [[ $# -ge 2 ]] || { echo "error: $1 requires a value" >&2; exit 2; }
      BUILD_TYPE="$2"; shift ;;
    *) echo "error: unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
  shift
done

if [[ "$CLEAN" == "1" ]]; then
  echo "==> removing $BUILD_DIR"
  rm -rf "$BUILD_DIR"
fi

echo "==> configuring ($BUILD_TYPE)"
cmake -S "$ROOT" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

echo "==> building with $JOBS job(s)"
cmake --build "$BUILD_DIR" -j "$JOBS"

echo "==> build complete: $BUILD_DIR"
echo "    edge:    $BUILD_DIR/bhoaneyes_edge"
echo "    backend: $BUILD_DIR/bhoaneyes_backend"
echo "    keygen:  $BUILD_DIR/bhoaneyes_keygen"
