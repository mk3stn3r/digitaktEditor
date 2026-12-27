#!/usr/bin/env bash
#
# Runs a plugin under gdb inside the minimal host and prints the one thing
# that actually identifies an arithmetic crash: the faulting instruction and
# its operands.
#
#   Tools/debug-plugin.sh /path/to/Plugin.vst3
#   Tools/debug-plugin.sh /path/to/Plugin.vst3 --generic
#
# Note it debugs the *host* and lets the host load the plugin. Pointing gdb at
# the plugin's .so directly asks Linux to execute a shared library, which
# fails immediately and tells you nothing about the plugin.

set -u

PLUGIN=${1:-}
shift || true

if [ -z "$PLUGIN" ]; then
    echo "usage: $0 /path/to/Plugin.vst3 [--generic] [--no-editor]" >&2
    exit 2
fi

if [ ! -e "$PLUGIN" ]; then
    echo "no such plugin: $PLUGIN" >&2
    exit 2
fi

HOST=""
for candidate in \
    "build/dtk-hostcheck_artefacts/Release/dtk-hostcheck" \
    "build/dtk-hostcheck_artefacts/dtk-hostcheck" \
    "$(dirname "$0")/../build/dtk-hostcheck_artefacts/Release/dtk-hostcheck"
do
    [ -x "$candidate" ] && { HOST="$candidate"; break; }
done

if [ -z "$HOST" ]; then
    echo "dtk-hostcheck not built. Run:" >&2
    echo "  cmake --build build --target dtk-hostcheck" >&2
    exit 2
fi

command -v gdb >/dev/null || { echo "gdb is not installed (sudo apt install gdb)" >&2; exit 2; }

echo "host:   $HOST"
echo "plugin: $PLUGIN"
echo
echo "Reproduce the crash in the plugin's window; gdb will stop and report."
echo

# nopass keeps the process stopped at the fault instead of handing the signal
# to the app's own handler, which would kill it before anything can be read.
exec gdb -q \
    -ex "set pagination off" \
    -ex "set confirm off" \
    -ex "handle SIGFPE stop nopass" \
    -ex "handle SIGSEGV stop nopass" \
    -ex "run" \
    -ex "printf \"\n=== faulting instruction ===\n\"" \
    -ex "x/i \$pc" \
    -ex "printf \"\n=== registers (for a div, the operand above is the divisor) ===\n\"" \
    -ex "info registers rax rbx rcx rdx rsi rdi" \
    -ex "printf \"\n=== backtrace, this thread ===\n\"" \
    -ex "bt" \
    -ex "printf \"\n=== backtrace, all threads ===\n\"" \
    -ex "thread apply all bt" \
    -ex "printf \"\n=== where the plugin is mapped ===\n\"" \
    -ex "info sharedlibrary" \
    --args "$HOST" "$PLUGIN" "$@"
