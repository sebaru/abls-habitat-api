#!/usr/bin/env bash
# =============================================================================
# 07-error-handling.sh - Tests des cas d'erreur et des limites
# =============================================================================
# Vérifie:
# - Payload JSON malformé → 400
# - Champs obligatoires manquants → 400/422
# - Ressource inexistante → 400/404
# - Token expiré → 401/403
# - Token avec mauvais issuer → 401/403
# - Méthode HTTP non supportée → 405
# - Données en doublon (UNIQUE constraint) → 4xx
# - Tentative de suppression d'une ressource protégée (DLS SYS) → 4xx
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 07 - Gestion des erreurs"

ADMIN_TOKEN=$(make_admin_token)

api_call_capture() {
    RESPONSE=$(api_call "$@")
    refresh_last_http_code
}

# =============================================================================
# TEST: Validation des UUID dans les paramètres et les corps de requête
# =============================================================================
for UUID_ROUTE in \
    'GET /domain/get domain_uuid' \
    'GET /server/get server_uuid' \
    'POST /domain/set domain_uuid' \
    'POST /domain/set_image domain_uuid' \
    'POST /domain/transfer domain_uuid' \
    'DELETE /domain/delete domain_uuid' \
    'POST /user/set_domain domain_uuid' \
    'POST /user/set user_uuid' \
    'POST /user/get target_user_uuid' \
    'POST /server/set/master server_uuid' \
    'DELETE /server/delete server_uuid' \
    'POST /audio/set server_uuid' \
    'POST /gpiod/set server_uuid' \
    'POST /imsg/set server_uuid' \
    'POST /meteo/set server_uuid' \
    'POST /modbus/set server_uuid' \
    'POST /phidget/set server_uuid' \
    'POST /shelly/set server_uuid' \
    'POST /sms/set server_uuid' \
    'POST /teleinfoedf/set server_uuid' \
    'POST /ups/set server_uuid'; do
    read -r UUID_METHOD UUID_PATH UUID_FIELD <<< "${UUID_ROUTE}"
    if [[ "${UUID_METHOD}" == "GET" ]]; then
        api_call_capture GET "${UUID_PATH}?${UUID_FIELD}=not-a-uuid" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}"
    else
        api_call_capture "${UUID_METHOD}" "${UUID_PATH}" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
            "{\"${UUID_FIELD}\":\"not-a-uuid\"}"
    fi
    assert_http_status 400 "${UUID_METHOD} ${UUID_PATH} UUID invalide → HTTP 400"
    assert_json_field "${RESPONSE}" "api_error" "${UUID_FIELD} is not a valid UUID" \
        "${UUID_METHOD} ${UUID_PATH} identifie le champ UUID invalide"
done

for UUID_BODY in '{}' '{"target_user_uuid":null}' '{"target_user_uuid":123}' \
    '{"target_user_uuid":true}' '{"target_user_uuid":[]}' '{"target_user_uuid":{}}'; do
    api_call_capture POST /user/get "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${UUID_BODY}"
    assert_http_status 400 "POST /user/get rejette ${UUID_BODY}"
    assert_json_field "${RESPONSE}" "api_error" "target_user_uuid is not a valid UUID" \
        "POST /user/get identifie target_user_uuid"
done

api_call_capture GET "/domain/get?domain_uuid=00000000-0000-0000-0000-000000000000" \
    "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}"
assert_http_status 404 "GET /domain/get UUID valide inconnu → HTTP 404"

# =============================================================================
# TEST: Payload JSON malformé
# =============================================================================
log_info "Test: POST /camera/add avec JSON malformé → 400"
api_call_capture POST /camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{invalid json !!!'
_test_start
if [[ "${LAST_HTTP_CODE}" == "400" ]]; then
    _test_pass "JSON malformé refusé (HTTP ${LAST_HTTP_CODE})"
else
    _test_fail "JSON malformé accepté" "HTTP=${LAST_HTTP_CODE} attendu 4xx"
fi

# =============================================================================
# TEST: Champs obligatoires manquants - POST /camera/add sans 'name'
# =============================================================================
log_info "Test: POST /camera/add sans le champ 'name' → 4xx"
api_call_capture POST /camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"url":"rtsp://192.168.1.99:554/stream"}'
# name est obligatoire (contrainte UNIQUE NOT NULL sur la table cameras)
_test_start
if [[ "${LAST_HTTP_CODE}" =~ ^4 ]]; then
    _test_pass "POST /camera/add sans name refusé (HTTP ${LAST_HTTP_CODE})"
