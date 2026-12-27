#!/bin/sh
# Turns docs/MANUAL.md and docs/CHEATSHEET.md into PDFs beside them.
#
#   Tools/build-docs.sh              both
#   Tools/build-docs.sh manual       only the manual
#   Tools/build-docs.sh cheatsheet   only the cheat sheet
#
# ./build.sh docs does the same. Needs pandoc and a Chromium-based browser
# (Chromium, Chrome, Brave, Edge or Vivaldi); set BROWSER_BIN to name another.
# The look is in docs/style.

set -e
cd "$(dirname "$0")/.."
work="$PWD/build-docs"          # not hidden and not /tmp: a snap browser sees neither

what="$*"
[ -n "$what" ] || what="manual cheatsheet"
for w in $what; do
    case $w in
        manual|cheatsheet) ;;
        *) sed -n '2,/^$/s/^# \{0,1\}//p' "$0"; exit 2 ;;
    esac
done

browser=$BROWSER_BIN
if [ -z "$browser" ]; then
    for b in chromium chromium-browser google-chrome google-chrome-stable \
             brave-browser microsoft-edge vivaldi; do
        if command -v $b >/dev/null; then browser=$b; break; fi
    done
fi
missing=""
command -v pandoc >/dev/null || missing="$missing pandoc"
[ -n "$browser" ]            || missing="$missing chromium"
if [ -n "$missing" ]; then
    echo "These packages are missing. Install them with:"
    echo "  sudo apt install$missing"
    exit 1
fi

# Chromium refuses to run as root with its sandbox on, e.g. in a container.
sandbox=""
[ "$(id -u)" != 0 ] || sandbox="--no-sandbox"

rm -rf "$work"
mkdir -p "$work"
trap 'rm -rf "$work"' EXIT
cp -R docs/images "$work/images"

make_pdf() {    # make_pdf <NAME> <title> <style>
    html="$work/$1.html"

    # A PDF cannot link to the file beside it, so those links become plain text.
    sed 's/\[\([^]]*\)\]([^)#]*\.\(md\|pdf\))/\1/g' "docs/$1.md" > "$work/$1.md"

    # The style is put in afterwards, where pandoc cannot touch it.
    pandoc -f gfm -t html5 --section-divs --metadata pagetitle="$2" \
           --template docs/style/page.html --variable style="@@STYLE@@" \
           "$work/$1.md" -o "$html"
    sed -i -e "/@@STYLE@@/r docs/style/$3.css" -e '/@@STYLE@@/d' "$html"

    # A missing picture or chapter would only leave a gap in the PDF.
    bad=0
    for i in $(grep -o 'src="[^"]*"' "$html" | cut -d'"' -f2 | sort -u); do
        [ -f "$work/$i" ] || { echo "docs/$1.md: no picture docs/$i"; bad=1; }
    done
    for i in $(grep -o 'href="#[^"]*"' "$html" | cut -d'#' -f2 | tr -d '"' | sort -u); do
        grep -qF "id=\"$i\"" "$html" || { echo "docs/$1.md: a link leads to #$i, which does not exist"; bad=1; }
    done
    [ $bad = 0 ] || return 1

    # Its own profile, so that it works while the browser is open.
    "$browser" --headless $sandbox --disable-gpu --user-data-dir="$work/profile" \
        --no-first-run --disable-background-networking --disable-component-update \
        --no-pdf-header-footer --print-to-pdf-no-header --generate-pdf-document-outline \
        --print-to-pdf="$work/$1.pdf" "file://$html" >"$work/browser.log" 2>&1 || true
    if [ ! -s "$work/$1.pdf" ]; then
        echo "$browser could not make $1.pdf:"
        tail -5 "$work/browser.log"
        return 1
    fi
    mv "$work/$1.pdf" "docs/$1.pdf"

    pages=""
    if command -v pdfinfo >/dev/null; then
        pages=$(pdfinfo "docs/$1.pdf" | sed -n 's/^Pages: *//p')
    fi
    echo "   docs/$1.pdf${pages:+ ($pages pages)}"
    if [ "$1" = CHEATSHEET ] && [ "${pages:-0}" -gt 2 ]; then
        echo "   Note: the cheat sheet no longer fits on two pages."
    fi
}

for w in $what; do
    case $w in
        manual)     make_pdf MANUAL "Digitakt Pattern Editor - Manual" manual ;;
        cheatsheet) make_pdf CHEATSHEET "Digitakt Pattern Editor - Cheat sheet" cheatsheet ;;
    esac
done
