#!/bin/sh
# Builds one version of the editor, several, or all of them. For Linux and
# macOS; on Windows use build.bat.
#
#   ./build.sh window        the window          -> dist/Digitakt Pattern Editor
#                            ("x11" means the same)
#   ./build.sh tui           for the terminal    -> dist/digitakt-tui
#   ./build.sh web           for the browser     -> dist/digitakt-web
#   ./build.sh vsti          VST3 instrument     -> dist/Digitakt Pattern Editor.vst3
#   ./build.sh all           these four
#   ./build.sh digiemu-standalone   only the emulated Digitakt -> dist/digiemu
#   ./build.sh digiemu-vst          the same as a VST3 instrument -> dist/digiemu.vst3
#   ./build.sh bench         measures this machine -> dist/dtk-bench
#   ./build.sh docs          manual, cheat sheet -> docs/MANUAL.pdf, docs/CHEATSHEET.pdf
#
#   --clean      start over instead of building only what changed
#   --install    also copy the VST3 to ~/.vst3 and the programs to ~/.local/bin,
#                and on Linux put the windowed ones into the menu
#                (macOS: ~/Library/Audio/Plug-Ins/VST3 and ~/Applications)
#   --universal  macOS: for Apple silicon and Intel in one
#   --tests      also build and run the tests
#   -jN          number of compilers at once (default: one per processor, fewer
#                when memory is short)
#
# Each version has its own build folder, so building one leaves the others alone.

set -e
cd "$(dirname "$0")"

usage() { sed -n '2,/^$/s/^# \{0,1\}//p' "$0"; }

if [ "$1" = emulator ]; then
    echo "The emulated Digitakt is a part of the editor now; nothing has to be installed."
    echo "Tools > Set Up Emulated Digitakt asks for the OS file from elektron.se."
    exit 0
fi

what="" docs=no clean=no install=no tests=OFF jobs="" universal=no
os=$(uname -s)
for a in "$@"; do
    case "$a" in
        x11|window) what="$what x11" ;;
        tui|web|vsti|bench|all|digiemu-vst|digiemu-standalone) what="$what $a" ;;
        docs)      docs=yes ;;
        --clean)   clean=yes ;;
        --install) install=yes ;;
        --tests)   tests=ON ;;
        --universal) universal=yes ;;
        -j*)       jobs=${a#-j} ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown: $a"; echo; usage; exit 2 ;;
    esac
done
[ -n "$what" ] || [ $docs = yes ] || { usage; exit 2; }

# A compiler takes up to JOB_MB of memory. More of them than fit make the
# machine swap, which is far slower than running fewer.
case "$what" in *x11*|*vsti*|*all*|*digiemu*) JOB_MB=1600 ;; *) JOB_MB=700 ;; esac
if [ -z "$jobs" ]; then
    jobs=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)
    if [ "$os" = Darwin ]; then         # macOS gives back what others need
        free=$(($(sysctl -n hw.memsize) / 1048576 * 3 / 4))
    else
        free=$(awk '/^MemAvailable/ { print int($2 / 1024) }' /proc/meminfo 2>/dev/null || true)
    fi
    if [ -n "$free" ] && [ "$jobs" -gt $((free / JOB_MB)) ]; then
        jobs=$((free / JOB_MB))
        [ "$jobs" -ge 1 ] || jobs=1
    fi
fi

# The documents need neither a compiler nor JUCE.
if [ $docs = yes ]; then
    echo "== docs"
    Tools/build-docs.sh
    [ -n "$what" ] || exit 0
fi

# Say what is missing before CMake does, and in one line.
if [ "$os" = Darwin ]; then
    xcode-select -p >/dev/null 2>&1 && xcrun --find clang >/dev/null 2>&1 || {
        echo "Apple's compiler is missing. Install Xcode from the App Store, or run:"
        echo "  xcode-select --install"; exit 1; }
    command -v cmake >/dev/null || {
        echo "CMake is missing. Get it from https://cmake.org/download, or run:"
        echo "  brew install cmake"; exit 1; }
else
missing=""
need() { pkg-config --exists "$1" 2>/dev/null || missing="$missing $2"; }
for tool in cmake git pkg-config; do
    command -v $tool >/dev/null || missing="$missing $tool"
done
command -v c++ >/dev/null || missing="$missing build-essential"
need alsa libasound2-dev
case " $what " in *" tui "*|*" all "*) need ncursesw libncurses-dev ;; esac
case "$what" in *x11*|*vsti*|*all*|*digiemu*)
    need x11 libx11-dev;           need xext libxext-dev
    need xinerama libxinerama-dev; need xrandr libxrandr-dev
    need xcursor libxcursor-dev;   need xcomposite libxcomposite-dev
    need freetype2 libfreetype-dev; need fontconfig libfontconfig1-dev ;;
esac
if [ -n "$missing" ]; then
    echo "These packages are missing. Install them with:"
    echo "  sudo apt install$missing"
    exit 1
fi
fi

