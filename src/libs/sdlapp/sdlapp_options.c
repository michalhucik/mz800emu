/*
 * File:   sdlapp_options.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * ---------------------------------------------------------------------------
 */

/**
 * @file sdlapp_options.c
 * @brief Implementace - viz sdlapp_options.h.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h> /* WideCharToMultiByte(): obraz argumentu v kódové stránce ANSI */
#include <glib.h> /* g_win32_get_command_line(): argumenty v UTF-8 */
#endif

#include "sdlapp_options.h"


/* === Stav modulu === */

static int s_argc = 0;
static char **s_argv = NULL;

/** @brief Index argumentu "--" (za ním už volby nejsou), bez něj s_argc. */
static int s_opt_end = 0;

/** @brief Indexy souborů v s_argv (malloc; plní sdlapp_options_validate()). */
static int *s_files = NULL;

/** @brief Počet platných položek s_files. */
static int s_file_count = 0;

/** @brief Počet voleb v s_argv (bez hodnot a bez "--"); plní sdlapp_options_validate(). */
static int s_option_count = 0;


/* === Helper === */

/**
 * @brief Porovnat argv token s názvem option.
 *
 * Podporujeme dvě formy zápisu hodnoty:
 *  - space-separated: `--name value` (tok je přesně rovno `name`)
 *  - equals-separated: `--name=value` (tok začíná `name=`, hodnota je
 *    bezprostředně za rovnítkem)
 *
 * @param tok argv token (např. `--fdc-impl`, `--fdc-impl=new`).
 * @param name kanonický název option (např. `--fdc-impl`).
 * @return 0 = přesná shoda (space form), 1 = shoda `name=` (equals form),
 *         -1 = neshoda.
 */
static int sdlapp_options_match_token ( const char *tok, const char *name )
{
    if ( !tok || !name ) return -1;
    size_t n = strlen ( name );
    if ( strncmp ( tok, name, n ) != 0 ) return -1;
    if ( tok[n] == '\0' ) return 0;
    if ( tok[n] == '=' ) return 1;
    return -1;
}


/**
 * @brief Najít index argv tokenu odpovídajícího @p name (space i equals forma).
 *
 * @return Index v argv (>= 1) nebo -1 pokud nenalezen.
 */
static int sdlapp_options_find_index ( const char *name )
{
    if ( !name || !s_argv ) return -1;
    int i;
    for ( i = 1; i < s_opt_end; i++ )
    {
        if ( s_argv[i] && sdlapp_options_match_token ( s_argv[i], name ) >= 0 ) return i;
    }
    return -1;
}


#ifdef _WIN32
/** @brief Argumenty příkazové řádky v UTF-8 (g_win32_get_command_line()); žijí do konce procesu. */
static gchar **s_cmdline_utf8 = NULL;

/** @brief Pole argumentů předané dál (ukazatele do s_cmdline_utf8 nebo do argv); žije do konce procesu. */
static char **s_argv_utf8 = NULL;


/**
 * @brief Zjistí, zda je řetězec celý v ASCII (bajty 0x00 až 0x7F).
 * @param s Řetězec (nesmí být NULL).
 */
static bool sdlapp_options_is_ascii ( const char *s )
{
    for ( ; *s; s++ )
    {
        if ( ( unsigned char ) *s > 0x7F ) return false;
    }
    return true;
}


/**
 * @brief Zjistí, zda je @p arg obrazem argumentu @p utf8 v kódové stránce ANSI.
 *
 * Převede @p utf8 do UTF-16 a pak WideCharToMultiByte(CP_ACP, 0) s výchozím
 * znakem NULL (tedy "?") a s náhradou best fit. Stejný převod dělá systém
 * pro GetCommandLineA(), ze které CRT (UCRT, mingw-w64) skládá argv z main():
 * sonda (krok S33, česká Windows, CP1250; argv, GetCommandLineA() a tento
 * převod vedle sebe) dala shodné bajty pro česká písmena, znaky
 * bez obrazu ("ф", "テ" na 3Fh, emoji na 3Fh 3Fh), best fit ("à" na "a",
 * "Ａ" na "A", "ー" na 97h) i pro "?" zadaný přímo; na prostředí (LANG,
 * LC_ALL) argv nezávisí.
 *
 * @param arg  Argument z argv (nesmí být NULL).
 * @param utf8 Tentýž argument z g_win32_get_command_line() (nesmí být NULL).
 * @return true = převod se povedl a dal přesně @p arg.
 */
