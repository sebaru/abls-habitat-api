#!/usr/bin/env bash
# =============================================================================
# 13-gpiod.sh - Tests des endpoints GPIOd
# =============================================================================
# Endpoints testés: GET /gpiod/list, POST /gpiod/set, POST /gpiod/set/io
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"
source "${SCRIPT_DIR}/../lib/mqtt-test-utils.sh"

log_suite "Suite 13 - GPIOd"

ADMIN_TOKEN=$(make_admin_token)
READONLY_TOKEN=$(make_readonly_token)

trap 'mqtt_capture_cleanup; test_run_cleanup_state' EXIT
GPIO_SERVER=$(db_domain_query "SELECT s.agent_tech_id FROM agent_server s JOIN agent_gpiod a USING (server_uuid) WHERE a.agent_tech_id='TEST_GPIOD';")
GPIO_SERVER_UUID=$(db_domain_query "SELECT server_uuid FROM agent_gpiod WHERE agent_tech_id='TEST_GPIOD';")
if [[ -z "${GPIO_SERVER}" || -z "${GPIO_SERVER_UUID}" ]] || \
   ! command -v mosquitto_sub >/dev/null || ! command -v stdbuf >/dev/null; then
    _test_start
    _test_fail "Préparation MQTT GPIOD" "Serveur ou outils MQTT introuvables"
    print_suite_summary "Suite 13 - GPIOd"
    exit 1
fi
GPIO_RESTART=$(mqtt_expected_command "${GPIO_SERVER}" RESTART TEST_GPIOD gpiod "${GPIO_SERVER_UUID}")

# =============================================================================
# GPIOd
# =============================================================================

log_info "Test: GET /gpiod/list?classe=IO"
RESPONSE=$(api_call GET "/gpiod/list?classe=IO" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /gpiod/list → HTTP 200"

GPIO_FOUND=$(echo "${RESPONSE}" | jq -r '.IO[] | select(.agent_tech_id == "TEST_GPIOD") | .agent_tech_id' 2>/dev/null | head -1)
_test_start
if [[ "${GPIO_FOUND}" == "TEST_GPIOD" ]]; then
    _test_pass "GET /gpiod/list contient TEST_GPIOD"
else
    _test_fail "GET /gpiod/list ne contient pas TEST_GPIOD" "${RESPONSE}"
fi

GPIOD_DB=$(db_domain_query "SELECT COUNT(*) FROM agent_gpiod_IO;")
GPIOD_API=$(echo "${RESPONSE}" | jq '.IO | length' 2>/dev/null)
_test_start
if [[ "${GPIOD_API}" == "${GPIOD_DB}" ]]; then
    _test_pass "GET /gpiod/list nombre cohérent avec BD (${GPIOD_DB})"
else
    _test_fail "GET /gpiod/list nombre incohérent" "API=${GPIOD_API}, BD=${GPIOD_DB}"
fi

log_info "Test: GET /gpiod/list - classe inconnue"
RESPONSE=$(api_call GET "/gpiod/list?classe=FOO" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 400 "GET /gpiod/list classe inconnue → HTTP 400"

log_info "Test: GET /gpiod/list - readonly (accès insuffisant)"
RESPONSE=$(api_call GET "/gpiod/list?classe=IO" "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 403 "GET /gpiod/list readonly → HTTP 403"

# POST /gpiod/set
log_info "Test: POST /gpiod/set - modification description"
RESPONSE=$(api_call POST /gpiod/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"server_uuid":"'"${TEST_AGENT_UUID}"'","agent_tech_id":"TEST_GPIOD","description":"GPIO modifié"}')

assert_http_status 200 "POST /gpiod/set → HTTP 200"

GPIO_DESC=$(db_domain_query "SELECT description FROM agent_gpiod WHERE agent_tech_id='TEST_GPIOD' LIMIT 1;")
_test_start
if [[ "${GPIO_DESC}" == "GPIO modifié" ]]; then
    _test_pass "POST /gpiod/set description mise à jour en BD"
else
    _test_fail "POST /gpiod/set description non mise à jour en BD" "BD='${GPIO_DESC}'"
fi

api_call POST /gpiod/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"server_uuid":"'"${TEST_AGENT_UUID}"'","agent_tech_id":"TEST_GPIOD","description":"GPIO de test"}' >/dev/null

log_info "Test: POST /gpiod/set - readonly (accès insuffisant)"
RESPONSE=$(api_call POST /gpiod/set "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"server_uuid":"'"${TEST_AGENT_UUID}"'","agent_tech_id":"TEST_GPIOD","description":"Tentative"}')
assert_http_status 403 "POST /gpiod/set readonly → HTTP 403"

# POST /gpiod/set/io
log_info "Test: POST /gpiod/set/io - modification libellé GPIO_01"
GPIO_IO_ID=$(db_domain_query "SELECT gpiod_io_id FROM agent_gpiod_IO WHERE agent_tech_id='TEST_GPIOD' AND agent_acronyme='GPIO_01' LIMIT 1;")
mqtt_capture_start TEST_GPIOD || { print_suite_summary "Suite 13 - GPIOd"; exit 1; }
RESPONSE=$(api_call POST /gpiod/set/io "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"gpiod_io_id":'"${GPIO_IO_ID:-0}"',"mode_inout":0,"mode_activelow":false,"description":"GPIO IO modifié"}')

assert_http_status 200 "POST /gpiod/set/io → HTTP 200"
mqtt_capture_assert "/gpiod/set/io publie RESTART au serveur propriétaire" "[${GPIO_RESTART}]"

GPIO_IO_LIB=$(db_domain_query "SELECT description FROM agent_gpiod_IO WHERE agent_tech_id='TEST_GPIOD' AND agent_acronyme='GPIO_01' LIMIT 1;")
_test_start
if [[ "${GPIO_IO_LIB}" == "GPIO IO modifié" ]]; then
    _test_pass "POST /gpiod/set/io libellé mis à jour en BD"
else
    _test_fail "POST /gpiod/set/io libellé non mis à jour en BD" "BD='${GPIO_IO_LIB}'"
fi
db_domain_query "UPDATE agent_gpiod_IO SET description='GPIO test 01' WHERE agent_tech_id='TEST_GPIOD' AND agent_acronyme='GPIO_01';" >/dev/null 2>&1 || true

print_suite_summary "Suite 13 - GPIOd"
[[ ${TESTS_FAILED} -eq 0 ]]