else
    _test_fail "POST /camera/add sans name accepté" "HTTP=${LAST_HTTP_CODE} attendu 4xx"
fi

# =============================================================================
# TEST: Champ chaîne avec un type JSON invalide
# =============================================================================
log_info "Test: POST /camera/add avec un nom non chaîne → 400"
api_call_capture POST /camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"name":123}'
assert_http_status 400 "POST /camera/add refuse un nom non chaîne"
assert_json_field "${RESPONSE}" "api_error" "name is not a valid string" \
    "POST /camera/add identifie le champ chaîne invalide"

# =============================================================================
# TEST: Nom de caméra en doublon - contrainte UNIQUE
# =============================================================================
log_info "Test: POST /camera/add avec un nom existant → erreur"
CAMERA_DUPLICATES_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM cameras WHERE name='Camera-Test-01';")
api_call_capture POST /camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"name":"Camera-Test-01","url":"rtsp://192.168.1.99:554/duplicate","access_level":0,"enable":true}'
CAMERA_DUPLICATES_AFTER=$(db_domain_query "SELECT COUNT(*) FROM cameras WHERE name='Camera-Test-01';")
_test_start
if [[ "${LAST_HTTP_CODE}" == "500" && "${CAMERA_DUPLICATES_BEFORE}" == "1" && "${CAMERA_DUPLICATES_AFTER}" == "1" ]]; then
    _test_pass "POST /camera/add refuse un nom existant (HTTP 500)"
else
    _test_fail "POST /camera/add accepte un nom existant" \
        "HTTP=${LAST_HTTP_CODE}, avant=${CAMERA_DUPLICATES_BEFORE}, après=${CAMERA_DUPLICATES_AFTER}"
fi

# =============================================================================
# TEST: Champs obligatoires manquants - POST /domain/add sans 'domain'
# =============================================================================
log_info "Test: POST /domain/transfer sans 'new_owner_email' → 400"
api_call_capture POST /domain/transfer "${ADMIN_TOKEN}" "" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\"}"
_test_start
if [[ "${LAST_HTTP_CODE}" =~ ^4 ]]; then
    _test_pass "POST /domain/transfer sans new_owner_email refusé (HTTP 400)"
else
    _test_fail "POST /domain/transfer sans new_owner_email" "HTTP=${LAST_HTTP_CODE} attendu 400"
fi

# =============================================================================
# TEST: camera_id inexistant pour /camera/set
# =============================================================================
log_info "Test: POST /camera/set avec camera_id inexistant → 4xx"
api_call_capture POST /camera/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"camera_id":9999999,"name":"fantome"}'
_test_start
if [[ "${LAST_HTTP_CODE}" =~ ^4 ]]; then
    _test_pass "camera_id inexistant refusé (HTTP ${LAST_HTTP_CODE})"
else
    _test_fail "camera_id inexistant accepté" "HTTP=${LAST_HTTP_CODE} attendu 4xx"
fi

# =============================================================================
# TEST: camera_id inexistant pour /camera/delete
# =============================================================================
log_info "Test: DELETE /camera/delete avec camera_id inexistant → 4xx"
api_call_capture DELETE /camera/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"camera_id":9999999}'
_test_start
if [[ "${LAST_HTTP_CODE}" =~ ^4 ]]; then
    _test_pass "camera_id inexistant pour delete refusé (HTTP ${LAST_HTTP_CODE})"
else
    _test_fail "camera_id inexistant pour delete accepté" "HTTP=${LAST_HTTP_CODE} attendu 4xx"
fi

# =============================================================================
# TEST: Endpoint DELETE non routé et méthode non supportée
# =============================================================================
log_info "Test: DELETE /user/profil (endpoint non routé) → 404"
api_call_capture DELETE /user/profil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{}'
_test_start
if [[ "${LAST_HTTP_CODE}" == "404" ]]; then
    _test_pass "DELETE /user/profil non routé → HTTP 404"
