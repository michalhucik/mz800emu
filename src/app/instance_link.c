/**
 * @file instance_link.c
 * @brief Jeden běžící program na adresář nastavení a jméno programu: implementace instance_link.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef _WIN32
#define _DEFAULT_SOURCE 1
#endif

#include "instance_link.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#ifdef _WIN32

#include <windows.h>


/** @brief Třída skrytého okna příjemce. */
#define INSTANCE_CLASS L"mz800emu-instance"

/** @brief Značka zprávy `WM_COPYDATA` (dwData), aby se nespletla s cizí. */
#define INSTANCE_COPYDATA_ID 0x4D5A454Du

/** @brief Odpověď okna na přijatou zprávu; 0 je i výchozí odpověď cizího okna. */
#define INSTANCE_ACCEPTED 1

/** @brief Pauza mezi hledáním okna vedoucího, který se teprve spouští (ms). */
#define INSTANCE_RETRY_MS 50

/** @brief Nejdelší jméno mutexu a okna ve znacích včetně konce. */
#define INSTANCE_NAME_MAX 96

/** @brief Nejdelší cesta adresáře nastavení ve znacích UTF-16 včetně konce (mez systému Windows). */
#define INSTANCE_PATH_MAX 32768


/** @brief Spojení vedoucího na Windows. Invariant: obě handle jsou platné. */
struct st_INSTANCE_LINK {
    HANDLE mutex;                       /**< Zámek; existence = vedoucí běží. */
    HWND window;                        /**< Skryté okno, které přijímá zprávy. */
    instance_message_cb_t cb;    /**< Příjem zprávy. */
    void *user;                         /**< Ukazatel pro cb. */
};


/**
 * @brief Jméno mutexu a okna pro adresář nastavení.
 *
 * Hash FNV-1a 64 absolutní cesty (GetFullPathNameW()) bez ohledu na koncový
 * oddělovač a velikost písmen. Tentýž adresář pod jiným jménem (odkaz,
 * připojený disk, krátké jméno 8.3) dostane jiné jméno.
 *
 * @param config_dir Adresář (UTF-8).
 * @param program    Jméno programu.
 * @param out        Jméno.
 * @param count      Velikost @p out ve znacích.
 */
static void instance_name ( const char *config_dir, const char *program, wchar_t *out, size_t count )
{
    static wchar_t w[INSTANCE_PATH_MAX], full[INSTANCE_PATH_MAX];
    if ( MultiByteToWideChar ( CP_UTF8, 0, config_dir, -1, w, INSTANCE_PATH_MAX ) <= 0 ) w[0] = L'\0';
    const DWORD got = GetFullPathNameW ( w, INSTANCE_PATH_MAX, full, NULL );
    wchar_t *path = ( got > 0 && got < INSTANCE_PATH_MAX ) ? full : w;
    (void) CharLowerW ( path );
    size_t len = wcslen ( path );
    while ( len > 0 && ( path[len - 1] == L'/' || path[len - 1] == L'\\' ) ) len--;
    uint64_t h = 14695981039346656037ull;
    for ( size_t i = 0; i < len; i++ ) h = ( h ^ (uint64_t) path[i] ) * 1099511628211ull;
    _snwprintf ( out, count, L"Local\\%hs-%08x%08x", program, (unsigned) ( h >> 32 ), (unsigned) h );
    out[count - 1] = L'\0';
}


/**
 * @brief Procedura skrytého okna: předá `WM_COPYDATA` se značkou emulátoru funkci příjmu.
 * @param hwnd Okno.
 * @param msg  Zpráva.
 * @param wp   Parametr zprávy.
 * @param lp   Parametr zprávy.
 * @return INSTANCE_ACCEPTED pro přijatou zprávu, 0 pro odmítnutou, jinak DefWindowProcW().
 */
static LRESULT CALLBACK instance_proc ( HWND hwnd, UINT msg, WPARAM wp, LPARAM lp )
{
    if ( msg == WM_COPYDATA ) {
        const st_INSTANCE_LINK *link = (const st_INSTANCE_LINK *) GetWindowLongPtrW ( hwnd, GWLP_USERDATA );
        const COPYDATASTRUCT *cd = (const COPYDATASTRUCT *) lp;
        if ( !link || !cd || cd->dwData != INSTANCE_COPYDATA_ID || !cd->lpData ) return 0;
        return link->cb ( cd->lpData, cd->cbData, link->user ) ? INSTANCE_ACCEPTED : 0;
    }
    return DefWindowProcW ( hwnd, msg, wp, lp );
}


