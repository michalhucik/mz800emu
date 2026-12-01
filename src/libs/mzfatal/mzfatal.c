/**
 * @file   mzfatal.c
 * @brief  Neinteraktivní režim chyb: implementace (viz mzfatal.h).
 *
 * Záznam se skládá do pole na zásobníku vlastními funkcemi (bez stdio
 * a bez alokace) a zapisuje se jedním voláním: na Windows WriteFile()
 * na popisovač stderr (GetStdHandle() při každém zápisu, protože
 * emulátor si stderr za běhu přesměrovává) a na předem otevřený
 * popisovač souboru, jinde write() na deskriptor 2 a deskriptor souboru.
 * Proces se ukončuje TerminateProcess() / _exit(), tedy bez atexit
 * a bez destruktorů, které by po chybě mohly uvíznout.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "mzfatal.h"

#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <assert.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/** @brief Nejvyšší délka jména programu v záznamu včetně koncové nuly. */
#define MZFATAL_TAG_MAX 64
/** @brief Délka pole pro jeden záznam; delší text se ořízne. */
#define MZFATAL_LINE_MAX 1024

/** @brief 1 = režim zapnutý (zapisuje jen mzfatal_enable()). */
static volatile int s_enabled = 0;
/** @brief 1 = hlášky programu se přebírají do záznamu. */
static volatile int s_capture_messages = 0;
/** @brief 1 = některé vlákno už zapisuje záznam o konci procesu (ochrana proti chybě v obsluze). */
static volatile int s_dying = 0;
/** @brief Jméno programu do záznamu. */
static char s_tag[MZFATAL_TAG_MAX] = "?";

#ifdef _WIN32
/** @brief Popisovač souboru se záznamy; INVALID_HANDLE_VALUE = žádný. */
static HANDLE s_log = INVALID_HANDLE_VALUE;
#else
/** @brief Deskriptor souboru se záznamy; -1 = žádný. */
static int s_log = -1;
#endif

/**
 * @brief Rozepsaný záznam.
 * @invariant len < MZFATAL_LINE_MAX - 1 (zbývá místo na konec řádku).
 */
typedef struct
{
    char buf[MZFATAL_LINE_MAX]; /**< text záznamu, bez koncové nuly */
    size_t len;                 /**< počet zapsaných znaků */
} st_MZFATAL_LINE;

/**
 * @brief Připíše znak; plný záznam znak zahodí.
 * @param l Záznam.
 * @param c Znak.
 */
static void line_putc(st_MZFATAL_LINE *l, char c)
{
    if (l->len < (MZFATAL_LINE_MAX - 2))
        l->buf[l->len++] = c;
}

/**
 * @brief Připíše text; konce řádků nahradí dvojicí znaků "\n" (resp. "\r").
 * @param l Záznam.
 * @param s Text; NULL = nic.
 */
static void line_puts(st_MZFATAL_LINE *l, const char *s)
{
    if (!s)
        return;
    for (; *s; s++)
    {
        if (*s == '\n')
        {
            line_putc(l, '\\');
            line_putc(l, 'n');
        }
        else if (*s == '\r')
        {
            line_putc(l, '\\');
            line_putc(l, 'r');
        }
        else
        {
            line_putc(l, *s);
        }
    }
}

/**
 * @brief Připíše číslo bez znaménka v desítkové soustavě.
 * @param l Záznam.
 * @param v Hodnota.
 */
static void line_putu(st_MZFATAL_LINE *l, unsigned long long v)
{
    char tmp[24];
    int n = 0;
    do
    {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && (n < (int)sizeof(tmp)));
    while (n > 0)
        line_putc(l, tmp[--n]);
}

/**
 * @brief Připíše číslo v šestnáctkové soustavě s předponou 0x.
 * @param l Záznam.
 * @param v Hodnota.
 */
