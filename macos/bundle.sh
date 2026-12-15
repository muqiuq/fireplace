#!/bin/sh
# Bundle the Homebrew runtime dependencies before signing the app.
set -eu
app=$1
exe="$app/Contents/MacOS/fireplace"
libs="$app/Contents/Frameworks"
licenses="$app/Contents/Resources/Licenses"
mkdir -p "$libs" "$licenses"

bundle_library() {
    install -m 755 "$1" "$libs/$2"
    codesign --force --sign - "$libs/$2"
    for file in "${1%/lib/*}/LICENSE.txt" "${1%/lib/*}/LICENSE"; do
        if [ -f "$file" ]; then
            cp "$file" "$licenses/$2.txt"
            break
        fi
    done
}

# Resolve the actual install names chosen by the linker.
otool -L "$exe" | sed -En 's@^[[:space:]]*(/.*/lib(SDL2|png)[^/]*\.dylib) \(compatibility.*@\1@p' |
while IFS= read -r lib; do
    name=${lib##*/}
    bundle_library "$lib" "$name"
    install_name_tool -change "$lib" "@executable_path/../Frameworks/$name" "$exe"
    case "$lib" in
        */sdl2-compat/*)
            # SDL2-compat loads SDL3 dynamically from its own directory.
            bundle_library "${lib%/sdl2-compat/*}/sdl3/lib/libSDL3.dylib" libSDL3.dylib
            ;;
    esac
done
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
