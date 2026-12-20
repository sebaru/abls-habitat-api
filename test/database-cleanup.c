#include "Http.h"

static GMutex test_mutex;
static GCond test_cond;
static gboolean query_started;
static gboolean release_query;
static gboolean fail_start;
static gboolean stop_started;
static gint starts;
static gint stop_finished;
static gint queries;
static my_ulonglong result_rows;
static MYSQL_RES test_result;
struct GLOBAL Global;

gboolean __real_Run_thread_detached ( const gchar *name, GThreadFunc func, gpointer data );

gboolean __wrap_Run_thread_detached ( const gchar *name, GThreadFunc func, gpointer data )
  { g_atomic_int_inc ( &starts );
    if (fail_start) return(FALSE);
    return __real_Run_thread_detached ( name, func, data );
  }

int __wrap_mysql_query ( MYSQL *mysql, const char *query )
  { (void)mysql; (void)query;
    g_mutex_lock ( &test_mutex );
    queries++;
    query_started = TRUE;
    g_cond_signal ( &test_cond );
    while (!release_query) g_cond_wait ( &test_cond, &test_mutex );
    g_mutex_unlock ( &test_mutex );
    return(0);
  }
MYSQL_RES *__wrap_mysql_store_result ( MYSQL *mysql )
  { (void)mysql; return(&test_result); }
/* Simule une fournée pleine sans exécuter de requêtes cleanup individuelles. */
my_ulonglong __wrap_mysql_num_rows ( MYSQL_RES *result )
  { (void)result; return(result_rows); }
MYSQL_ROW __wrap_mysql_fetch_row ( MYSQL_RES *result )
  { (void)result; return(NULL); }
void __wrap_mysql_free_result ( MYSQL_RES *result )
  { (void)result; }

gboolean MEMCACHE_Build_key ( struct DOMAIN *domain, gchar *query, gchar *key, gsize size )
  { (void)domain; (void)query; (void)key; (void)size; g_assert_not_reached(); }
gchar *MEMCACHE_Get ( struct DOMAIN *domain, gchar *key )
  { (void)domain; (void)key; g_assert_not_reached(); }
void MEMCACHE_Set ( struct DOMAIN *domain, gchar *key, gchar *value, gint retention )
  { (void)domain; (void)key; (void)value; (void)retention; g_assert_not_reached(); }

static gpointer stop_cleanup ( gpointer data )
  { g_mutex_lock ( &test_mutex );
    stop_started = TRUE;
    g_cond_broadcast ( &test_cond );
    g_mutex_unlock ( &test_mutex );
    DB_Cleanup_stop ( data );
    g_atomic_int_set ( &stop_finished, TRUE );
    return(NULL);
  }

int main ( void )
  { struct DOMAIN domain = {0};
    MYSQL test_mysql = {0};
    domain.uuid = "test";
    domain.db_slot[0].db_mysql = &test_mysql;
    g_mutex_init ( &domain.db_slot[0].db_mutex );
    g_mutex_init ( &domain.database_cleanup_mutex );
    g_cond_init ( &domain.database_cleanup_cond );
    g_atomic_int_set ( &Global.Keep_running, TRUE );

    DB_Cleanup ( "master", &domain, NULL );
    g_assert_cmpint ( starts, ==, 0 );

    fail_start = TRUE;
    DB_Cleanup ( "test", &domain, NULL );
    g_assert_false ( domain.database_cleanup_running );
    fail_start = FALSE;

    release_query = TRUE;
    for (gint i = 0; i < 20; i++)
     { DB_Cleanup ( "test", &domain, NULL );
       g_mutex_lock ( &domain.database_cleanup_mutex );
       while (domain.database_cleanup_running)
        { g_assert_true ( g_cond_wait_until ( &domain.database_cleanup_cond, &domain.database_cleanup_mutex,
                                              g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND ) ); }
       g_mutex_unlock ( &domain.database_cleanup_mutex );
     }
    g_assert_cmpint ( queries, ==, 20 );
    g_mutex_lock ( &test_mutex );
    query_started = FALSE;
    release_query = FALSE;
    result_rows = 100;
    g_mutex_unlock ( &test_mutex );

    DB_Cleanup ( "test", &domain, NULL );
    g_mutex_lock ( &test_mutex );
    while (!query_started)
     { g_assert_true ( g_cond_wait_until ( &test_cond, &test_mutex, g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND ) ); }
    g_mutex_unlock ( &test_mutex );

    DB_Cleanup ( "test", &domain, NULL );
    g_assert_cmpint ( g_atomic_int_get ( &starts ), ==, 22 );
    g_atomic_int_set ( &Global.Keep_running, FALSE );
    GThread *stopper = g_thread_new ( "stop-test", stop_cleanup, &domain );
    g_mutex_lock ( &test_mutex );
    while (!stop_started)
     { g_assert_true ( g_cond_wait_until ( &test_cond, &test_mutex, g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND ) ); }
    g_mutex_unlock ( &test_mutex );
    g_assert_false ( g_atomic_int_get ( &stop_finished ) );

    g_mutex_lock ( &test_mutex );
    release_query = TRUE;
    g_cond_signal ( &test_cond );
    g_mutex_unlock ( &test_mutex );
    g_thread_join ( stopper );
    g_assert_true ( g_atomic_int_get ( &stop_finished ) );
    g_assert_cmpint ( queries, ==, 21 );
    g_assert_false ( domain.database_cleanup_running );
    DB_Cleanup ( "test", &domain, NULL );
    g_assert_cmpint ( g_atomic_int_get ( &starts ), ==, 22 );

    g_cond_clear ( &domain.database_cleanup_cond );
    g_mutex_clear ( &domain.database_cleanup_mutex );
    g_mutex_clear ( &domain.db_slot[0].db_mutex );
    g_cond_clear ( &test_cond );
    g_mutex_clear ( &test_mutex );
    return(0);
  }