static void line_putx(st_MZFATAL_LINE *l, unsigned long long v)
{
    static const char digits[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    do
    {
        tmp[n++] = digits[v & 0xfu];
        v >>= 4;
    } while (v && (n < (int)sizeof(tmp)));
    line_putc(l, '0');
    line_putc(l, 'x');
    while (n > 0)
        line_putc(l, tmp[--n]);
}

/**
 * @brief Začne záznam: "MZFATAL kind=<kind> program=<tag> pid=<n>".
 * @param l    Záznam (inicializuje se).
 * @param kind Druh záznamu.
 */
static void line_begin(st_MZFATAL_LINE *l, const char *kind)
{
    l->len = 0;
    line_puts(l, "MZFATAL kind=");
    line_puts(l, kind);
    line_puts(l, " program=");
    line_puts(l, s_tag);
    line_puts(l, " pid=");
#ifdef _WIN32
    line_putu(l, (unsigned long long)GetCurrentProcessId());
#else
    line_putu(l, (unsigned long long)getpid());
#endif
}

/**
 * @brief Ukončí záznam koncem řádku a zapíše ho na stderr a do souboru.
 * @param l       Záznam.
 * @param to_file true = zapsat i do souboru se záznamy (je-li otevřený).
 * @note Bez alokace a zámků; chyby zápisu se ignorují (není kam je hlásit).
 */
static void line_emit(st_MZFATAL_LINE *l, bool to_file)
{
    l->buf[l->len++] = '\n';
#ifdef _WIN32
    DWORD written = 0;
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if ((err != NULL) && (err != INVALID_HANDLE_VALUE))
    {
        WriteFile(err, l->buf, (DWORD)l->len, &written, NULL);
        FlushFileBuffers(err);
    }
    if (to_file && (s_log != INVALID_HANDLE_VALUE))
    {
        WriteFile(s_log, l->buf, (DWORD)l->len, &written, NULL);
        FlushFileBuffers(s_log);
    }
#else
    ssize_t r = write(2, l->buf, l->len);
    (void)r;
    if (to_file && (s_log >= 0))
    {
        r = write(s_log, l->buf, l->len);
        (void)r;
        fsync(s_log);
    }
#endif
}

/**
 * @brief Ukončí proces hned, bez atexit a destruktorů.
 * @param code Návratový kód procesu.
 */
static void mzfatal_die(int code)
{
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), (UINT)code);
    for (;;)
        Sleep(1000);
#else
    _exit(code);
#endif
}

/**
 * @brief Označí, že proces končí; druhý vstup (chyba v obsluze, jiné vlákno) proces rovnou ukončí.
 * @param code Návratový kód pro případ druhého vstupu.
 */
static void mzfatal_enter_dying(int code)
{
#if defined(__GNUC__) || defined(__clang__)
    if (__sync_lock_test_and_set(&s_dying, 1))
        mzfatal_die(code);
#else
    if (s_dying)
        mzfatal_die(code);
    s_dying = 1;
#endif
}

/**
 * @brief Obsluha SIGABRT: zapíše záznam kind=abort a ukončí proces kódem MZFATAL_EXIT_ABORT.
 * @param sig Číslo signálu (nepoužito).
 */
static void mzfatal_on_abort(int sig)
{
    (void)sig;
    mzfatal_enter_dying(MZFATAL_EXIT_ABORT);
    st_MZFATAL_LINE l;
    line_begin(&l, "abort");
    line_emit(&l, true);
    mzfatal_die(MZFATAL_EXIT_ABORT);
}

#ifdef _WIN32

/**
 * @brief Filtr neošetřené výjimky: zapíše záznam kind=crash a ukončí proces kódem MZFATAL_EXIT_CRASH.
 * @param info Popis výjimky od systému.
 * @return Nevrací se (proces končí); formálně EXCEPTION_EXECUTE_HANDLER.
 */
static LONG WINAPI mzfatal_on_exception(EXCEPTION_POINTERS *info)
{
    mzfatal_enter_dying(MZFATAL_EXIT_CRASH);
    st_MZFATAL_LINE l;
    line_begin(&l, "crash");
    if (info && info->ExceptionRecord)
    {
        line_puts(&l, " code=");
        line_putx(&l, (unsigned long long)info->ExceptionRecord->ExceptionCode);
        line_puts(&l, " addr=");
        line_putx(&l, (unsigned long long)(uintptr_t)info->ExceptionRecord->ExceptionAddress);
    }
    line_emit(&l, true);
    mzfatal_die(MZFATAL_EXIT_CRASH);
    return EXCEPTION_EXECUTE_HANDLER;
}

#else /* !_WIN32 */

/**
 * @brief Obsluha SIGSEGV, SIGFPE, SIGILL a SIGBUS: záznam kind=crash a konec kódem MZFATAL_EXIT_CRASH.
 * @param sig  Číslo signálu (do záznamu jako code).
 * @param info Podrobnosti signálu; si_addr jde do záznamu jako addr.
 * @param ctx  Kontext (nepoužito).
 */