en_INSTANCE_LINK_ROLE instance_link_open ( const char *config_dir, const char *program, instance_message_cb_t cb, void *user,
                                               st_INSTANCE_LINK **link )
{
    *link = NULL;
    wchar_t name[INSTANCE_NAME_MAX];
    instance_name ( config_dir, program, name, sizeof ( name ) / sizeof ( name[0] ) );

    HANDLE mutex = CreateMutexW ( NULL, FALSE, name );
    if ( !mutex ) {
        /* mutex procesu s vyššími právy otevřít nejde, vedoucí ale běží */
        return ( GetLastError () == ERROR_ACCESS_DENIED ) ? INSTANCE_LINK_OTHER : INSTANCE_LINK_UNAVAILABLE;
    }
    if ( GetLastError () == ERROR_ALREADY_EXISTS ) {
        CloseHandle ( mutex );
        return INSTANCE_LINK_OTHER;
    }

    WNDCLASSEXW wc;
    memset ( &wc, 0, sizeof ( wc ) );
    wc.cbSize = sizeof ( wc );
    wc.lpfnWndProc = instance_proc;
    wc.hInstance = GetModuleHandleW ( NULL );
    wc.lpszClassName = INSTANCE_CLASS;
    (void) RegisterClassExW ( &wc ); /* opakovaná registrace selže, třída ale platí */

    st_INSTANCE_LINK *l = calloc ( 1, sizeof ( *l ) );
    HWND window = l ? CreateWindowExW ( 0, INSTANCE_CLASS, name, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL )
                    : NULL;
    if ( !window ) {
        free ( l );
        CloseHandle ( mutex );
        return INSTANCE_LINK_UNAVAILABLE;
    }
    l->mutex = mutex;
    l->window = window;
    l->cb = cb;
    l->user = user;
    SetWindowLongPtrW ( window, GWLP_USERDATA, (LONG_PTR) l );
    *link = l;
    return INSTANCE_LINK_LEADER;
}


bool instance_link_send ( const char *config_dir, const char *program, const void *data, size_t size, int timeout_ms )
{
    if ( !data || size == 0 || size > INSTANCE_LINK_MSG_MAX ) return false;
    wchar_t name[INSTANCE_NAME_MAX];
    instance_name ( config_dir, program, name, sizeof ( name ) / sizeof ( name[0] ) );

    const ULONGLONG start = GetTickCount64 ();
    for ( ;; ) {
        const ULONGLONG spent = GetTickCount64 () - start;
        if ( spent >= (ULONGLONG) timeout_ms ) return false;
        HWND window = FindWindowExW ( HWND_MESSAGE, NULL, INSTANCE_CLASS, name );
        if ( !window ) {
            if ( spent >= INSTANCE_LINK_FIND_MS ) return false;
            Sleep ( INSTANCE_RETRY_MS );
            continue;
        }
        DWORD pid = 0;
        (void) GetWindowThreadProcessId ( window, &pid );
        if ( pid != 0 ) (void) AllowSetForegroundWindow ( pid );
        COPYDATASTRUCT cd = { INSTANCE_COPYDATA_ID, (DWORD) size, (PVOID) data };
        DWORD_PTR result = 0;
        const LRESULT ok = SendMessageTimeoutW ( window, WM_COPYDATA, 0, (LPARAM) &cd, SMTO_NORMAL,
                                                 (UINT) ( (ULONGLONG) timeout_ms - spent ), &result );
        return ok != 0 && result == INSTANCE_ACCEPTED;
    }
}


void instance_link_poll ( st_INSTANCE_LINK *link )
{
    /* WM_COPYDATA doručí smyčka zpráv programu (SDL). Vlastní výběr PeekMessageW() jen pro skryté okno sem nepatří:
     * po několika sekundách nečinnosti by Windows označily i viditelná okna vlákna za neodpovídající. */
    (void) link;
}


void instance_link_close ( st_INSTANCE_LINK *link )
{
    if ( !link ) return;
    DestroyWindow ( link->window );
    CloseHandle ( link->mutex );
    free ( link );
}


#else /* POSIX */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
/** @brief Na macOS příznak není, místo něj se nastavuje SO_NOSIGPIPE. */
#define MSG_NOSIGNAL 0
#endif

/** @brief Přípona souboru zámku v adresáři nastavení (jméno = program). */
#define INSTANCE_LOCK_SUFFIX ".lock"

/** @brief Přípona soketu v adresáři nastavení (jméno = program). */
#define INSTANCE_SOCKET_SUFFIX ".sock"

/** @brief Bajt, kterým vedoucí potvrdí přijetí. */
#define INSTANCE_ACCEPTED 'K'

/** @brief Pauza mezi pokusy o spojení s vedoucím, který se teprve spouští (ms). */
#define INSTANCE_RETRY_MS 50

