#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")"
if [[ $(uname -s) != Darwin ]]; then
    echo "Для сборки Chanda.app нужна macOS." >&2
    exit 1
fi

export PATH="$PWD/.qt/tools/bin:$PATH"
qt_root="${QT_ROOT:-$PWD/.qt/6.12.1/macos}"
if [[ -d "$qt_root" ]]; then
    export CMAKE_PREFIX_PATH="$qt_root${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
fi

arch=$(uname -m)
build="$PWD/build/macos-$arch"
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-14.4}" \
    -DLISTVA_TESTS=ON -DCHANDA_WEB_BROWSER=ON -DCHANDA_MEDIA_PLAYER=ON -DCHANDA_PDF_VIEWER=ON
cmake --build "$build" --parallel
ctest --test-dir "$build" --output-on-failure

version=$(/usr/bin/plutil -extract CFBundleShortVersionString raw "$build/Chanda.app/Contents/Info.plist")
name="Chanda-$version-macOS-$arch"
mkdir -p dist
out=$(mktemp -d "$PWD/dist/$name.XXXXXX")
# macdeployqt can report unresolved frameworks and still return success.
cmake --install "$build" --prefix "$out" 2>&1 | tee "$build/deploy.log"
if grep -q '^ERROR:' "$build/deploy.log"; then
    echo "Проверьте зависимости в $build/deploy.log." >&2
    exit 1
fi
app="$out/Chanda.app"
codesign --verify --deep --strict "$app"
"$app/Contents/MacOS/Chanda" --version
ditto -c -k --keepParent "$app" "$out/$name.zip"
printf '%s\n' "$app" "$out/$name.zip"
