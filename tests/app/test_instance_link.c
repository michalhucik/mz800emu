/**
 * @file test_instance_link.c
 * @brief Testy spojení běžících programů (instance_link): vedoucí proces, předání zprávy, uvolnění po konci.
 *
 * Na POSIX posílá potomek z fork(), na Windows tentýž proces (SendMessageTimeoutW()
 * do okna vlastního vlákna zavolá proceduru okna přímo).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "unity.h"
#include "mztest_tmpdir.h"
#include "app/instance_link.h"

#ifdef _WIN32
#include <windows.h>
#include <SDL3/SDL.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#endif


/** @brief Jméno programu ve všech testech. */
#define PROG "testemu"

/** @brief Porovnání celých čísel: skutečná hodnota, očekávaná. */
#define EQ_INT( actual, expected ) TEST_ASSERT_EQUAL_INT ( ( expected ), ( actual ) )


void setUp ( void ) {}
void tearDown ( void ) {}


/** @brief Co příjem dostal. */
typedef struct st_RECEIVED {
    char *data;         /**< Kopie poslední zprávy (free()). */
    size_t size;        /**< Délka poslední zprávy. */
    int count;          /**< Počet zpráv. */
    bool accept;        /**< Odpověď odesílateli. */
} st_RECEIVED;


/** @brief Příjem zprávy: uloží kopii. @param data Zpráva. @param size Délka. @param user st_RECEIVED. @return accept. */
static bool receive ( const void *data, size_t size, void *user )
{
    st_RECEIVED *r = user;
    free ( r->data );
    r->data = malloc ( size );
    if ( r->data ) memcpy ( r->data, data, size );
    r->size = size;
    r->count++;
    return r->accept;
}


/**
 * @brief Pošle zprávu a zatím obsluhuje vedoucího.
 * @param dir  Adresář nastavení.
 * @param link Vedoucí (NULL = žádný neběží).
 * @param data Zpráva.
 * @param size Délka.
 * @return Výsledek instance_link_send().
 */
static bool send_to ( const char *dir, st_INSTANCE_LINK *link, const void *data, size_t size )
{
#ifdef _WIN32
    const bool ok = instance_link_send ( dir, PROG, data, size, 5000 );
    instance_link_poll ( link );
    return ok;
#else
    const pid_t pid = fork ();
    if ( pid == 0 ) _exit ( instance_link_send ( dir, PROG, data, size, 5000 ) ? 0 : 1 );
    if ( pid < 0 ) return false;
    int st = 0;
    while ( waitpid ( pid, &st, WNOHANG ) == 0 ) {
        instance_link_poll ( link );
        (void) poll ( NULL, 0, 5 );
    }
    return WIFEXITED ( st ) && WEXITSTATUS ( st ) == 0;
#endif
}


/** @brief Druhý proces nad stejným adresářem není vedoucí, nad jiným ano; po zavření vede další. */
static void test_instance_roles ( void )
{
    const char *a = mztest_tmpdir_make ( "inst_a_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( a );
    const char *b = mztest_tmpdir_make ( "inst_b_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( b );
    st_RECEIVED r = { 0 };
    st_INSTANCE_LINK *la = NULL, *lb = NULL, *other = NULL;
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &la ), INSTANCE_LINK_LEADER );
    TEST_ASSERT_NOT_NULL ( la );
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &other ), INSTANCE_LINK_OTHER );
    TEST_ASSERT_NULL ( other );
    /* tentýž adresář s oddělovačem na konci */
    char slash[1024];
    snprintf ( slash, sizeof ( slash ), "%s/", a );
    EQ_INT ( instance_link_open ( slash, PROG, receive, &r, &other ), INSTANCE_LINK_OTHER );
    EQ_INT ( instance_link_open ( b, PROG, receive, &r, &lb ), INSTANCE_LINK_LEADER );
    /* jiný program nad stejným adresářem */
    EQ_INT ( instance_link_open ( a, "otheremu", receive, &r, &other ), INSTANCE_LINK_LEADER );
    instance_link_close ( other );
    other = NULL;

    instance_link_close ( la );
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &la ), INSTANCE_LINK_LEADER );
    instance_link_close ( la );
    instance_link_close ( lb );
    instance_link_poll ( NULL );
    instance_link_close ( NULL );
}