static void mzfatal_on_crash(int sig, siginfo_t *info, void *ctx)
{
    (void)ctx;
    mzfatal_enter_dying(MZFATAL_EXIT_CRASH);
    st_MZFATAL_LINE l;
    line_begin(&l, "crash");
    line_puts(&l, " code=");
    line_putx(&l, (unsigned long long)sig);
    line_puts(&l, " addr=");
    line_putx(&l, (unsigned long long)(uintptr_t)(info ? info->si_addr : NULL));
    line_emit(&l, true);
    mzfatal_die(MZFATAL_EXIT_CRASH);
}

#endif /* _WIN32 */

void mzfatal_enable(const char *program_tag, const char *log_path)
{
    if (program_tag)
    {
        strncpy(s_tag, program_tag, MZFATAL_TAG_MAX - 1);
        s_tag[MZFATAL_TAG_MAX - 1] = '\0';
        /* mezera by rozbila rozbor záznamu na dvojice klíč=hodnota */
        for (char *p = s_tag; *p; p++)
        {
            if ((*p == ' ') || (*p == '\t') || (*p == '\n') || (*p == '\r'))
                *p = '_';
        }
    }

#ifdef _WIN32
    if (log_path && (s_log == INVALID_HANDLE_VALUE))
    {
        s_log = CreateFileA(log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (s_log == INVALID_HANDLE_VALUE)
            fprintf(stderr, "mzfatal: cannot open log file '%s' (error %lu)\n", log_path,
                    (unsigned long)GetLastError());
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_error_mode(_OUT_TO_STDERR);
#if defined(_UCRT) || defined(_MSC_VER)
    /* Jen UCRT a MSVC: msvcrt.dll (MSYS2 MINGW64) funkci neexportuje, hlavičky
     * mingw-w64 ji přesto deklarují a link by selhal (undefined reference
     * to __imp__set_abort_behavior). S msvcrt.dll jde abort() dál přes
     * obsluhu SIGABRT níže. */
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    signal(SIGABRT, mzfatal_on_abort);
    SetUnhandledExceptionFilter(mzfatal_on_exception);
#else
    if (log_path && (s_log < 0))
    {
        s_log = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (s_log < 0)
            fprintf(stderr, "mzfatal: cannot open log file '%s'\n", log_path);
    }
    signal(SIGABRT, mzfatal_on_abort);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = mzfatal_on_crash;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
#endif

    s_enabled = 1;
}

bool mzfatal_is_enabled(void)
{
    return s_enabled != 0;
}

void mzfatal_report(const char *kind, const char *expr, const char *file, int line)
{
    bool enabled = (s_enabled != 0);
    if (enabled)
        mzfatal_enter_dying(MZFATAL_EXIT_ASSERT);

    st_MZFATAL_LINE l;
    line_begin(&l, kind ? kind : "assert");
    if (file)
    {
        line_puts(&l, " file=");
        line_puts(&l, file);
        line_puts(&l, " line=");
        line_putu(&l, (unsigned long long)((line > 0) ? line : 0));
    }
    if (expr)
    {
        line_puts(&l, " expr=");
        line_puts(&l, expr);
    }
    line_emit(&l, enabled);

    if (enabled)
        mzfatal_die(MZFATAL_EXIT_ASSERT);
}

void mzfatal_imgui_assert(const char *expr, const char *file, int line)
{
    if (s_enabled)
    {
        mzfatal_report("assert", expr, file, line);
        return;
    }
#ifdef _WIN32
    /* totéž, co dělá makro assert() z <assert.h> toolchainu */
    _assert(expr, file, (unsigned)line);
#else
    fprintf(stderr, "Assertion failed: (%s), file %s, line %d\n", expr ? expr : "", file ? file : "", line);
    fflush(stderr);
    abort();
#endif
}

void mzfatal_set_message_capture(bool capture)
{
    s_capture_messages = capture ? 1 : 0;
}

bool mzfatal_message(const char *level, const char *text)
{
    if (!s_enabled || !s_capture_messages)
        return false;
    st_MZFATAL_LINE l;
    line_begin(&l, "message");
    line_puts(&l, " level=");
    line_puts(&l, level ? level : "info");
    line_puts(&l, " text=");
    line_puts(&l, text);
    line_emit(&l, true);
    return true;
}