static bool sdlapp_options_matches_acp ( const char *arg, const char *utf8 )
{
    gunichar2 *w = g_utf8_to_utf16 ( utf8, -1, NULL, NULL, NULL );
    if ( !w ) return false;
    bool ok = false;
    const int n = WideCharToMultiByte ( CP_ACP, 0, ( LPCWCH ) w, -1, NULL, 0, NULL, NULL );
    if ( n > 0 )
    {
        char *a = g_malloc ( ( gsize ) n );
        if ( WideCharToMultiByte ( CP_ACP, 0, ( LPCWCH ) w, -1, a, n, NULL, NULL ) == n )
        {
            ok = ( strcmp ( a, arg ) == 0 );
        }
        g_free ( a );
    }
    g_free ( w );
    return ok;
}


/**
 * @brief Na Windows složí argumenty v UTF-8, pokud příkazová řádka procesu odpovídá @p argv.
 *
 * argv z main() je na Windows v kódové stránce ANSI: cesta s diakritikou
 * (--cfg-dir, --config, --run-mzf, ...) by pak nebyla v UTF-8, kterou čekají
 * souborové funkce GLib a zbytek programu, a znak mimo stránku ANSI by se
 * ztratil úplně ("?", případně náhrada best fit). g_win32_get_command_line()
 * vrací argumenty procesu v UTF-8 (z GetCommandLineW()).
 *
 * Pravidlo shody: příkazová řádka nemá víc argumentů než @p argc; argument
 * @p argv celý v ASCII se shoduje s argumentem v UTF-8 na stejném místě,
 * nebo s jeho obrazem v kódové stránce ANSI (sdlapp_options_matches_acp();
 * např. "????-?" za "файл-テ", "cat" za "càt"); argument s bajtem nad 0x7F
 * se nekontroluje (jako před krokem S33); argumenty navíc na konci @p argv
 * (například --headless, které doplní režim pipe) jsou celé v ASCII. Při
 * shodě se každý argument na místě z příkazové řádky nahradí argumentem
 * v UTF-8 (argument v ASCII shodný s UTF-8 má tutéž hodnotu), argumenty
 * navíc zůstanou. Jinak (umělé argv testu, jiný rozklad příkazové řádky,
 * např. "＂" s náhradou na uvozovku) zůstane @p argv celé beze změny.
 *
 * @param argc Počet argumentů.
 * @param argv Argumenty z main() (případně s doplněnými argumenty na konci).
 * @return true = s_argv_utf8 (a s_cmdline_utf8) nastavené; false = beze změny.
 * @post Při true ukazuje s_argv_utf8 na argc + 1 položek (poslední NULL);
 *       paměť vlastní modul a žije do konce procesu (ani další volání
 *       předchozí pole neuvolní).
 */
static bool sdlapp_options_utf8_argv ( int argc, char **argv )
{
    gchar **w = g_win32_get_command_line ( );
    if ( !w ) return false;
    const int wn = ( int ) g_strv_length ( w );
    bool ok = ( wn <= argc );
    for ( int i = 0; ok && i < argc; i++ )
    {
        if ( !argv[i] ) ok = false;
        else if ( i >= wn ) ok = sdlapp_options_is_ascii ( argv[i] );
        else if ( sdlapp_options_is_ascii ( argv[i] ) )
        {
            ok = ( strcmp ( argv[i], w[i] ) == 0 ) || sdlapp_options_matches_acp ( argv[i], w[i] );
        }
    }
    if ( !ok )
    {
        g_strfreev ( w );
        return false;
    }
    char **out = g_new0 ( char *, ( gsize ) argc + 1 );
    for ( int i = 0; i < argc; i++ )
    {
        out[i] = ( i < wn ) ? w[i] : argv[i];
    }
    /* Předchozí pole se záměrně neuvolňuje: hodnoty z sdlapp_option_value()
     * po prvním volání (main()) mohou být ještě držené, když režim pipe
     * volá sdlapp_options_init() podruhé. */
    s_cmdline_utf8 = w;
    s_argv_utf8 = out;
    return true;
}
#endif


/* === Public API === */

void sdlapp_options_init ( int argc, char **argv )
{
    s_argc = argc;
    s_argv = argv;
    s_opt_end = argc;
    free ( s_files );
    s_files = NULL;
    s_file_count = 0;
    s_option_count = 0;
#ifdef _WIN32
    if ( argv && sdlapp_options_utf8_argv ( argc, argv ) ) s_argv = s_argv_utf8;
#endif
}


bool sdlapp_option_present ( const char *name )
{
    return sdlapp_options_find_index ( name ) > 0;
}