/** @brief Zpráva dojde celá (i delší než buffer soketu), odmítnutí se odesílatel dozví, jiný adresář ji nedostane. */
static void test_instance_message ( void )
{
    const char *a = mztest_tmpdir_make ( "inst_msg_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( a );
    const char *b = mztest_tmpdir_make ( "inst_none_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( b );
    st_RECEIVED r = { 0 };
    r.accept = true;
    st_INSTANCE_LINK *l = NULL;
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &l ), INSTANCE_LINK_LEADER );

    TEST_ASSERT_TRUE_MESSAGE ( send_to ( a, l, "hello", 6 ), "short message" );
    EQ_INT ( r.count, 1 );
    TEST_ASSERT_TRUE_MESSAGE ( r.size == 6 && memcmp ( r.data, "hello", 6 ) == 0, "content" );

    const size_t big = 900000;
    char *m = malloc ( big );
    TEST_ASSERT_NOT_NULL ( m );
    for ( size_t i = 0; i < big; i++ ) m[i] = (char) ( i * 7 + i / 251 );
    TEST_ASSERT_TRUE_MESSAGE ( send_to ( a, l, m, big ), "long message" );
    TEST_ASSERT_TRUE_MESSAGE ( r.size == big && memcmp ( r.data, m, big ) == 0, "long content" );
    free ( m );

    r.accept = false;
    TEST_ASSERT_TRUE_MESSAGE ( !send_to ( a, l, "no", 3 ), "refused message" );
    EQ_INT ( r.count, 3 );

    TEST_ASSERT_TRUE_MESSAGE ( !send_to ( b, l, "x", 2 ), "nobody leads the other folder" );
    EQ_INT ( r.count, 3 );
    instance_link_close ( l );
    TEST_ASSERT_TRUE_MESSAGE ( !send_to ( a, NULL, "x", 2 ), "the leader is gone" );
    free ( r.data );
}


#ifdef _WIN32
/**
 * @brief Windows: poll() nevybírá zprávy skrytého okna, to dělá smyčka zpráv programu.
 *
 * Výběr PeekMessageW() jen pro skryté okno vede k tomu, že Windows po několika sekundách nečinnosti označí i viditelná
 * okna vlákna za neodpovídající. Samotný projev test neměří (potřebuje viditelné okno).
 */
static void test_instance_poll_leaves_messages ( void )
{
    const char *a = mztest_tmpdir_make ( "inst_poll_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( a );
    st_RECEIVED r = { 0 };
    st_INSTANCE_LINK *l = NULL;
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &l ), INSTANCE_LINK_LEADER );

    /* okno tohoto procesu, ne běžícího emulátoru */
    HWND window = NULL;
    while ( ( window = FindWindowExW ( HWND_MESSAGE, window, L"mz800emu-instance", NULL ) ) != NULL ) {
        DWORD pid = 0;
        (void) GetWindowThreadProcessId ( window, &pid );
        if ( pid == GetCurrentProcessId () ) break;
    }
    TEST_ASSERT_TRUE_MESSAGE ( window != NULL, "hidden window of this process" );
    TEST_ASSERT_TRUE_MESSAGE ( PostMessageW ( window, WM_APP, 1, 2 ), "post" );
    instance_link_poll ( l );
    MSG msg;
    TEST_ASSERT_TRUE_MESSAGE ( PeekMessageW ( &msg, NULL, WM_APP, WM_APP, PM_REMOVE ), "the message is left to the message loop" );
    TEST_ASSERT_TRUE_MESSAGE ( msg.hwnd == window && msg.wParam == 1 && msg.lParam == 2, "the same message" );
    instance_link_close ( l );
}


