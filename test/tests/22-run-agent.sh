#!/usr/bin/env bash
# =============================================================================
# 22-run-agent.sh - Tests des endpoints /run/* (authentification agent HMAC)
# =============================================================================
# Endpoints testés:
#   Sécurité : signature invalide → 403, domaine manquant → 400
#   GET  : /run/users/wanna_be_notified, /run/dls/load, /run/dls/plugins,
#          /run/mapping/list, /run/horloges
#   POST : /run/agent/config, /run/mapping/search_txt,
#           /run/user/can_send_txt_cde, /run/modbus/add/io,
#           /run/phidget/add/io, /run/gpiod/add/io,
#           /run/agent/add/{di,ci,do,ai,ao,mono,bi,watchdog,horloge},
#           /run/horloge/add, /run/horloge/add/tick, /run/horloge/del/tick,
#           /run/mnemos/save
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 22 - Endpoints /run/* (Agent HMAC)"

ADMIN_TOKEN=$(make_admin_token)
READONLY_TOKEN=$(make_readonly_token)
# L'agent DLS SYS est normalement créé par Server_load du master; on le crée directement ici.
db_domain_query "INSERT IGNORE INTO agent_dls (server_uuid, agent_tech_id) VALUES ('${TEST_AGENT_UUID}', 'SYS');" >/dev/null
DLS_CONFIG='{"agent_classe":"dls","version":"test-dls","start_time":1}'
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" "${DLS_CONFIG}")
assert_http_status 200 "DLS agent configuration loaded"
assert_json_field "${RESPONSE}" "audio_tech_id" "MIGRATED_AUDIO" "DLS audio_tech_id from domain"
assert_json_field "${RESPONSE}" "log_level" "6" "DLS runtime log level independent from compilation debug"
assert_json_field "${RESPONSE}" "agent_tech_id" "SYS" "DLS identity loaded"
assert_db_field "agent_dls" "version" "test-dls" "DLS startup version saved" "agent_tech_id='SYS'"

PHIDGET_FACILITY_CONFIG='{"agent_classe":"phidget","version":"test","start_time":1}'
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" TEST_PHIDGET "${TEST_DOMAIN_SECRET}" "${PHIDGET_FACILITY_CONFIG}")
assert_http_status 200 "Phidget configuration loads without facility selections"
assert_json_field "${RESPONSE}" "log_facilities" "[]" "No debug facilities selected after migration"
db_domain_query "INSERT INTO agent_log_facilities (agent_tech_id, log_facility_id) SELECT 'TEST_PHIDGET', log_facility_id FROM log_facilities WHERE log_facility IN ('http', 'mqtt_api');" >/dev/null
db_domain_query "INSERT INTO agent_log_facilities (agent_tech_id, log_facility_id) SELECT 'TEST_MODBUS', log_facility_id FROM log_facilities WHERE log_facility='plugin';" >/dev/null
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" TEST_PHIDGET "${TEST_DOMAIN_SECRET}" "${PHIDGET_FACILITY_CONFIG}")
assert_http_status 200 "Phidget configuration loads numeric facility selections"
_test_start
if echo "${RESPONSE}" | jq -e '.log_facilities == [{"log_facility":"http"},{"log_facility":"mqtt_api"}] and .nbr_log_facilities == 2' >/dev/null 2>&1; then
    _test_pass "Phidget configuration preserves facility names and excludes other agent selections"
else
    _test_fail "Incorrect Phidget facility configuration" "${RESPONSE}"
fi
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" TEST_MODBUS "${TEST_DOMAIN_SECRET}" \
    '{"agent_classe":"modbus","version":"test","start_time":1}')
assert_http_status 200 "Modbus configuration loads facility selections"
_test_start
if echo "${RESPONSE}" | jq -e '.log_facilities == [{"log_facility":"plugin"}] and .nbr_log_facilities == 1' >/dev/null 2>&1; then
    _test_pass "Facility selections isolated per agent"
else
    _test_fail "Incorrect Modbus facility configuration" "${RESPONSE}"
fi
db_domain_query "DELETE FROM agent_log_facilities WHERE agent_tech_id IN ('TEST_PHIDGET', 'TEST_MODBUS');" >/dev/null
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" TEST_PHIDGET "${TEST_DOMAIN_SECRET}" "${PHIDGET_FACILITY_CONFIG}")
assert_http_status 200 "Phidget configuration loads after clearing facilities"
assert_json_field "${RESPONSE}" "log_facilities" "[]" "Empty facility selections return an empty array"

RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "00000000-0000-0000-0000-000000000000" SYS "${TEST_DOMAIN_SECRET}" "${DLS_CONFIG}")
assert_http_status 404 "DLS configuration refused on another server"
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" UNKNOWN_DLS "${TEST_DOMAIN_SECRET}" "${DLS_CONFIG}")
assert_http_status 404 "Unknown DLS identity refused"

RESPONSE=$(api_call GET "/agent/list?classe=dls" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "DLS agent list available"
assert_json_array_not_empty "${RESPONSE}" "agents" "DLS agent list populated"
RESPONSE=$(api_call POST /domain/set "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"domain_uuid":"'"${TEST_DOMAIN_UUID}"'","audio_tech_id":"OTHER_AUDIO"}')
assert_http_status 403 "DLS audio configuration protected"
RESPONSE=$(api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"domain_uuid":"'"${TEST_DOMAIN_UUID}"'","audio_tech_id":"edited_audio"}')
assert_http_status 200 "DLS audio configuration edited"
assert_master_db_field "domains" "audio_tech_id" "EDITED_AUDIO" "DLS audio normalized" "domain_uuid='${TEST_DOMAIN_UUID}'"
RESPONSE=$(api_call POST /agent/log_level "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"agent_tech_id":"SYS","log_level":7}')
assert_http_status 200 "DLS generic log level updated"
assert_db_field "agent_dls" "log_level" "7" "DLS runtime log level saved" "agent_tech_id='SYS'"
api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"domain_uuid":"'"${TEST_DOMAIN_UUID}"'","audio_tech_id":"MIGRATED_AUDIO"}' >/dev/null
api_call POST /agent/log_level "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"agent_tech_id":"SYS","log_level":6}' >/dev/null

# =============================================================================
# VALIDATION DE SÉCURITÉ
# =============================================================================

# TEST: Signature incorrecte → 403
log_info "Test: /run/agent/config - signature incorrecte (mauvais secret)"
RESPONSE=$(api_call_agent POST /run/agent/config \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "wrong-secret-xxx" \
    '{"start_time":1,"agent_hostname":"test-host","version":"0.0.0","branche":"test"}')
assert_http_status 403 "/run/agent/config mauvais secret → HTTP 403"

# TEST: X-ABLS-DOMAIN manquant → 400
log_info "Test: /run/agent/config - X-ABLS-DOMAIN manquant"
FULL_RESPONSE=$(curl -s --max-time 15 -w "\n__HTTP_CODE:%{http_code}" -X POST "${API_URL}/run/agent/config" \
    -H "Content-Type: application/json" \
    -H "Origin: abls-habitat.fr" \
    -H "X-ABLS-SERVER: ${TEST_AGENT_UUID}" \
    -H "X-ABLS-AGENT: ${TEST_AGENT_TECH_ID}" \
    -H "X-ABLS-TIMESTAMP: $(date +%s)" \
    -H "X-ABLS-SIGNATURE: invalide" \
    -d '{"start_time":1}' 2>/dev/null)
PARSED_RESPONSE=$(extract_http_response_parts "${FULL_RESPONSE}")
HTTP_CODE="$(echo "${PARSED_RESPONSE}" | sed -n '1p')"
HTTP_BODY="$(echo "${PARSED_RESPONSE}" | sed -n '2,$p')"
[[ -n "${HTTP_BODY}" ]] || HTTP_CODE="000"
set_last_http_result "${HTTP_CODE}" "${HTTP_BODY}" || {
    log_fail "Impossible d'enregistrer la réponse HTTP de /run/agent/config"
    exit 1
}
_test_start
if [[ "${HTTP_CODE}" == "400" ]]; then
    _test_pass "/run/* sans X-ABLS-DOMAIN → HTTP 400"
else
    _test_fail "/run/* sans X-ABLS-DOMAIN" "attendu: 400, reçu: ${HTTP_CODE}"
fi

# TEST: X-ABLS-SERVER manquant → 400 (le mode legacy agent_uuid seul n'est plus supporté)
log_info "Test: /run/agent/config - X-ABLS-SERVER manquant"
HTTP_CODE=$(curl -s -o /dev/null -w "%{http_code}" -X POST "${API_URL}/run/agent/config" \
    -H "Content-Type: application/json" \
    -H "Origin: abls-habitat.fr" \
    -H "X-ABLS-DOMAIN: ${TEST_DOMAIN_UUID}" \
    -H "X-ABLS-AGENT: ${TEST_AGENT_TECH_ID}" \
    -H "X-ABLS-TIMESTAMP: $(date +%s)" \
    -H "X-ABLS-SIGNATURE: invalide" \
    -d '{"start_time":1}' 2>/dev/null)
_test_start
if [[ "${HTTP_CODE}" == "400" ]]; then
    _test_pass "/run/* sans X-ABLS-SERVER → HTTP 400"
else
    _test_fail "/run/* sans X-ABLS-SERVER" "attendu: 400, reçu: ${HTTP_CODE}"
fi

# TEST: X-ABLS-DOMAIN et X-ABLS-SERVER doivent respecter le format UUID
log_info "Test: /run/agent/config - UUID invalides dans les headers"
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "not-a-uuid" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 400 "/run/* X-ABLS-DOMAIN invalide → HTTP 400"
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "${TEST_DOMAIN_UUID}" "not-a-uuid" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 400 "/run/* X-ABLS-SERVER invalide → HTTP 400"

# TEST: X-ABLS-AGENT doit être un tech_id valide (String_is_valid_tech_id: 1 à 32 caractères [A-Za-z0-9_])
log_info "Test: /run/* - X-ABLS-AGENT validé comme tech_id"
AGENT_ID_32=$(printf 'A%.0s' {1..32})
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${AGENT_ID_32}" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 200 "/run/* X-ABLS-AGENT de 32 caractères → HTTP 200"
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${AGENT_ID_32}A" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 400 "/run/* X-ABLS-AGENT de 33 caractères → HTTP 400"
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "BAD-AGENT" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 400 "/run/* X-ABLS-AGENT avec caractère interdit → HTTP 400"

EMPTY_AGENT_TS=$(date +%s)
EMPTY_AGENT_SIGNATURE=$(printf '%s%s%s%s' "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_DOMAIN_SECRET}" "${EMPTY_AGENT_TS}" \
    | openssl dgst -sha256 -binary | openssl enc -A -base64)
HTTP_CODE=$(curl -s -o /dev/null -w "%{http_code}" -X GET "${API_URL}/run/users/wanna_be_notified" \
    -H "Origin: abls-habitat.fr" \
    -H "X-ABLS-DOMAIN: ${TEST_DOMAIN_UUID}" \
    -H "X-ABLS-SERVER: ${TEST_AGENT_UUID}" \
    -H "X-ABLS-AGENT;" \
    -H "X-ABLS-TIMESTAMP: ${EMPTY_AGENT_TS}" \
    -H "X-ABLS-SIGNATURE: ${EMPTY_AGENT_SIGNATURE}" 2>/dev/null)
_test_start
if [[ "${HTTP_CODE}" == "400" ]]; then
    _test_pass "/run/* X-ABLS-AGENT vide (signature valide) → HTTP 400"
else
    _test_fail "/run/* X-ABLS-AGENT vide" "attendu: 400, reçu: ${HTTP_CODE}"
fi

# =============================================================================
# GET /run/users/wanna_be_notified
# =============================================================================
log_info "Test: GET /run/users/wanna_be_notified"
RESPONSE=$(api_call_agent GET /run/users/wanna_be_notified \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 200 "GET /run/users/wanna_be_notified → HTTP 200"

# =============================================================================
# GET /run/dls/load
# =============================================================================
log_info "Test: GET /run/dls/load?tech_id=TEST_DLS"
RESPONSE=$(api_call_agent GET "/run/dls/load?tech_id=TEST_DLS" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /run/dls/load → HTTP 200"
else
    _test_fail "GET /run/dls/load" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

RESPONSE=$(api_call_agent POST "/run/dls/load" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "POST /run/dls/load returns live metadata"
DLS_ABI=$(echo "${RESPONSE}" | jq -r '.dls_abi_version // empty')
_test_start
if [[ "${DLS_ABI}" =~ ^[1-9][0-9]*$ ]]; then
    _test_pass "DLS load returns a positive ABI"
else
    _test_fail "DLS load missing ABI" "${RESPONSE}"
    DLS_ABI=1
fi

RESPONSE=$(api_call_agent POST "/run/dls/compil" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" TEST_MODBUS "${TEST_DOMAIN_SECRET}" \
    "{\"tech_id\":\"TEST_DLS\",\"dls_abi_version\":${DLS_ABI}}")
assert_http_status 403 "Only a DLS agent can request regeneration"
RESPONSE=$(api_call_agent POST "/run/dls/compil" \
    "${TEST_DOMAIN_UUID}" "00000000-0000-0000-0000-000000000000" SYS "${TEST_DOMAIN_SECRET}" \
    "{\"tech_id\":\"TEST_DLS\",\"dls_abi_version\":${DLS_ABI}}")
assert_http_status 403 "DLS agent cannot request regeneration from another server"
RESPONSE=$(api_call_agent POST "/run/dls/compil" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" UNKNOWN_DLS "${TEST_DOMAIN_SECRET}" \
    "{\"tech_id\":\"TEST_DLS\",\"dls_abi_version\":${DLS_ABI}}")
assert_http_status 403 "Unknown DLS agent cannot request regeneration"
RESPONSE=$(api_call_agent POST "/run/dls/compil" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
    "{\"tech_id\":\"TEST_DLS\",\"dls_abi_version\":$((DLS_ABI + 1))}")
assert_http_status 409 "Incompatible DLS ABI cannot request regeneration"
RESPONSE=$(api_call_agent POST "/run/dls/compil" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
    "{\"tech_id\":\"NO_SUCH_DLS\",\"dls_abi_version\":${DLS_ABI}}")
assert_http_status 404 "Unknown DLS cannot be regenerated"
# =============================================================================
# GET /run/horloges
# =============================================================================
log_info "Test: GET /run/horloges"
RESPONSE=$(api_call_agent GET /run/horloges \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /run/horloges → HTTP 200"
else
    _test_fail "GET /run/horloges" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/agent/start is not routed; preserve that contract explicitly
# =============================================================================
log_info "Test: POST /run/agent/start - route absente"
RESPONSE=$(api_call_agent POST /run/agent/start \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" '{}')
assert_http_status 404 "POST /run/agent/start absent du dispatch → HTTP 404"

# =============================================================================
# GET /run/mapping/list
# =============================================================================
log_info "Test: GET /run/mapping/list"
RESPONSE=$(api_call_agent GET /run/mapping/list \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" '')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /run/mapping/list → HTTP 200"
else
    _test_fail "GET /run/mapping/list" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/mapping/search_txt
# =============================================================================
log_info "Test: POST /run/mapping/search_txt"
RESPONSE=$(api_call_agent POST /run/mapping/search_txt \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"agent_acronyme":"MOD_AI_01"}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/mapping/search_txt → HTTP 200"
else
    _test_fail "POST /run/mapping/search_txt" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/user/can_send_txt_cde
# =============================================================================
log_info "Test: POST /run/user/can_send_txt_cde"
RESPONSE=$(api_call_agent POST /run/user/can_send_txt_cde \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"xmpp":"test@example.com"}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/user/can_send_txt_cde → HTTP 200"
else
    _test_fail "POST /run/user/can_send_txt_cde" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/modbus/add/io - Ajouter des E/S Modbus détectées par l'agent
# =============================================================================
log_info "Test: POST /run/modbus/add/io"
RESPONSE=$(api_call_agent POST /run/modbus/add/io \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "TEST_MODBUS" "${TEST_DOMAIN_SECRET}" \
    '{"nbr_entree_ana":0,"nbr_entree_tor":0,"nbr_sortie_ana":0,"nbr_sortie_tor":0}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/modbus/add/io → HTTP 200"
else
    _test_fail "POST /run/modbus/add/io" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/phidget/add/io - Ajouter des E/S Phidget détectées par l'agent
# =============================================================================
log_info "Test: POST /run/phidget/add/io"
RESPONSE=$(api_call_agent POST /run/phidget/add/io \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "TEST_PHIDGET" "${TEST_DOMAIN_SECRET}" \
    '{"nbr_lignes":0}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/phidget/add/io → HTTP 200"
else
    _test_fail "POST /run/phidget/add/io" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/gpiod/add/io - Ajouter des GPIO détectées par l'agent
# =============================================================================
log_info "Test: POST /run/gpiod/add/io"
RESPONSE=$(api_call_agent POST /run/gpiod/add/io \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "TEST_GPIOD" "${TEST_DOMAIN_SECRET}" \
    '{"nbr_lignes":0}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/gpiod/add/io → HTTP 200"
else
    _test_fail "POST /run/gpiod/add/io" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/horloge/add - Créer une horloge
# =============================================================================
log_info "Test: POST /run/horloge/add"
RESPONSE=$(api_call_agent POST /run/horloge/add \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"tech_id":"TEST_DLS","acronyme":"HORLOGE_RUN_TEST","libelle":"Horloge run test"}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/horloge/add → HTTP 200"
else
    _test_fail "POST /run/horloge/add" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/horloge/add/tick - Ajouter une plage horaire
# =============================================================================
log_info "Test: POST /run/horloge/add/tick"
RESPONSE=$(api_call_agent POST /run/horloge/add/tick \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"tech_id":"TEST_DLS","acronyme":"HORLOGE_RUN_TEST","heure":8,"minute":0}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/horloge/add/tick → HTTP 200"
else
    _test_fail "POST /run/horloge/add/tick" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/horloge/del/tick - Supprimer une plage horaire
# =============================================================================
log_info "Test: POST /run/horloge/del/tick"
RESPONSE=$(api_call_agent POST /run/horloge/del/tick \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"tech_id":"TEST_DLS","acronyme":"HORLOGE_RUN_TEST"}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/horloge/del/tick → HTTP 200"
else
    _test_fail "POST /run/horloge/del/tick" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# Nettoyage horloge temporaire
db_domain_query "DELETE FROM mnemos_HORLOGE WHERE tech_id='TEST_DLS' AND acronyme='HORLOGE_RUN_TEST';" >/dev/null 2>&1 || true

# =============================================================================
# POST /run/mnemos/save - Sauvegarder des mnémos depuis un agent
# =============================================================================
log_info "Test: POST /run/mnemos/save - sauvegarde AI"
RESPONSE=$(api_call_agent POST /run/mnemos/save \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"mnemos_AI":[{"classe":"AI","tech_id":"TEST_DLS","acronyme":"TEST_AI","archivage":false}]}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /run/mnemos/save → HTTP 200"
else
    _test_fail "POST /run/mnemos/save" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# POST /run/mnemos/save - Etat MESSAGE / WATCHDOG, restitué par /run/dls/load
# =============================================================================
log_info "Test: POST /run/mnemos/save - sauvegarde MESSAGE et WATCHDOG"
db_domain_query "INSERT INTO mnemos_WATCHDOG (tech_id, acronyme, libelle, restant, etat) VALUES
  ('TEST_DLS','WD_RUN_ACTIF','Watchdog actif de test',1234,0), ('TEST_DLS','WD_RUN_ECHU','Watchdog échu de test',1234,1)
  ON DUPLICATE KEY UPDATE restant=1234, etat=VALUES(etat);" >/dev/null
RESPONSE=$(api_call_agent POST /run/mnemos/save \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"mnemos_MESSAGE":[{"tech_id":"TEST_DLS","acronyme":"TEST_MSG","etat":true,"libelle_converted":"Température 21.5 °C"}],
      "mnemos_WATCHDOG":[{"tech_id":"TEST_DLS","acronyme":"WD_RUN_ACTIF","restant":6000,"etat":true},
                         {"tech_id":"TEST_DLS","acronyme":"WD_RUN_ECHU","restant":0}]}')
assert_http_status 200 "POST /run/mnemos/save MESSAGE/WATCHDOG → HTTP 200"
assert_db_field "msgs" "etat" "1" "Etat du message sauvegardé" "tech_id='TEST_DLS' AND acronyme='TEST_MSG'"
assert_db_field "msgs" "libelle_converted" "Température 21.5 °C" "Libellé converti du message sauvegardé" \
    "tech_id='TEST_DLS' AND acronyme='TEST_MSG'"
assert_db_field "mnemos_WATCHDOG" "restant" "6000" "Décompte du watchdog actif sauvegardé" \
    "tech_id='TEST_DLS' AND acronyme='WD_RUN_ACTIF'"
assert_db_field "mnemos_WATCHDOG" "restant" "0" "Décompte du watchdog échu remis à zéro" \
    "tech_id='TEST_DLS' AND acronyme='WD_RUN_ECHU'"
assert_db_field "mnemos_WATCHDOG" "etat" "1" "Etat du watchdog actif sauvegardé" \
    "tech_id='TEST_DLS' AND acronyme='WD_RUN_ACTIF'"
assert_db_field "mnemos_WATCHDOG" "etat" "0" "Etat absent (ancien agent) remis à FALSE" \
    "tech_id='TEST_DLS' AND acronyme='WD_RUN_ECHU'"

log_info "Test: GET /run/dls/load - restitution de l'état MESSAGE et WATCHDOG"
RESPONSE=$(api_call_agent GET "/run/dls/load?tech_id=TEST_DLS" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" "")
assert_http_status 200 "GET /run/dls/load → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '
     ([.mnemos_MESSAGE[]  | select(.acronyme=="TEST_MSG")     | .etat]    == [true]) and
     ([.mnemos_MESSAGE[]  | select(.acronyme=="TEST_MSG")     | .libelle_converted] == ["Température 21.5 °C"]) and
     ([.mnemos_WATCHDOG[] | select(.acronyme=="WD_RUN_ACTIF") | .restant] == [6000]) and
     ([.mnemos_WATCHDOG[] | select(.acronyme=="WD_RUN_ACTIF") | .etat]    == [true]) and
     ([.mnemos_WATCHDOG[] | select(.acronyme=="WD_RUN_ECHU")  | .restant] == [0]) and
     ([.mnemos_WATCHDOG[] | select(.acronyme=="WD_RUN_ECHU")  | .etat]    == [false])' >/dev/null 2>&1; then
    _test_pass "GET /run/dls/load restitue etat des messages, restant et etat des watchdogs"
else
    _test_fail "GET /run/dls/load etat/restant incorrects" "${RESPONSE}"
fi

log_info "Test: POST /run/mnemos/save - MESSAGE sans libelle_converted (ancien agent DLS)"
RESPONSE=$(api_call_agent POST /run/mnemos/save \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" \
    '{"mnemos_MESSAGE":[{"tech_id":"TEST_DLS","acronyme":"TEST_MSG","etat":false}]}')
assert_http_status 200 "POST /run/mnemos/save MESSAGE sans libelle_converted → HTTP 200"
assert_db_field "msgs" "etat" "0" "Etat du message mis à jour sans libelle_converted" "tech_id='TEST_DLS' AND acronyme='TEST_MSG'"
assert_db_field "msgs" "libelle_converted" "Température 21.5 °C" "Libellé converti conservé si absent de la sauvegarde" \
    "tech_id='TEST_DLS' AND acronyme='TEST_MSG'"

db_domain_query "DELETE FROM mnemos_WATCHDOG WHERE tech_id='TEST_DLS' AND acronyme IN ('WD_RUN_ACTIF','WD_RUN_ECHU');" >/dev/null 2>&1 || true
db_domain_query "UPDATE msgs SET etat=0, libelle_converted='' WHERE tech_id='TEST_DLS' AND acronyme='TEST_MSG';" >/dev/null 2>&1 || true

# =============================================================================
# GET /run/dls/plugins
# =============================================================================
log_info "Test: GET /run/dls/plugins"
RESPONSE=$(api_call_agent GET /run/dls/plugins \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" '')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /run/dls/plugins → HTTP 200"
else
    _test_fail "GET /run/dls/plugins" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

for add_route in mono bi; do
    mnemo_class="${add_route^^}"
    mnemo_table="mnemos_${mnemo_class}"
    mnemo_acronyme="RUN_AGENT_TEST_${mnemo_class}"
    mnemo_where="tech_id='SYS' AND acronyme='${mnemo_acronyme}'"
    db_domain_query "DELETE FROM ${mnemo_table} WHERE ${mnemo_where};" >/dev/null

    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        "{\"agent_acronyme\":\"${mnemo_acronyme}\",\"description\":\"Agent ${mnemo_class} test\",\"agent_tech_id\":\"IGNORED_AGENT\"}")
    assert_http_status 200 "Create agent ${mnemo_class} without group or archive"
    assert_db_count "${mnemo_table}" 1 "Agent ${mnemo_class} created under authenticated identity" "${mnemo_where}"
    assert_db_count "${mnemo_table}" 0 "Payload identity ignored for ${mnemo_class}" "tech_id='IGNORED_AGENT' AND acronyme='${mnemo_acronyme}'"
    assert_db_field "${mnemo_table}" libelle "Agent ${mnemo_class} test" "Agent ${mnemo_class} description saved" "${mnemo_where}"
    assert_db_field "${mnemo_table}" used 1 "Agent ${mnemo_class} marked used" "${mnemo_where}"
    assert_db_field "${mnemo_table}" deletable 0 "Agent ${mnemo_class} not deletable" "${mnemo_where}"
    if [[ "${add_route}" == bi ]]; then
        assert_db_field "${mnemo_table}" groupe 0 "Agent BI group defaults to zero" "${mnemo_where}"
        db_domain_query "UPDATE ${mnemo_table} SET groupe=7 WHERE ${mnemo_where};" >/dev/null
    fi
    db_domain_query "UPDATE ${mnemo_table} SET etat=1, used=0 WHERE ${mnemo_where};" >/dev/null

    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        "{\"agent_acronyme\":\"${mnemo_acronyme}\",\"description\":\"Updated ${mnemo_class} test\",\"groupe\":9}")
    assert_http_status 200 "Repeated agent ${mnemo_class} creation succeeds"
    assert_db_count "${mnemo_table}" 1 "Repeated ${mnemo_class} creation does not duplicate" "${mnemo_where}"
    assert_db_field "${mnemo_table}" libelle "Updated ${mnemo_class} test" "Agent ${mnemo_class} description updated" "${mnemo_where}"
    assert_db_field "${mnemo_table}" etat 1 "Repeated ${mnemo_class} creation preserves state" "${mnemo_where}"
    assert_db_field "${mnemo_table}" used 1 "Repeated ${mnemo_class} creation marks used" "${mnemo_where}"
    if [[ "${add_route}" == bi ]]; then
        assert_db_field "${mnemo_table}" groupe 0 "Agent BI group forced to zero despite payload and previous group" "${mnemo_where}"
    fi
    assert_db_count mappings 0 "Agent ${mnemo_class} does not create mapping" "agent_tech_id='SYS' AND agent_acronyme='${mnemo_acronyme}'"

    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        '{"description":"Missing acronym"}')
    assert_http_status 400 "Agent ${mnemo_class} requires agent_acronyme"
    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        '{"agent_acronyme":123,"description":"Invalid acronym type"}')
    assert_http_status 400 "Agent ${mnemo_class} rejects non-string agent_acronyme"
    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        "{\"agent_acronyme\":\"${mnemo_acronyme}\"}")
    assert_http_status 400 "Agent ${mnemo_class} requires description"
    assert_db_field "${mnemo_table}" libelle "Updated ${mnemo_class} test" "Invalid ${mnemo_class} requests leave description unchanged" "${mnemo_where}"

    db_domain_query "DELETE FROM ${mnemo_table} WHERE ${mnemo_where};" >/dev/null
done

# TEST: agent_acronyme invalide rejeté en 400, sous l'identité authentifiée
log_info "Test: POST /run/agent/add/di - agent_acronyme avec simple quote rejeté"
QUOTE_ACRONYME="RUN_Q',agent_tech_id='HACK"
QUOTE_ACRONYME_SQL="RUN_Q'',agent_tech_id=''HACK"
QUOTE_CLEANUP="DELETE FROM mnemos_DI WHERE tech_id='SYS' AND acronyme='${QUOTE_ACRONYME_SQL}';
               DELETE FROM mappings WHERE agent_acronyme LIKE 'RUN\\_Q%';"
db_domain_query "${QUOTE_CLEANUP}" >/dev/null
RESPONSE=$(api_call_agent POST /run/agent/add/di \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
    "{\"agent_acronyme\":\"${QUOTE_ACRONYME}\",\"description\":\"Quote test\"}")
assert_http_status 400 "Agent DI avec simple quote dans l'acronyme → HTTP 400"
assert_db_count mnemos_DI 0 "Acronyme invalide: aucun mnemo DI créé" \
    "tech_id='SYS' AND acronyme LIKE 'RUN\\_Q%'"
assert_db_count mappings 0 "Acronyme invalide: aucun mapping créé" \
    "agent_acronyme LIKE 'RUN\\_Q%'"
assert_db_count mappings 0 "Acronyme sans effet sur l'agent_tech_id du mapping" "agent_tech_id='HACK'"
db_domain_query "${QUOTE_CLEANUP}" >/dev/null

for add_route in di ci do ai ao mono bi watchdog horloge; do
    RESPONSE=$(api_call_agent POST "/run/agent/add/${add_route}" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" '{}')
    assert_http_status 400 "POST /run/agent/add/${add_route} sans champs requis → HTTP 400"
done

DLS_ORIGINAL_SOURCE=$(db_domain_query "SELECT TO_BASE64(sourcecode) FROM dls WHERE tech_id='TEST_DLS';" | tr -d '\n')
db_domain_query "UPDATE dls SET sourcecode=CONCAT(sourcecode, CHAR(10),
    '#define TEST_REMAP_BUS <-> _BUS(tech_id=\"SYS\", commande=\"test\");') WHERE tech_id='TEST_DLS';" >/dev/null
DLS_COMPIL_BEFORE=$(db_domain_query "SELECT nbr_compil FROM dls WHERE tech_id='TEST_DLS';")
DLS_COMPIL_LOCK="RUN_DLS_COMPIL_$$"
DLS_LOCK_PID=""
DLS_HTTP_PID=""
DLS_RELOAD_PID=""
DLS_HTTP_OUTPUT=$(mktemp)
DLS_RELOAD_CAPTURE=$(mktemp)
db_domain_query "START TRANSACTION;
                 SELECT dls_id FROM dls WHERE tech_id='TEST_DLS' FOR UPDATE;
                 DO GET_LOCK('${DLS_COMPIL_LOCK}', 1); DO SLEEP(5);
                 COMMIT; DO RELEASE_LOCK('${DLS_COMPIL_LOCK}');" >/dev/null &
DLS_LOCK_PID=$!
DLS_LOCK_READY=false
for ((i=0; i<100; i++)); do
    if [[ "$(db_domain_query "SELECT IS_USED_LOCK('${DLS_COMPIL_LOCK}') IS NOT NULL;")" == "1" ]]; then
        DLS_LOCK_READY=true
        break
    fi
    sleep 0.1
done

if command -v mosquitto_sub >/dev/null 2>&1; then
    mosquitto_sub -h 127.0.0.1 -p "${MQTT_PORT:-11883}" \
        -t "${TEST_DOMAIN_UUID}/DLS/RELOAD/TEST_DLS" -C 1 -W 20 \
        >"${DLS_RELOAD_CAPTURE}" 2>/dev/null &
    DLS_RELOAD_PID=$!
    sleep 0.2
fi

(
    DLS_COMPIL_RESPONSE=$(api_call_agent POST "/run/dls/compil" \
        "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" \
        "{\"tech_id\":\"TEST_DLS\",\"dls_abi_version\":${DLS_ABI}}")
    refresh_last_http_code
    printf '%s\n%s\n' "${LAST_HTTP_CODE}" "${DLS_COMPIL_RESPONSE}" >"${DLS_HTTP_OUTPUT}"
) &
DLS_HTTP_PID=$!

for ((i=0; i<30; i++)); do
    [[ -s "${DLS_HTTP_OUTPUT}" ]] && break
    sleep 0.1
done
DLS_LOCK_STILL_HELD=$(db_domain_query "SELECT IS_USED_LOCK('${DLS_COMPIL_LOCK}') IS NOT NULL;")
DLS_COMPIL_HTTP_CODE=$(sed -n '1p' "${DLS_HTTP_OUTPUT}")
DLS_COMPIL_RESPONSE=$(sed -n '2p' "${DLS_HTTP_OUTPUT}")
_test_start
if [[ "${DLS_LOCK_READY}" == true && "${DLS_LOCK_STILL_HELD}" == "1" &&
      "${DLS_COMPIL_HTTP_CODE}" == "200" ]] &&
   echo "${DLS_COMPIL_RESPONSE}" | jq -e '.api_result == "DLS compilation queued"' >/dev/null 2>&1; then
    _test_pass "DLS agent compilation returns while the compiler is blocked on SQL"
else
    _test_fail "DLS agent compilation was not queued asynchronously" \
        "lock_ready=${DLS_LOCK_READY}, lock_held=${DLS_LOCK_STILL_HELD}, response=$(cat "${DLS_HTTP_OUTPUT}")"
fi

wait "${DLS_LOCK_PID}" 2>/dev/null
wait "${DLS_HTTP_PID}" 2>/dev/null
DLS_LOCK_PID=""
DLS_HTTP_PID=""
_test_start
if [[ "${DLS_COMPIL_HTTP_CODE}" == "200" ]]; then
    _test_pass "DLS agent compilation request accepted"
else
    _test_fail "DLS agent compilation request" "attendu: 200, reçu: ${DLS_COMPIL_HTTP_CODE}"
fi

DLS_POOL_IDLE=false
for ((i=0; i<150; i++)); do
    DLS_POOL_STATUS=$(curl -fsS --max-time 2 \
        -H "Authorization: Bearer ${ADMIN_TOKEN}" \
        -H "X-ABLS-DOMAIN: ${TEST_DOMAIN_UUID}" "${API_URL}/status" 2>/dev/null) || DLS_POOL_STATUS=""
    DLS_COMPIL_AFTER=$(db_domain_query "SELECT nbr_compil FROM dls WHERE tech_id='TEST_DLS';")
    if [[ "${DLS_COMPIL_AFTER}" -gt "${DLS_COMPIL_BEFORE}" ]] &&
       echo "${DLS_POOL_STATUS}" | jq -e '.dls_compil_pool_busy == 0 and .dls_compil_pool_queued == 0' >/dev/null 2>&1; then
        DLS_POOL_IDLE=true
        break
    fi
    sleep 0.1
done
if [[ -n "${DLS_RELOAD_PID}" ]]; then
    wait "${DLS_RELOAD_PID}" 2>/dev/null
fi
_test_start
if [[ "${DLS_POOL_IDLE}" == true ]]; then
    _test_pass "Queued DLS plugin compilation completed"
else
    _test_fail "Queued DLS plugin compilation did not complete" "status=${DLS_POOL_STATUS}"
fi
if [[ -n "${DLS_RELOAD_PID}" ]]; then
    _test_start
    if [[ -s "${DLS_RELOAD_CAPTURE}" ]] &&
       jq -e '.tech_id == "TEST_DLS"' "${DLS_RELOAD_CAPTURE}" >/dev/null 2>&1; then
        _test_pass "Successful agent compilation publishes DLS/RELOAD/TEST_DLS"
    else
        _test_fail "DLS reload message missing or unexpected" "$(cat "${DLS_RELOAD_CAPTURE}")"
    fi
fi
rm -f -- "${DLS_HTTP_OUTPUT}" "${DLS_RELOAD_CAPTURE}"

RESPONSE=$(api_call_agent POST "/run/dls/load" \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "Compiled DLS metadata is available"
db_domain_query "UPDATE dls SET sourcecode=FROM_BASE64('${DLS_ORIGINAL_SOURCE}') WHERE tech_id='TEST_DLS';" >/dev/null
_test_start
if echo "${RESPONSE}" | jq -e --arg abi "${DLS_ABI}" \
    '.codec | contains("#if !defined(DLS_ABI_VERSION) || DLS_ABI_VERSION != \($abi)") and contains("guint abi_version (void)") and contains("gchar *compil_date (void)")' >/dev/null; then
    _test_pass "Generated C checks and exports the ABI and exposes a separate date"
else
    _test_fail "Generated C missing ABI or date" "${RESPONSE}"
fi

# Les corps générés (actions, init des visuels/BI groupés) référencent 'plugin' :
# Go et Init doivent donc déclarer leur paramètre sous ce nom, sinon gcc échoue sur l'agent.
_test_start
if echo "${RESPONSE}" | jq -e \
    '.codec | contains("void Go ( struct DLS_PLUGIN *plugin )") and contains("void Init ( struct DLS_PLUGIN *plugin )")' >/dev/null; then
    _test_pass "Generated Go and Init declare the 'plugin' parameter used by their bodies"
else
    _test_fail "Generated Go/Init parameter is not named 'plugin'" "${RESPONSE}"
fi

REMAP_TEST_DIR=$(mktemp -d)
echo "${RESPONSE}" | jq -r '.codec' > "${REMAP_TEST_DIR}/codec.c"
_test_start
if grep -q '^_TEST_DLS_TEST_REMAP_BUS = NULL;' "${REMAP_TEST_DIR}/codec.c" &&
   ! grep -q '^if (!_TEST_DLS_TEST_REMAP_BUS)' "${REMAP_TEST_DIR}/codec.c"; then
    _test_pass "Generated remap excludes BUS aliases from lookup failures"
else
    _test_fail "Generated remap does not handle BUS aliases correctly" ""
fi
{
    cat <<'EOF'
#include <stddef.h>
typedef int gboolean;
typedef void *gpointer;
#define TRUE 1
#define FALSE 0
struct DLS_PLUGIN;
static int calls, fail_at = -1;
static char value;
static void *test_lookup(const char *tech_id, const char *acronyme)
{
    (void)tech_id; (void)acronyme;
    return calls++ == fail_at ? NULL : &value;
}
EOF
    sed -n '/^ static struct DLS_.* = NULL;/p; /^ static gpointer .* = NULL;/p' "${REMAP_TEST_DIR}/codec.c"
    grep -oE 'Dls_data_[A-Z_]+_lookup' "${REMAP_TEST_DIR}/codec.c" | sort -u |
        sed 's/^\(.*\)$/#define \1 test_lookup/'
    awk '/^ gboolean remap_all_alias / { copy=1 } copy { print } copy && /^}/ { exit }' "${REMAP_TEST_DIR}/codec.c"
    cat <<'EOF'
int main(void)
{
    if (!remap_all_alias(NULL) || calls < 2) return 1;
    int total = calls;
    for (int i = 0; i < total; i++)
    {
        calls = 0;
        fail_at = i;
        if (remap_all_alias(NULL) || calls != total) return 2;
    }
    return 0;
}
EOF
} > "${REMAP_TEST_DIR}/test.c"
_test_start
if gcc -std=c99 "${REMAP_TEST_DIR}/test.c" -o "${REMAP_TEST_DIR}/test" &&
   "${REMAP_TEST_DIR}/test"; then
    _test_pass "Generated remap returns FALSE for each missing alias without skipping other lookups"
else
    _test_fail "Generated remap did not report or fully process missing aliases" "See compiler output above"
fi
rm -f -- "${REMAP_TEST_DIR}/codec.c" "${REMAP_TEST_DIR}/test.c" "${REMAP_TEST_DIR}/test"
rmdir -- "${REMAP_TEST_DIR}"

RESPONSE=$(api_call POST "/dls/compil" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
_test_start
if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null; then
    _test_pass "Restored TEST_DLS source and generated codec"
else
    _test_fail "Could not recompile restored TEST_DLS source" "${RESPONSE}"
fi

print_suite_summary "Suite 22 - Endpoints /run/* (Agent HMAC)"
[[ ${TESTS_FAILED} -eq 0 ]]
