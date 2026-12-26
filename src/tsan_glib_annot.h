/**
 * @file tsan_glib_annot.h
 * @brief Anotace zámků GLib pro ThreadSanitizer.
 *
 * GLib v Linuxu staví GMutex, GCond a GRWLock přímo na futexu, mimo pthread.
 * ThreadSanitizer takové zámky nevidí a každý přístup, který chrání, hlásí
 * jako souběh. Hlavička proto v buildu s `-fsanitize=thread` obalí volání
 * zámků GLib anotacemi z `<sanitizer/tsan_interface.h>` a předání dat přes
 * GAsyncQueue a GThreadPool označí jako uspořádané (release při vložení,
 * acquire při vyjmutí).
 *
 * Hlavičku nikdo nevkládá ručně: CMake ji přidá volbou `-include` všem
 * překladovým jednotkám, když MZ_SANITIZE obsahuje `thread`. Mimo build
 * s ThreadSanitizerem je prázdná.
 *
 * Omezení:
 * - anotuje jen volání ze zdrojů emulátoru; zámky uvnitř GLib (hlavní smyčka,
 *   GThreadPool, g_once) a inline funkce z hlaviček GLib (GMutexLocker)
 *   zůstávají neanotované;
 * - makra nahrazují jména funkcí, takže adresu funkce (`&g_mutex_lock`)
 *   nejde vzít; kód emulátoru to nedělá.
 */

#ifndef TSAN_GLIB_ANNOT_H
#define TSAN_GLIB_ANNOT_H

#if defined(__SANITIZE_THREAD__) && defined(__has_include)
#if __has_include(<glib.h>) && __has_include(<sanitizer/tsan_interface.h>)

/* Hlavička jde před vše ostatní, i před feature makra jednotlivých zdrojů
 * (_XOPEN_SOURCE, _DEFAULT_SOURCE): systémové hlavičky se proto vkládají
 * s nejširší sadou deklarací, jinak by zdroji chyběl např. realpath(). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include <glib.h>
#include <sanitizer/tsan_interface.h>

/** @brief g_mutex_init() s oznámením vzniku zámku. */
static inline void mz_tsan_mutex_init ( GMutex *m ) {
    g_mutex_init ( m );
    __tsan_mutex_create ( m, 0 );
}

/** @brief g_mutex_clear() s oznámením zániku zámku. */
static inline void mz_tsan_mutex_clear ( GMutex *m ) {
    __tsan_mutex_destroy ( m, 0 );
    g_mutex_clear ( m );
}

/** @brief g_mutex_lock() s anotací zamčení. */
static inline void mz_tsan_mutex_lock ( GMutex *m ) {
    __tsan_mutex_pre_lock ( m, 0 );
    g_mutex_lock ( m );
    __tsan_mutex_post_lock ( m, 0, 0 );
}

/** @brief g_mutex_trylock() s anotací pokusu o zamčení. @return Jako g_mutex_trylock(). */
static inline gboolean mz_tsan_mutex_trylock ( GMutex *m ) {
    __tsan_mutex_pre_lock ( m, __tsan_mutex_try_lock );
    gboolean ok = g_mutex_trylock ( m );
    __tsan_mutex_post_lock ( m, ok ? __tsan_mutex_try_lock : ( __tsan_mutex_try_lock | __tsan_mutex_try_lock_failed ), 0 );
    return ok;
}

/** @brief g_mutex_unlock() s anotací odemčení. */
static inline void mz_tsan_mutex_unlock ( GMutex *m ) {
    __tsan_mutex_pre_unlock ( m, 0 );
    g_mutex_unlock ( m );
    __tsan_mutex_post_unlock ( m, 0 );
}

/** @brief g_cond_wait(): čekání zámek uvolní a před návratem znovu zamkne. */
static inline void mz_tsan_cond_wait ( GCond *c, GMutex *m ) {
    __tsan_mutex_pre_unlock ( m, 0 );
    __tsan_mutex_post_unlock ( m, 0 );
    g_cond_wait ( c, m );
    __tsan_mutex_pre_lock ( m, 0 );
    __tsan_mutex_post_lock ( m, 0, 0 );
}

/** @brief g_cond_wait_until() s anotací jako mz_tsan_cond_wait(). @return Jako g_cond_wait_until(). */
static inline gboolean mz_tsan_cond_wait_until ( GCond *c, GMutex *m, gint64 end_time ) {
    __tsan_mutex_pre_unlock ( m, 0 );
    __tsan_mutex_post_unlock ( m, 0 );
    gboolean r = g_cond_wait_until ( c, m, end_time );
    __tsan_mutex_pre_lock ( m, 0 );
    __tsan_mutex_post_lock ( m, 0, 0 );
    return r;
}

/** @brief g_rw_lock_writer_lock() s anotací. */
static inline void mz_tsan_rw_writer_lock ( GRWLock *l ) {
    __tsan_mutex_pre_lock ( l, 0 );
    g_rw_lock_writer_lock ( l );
    __tsan_mutex_post_lock ( l, 0, 0 );
}