/** @brief Nejdelší čtení jedné zprávy vedoucím (ms), aby odesílatel, který nic nepošle, nezastavil okno. */
#define INSTANCE_SERVE_MS 250


/** @brief Spojení vedoucího na POSIX. Invariant: oba deskriptory jsou otevřené. */
struct st_INSTANCE_LINK {
    int lock_fd;                        /**< Soubor se zámkem flock(). */
    int listen_fd;                      /**< Neblokující naslouchající soket. */
    struct sockaddr_un addr;            /**< Adresa soketu (kvůli smazání). */
    instance_message_cb_t cb;    /**< Příjem zprávy. */
    void *user;                         /**< Ukazatel pro cb. */
};


/**
 * @brief Připraví deskriptor: zavření při exec() (zámek nesmí zdědit spuštěný podproces) a žádný SIGPIPE.
 * @param fd     Deskriptor.
 * @param socket true = jde o soket (na macOS SO_NOSIGPIPE).
 */
static void instance_setup_fd ( int fd, bool socket )
{
    const int f = fcntl ( fd, F_GETFD );
    if ( f >= 0 ) (void) fcntl ( fd, F_SETFD, f | FD_CLOEXEC );
#ifdef SO_NOSIGPIPE
    const int on = 1;
    if ( socket ) (void) setsockopt ( fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof ( on ) );
#else
    (void) socket;
#endif
}


/**
 * @brief Adresa soketu v adresáři nastavení.
 * @param config_dir Adresář.
 * @param program    Jméno programu.
 * @param addr       Adresa.
 * @return false, když se cesta nevejde do sun_path.
 */
static bool instance_address ( const char *config_dir, const char *program, struct sockaddr_un *addr )
{
    memset ( addr, 0, sizeof ( *addr ) );
    addr->sun_family = AF_UNIX;
    const int n = snprintf ( addr->sun_path, sizeof ( addr->sun_path ), "%s/%s%s", config_dir, program, INSTANCE_SOCKET_SUFFIX );
    return n > 0 && (size_t) n < sizeof ( addr->sun_path );
}


en_INSTANCE_LINK_ROLE instance_link_open ( const char *config_dir, const char *program, instance_message_cb_t cb, void *user,
                                               st_INSTANCE_LINK **link )
{
    *link = NULL;
    struct sockaddr_un addr;
    char lock_path[4096];
    const int n = snprintf ( lock_path, sizeof ( lock_path ), "%s/%s%s", config_dir, program, INSTANCE_LOCK_SUFFIX );
    if ( n <= 0 || (size_t) n >= sizeof ( lock_path ) || !instance_address ( config_dir, program, &addr ) ) {
        return INSTANCE_LINK_UNAVAILABLE;
    }

    const int lock_fd = open ( lock_path, O_RDWR | O_CREAT, 0600 );
    if ( lock_fd < 0 ) return INSTANCE_LINK_UNAVAILABLE;
    instance_setup_fd ( lock_fd, false );
    if ( flock ( lock_fd, LOCK_EX | LOCK_NB ) != 0 ) {
        const bool held = ( errno == EWOULDBLOCK );
        close ( lock_fd );
        return held ? INSTANCE_LINK_OTHER : INSTANCE_LINK_UNAVAILABLE;
    }

    /* zámek máme, případný soket je po procesu, který spadl */
    (void) unlink ( addr.sun_path );
    const int fd = socket ( AF_UNIX, SOCK_STREAM, 0 );
    if ( fd >= 0 ) instance_setup_fd ( fd, true );
    st_INSTANCE_LINK *l = calloc ( 1, sizeof ( *l ) );
    const int fl = ( fd >= 0 ) ? fcntl ( fd, F_GETFL ) : -1;
    if ( !l || fl < 0 || fcntl ( fd, F_SETFL, fl | O_NONBLOCK ) != 0
         || bind ( fd, (const struct sockaddr *) &addr, sizeof ( addr ) ) != 0
         || chmod ( addr.sun_path, 0600 ) != 0 || listen ( fd, 64 ) != 0 ) {
        if ( fd >= 0 ) close ( fd );
        free ( l );
        close ( lock_fd );
        return INSTANCE_LINK_UNAVAILABLE;
    }
    l->lock_fd = lock_fd;
    l->listen_fd = fd;
    l->addr = addr;
    l->cb = cb;
    l->user = user;
    *link = l;
    return INSTANCE_LINK_LEADER;
}


/**
 * @brief Monotónní čas.
 * @return Čas v ms.
 */
static int64_t instance_now_ms ( void )
{
    struct timespec ts;
    clock_gettime ( CLOCK_MONOTONIC, &ts );
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}


/**
 * @brief Omezí čekání čtení i zápisu soketu.
 * @param fd Soket.
 * @param ms Nejdelší čekání jedné operace v ms (> 0).
 */