# JUCE and Ableton Link are downloaded once and shared by all build folders.
# Linux stays on the JUCE everything was tried with; today's Xcode needs a newer
# one. CMakeLists.txt and build.bat name the same versions.
if [ -z "$JUCE_PATH" ] && [ "$os" = Darwin ]; then
    JUCE_PATH="$PWD/.deps/JUCE-8.0.14"
    [ -f "$JUCE_PATH/modules/juce_core/juce_core.h" ] || {
        echo "== Downloading JUCE (once, about 200 MB)"
        rm -rf "$JUCE_PATH"
        git -c advice.detachedHead=false clone -q --depth 1 --branch 8.0.14 \
            https://github.com/juce-framework/JUCE.git "$JUCE_PATH"; }
elif [ -z "$JUCE_PATH" ]; then
    JUCE_PATH="$PWD/build/_deps/juce-src"       # from an earlier plain build
    if [ ! -f "$JUCE_PATH/modules/juce_core/juce_core.h" ]; then
        JUCE_PATH="$PWD/.deps/JUCE"
        [ -f "$JUCE_PATH/modules/juce_core/juce_core.h" ] || {
            echo "== Downloading JUCE (once, about 200 MB)"
            rm -rf "$JUCE_PATH"
            git -c advice.detachedHead=false clone -q --depth 1 --branch 8.0.4 \
                https://github.com/juce-framework/JUCE.git "$JUCE_PATH"; }
    fi
fi
# The emulated Digitakt alone has no use for Link.
case " $what " in *" x11 "*|*" tui "*|*" web "*|*" vsti "*|*" bench "*|*" all "*) link=ON ;; *) link=OFF ;; esac
if [ -z "$LINK_PATH" ] && [ $link = ON ]; then
    LINK_PATH="$PWD/.deps/link"
    [ -f "$LINK_PATH/modules/asio-standalone/asio/include/asio.hpp" ] || {
        echo "== Downloading Ableton Link (once)"
        rm -rf "$LINK_PATH"
        git -c advice.detachedHead=false clone -q --depth 1 --branch Link-3.1.2 \
            https://github.com/Ableton/link.git "$LINK_PATH"
        git -C "$LINK_PATH" submodule -q update --init --depth 1 modules/asio-standalone; }
fi

# Where things go, which is the only other difference between the systems.
app="Digitakt Pattern Editor" digiemu="digiemu" programs="$HOME/.local/bin" plugins="$HOME/.vst3" apps="$HOME/.local/bin"
set --
if [ "$os" = Darwin ]; then
    app="Digitakt Pattern Editor.app" digiemu="digiemu.app" plugins="$HOME/Library/Audio/Plug-Ins/VST3" apps="$HOME/Applications"
    [ $universal = no ] || set -- "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
fi

mkdir -p dist
take() {        # take <file or folder in the build> <where it goes>
    rm -rf "dist/$(basename "$1")"
    cp -R "$1" dist/
    echo "   dist/$(basename "$1")"
    [ "$install" = yes ] || return 0
    mkdir -p "$2"
    rm -rf "$2/$(basename "$1")"
    cp -R "$1" "$2/"
    echo "   $2/$(basename "$1")"
}

menu() {        # menu <name> <program> <file name>: an entry with the icon
    [ "$install" = yes ] && [ "$(uname -s)" = Linux ] || return 0
    share="${XDG_DATA_HOME:-$HOME/.local/share}"
    mkdir -p "$share/applications" "$share/icons/hicolor/256x256/apps" "$share/icons/hicolor/48x48/apps"
    cp Assets/icon-256.png "$share/icons/hicolor/256x256/apps/digitakt-editor.png"
    cp Assets/icon-48.png "$share/icons/hicolor/48x48/apps/digitakt-editor.png"
    cat > "$share/applications/$3.desktop" <<END
[Desktop Entry]
Type=Application
Name=$1
Exec="$apps/$2"
Icon=digitakt-editor
StartupWMClass=$1
Categories=AudioVideo;Audio;Midi;
END
    echo "   $share/applications/$3.desktop"
}

for v in $what; do
    x11=OFF tui=OFF web=OFF vsti=OFF emuvst=OFF emuapp=OFF only=""
    case $v in
        x11) x11=ON ;; tui) tui=ON ;; web) web=ON ;; vsti) vsti=ON ;;
        digiemu-vst) emuvst=ON ;; digiemu-standalone) emuapp=ON ;;
        bench) web=ON only=dtk-bench ;;
        all) x11=ON tui=ON web=ON vsti=ON ;;
    esac
    dir="build-$v"
    echo "== $v"
    [ "$clean" = no ] || rm -rf "$dir"
    cmake -S . -B "$dir" -DCMAKE_BUILD_TYPE=Release \
          -DJUCE_PATH="$JUCE_PATH" -DLINK_PATH="$LINK_PATH" \
          -DDTK_BUILD_X11=$x11 -DDTK_BUILD_TUI=$tui -DDTK_BUILD_WEB=$web \
          -DDTK_BUILD_VSTI=$vsti -DDTK_BUILD_TESTS=$tests -DDTK_LINK=$link \
          -DDTK_BUILD_DIGIEMU_VST=$emuvst -DDTK_BUILD_DIGIEMU_APP=$emuapp "$@" >/dev/null
    if [ -n "$only" ]; then
        cmake --build "$dir" -j "$jobs" --target $only
        take "$dir/$only" "$programs"
        echo "   Run it with: dist/$only"
        continue
    fi
    cmake --build "$dir" -j "$jobs"
    [ $tests = OFF ] || (cd "$dir" && ctest --output-on-failure)

    echo "== $v is ready"
    [ $x11 = OFF ]  || take "$dir/DigitaktPatternEditor_artefacts/Release/$app" "$apps"
    [ $x11 = OFF ]  || menu "Digitakt Pattern Editor" "$app" digitakt-editor
    [ $tui = OFF ]  || take "$dir/digitakt-tui" "$programs"
    [ $web = OFF ]  || take "$dir/digitakt-web" "$programs"
    [ $vsti = OFF ] || take "$dir/DigitaktPlugin_artefacts/Release/VST3/Digitakt Pattern Editor.vst3" "$plugins"
    [ $emuvst = OFF ] || take "$dir/Digiemu_artefacts/Release/VST3/digiemu.vst3" "$plugins"
    [ $emuapp = OFF ] || take "$dir/Digiemu_artefacts/Release/Standalone/$digiemu" "$apps"
    [ $emuapp = OFF ] || menu "digiemu" "$digiemu" digiemu
done