/**
 * @brief Hodnota option z argv tokenu na indexu @p idx (obě formy zápisu).
 *
 * @return Hodnota, nebo NULL, když u space formy chybí další token.
 */
static const char *sdlapp_options_value_at ( int idx, const char *name )
{
    const char *tok = s_argv[ idx ];
    size_t n = strlen ( name );
    /* Equals form: `--name=value` - hodnota začíná za rovnítkem. */
    if ( tok[n] == '=' ) return tok + n + 1;
    /* Space form: `--name value` - hodnota je v dalším argv tokenu. */
    if ( idx + 1 >= s_argc ) return NULL;
    return s_argv[ idx + 1 ];
}


int sdlapp_option_count ( const char *name )
{
    if ( !name || !s_argv ) return 0;
    int count = 0;
    int i;
    for ( i = 1; i < s_opt_end; i++ )
    {
        if ( s_argv[i] && sdlapp_options_match_token ( s_argv[i], name ) >= 0 ) count++;
    }
    return count;
}


const char *sdlapp_option_value_nth ( const char *name, int n )
{
    if ( !name || !s_argv || n < 0 ) return NULL;
    int i;
    for ( i = 1; i < s_opt_end; i++ )
    {
        if ( s_argv[i] && sdlapp_options_match_token ( s_argv[i], name ) >= 0 )
        {
            if ( n == 0 ) return sdlapp_options_value_at ( i, name );
            n--;
        }
    }
    return NULL;
}


const char *sdlapp_option_value ( const char *name )
{
    int idx = sdlapp_options_find_index ( name );
    if ( idx < 0 ) return NULL;
    return sdlapp_options_value_at ( idx, name );
}


/**
 * @brief Validovat jednu hodnotu VALUE option vůči deklarovanému typu.
 *
 * Vytiskne chybu na stderr a vrátí false při neúspěchu. Pro
 * @c SDLAPP_OPTVAL_NONE / @c SDLAPP_OPTVAL_STRING vždy true (string je
 * neprázdný garantován callerem - i+1 < s_argc).
 *
 * @param def Definice option (pro name + value_type + allowed_values).
 * @param val Hodnota z argv (nesmí být NULL).
 * @return true při úspěchu, jinak false.
 */
static bool sdlapp_options_validate_value ( const st_SDLAPP_OPTION_DEF *def,
                                            const char *val )
{
    switch ( def->value_type )
    {
        case SDLAPP_OPTVAL_NONE:
        case SDLAPP_OPTVAL_STRING:
            return true;

        case SDLAPP_OPTVAL_ENUM:
        {
            if ( !def->allowed_values ) return true; /* schema nedeklaruje - tichý průchod */
            const char *const *p;
            for ( p = def->allowed_values; *p != NULL; p++ )
            {
                if ( strcmp ( *p, val ) == 0 ) return true;
            }
            fprintf ( stderr, "Invalid value for %s: '%s'. Allowed: ", def->name, val );
            for ( p = def->allowed_values; *p != NULL; p++ )
            {
                fprintf ( stderr, "%s%s", ( p == def->allowed_values ) ? "" : "|", *p );
            }
            fprintf ( stderr, "\n" );
            return false;
        }

        case SDLAPP_OPTVAL_BOOL_ON_OFF:
            if ( strcmp ( val, "on" ) == 0 || strcmp ( val, "off" ) == 0 ) return true;
            fprintf ( stderr, "Invalid value for %s: '%s'. Allowed: on|off\n", def->name, val );
            return false;

        case SDLAPP_OPTVAL_UINT:
        {
            const char *p = val;
            if ( !*p )
            {
                fprintf ( stderr, "Invalid value for %s: empty (expected non-negative integer)\n", def->name );
                return false;
            }
            for ( ; *p; p++ )
            {
                if ( *p < '0' || *p > '9' )
                {
                    fprintf ( stderr, "Invalid value for %s: '%s' (expected non-negative integer)\n",
                              def->name, val );
                    return false;
                }
            }
            return true;
        }
    }
    /* Neznámý value_type v deklaraci = bug v tabulce, hlas a pokračuj. */
    fprintf ( stderr, "Internal: unknown value_type %d for %s\n",
              (int) def->value_type, def->name );
    return false;
}


