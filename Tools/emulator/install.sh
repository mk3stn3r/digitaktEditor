#!/bin/sh
# Installs digiemu, which emulates a Digitakt, for the editor to use.
#
#   Tools/emulator/install.sh [Digitakt_OS1.53.syx]
#
# With a file it also sets up that operating system. Elektron offers it for
# download on elektron.se; it is theirs and comes with neither program.
# Everything goes into the editor's settings folder, under "emulator".
# Running it again repairs or updates; the data folder is never touched.

set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=https://github.com/orwell68/digiemumac.git
commit=3206402661923d94f22a586ce7e971b263f70c6a

if [ "$(uname -s)" = Darwin ]; then
    base="$HOME/Library/Application Support"
else
    base="${XDG_CONFIG_HOME:-$HOME/.config}"
fi
dir="${DIGITAKT_EMULATOR:-$base/digitakt-editor/emulator}"

case "$1" in
    "") ;;
    *.syx|*.SYX) [ -f "$1" ] || { echo "There is no file $1"; exit 2; } ;;
    *) echo "Not a .syx file: $1"; exit 2 ;;
esac

missing=""
for tool in git cmake cc shasum; do
    command -v $tool >/dev/null || missing="$missing $tool"
done
[ -z "$missing" ] || { echo "These programs are missing:$missing"; exit 1; }

# It wants Python 3.12 exactly, with the parts for windows and environments.
# PYTHON=/path/to/python3.12 chooses one, PYTHON=uv lets uv fetch one.
python="" uv=""
for p in "$PYTHON" python3.12 python3; do
    [ "$p" != uv ] || break
    [ -n "$p" ] && "$p" -c 'import sys, tkinter, ensurepip; sys.exit(sys.version_info[:2] != (3, 12))' 2>/dev/null \
        && { python=$p; break; }
done
if [ -z "$python" ]; then
    command -v uv >/dev/null && uv=uv
    [ -n "$uv" ] || { [ ! -x "$HOME/.local/bin/uv" ] || uv="$HOME/.local/bin/uv"; }
    [ -n "$uv" ] || {
        echo "The emulator needs Python 3.12 with tkinter."
        if [ "$(uname -s)" = Darwin ]; then
            echo "Install it with:  brew install python@3.12 python-tk@3.12"
        else
            echo "On Linux Mint 22 or Ubuntu 24.04:"
            echo "  sudo apt install python3.12 python3.12-venv python3-tk"
            echo "Older systems do not have that version. There, install uv, which brings"
            echo "its own Python: https://docs.astral.sh/uv/getting-started/installation"
        fi
        echo "Then run this again."
        exit 1; }
fi

mkdir -p "$dir"
echo "== The emulator (digiemu)"
[ -d "$dir/digiemu/.git" ] || git init -q "$dir/digiemu"
if [ "$(git -C "$dir/digiemu" rev-parse -q --verify HEAD 2>/dev/null)" != $commit ]; then
    git -C "$dir/digiemu" fetch -q --depth 1 "$repo" $commit
    git -C "$dir/digiemu" -c advice.detachedHead=false checkout -q -f $commit
fi

echo "== Its Python"
if ! "$dir/venv/bin/python" -c 'import sys, tkinter; sys.exit(sys.version_info[:2] != (3, 12))' 2>/dev/null; then
    rm -rf "$dir/venv"
    if [ -n "$python" ]; then "$python" -m venv "$dir/venv"
    else "$uv" venv -q --seed --python 3.12 --python-preference only-managed "$dir/venv"; fi
fi
"$dir/venv/bin/python" -m pip install -q --disable-pip-version-check -r "$dir/digiemu/requirements.txt"

cd "$dir/digiemu"
if ! "$dir/venv/bin/python" -m emu.unicorn_compat >/dev/null 2>&1; then
    echo "== Its processor (compiled once, a few minutes)"
    log="$dir/install.log"
    PYTHON="$dir/venv/bin/python" PYTHONPATH="$dir/digiemu" \
        bash tools/install-patched-unicorn.sh >"$log" 2>&1 || {
        tail -20 "$log"; echo "That failed. All of it is in $log"; exit 1; }
fi
cd - >/dev/null

rm -rf "$dir/bridge"
mkdir "$dir/bridge"
cp "$here/bridge.py" "$here/midi_port.py" "$dir/bridge/"
echo "== The emulator is installed in $dir"

setup() {
    "$dir/venv/bin/python" "$dir/bridge/bridge.py" --digiemu "$dir/digiemu" --home "$dir/data" --setup "$@"
}
if [ -n "$1" ]; then
    rc=0; setup "$1" || rc=$?
    if [ $rc = 4 ]; then
        printf "The emulator's authors have not tried this version. Try it anyway? [y/N] "
        read -r answer || answer=n
        case "$answer" in y*|Y*) rc=0; setup "$1" --yes || rc=$? ;; esac
    fi
    [ $rc = 0 ] || { echo "The operating system was not set up."; exit $rc; }
    echo "== Ready: choose \"Emulated Digitakt\" as MIDI output"
elif [ ! -f "$dir/data/ready" ]; then
    echo "   Now it needs the Digitakt's operating system, a .syx file from elektron.se:"
    echo "   Tools > Set Up Emulated Digitakt in the window, or"
    echo "   ./build.sh emulator Digitakt_OS1.53.syx"
fi