else
    _test_fail "DELETE /user/profil a retourné un code inattendu" "HTTP=${LAST_HTTP_CODE} attendu 404"
fi

log_info "Test: PUT /ping (méthode non supportée) → 405"
api_call_capture PUT /ping "" ""
assert_http_status 405 "PUT /ping refusé (HTTP 405)"

# =============================================================================
# TEST: UNIQUE constraint violation (nom de caméra en doublon)
# =============================================================================
log_info "Test: POST /camera/add avec nom en doublon → erreur"
# Camera-Test-01 est déjà dans les fixtures
api_call_capture POST /camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"name":"Camera-Test-01","url":"rtsp://192.168.1.99:554/stream","access_level":0,"enable":true}'
COUNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM cameras WHERE name='Camera-Test-01';")
_test_start
if [[ "${LAST_HTTP_CODE}" == "500" && "${COUNT_AFTER}" == "1" ]]; then
    _test_pass "Nom de caméra en doublon refusé (HTTP 500)"
elif [[ "${COUNT_AFTER}" -gt 1 ]]; then
    _test_fail "Nom de caméra en doublon créé 2 fois en BD" "HTTP=${LAST_HTTP_CODE}"
else
    _test_fail "Comportement inattendu pour doublon" "HTTP=${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: Suppression d'un DLS système (SYS) → 4xx
# =============================================================================
log_info "Test: DELETE /dls/delete sur DLS 'SYS' (protégé) → 403"
SYS_DLS_ID=$(db_domain_query "SELECT dls_id FROM dls WHERE tech_id='SYS';")
api_call_capture DELETE /dls/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"SYS"}'
SYS_STILL_EXISTS=$(db_domain_query "SELECT COUNT(*) FROM dls WHERE tech_id='SYS';")
_test_start
if [[ "${LAST_HTTP_CODE}" == "403" && "${SYS_STILL_EXISTS}" == "1" ]]; then
    _test_pass "Suppression DLS SYS refusée (HTTP 403)"
else
    _test_fail "Suppression DLS SYS refusée" "HTTP=${LAST_HTTP_CODE}, présent=${SYS_STILL_EXISTS}"
fi

# =============================================================================
# TEST: Endpoint inexistant → 404
# =============================================================================
log_info "Test: GET /ceci/nexiste/pas → 404"
api_call_capture GET /ceci/nexiste/pas "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}"
_test_start
if [[ "${LAST_HTTP_CODE}" == "404" ]]; then
    _test_pass "Endpoint inexistant → 404"
else
    _test_fail "Endpoint inexistant n'a pas retourné 404" "HTTP=${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: Header X-ABLS-DOMAIN manquant sur endpoint qui en a besoin
# =============================================================================
log_info "Test: GET /camera/list sans header X-ABLS-DOMAIN → 4xx"
api_call_capture GET /camera/list "${ADMIN_TOKEN}" ""
_test_start
if [[ "${LAST_HTTP_CODE}" == "400" ]]; then
    _test_pass "Absence de X-ABLS-DOMAIN refusée (HTTP 400)"
else
    _test_fail "Absence de X-ABLS-DOMAIN refusée avec un code inattendu" "HTTP=${LAST_HTTP_CODE} attendu 400"
fi

# =============================================================================
# TEST: domain_uuid inexistant dans X-ABLS-DOMAIN
# =============================================================================
log_info "Test: GET /camera/list avec domain_uuid invalide → 400"
RESPONSE=$(api_call GET /camera/list "${ADMIN_TOKEN}" "not-a-uuid")
assert_http_status 400 "domain_uuid invalide refusé (HTTP 400)"

log_info "Test: GET /camera/list avec domain_uuid inconnu → 4xx"
FAKE_DOMAIN="00000000-dead-beef-0000-000000000000"
api_call_capture GET /camera/list "${ADMIN_TOKEN}" "${FAKE_DOMAIN}"
_test_start
if [[ "${LAST_HTTP_CODE}" == "404" ]]; then
    _test_pass "domain_uuid inexistant refusé (HTTP 404)"
else
    _test_fail "domain_uuid inconnu a retourné un code inattendu" "HTTP=${LAST_HTTP_CODE} attendu 404"
fi

print_suite_summary "Suite 07 - Error Handling"
[[ ${TESTS_FAILED} -eq 0 ]]