/** @brief g_rw_lock_writer_unlock() s anotací. */
static inline void mz_tsan_rw_writer_unlock ( GRWLock *l ) {
    __tsan_mutex_pre_unlock ( l, 0 );
    g_rw_lock_writer_unlock ( l );
    __tsan_mutex_post_unlock ( l, 0 );
}

/** @brief g_rw_lock_reader_lock() s anotací sdíleného zamčení. */
static inline void mz_tsan_rw_reader_lock ( GRWLock *l ) {
    __tsan_mutex_pre_lock ( l, __tsan_mutex_read_lock );
    g_rw_lock_reader_lock ( l );
    __tsan_mutex_post_lock ( l, __tsan_mutex_read_lock, 0 );
}

/** @brief g_rw_lock_reader_unlock() s anotací sdíleného odemčení. */
static inline void mz_tsan_rw_reader_unlock ( GRWLock *l ) {
    __tsan_mutex_pre_unlock ( l, __tsan_mutex_read_lock );
    g_rw_lock_reader_unlock ( l );
    __tsan_mutex_post_unlock ( l, __tsan_mutex_read_lock );
}

/** @brief g_async_queue_push(): vše před vložením předchází vyjmutí. */
static inline void mz_tsan_async_queue_push ( GAsyncQueue *q, gpointer data ) {
    __tsan_release ( q );
    g_async_queue_push ( q, data );
}

/** @brief g_async_queue_pop() s návazností na vložení. @return Jako g_async_queue_pop(). */
static inline gpointer mz_tsan_async_queue_pop ( GAsyncQueue *q ) {
    gpointer p = g_async_queue_pop ( q );
    __tsan_acquire ( q );
    return p;
}

/** @brief g_async_queue_try_pop() s návazností na vložení. @return Jako g_async_queue_try_pop(). */
static inline gpointer mz_tsan_async_queue_try_pop ( GAsyncQueue *q ) {
    gpointer p = g_async_queue_try_pop ( q );
    __tsan_acquire ( q );
    return p;
}

/**
 * @brief Funkce pracovního vlákna poolu založeného v této překladové jednotce.
 *
 * Jedna na překladovou jednotku: emulátor zakládá jediný GThreadPool
 * (dispatch_runner.c). Druhý pool ve stejném souboru by první přepsal.
 */
static GFunc mz_tsan_pool_func __attribute__ ( ( unused ) );

/** @brief Trampolína poolu: převezme návaznost od g_thread_pool_push() a zavolá původní funkci. */
static void __attribute__ ( ( unused ) ) mz_tsan_pool_trampoline ( gpointer data, gpointer user_data ) {
    __tsan_acquire ( data );
    mz_tsan_pool_func ( data, user_data );
}

/** @brief g_thread_pool_new() s trampolínou. @return Jako g_thread_pool_new(). */
static inline GThreadPool* mz_tsan_thread_pool_new ( GFunc func, gpointer user_data, gint max_threads, gboolean exclusive, GError **error ) {
    mz_tsan_pool_func = func;
    return g_thread_pool_new ( mz_tsan_pool_trampoline, user_data, max_threads, exclusive, error );
}

/** @brief g_thread_pool_push(): vše před předáním úlohy předchází jejímu zpracování. @return Jako g_thread_pool_push(). */
static inline gboolean mz_tsan_thread_pool_push ( GThreadPool *pool, gpointer data, GError **error ) {
    __tsan_release ( data );
    return g_thread_pool_push ( pool, data, error );
}

#define g_thread_pool_new(f, u, n, e, err)  mz_tsan_thread_pool_new ( f, u, n, e, err )
#define g_thread_pool_push(p, d, err)       mz_tsan_thread_pool_push ( p, d, err )
#define g_mutex_init(m)             mz_tsan_mutex_init ( m )
#define g_mutex_clear(m)            mz_tsan_mutex_clear ( m )
#define g_mutex_lock(m)             mz_tsan_mutex_lock ( m )
#define g_mutex_trylock(m)          mz_tsan_mutex_trylock ( m )
#define g_mutex_unlock(m)           mz_tsan_mutex_unlock ( m )
#define g_cond_wait(c, m)           mz_tsan_cond_wait ( c, m )
#define g_cond_wait_until(c, m, t)  mz_tsan_cond_wait_until ( c, m, t )
#define g_rw_lock_writer_lock(l)    mz_tsan_rw_writer_lock ( l )
#define g_rw_lock_writer_unlock(l)  mz_tsan_rw_writer_unlock ( l )
#define g_rw_lock_reader_lock(l)    mz_tsan_rw_reader_lock ( l )
#define g_rw_lock_reader_unlock(l)  mz_tsan_rw_reader_unlock ( l )
#define g_async_queue_push(q, d)    mz_tsan_async_queue_push ( q, d )
#define g_async_queue_pop(q)        mz_tsan_async_queue_pop ( q )
#define g_async_queue_try_pop(q)    mz_tsan_async_queue_try_pop ( q )

#endif /* __has_include */
#endif /* __SANITIZE_THREAD__ */

#endif /* TSAN_GLIB_ANNOT_H */