bool sdlapp_options_validate ( const st_SDLAPP_OPTION_DEF *known )
{
    if ( !s_argv ) return true; /* sdlapp_options_init nebyl zavolán - nic k validaci */

    free ( s_files );
    s_files = NULL;
    s_file_count = 0;
    s_option_count = 0;
    if ( s_argc > 0 ) s_files = calloc ( (size_t) s_argc, sizeof ( *s_files ) );

    int i;
    for ( i = 1; i < s_argc; i++ )
    {
        const char *tok = s_argv[i];
        if ( !tok ) continue;

        /* Token, který nezačíná '-', je soubor (hodnoty za VALUE option
         * přeskočí `i++` níže). Samotné "-" nemá význam. */
        if ( tok[0] != '-' )
        {
            if ( tok[0] != '\0' && s_files ) s_files[ s_file_count++ ] = i;
            continue;
        }
        if ( tok[1] == '\0' ) continue;

        /* "--" končí volby: zbytek jsou soubory. Zkrácení s_argc by je
         * schovalo, proto je vyhledávání voleb přeskočí samo (s_opt_end). */
        if ( strcmp ( tok, "--" ) == 0 )
        {
            s_opt_end = i;
            for ( i++; i < s_argc; i++ )
            {
                if ( s_argv[i] && s_argv[i][0] != '\0' && s_files ) s_files[ s_file_count++ ] = i;
            }
            break;
        }

        /* Cokoli začínající '-' (long "--xxx" i short "-x") musí být ve
         * whitelistu. Aktuálně podporujeme jen long options, takže short
         * options budou vždy unknown. Token může být buď přesné jméno
         * (space form: `--name value`) nebo `name=value` (equals form). */
        const st_SDLAPP_OPTION_DEF *def = NULL;
        int match_kind = -1; /* 0 = exact (space form), 1 = name= (equals form) */
        const st_SDLAPP_OPTION_DEF *p;
        for ( p = known; p && p->name != NULL; p++ )
        {
            int m = sdlapp_options_match_token ( tok, p->name );
            if ( m >= 0 )
            {
                def = p;
                match_kind = m;
                break;
            }
        }
        if ( !def )
        {
            fprintf ( stderr, "Unknown option: %s\n", tok );
            fprintf ( stderr, "Use --help for list of valid options.\n" );
            return false;
        }
        s_option_count++;

        /* Pokud VALUE option, vytáhni hodnotu podle formy, validuj typ. */
        if ( def->kind == SDLAPP_OPTION_VALUE )
        {
            const char *val;
            if ( match_kind == 1 )
            {
                /* Equals form: hodnota je za rovnítkem ve stejném tokenu. */
                val = tok + strlen ( def->name ) + 1;
                if ( !*val )
                {
                    fprintf ( stderr, "Option %s requires a value.\n", def->name );
                    return false;
                }
            }
            else
            {
                /* Space form: hodnota je v dalším argv tokenu (může začínat
                 * '-' jako součást cesty - skipneme i++). */
                if ( i + 1 >= s_argc )
                {
                    fprintf ( stderr, "Option %s requires a value.\n", def->name );
                    return false;
                }
                val = s_argv[ i + 1 ];
                i++;
            }
            if ( !sdlapp_options_validate_value ( def, val ) )
            {
                return false;
            }
        }
    }

    return true;
}


int sdlapp_option_file_count ( void )
{
    return s_file_count;
}


const char *sdlapp_option_file ( int n )
{
    return ( n >= 0 && n < s_file_count ) ? s_argv[ s_files[n] ] : NULL;
}


bool sdlapp_options_only_files ( const char *allowed )
{
    return s_option_count == ( allowed ? sdlapp_option_count ( allowed ) : 0 );
}


void sdlapp_options_print_help ( const char *prog_name, const st_SDLAPP_OPTION_DEF *known )
{
    printf ( "Usage: %s [OPTIONS] [FILES]\n\n", prog_name ? prog_name : "mz800emu" );
    printf ( "Options:\n" );

    if ( !known ) return;

    /* Spočítat max šířku jména + placeholder pro zarovnání popisu. */
    size_t max_w = 0;
    const st_SDLAPP_OPTION_DEF *p;
    for ( p = known; p->name != NULL; p++ )
    {
        size_t w = strlen ( p->name );
        if ( p->kind == SDLAPP_OPTION_VALUE && p->value_placeholder )
        {
            w += 1 + strlen ( p->value_placeholder );
        }
        if ( w > max_w ) max_w = w;
    }

    for ( p = known; p->name != NULL; p++ )
    {
        char buf[ 128 ];
        if ( p->kind == SDLAPP_OPTION_VALUE && p->value_placeholder )
        {
            snprintf ( buf, sizeof ( buf ), "%s %s", p->name, p->value_placeholder );
        }
        else
        {
            snprintf ( buf, sizeof ( buf ), "%s", p->name );
        }
        printf ( "  %-*s  %s\n", (int)max_w, buf,
                 p->description ? p->description : "" );
    }
}