/** @brief Odesílatel v jiném vlákně: zprávu pak musí doručit výběr zpráv příjemce. @param dir Adresář. @return 1 = přijato. */
static DWORD WINAPI sender_thread ( LPVOID dir )
{
    return instance_link_send ( dir, PROG, "hello", 6, 5000 ) ? 1 : 0;
}


/** @brief Windows: zprávu z jiného vlákna doručí samotná SDL_PumpEvents(), bez instance_link_poll() a bez okna SDL. */
static void test_instance_message_by_sdl_loop ( void )
{
    const char *a = mztest_tmpdir_make ( "inst_sdl_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( a );
    SDL_SetHint ( SDL_HINT_VIDEO_DRIVER, "windows" );
    TEST_ASSERT_TRUE_MESSAGE ( SDL_Init ( SDL_INIT_VIDEO ), SDL_GetError () );
    st_RECEIVED r = { 0 };
    r.accept = true;
    st_INSTANCE_LINK *l = NULL;
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &l ), INSTANCE_LINK_LEADER );

    HANDLE t = CreateThread ( NULL, 0, sender_thread, (LPVOID) a, 0, NULL );
    TEST_ASSERT_NOT_NULL ( t );
    for ( int i = 0; i < 700 && WaitForSingleObject ( t, 10 ) == WAIT_TIMEOUT; i++ ) SDL_PumpEvents ();
    DWORD accepted = 0;
    TEST_ASSERT_TRUE ( GetExitCodeThread ( t, &accepted ) );
    CloseHandle ( t );
    EQ_INT ( accepted, 1 );
    EQ_INT ( r.count, 1 );
    TEST_ASSERT_TRUE_MESSAGE ( r.size == 6 && memcmp ( r.data, "hello", 6 ) == 0, "content" );
    instance_link_close ( l );
    free ( r.data );
    SDL_Quit ();
}
#else
/** @brief POSIX: po pádu vedoucího (bez zavření) vede další proces; odesílatel bez dat příjem nezastaví. */
static void test_instance_crash_and_silent_client ( void )
{
    const char *a = mztest_tmpdir_make ( "inst_crash_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( a );
    st_RECEIVED r = { 0 };
    r.accept = true;
    st_INSTANCE_LINK *l = NULL;
    const pid_t pid = fork ();
    if ( pid == 0 ) _exit ( instance_link_open ( a, PROG, receive, &r, &l ) == INSTANCE_LINK_LEADER ? 0 : 1 );
    int st = 0;
    TEST_ASSERT_TRUE_MESSAGE ( waitpid ( pid, &st, 0 ) == pid && WIFEXITED ( st ) && WEXITSTATUS ( st ) == 0, "child led" );
    EQ_INT ( instance_link_open ( a, PROG, receive, &r, &l ), INSTANCE_LINK_LEADER );

    struct sockaddr_un addr;
    memset ( &addr, 0, sizeof ( addr ) );
    addr.sun_family = AF_UNIX;
    snprintf ( addr.sun_path, sizeof ( addr.sun_path ), "%.80s/" PROG ".sock", a );
    const int fd = socket ( AF_UNIX, SOCK_STREAM, 0 );
    TEST_ASSERT_TRUE_MESSAGE ( fd >= 0 && connect ( fd, (struct sockaddr *) &addr, sizeof ( addr ) ) == 0, "silent client" );
    instance_link_poll ( l );     /* vrátí se po INSTANCE_SERVE_MS */
    EQ_INT ( r.count, 0 );
    close ( fd );
    TEST_ASSERT_TRUE_MESSAGE ( send_to ( a, l, "ok", 3 ), "the next message goes through" );
    instance_link_close ( l );
    free ( r.data );
}
#endif


int main ( void )
{
    UNITY_BEGIN ();
    RUN_TEST ( test_instance_roles );
    RUN_TEST ( test_instance_message );
#ifdef _WIN32
    RUN_TEST ( test_instance_poll_leaves_messages );
    RUN_TEST ( test_instance_message_by_sdl_loop );
#else
    RUN_TEST ( test_instance_crash_and_silent_client );
#endif
    return mztest_tmpdir_finish ( UNITY_END () );
}