static void instance_io_timeout ( int fd, int64_t ms )
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = ( ms % 1000 ) * 1000;
    (void) setsockopt ( fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof ( tv ) );
    (void) setsockopt ( fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof ( tv ) );
}


/**
 * @brief Pošle celá data.
 * @param fd   Spojený soket.
 * @param data Data.
 * @param size Délka.
 * @return false při chybě nebo vypršení času soketu.
 */
static bool instance_write_all ( int fd, const char *data, size_t size )
{
    while ( size > 0 ) {
        const ssize_t n = send ( fd, data, size, MSG_NOSIGNAL );
        if ( n < 0 && errno == EINTR ) continue;
        if ( n <= 0 ) return false;
        data += n;
        size -= (size_t) n;
    }
    return true;
}


bool instance_link_send ( const char *config_dir, const char *program, const void *data, size_t size, int timeout_ms )
{
    struct sockaddr_un addr;
    if ( !data || size == 0 || size > INSTANCE_LINK_MSG_MAX || !instance_address ( config_dir, program, &addr ) ) return false;

    const int64_t start = instance_now_ms (), end = start + timeout_ms;
    for ( ;; ) {
        const int64_t left = end - instance_now_ms ();
        if ( left <= 0 ) return false;
        const int fd = socket ( AF_UNIX, SOCK_STREAM, 0 );
        if ( fd < 0 ) return false;
        instance_setup_fd ( fd, true );
        instance_io_timeout ( fd, left );
        if ( connect ( fd, (const struct sockaddr *) &addr, sizeof ( addr ) ) != 0 ) {
            close ( fd );
            if ( instance_now_ms () - start >= INSTANCE_LINK_FIND_MS ) return false;
            (void) poll ( NULL, 0, INSTANCE_RETRY_MS );
            continue;
        }
        char reply = 0;
        bool ok = instance_write_all ( fd, data, size ) && shutdown ( fd, SHUT_WR ) == 0;
        if ( ok ) {
            ssize_t n;
            do {
                n = recv ( fd, &reply, 1, 0 );
            } while ( n < 0 && errno == EINTR );
            ok = ( n == 1 && reply == INSTANCE_ACCEPTED );
        }
        close ( fd );
        return ok;
    }
}


/**
 * @brief Přečte zprávu z přijatého spojení, předá ji a odpoví; celé čtení trvá nejvýš INSTANCE_SERVE_MS.
 * @param link Spojení vedoucího.
 * @param fd   Přijaté spojení (zavírá volající).
 */
static void instance_serve ( const st_INSTANCE_LINK *link, int fd )
{
    const int64_t end = instance_now_ms () + INSTANCE_SERVE_MS;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    bool ok = false;
    for ( ;; ) {
        const int64_t left = end - instance_now_ms ();
        if ( left <= 0 || len > INSTANCE_LINK_MSG_MAX ) break;
        if ( len == cap ) {
            const size_t bigger_cap = cap ? cap * 2 : 4096;
            char *bigger = realloc ( buf, bigger_cap );
            if ( !bigger ) break;
            buf = bigger;
            cap = bigger_cap;
        }
        instance_io_timeout ( fd, left );
        const ssize_t n = recv ( fd, buf + len, cap - len, 0 );
        if ( n < 0 && errno == EINTR ) continue;
        if ( n < 0 ) break;
        if ( n == 0 ) {
            ok = ( len > 0 );
            break;
        }
        len += (size_t) n;
    }
    if ( ok && link->cb ( buf, len, link->user ) ) {
        const char reply = INSTANCE_ACCEPTED;
        (void) instance_write_all ( fd, &reply, 1 );
    }
    free ( buf );
}


void instance_link_poll ( st_INSTANCE_LINK *link )
{
    if ( !link ) return;
    /* jen jedno spojení na průchod, aby víc mlčících odesílatelů nezastavilo okno na delší dobu */
    const int fd = accept ( link->listen_fd, NULL, NULL );
    if ( fd < 0 ) return;
    instance_setup_fd ( fd, true );
    /* na BSD a macOS přijatý soket dědí O_NONBLOCK, čtení se omezuje časem */
    const int fl = fcntl ( fd, F_GETFL );
    if ( fl >= 0 ) (void) fcntl ( fd, F_SETFL, fl & ~O_NONBLOCK );
    instance_serve ( link, fd );
    close ( fd );
}


void instance_link_close ( st_INSTANCE_LINK *link )
{
    if ( !link ) return;
    close ( link->listen_fd );
    (void) unlink ( link->addr.sun_path );
    close ( link->lock_fd ); /* zámek až po smazání soketu, aby se nesmazal soket nástupce */
    free ( link );
}

#endif
