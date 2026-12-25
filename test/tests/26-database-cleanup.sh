#!/usr/bin/env bash
TEST_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${TEST_DIR}/../lib/test-utils.sh"

log_suite "Suite 26 - Nettoyage SQL détaché"

TEST_BINARY=$(mktemp "${TMPDIR:-/tmp}/abls-cleanup-test.XXXXXX")
trap 'rm -f "${TEST_BINARY}"; test_run_cleanup_state' EXIT

_test_start
if gcc -g -ffunction-sections -fdata-sections -Wno-discarded-qualifiers \
    -I"${TEST_DIR}/../../Include" \
    $(pkg-config --cflags abls-libs libsoup-3.0 json-glib-1.0 libmemcached libmosquitto openssl libjwt) \
    $(mariadb_config --cflags) \
    "${TEST_DIR}/../../database.c" "${TEST_DIR}/../database-cleanup.c" \
    -Wl,--gc-sections -Wl,--wrap=Run_thread_detached -Wl,--wrap=mysql_query \
    -Wl,--wrap=mysql_store_result -Wl,--wrap=mysql_num_rows -Wl,--wrap=mysql_fetch_row -Wl,--wrap=mysql_free_result \
    $(pkg-config --libs abls-libs libsoup-3.0 json-glib-1.0) $(mariadb_config --libs) -o "${TEST_BINARY}" &&
    timeout 15s "${TEST_BINARY}"; then
    _test_pass "Nettoyage unique, échec de démarrage et arrêt synchronisé"
else
    _test_fail "Nettoyage SQL détaché" "Échec de compilation ou du test"
fi

print_suite_summary "Suite 26 - Nettoyage SQL détaché"
[[ ${TESTS_FAILED} -eq 0 ]]
