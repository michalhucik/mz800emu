#!/usr/bin/env bash
# Přiloží k balíku pro Windows licence přibalených knihoven DLL.
#
#   collect-licenses.sh <složka balíku> <kořen toolchainu MSYS2>
#
# Ke každé knihovně *.dll ve složce balíku zjistí balík MSYS2, který ji
# nainstaloval (pacman -Qqo), a zkopíruje všechny jeho soubory ze
# share/licenses/ i s podsložkami do <složka balíku>/licenses/. Podsložky
# jsou podstatné: gettext-runtime má text LGPL knihovny libintl až
# v intl/COPYING.LIB. Staré licence v <složka balíku>/licenses/ se nejdřív
# smažou, aby balík odpovídal knihovnám, které v něm právě jsou.
#
# Knihovna, kterou žádný balík nevlastní, nebo balík bez licencí je chyba:
# vypíše se a skript skončí kódem 1, balík se tedy bez licencí nevydá.
#
# Kořen toolchainu je například C:/msys64/ucrt64; jeho nadřazená složka je
# kořen MSYS2, ke kterému se vztahují cesty z pacmanu (/ucrt64/share/...).
# Program pacman se bere z proměnné PACMAN, jinak <kořen MSYS2>/usr/bin/pacman,
# jinak z PATH. Výstup anglicky.

set -u

if [[ $# -ne 2 ]]; then
    echo "Usage: $0 <dist-dir> <msys2-toolchain-dir>" >&2
    exit 2
fi

DIST_DIR="$1"
TOOLCHAIN="${2%/}"
MSYS_ROOT="$(dirname "$TOOLCHAIN")"
PREFIX="/$(basename "$TOOLCHAIN")"

if [[ ! -d "$DIST_DIR" ]]; then
    echo "Error: distribution directory '$DIST_DIR' does not exist." >&2
    exit 2
fi

PACMAN="${PACMAN:-}"
if [[ -z "$PACMAN" ]]; then
    for candidate in "$MSYS_ROOT/usr/bin/pacman.exe" "$MSYS_ROOT/usr/bin/pacman"; do
        if [[ -x "$candidate" ]]; then PACMAN="$candidate"; break; fi
    done
fi
if [[ -z "$PACMAN" ]]; then PACMAN="$(command -v pacman || true)"; fi
if [[ -z "$PACMAN" ]]; then
    echo "Error: pacman not found, cannot tell which packages the bundled libraries come from." >&2
    exit 2
fi

rm -rf "$DIST_DIR/licenses"

declare -A DONE
failed=0
count=0

while IFS= read -r dll; do
    name="$(basename "$dll")"
    owner="$("$PACMAN" -Qqo "$TOOLCHAIN/bin/$name" 2>/dev/null | tr -d '\r' | head -n 1)"
    if [[ -z "$owner" ]]; then
        echo "Error: no installed package owns $name ($TOOLCHAIN/bin/$name)." >&2
        failed=1
        continue
    fi
    if [[ -n "${DONE[$owner]:-}" ]]; then continue; fi
    DONE[$owner]=1

    copied=0
    while IFS= read -r path; do
        path="${path%$'\r'}"
        case "$path" in
            "$PREFIX"/share/licenses/*/) continue ;;
            "$PREFIX"/share/licenses/*) ;;
            *) continue ;;
        esac
        rel="${path#"$PREFIX"/share/licenses/}"
        src="$MSYS_ROOT$path"
        if [[ ! -f "$src" ]]; then continue; fi
        mkdir -p "$DIST_DIR/licenses/$(dirname "$rel")" && cp -f "$src" "$DIST_DIR/licenses/$rel" || {
            echo "Error: cannot copy $src." >&2
            failed=1
            continue
        }
        copied=$((copied + 1))
    done < <("$PACMAN" -Qql "$owner" 2>/dev/null)

    if [[ $copied -eq 0 ]]; then
        echo "Error: package $owner ($name) has no files in $PREFIX/share/licenses." >&2
        failed=1
    else
        echo "  $owner: $copied license file(s)"
        count=$((count + 1))
    fi
done < <(find "$DIST_DIR" -maxdepth 1 -type f -iname "*.dll" | sort)

if [[ $failed -ne 0 ]]; then
    echo "Error: the licenses of the bundled libraries are not complete." >&2
    exit 1
fi
echo "Licenses of $count package(s) copied to $DIST_DIR/licenses/"
