#!/usr/bin/env bash
# check_dist.sh - kontrola zdrojů a obsahu distribuce (make dist).
#
# Použití:
#   tools/check_dist.sh catalogs <locale_dir> "<domény>" "<jazyky>"
#       Před překladem: pro každou doménu a jazyk musí existovat
#       <locale_dir>/<jazyk>/LC_MESSAGES/<doména>.po i sestavený .mo.
#
#   tools/check_dist.sh package <dist_dir> <locale_dir> "<domény>" "<jazyky>" \
#                               "<binárky>" <licence>
#       Po sestavení: v <dist_dir> musí být každá binárka (jméno nebo
#       jméno.exe), soubor LICENSE shodný s <licence> a pro každou doménu
#       a jazyk katalog locale/<jazyk>/LC_MESSAGES/<doména>.mo shodný se
#       sestaveným katalogem v <locale_dir>. Jiný katalog v locale/ (např.
#       chybná doména mz700emu-pal.mo) je chyba: stejný počet souborů může
#       skrývat špatné jméno.
#
# Seznam domén je doména gettext podle src/i18n.h (mz<arch>emu): obě
# varianty MZ-700 (PAL i NTSC) sdílí doménu mz700emu.
#
# Každá chyba se vypíše na stderr s cestou ("ERROR: ..."); skript projde
# všechno a skončí kódem 1, pokud našel aspoň jednu chybu, jinak 0.
# Kód 2 = chybné použití.

set -u

errors=0

# Vypíše chybu a započítá ji.
fail() {
    echo "ERROR: $*" >&2
    errors=$((errors + 1))
}

usage() {
    echo "usage: $0 catalogs <locale_dir> <domains> <langs>" >&2
    echo "       $0 package <dist_dir> <locale_dir> <domains> <langs> <binaries> <license>" >&2
    exit 2
}

[ $# -ge 1 ] || usage
mode=$1
shift

case "$mode" in
catalogs)
    [ $# -eq 3 ] || usage
    locale_dir=$1 domains=$2 langs=$3
    [ -n "$domains" ] || fail "empty list of gettext domains"
    [ -n "$langs" ] || fail "empty list of languages"
    for domain in $domains; do
        for lang in $langs; do
            base="$locale_dir/$lang/LC_MESSAGES/$domain"
            [ -f "$base.po" ] || fail "missing translation source $base.po"
            [ -f "$base.mo" ] || fail "missing compiled catalog $base.mo"
        done
    done
    ;;
package)
    [ $# -eq 6 ] || usage
    dist_dir=$1 locale_dir=$2 domains=$3 langs=$4 binaries=$5 license=$6
    [ -d "$dist_dir" ] || { fail "distribution directory $dist_dir does not exist"; exit 1; }
    for bin in $binaries; do
        [ -f "$dist_dir/$bin" ] || [ -f "$dist_dir/$bin.exe" ] \
            || fail "missing binary $dist_dir/$bin"
    done
    if [ ! -f "$dist_dir/LICENSE" ]; then
        fail "missing $dist_dir/LICENSE"
    elif ! cmp -s "$license" "$dist_dir/LICENSE"; then
        fail "$dist_dir/LICENSE differs from $license"
    fi
    for domain in $domains; do
        for lang in $langs; do
            src="$locale_dir/$lang/LC_MESSAGES/$domain.mo"
            dst="$dist_dir/locale/$lang/LC_MESSAGES/$domain.mo"
            if [ ! -f "$dst" ]; then
                fail "missing catalog $dst"
            elif ! cmp -s "$src" "$dst"; then
                fail "catalog $dst differs from $src"
            fi
        done
    done
    # Katalogy, které v seznamu nejsou (chybná doména nebo jazyk).
    if [ -d "$dist_dir/locale" ]; then
        while IFS= read -r mo; do
            rel=${mo#"$dist_dir/locale/"}
            lang=${rel%%/*}
            domain=$(basename "$mo" .mo)
            ok=0
            for d in $domains; do
                for l in $langs; do
                    if [ "$d" = "$domain" ] && [ "$l" = "$lang" ] \
                        && [ "$rel" = "$l/LC_MESSAGES/$d.mo" ]; then
                        ok=1
                    fi
                done
            done
            [ $ok -eq 1 ] || fail "unexpected catalog $mo"
        done < <(find "$dist_dir/locale" -type f -name '*.mo' | sort)
    fi
    ;;
*)
    usage
    ;;
esac

if [ $errors -gt 0 ]; then
    echo "check_dist.sh $mode: $errors error(s)" >&2
    exit 1
fi
exit 0
