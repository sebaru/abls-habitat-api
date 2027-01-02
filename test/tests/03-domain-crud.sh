#!/usr/bin/env bash
# =============================================================================
# 03-domain-crud.sh - Tests CRUD sur les domaines
# =============================================================================
# Endpoints testés: GET /domain/list, GET /domain/get, GET /domain/status,
#                   GET /domain/image, POST /domain/set, POST /domain/set_image,
#                   POST /domain/add, POST /domain/transfer,
#                   DELETE /domain/delete
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 03 - Domain CRUD"

ADMIN_TOKEN=$(make_admin_token)
USER_TOKEN=$(make_user_token)
READONLY_TOKEN=$(make_readonly_token)

# =============================================================================
# TEST: GET /domain/list
# =============================================================================
log_info "Test: GET /domain/list"
RESPONSE=$(api_call GET /domain/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /domain/list → HTTP 200"
assert_json_array_not_empty "${RESPONSE}" "domains" "GET /domain/list retourne des domaines"

# Vérifier que le domaine de test est dans la liste
DOMAIN_IN_LIST=$(echo "${RESPONSE}" | jq -r '.domains[] | select(.domain_uuid == "'${TEST_DOMAIN_UUID}'") | .domain_uuid' 2>/dev/null)
_test_start
if [[ "${DOMAIN_IN_LIST}" == "${TEST_DOMAIN_UUID}" ]]; then
    _test_pass "GET /domain/list contient le domaine de test"
else
    _test_fail "GET /domain/list ne contient pas le domaine de test" "${RESPONSE}"
fi

# =============================================================================
# TEST: GET /domain/get
# =============================================================================
log_info "Test: GET /domain/get"
RESPONSE=$(api_call GET "/domain/get?domain_uuid=${TEST_DOMAIN_UUID}" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /domain/get → HTTP 200"
assert_json_field "${RESPONSE}" "domain_uuid" "${TEST_DOMAIN_UUID}" "GET /domain/get uuid correct"
assert_json_field "${RESPONSE}" "domain_name" "Domaine de Test Principal" "GET /domain/get name correct"
assert_json_field "${RESPONSE}" "ia_provider" "mistral" "GET /domain/get fournisseur IA par défaut"
assert_json_field "${RESPONSE}" "has_mistral_api_key" "false" "GET /domain/get état clé Mistral"
_test_start
if echo "${RESPONSE}" | jq -e '(has("mistral_api_key") | not)' >/dev/null 2>&1; then
    _test_pass "GET /domain/get n'expose pas les secrets IA"
else
    _test_fail "GET /domain/get expose un secret IA"
fi

# =============================================================================
# TEST: GET /domain/status
# =============================================================================
log_info "Test: GET /domain/status"
RESPONSE=$(api_call GET /domain/status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /domain/status → HTTP 200"
assert_json_field "${RESPONSE}" "nbr_syns" "not_empty" "GET /domain/status nbr_syns présent"
assert_json_field "${RESPONSE}" "nbr_dls" "not_empty" "GET /domain/status nbr_dls présent"
assert_json_field "${RESPONSE}" "nbr_cameras" "not_empty" "GET /domain/status nbr_cameras présent"
_test_start
if echo "${RESPONSE}" | jq -e 'has("master_cache_hits") | not' >/dev/null 2>&1; then
    _test_pass "GET /domain/status ne contient plus les compteurs du cache master"
else
    _test_fail "GET /domain/status contient encore les compteurs du cache master" "${RESPONSE}"
fi

# Cohérence BD: le nombre de synoptiques doit correspondre
NBR_SYNS_DB=$(db_domain_query "SELECT COUNT(*) FROM syns;")
NBR_SYNS_API=$(echo "${RESPONSE}" | jq -r '.nbr_syns // 0' 2>/dev/null)
_test_start
if [[ "${NBR_SYNS_API}" == "${NBR_SYNS_DB}" ]]; then
    _test_pass "GET /domain/status nbr_syns cohérent avec BD (${NBR_SYNS_DB})"
else
    _test_fail "GET /domain/status nbr_syns incohérent" "API=${NBR_SYNS_API}, BD=${NBR_SYNS_DB}"
fi

# =============================================================================
# TEST: POST /domain/cache/flush
# =============================================================================
log_info "Test: POST /domain/cache/flush"
GEN_BEFORE=$(api_call GET /domain/status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" | jq -r '.cache_generation // 0' 2>/dev/null)
RESPONSE=$(api_call POST /domain/cache/flush "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 200 "POST /domain/cache/flush → HTTP 200"

GEN_AFTER=$(api_call GET /domain/status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" | jq -r '.cache_generation // 0' 2>/dev/null)
_test_start
if [[ "${GEN_AFTER}" -gt "${GEN_BEFORE}" ]]; then
    _test_pass "POST /domain/cache/flush incrémente cache_generation (${GEN_BEFORE} → ${GEN_AFTER})"
else
    _test_fail "POST /domain/cache/flush n'a pas incrémenté cache_generation" "avant=${GEN_BEFORE}, après=${GEN_AFTER}"
fi

log_info "Test: POST /domain/cache/flush - readonly"
RESPONSE=$(api_call POST /domain/cache/flush "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 403 "POST /domain/cache/flush readonly → HTTP 403"

# =============================================================================
# TEST: POST /domain/set - Modification du nom du domaine
# =============================================================================
log_info "Test: POST /domain/set - modification domain_name"
RESPONSE=$(api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"domain_name\":\"Domaine Test Modifié\"}")

assert_http_status 200 "POST /domain/set → HTTP 200"

# Vérifier la modification en base (table master)
assert_master_db_field "domains" "domain_name" "Domaine Test Modifié" \
    "POST /domain/set mise à jour domain_name en BD" \
    "domain_uuid='${TEST_DOMAIN_UUID}'"

# Remettre le nom initial
api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"domain_name\":\"Domaine de Test Principal\"}" >/dev/null

# =============================================================================
# TEST: POST /domain/set - Readonly ne peut pas modifier (access_level < 8)
# =============================================================================
log_info "Test: POST /domain/set - readonly (accès insuffisant)"
RESPONSE=$(api_call POST /domain/set "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"domain_name\":\"Tentative Non Autorisée\"}")

assert_http_status 403 "POST /domain/set readonly → HTTP 403"

assert_master_db_field "domains" "domain_name" "Domaine de Test Principal" \
    "POST /domain/set non autorisé n'a pas modifié la BD" \
    "domain_uuid='${TEST_DOMAIN_UUID}'"

# =============================================================================
# TEST: POST /domain/add - Création d'un nouveau domaine
# =============================================================================
log_info "Test: POST /domain/add - création nouveau domaine"
# Snapshot avant création
DOMAINS_BEFORE=$(db_query "SELECT COUNT(*) FROM domains;" master)

RESPONSE=$(api_call POST /domain/add "${ADMIN_TOKEN}" "" \
    '{"domain_name":"Test Domain Create"}')

assert_http_status 200 "POST /domain/add → HTTP 200"

# Récupérer l'UUID du domaine créé depuis la réponse
NEW_DOMAIN_UUID=$(echo "${RESPONSE}" | jq -r '.domain_uuid // empty' 2>/dev/null)
_test_start
if [[ -n "${NEW_DOMAIN_UUID}" && "${NEW_DOMAIN_UUID}" != "null" ]]; then
    _test_pass "POST /domain/add retourne un domain_uuid (${NEW_DOMAIN_UUID})"
    assert_master_db_field "domains" "db_version" "139" "POST /domain/add initialise la version du schéma" "domain_uuid='${NEW_DOMAIN_UUID}'"
else
    _test_fail "POST /domain/add ne retourne pas de domain_uuid" "${RESPONSE}"
    NEW_DOMAIN_UUID=""
fi

# Vérifier l'INSERT en base
DOMAINS_AFTER=$(db_query "SELECT COUNT(*) FROM domains;" master)
_test_start
if [[ "$((DOMAINS_BEFORE + 1))" == "${DOMAINS_AFTER}" ]]; then
    _test_pass "POST /domain/add a créé 1 domaine en BD (${DOMAINS_BEFORE} → ${DOMAINS_AFTER})"
else
    _test_fail "POST /domain/add n'a pas incrémenté le nombre de domaines" \
        "avant=${DOMAINS_BEFORE}, après=${DOMAINS_AFTER}"
fi

# Vérifier les champs en BD si on a un UUID
if [[ -n "${NEW_DOMAIN_UUID}" ]]; then
    # /domain/add force actuellement un nom par défaut côté API.
    # On vérifie seulement que le nom créé en base n'est pas vide.
    NEW_DOMAIN_NAME=$(db_query "SELECT domain_name FROM domains WHERE domain_uuid='${NEW_DOMAIN_UUID}';" master)
    _test_start
    if [[ -n "${NEW_DOMAIN_NAME}" ]]; then
        _test_pass "POST /domain/add domain_name en BD non vide (${NEW_DOMAIN_NAME})"
    else
        _test_fail "POST /domain/add domain_name en BD vide" "domain_uuid=${NEW_DOMAIN_UUID}"
    fi

    # Vérifier que le schéma du nouveau domaine contient les tables nécessaires.
    NEW_DOMAIN_DB_PASSWORD=$(db_query "SELECT db_password FROM domains WHERE domain_uuid='${NEW_DOMAIN_UUID}';" master)

    domain_db_query() {
        local sql="$1"
        local port="${2:-${DB_PORT}}"

        "${DB_CLIENT}" \
            -h "${DB_HOST}" \
            -P "${port}" \
            -u "${NEW_DOMAIN_UUID}" \
            -p"${NEW_DOMAIN_DB_PASSWORD}" \
            --connect-timeout=3 \
            --silent \
            --skip-column-names \
            "${NEW_DOMAIN_UUID}" \
            -e "${sql}" 2>/dev/null
    }

    NEW_TRIGGER_TABLE=$(domain_db_query "SELECT COUNT(*) FROM information_schema.TABLES WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='mnemos_TRIGGER';")
    _test_start
    if [[ "${NEW_TRIGGER_TABLE}" == "1" ]]; then
        _test_pass "Le nouveau domaine possède la table des triggers"
    else
        _test_fail "Table des triggers absente du nouveau domaine" "tables=${NEW_TRIGGER_TABLE}"
    fi
    NEW_TRIGGER_MAP_SMS=$(domain_db_query "SELECT CONCAT(COLUMN_TYPE, '|', IS_NULLABLE, '|', COALESCE(COLUMN_DEFAULT,'NULL'))
        FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='mnemos_TRIGGER' AND COLUMN_NAME='map_sms';")
    _test_start
    if [[ "${NEW_TRIGGER_MAP_SMS}" == "varchar(64)|YES|NULL" ]]; then
        _test_pass "Le nouveau domaine possède map_sms nullable et NULL par défaut"
    else
        _test_fail "Colonne map_sms incorrecte" "${NEW_TRIGGER_MAP_SMS}"
    fi

    RUNNING_STATUS_SCHEMA=$(domain_db_query "SELECT CONCAT(c.COLUMN_TYPE, '|', c.COLUMN_DEFAULT, '|', p.COLUMN_NAME)
        FROM information_schema.COLUMNS c JOIN information_schema.COLUMNS p
        ON p.TABLE_SCHEMA=c.TABLE_SCHEMA AND p.TABLE_NAME=c.TABLE_NAME AND p.ORDINAL_POSITION=c.ORDINAL_POSITION-1
        WHERE c.TABLE_SCHEMA=DATABASE() AND c.TABLE_NAME='dls' AND c.COLUMN_NAME='running_status';")
    _test_start
    if [[ "${RUNNING_STATUS_SCHEMA}" == "varchar(128)|'never started'|enable" ]]; then
        _test_pass "POST /domain/add creates running_status after enable with default never started"
    else
        _test_fail "Incorrect running_status schema in new domain" "${RUNNING_STATUS_SCHEMA}"
    fi

    DLS_COMPIL_STATUS_COLUMNS=$(domain_db_query "SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='dls' AND COLUMN_NAME='compil_status';")
    _test_start
    if [[ "${DLS_COMPIL_STATUS_COLUMNS}" == "0" ]]; then
        _test_pass "POST /domain/add crée dls sans compil_status"
    else
        _test_fail "POST /domain/add conserve compil_status" "columns=${DLS_COMPIL_STATUS_COLUMNS}"
    fi
    DLS_ERROR_LOG_COLUMNS=$(domain_db_query "SELECT GROUP_CONCAT(COLUMN_NAME) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='dls' AND COLUMN_NAME IN ('errorlog', 'error_log');")
    _test_start
    if [[ "${DLS_ERROR_LOG_COLUMNS}" == "error_log" ]]; then
        _test_pass "POST /domain/add crée dls avec error_log uniquement"
    else
        _test_fail "POST /domain/add utilise un mauvais nom de journal" "columns=${DLS_ERROR_LOG_COLUMNS}"
    fi

    REQUIRED_DOMAIN_TABLES=(
        agents agent_server agent_dls agent_teleinfoedf agent_ups agent_meteo agent_modbus
        log_facilities agent_log_facilities
        agent_modbus_DI agent_modbus_DO agent_modbus_AI agent_modbus_AO
        agent_shelly agent_sms agent_assistant agent_audio agent_audio_zones agent_audio_zone_map agent_radio agent_dmx
        agent_imsg agent_gpiod agent_gpiod_IO agent_phidget agent_phidget_IO
        syns dls dls_packages dls_params mappings mnemos_DI mnemos_DO
        mnemos_AI mnemos_AO mnemos_BI mnemos_MONO mnemos_WATCHDOG mnemos_CI mnemos_CH
        mnemos_TEMPO mnemos_HORLOGE mnemos_HORLOGE_ticks mnemos_REGISTRE mnemos_VISUEL
        syns_motifs tableau tableau_map msgs
        histo_msgs audit_log cleanup cameras syn_cameras
    )
    REQUIRED_ARCH_TABLES=(histo_bit)
    MISSING_TABLES=()

    REGISTER_VOICE_COLUMNS=$(domain_db_query "SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='mnemos_REGISTRE' AND COLUMN_NAME IN ('map_question_vocale', 'map_reponse_vocale');")
    _test_start
    if [[ "${REGISTER_VOICE_COLUMNS}" == "0" ]]; then
        _test_pass "New domain register schema omits legacy voice columns"
    else
        _test_fail "New domain register schema contains legacy voice columns" "columns=${REGISTER_VOICE_COLUMNS}"
    fi

    IMSG_COLUMNS=$(domain_db_query "SELECT GROUP_CONCAT(COLUMN_NAME ORDER BY COLUMN_NAME) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='agent_imsg' AND COLUMN_NAME IN ('jabberid', 'password', 'jabber_id', 'jabber_password');")
    IMSG_COLUMN_DEFINITIONS=$(domain_db_query "SELECT COUNT(*) FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='agent_imsg' AND COLUMN_NAME IN ('jabber_id', 'jabber_password') AND DATA_TYPE='varchar' AND CHARACTER_MAXIMUM_LENGTH=80 AND COLLATION_NAME IN ('utf8_unicode_ci', 'utf8mb3_unicode_ci') AND IS_NULLABLE='NO' AND COLUMN_DEFAULT=QUOTE('DEFAULT');")
    _test_start
    if [[ "${IMSG_COLUMNS}" == "jabber_id,jabber_password" && "${IMSG_COLUMN_DEFINITIONS}" == "2" ]]; then
        _test_pass "New domain IMSG credential columns and defaults correct"
    else
        _test_fail "New domain IMSG schema incorrect" "columns=${IMSG_COLUMNS}, valid definitions=${IMSG_COLUMN_DEFINITIONS}"
    fi

    NEW_FACILITY_SCHEMA=$(domain_db_query "SELECT COUNT(*) FROM information_schema.COLUMNS AS c INNER JOIN information_schema.KEY_COLUMN_USAGE AS k ON k.TABLE_SCHEMA=c.TABLE_SCHEMA AND k.TABLE_NAME=c.TABLE_NAME AND k.COLUMN_NAME=c.COLUMN_NAME WHERE c.TABLE_SCHEMA=DATABASE() AND c.TABLE_NAME='agent_log_facilities' AND c.COLUMN_NAME='log_facility_id' AND c.DATA_TYPE='int' AND c.IS_NULLABLE='NO' AND k.REFERENCED_TABLE_NAME='log_facilities' AND k.REFERENCED_COLUMN_NAME='log_facility_id';")
    NEW_FACILITY_NAMES=$(domain_db_query "SELECT GROUP_CONCAT(log_facility ORDER BY log_facility) FROM log_facilities;")
    MIGRATED_FACILITY_NAMES=$(db_domain_query "SELECT GROUP_CONCAT(log_facility ORDER BY log_facility) FROM log_facilities;")
    _test_start
    if [[ "${NEW_FACILITY_SCHEMA}" == "1" && -n "${NEW_FACILITY_NAMES}" && "${NEW_FACILITY_NAMES}" == "${MIGRATED_FACILITY_NAMES}" ]]; then
        _test_pass "New and migrated domains share numeric facility schema and catalogue"
    else
        _test_fail "New domain facility schema or catalogue incorrect" "FK=${NEW_FACILITY_SCHEMA}, catalogue=${NEW_FACILITY_NAMES}"
    fi

    if [[ -z "${NEW_DOMAIN_DB_PASSWORD}" ]]; then
        MISSING_TABLES+=("db.__connection__")
    else
        for table_name in "${REQUIRED_DOMAIN_TABLES[@]}"; do
            table_exists=$(domain_db_query "SHOW TABLES LIKE '${table_name}';")
            if [[ "${table_exists}" != "${table_name}" ]]; then
                MISSING_TABLES+=("db.${table_name}")
            fi
        done

        for table_name in "${REQUIRED_ARCH_TABLES[@]}"; do
            table_exists=$(domain_db_query "SHOW TABLES LIKE '${table_name}';" "${DB_ARCH_PORT}")
            if [[ "${table_exists}" != "${table_name}" ]]; then
                MISSING_TABLES+=("arch.${table_name}")
            fi
        done
    fi

    _test_start
    if [[ ${#MISSING_TABLES[@]} -eq 0 ]]; then
        _test_pass "POST /domain/add crée toutes les tables nécessaires du domaine"
    else
        _test_fail "POST /domain/add schéma de domaine incomplet" "tables manquantes: ${MISSING_TABLES[*]}"
    fi

    # Vérifier que l'user admin a accès au nouveau domaine
    ADMIN_GRANT=$(db_query "SELECT access_level FROM users_grants WHERE user_uuid='${TEST_ADMIN_UUID}' AND domain_uuid='${NEW_DOMAIN_UUID}';" master)
    _test_start
    if [[ -n "${ADMIN_GRANT}" ]]; then
        _test_pass "POST /domain/add crée un grant admin (level=${ADMIN_GRANT})"
    else
        _test_fail "POST /domain/add n'a pas créé de grant pour l'admin"
    fi
fi

# =============================================================================
# TEST: GET /domain/image
# =============================================================================
log_info "Test: GET /domain/image"
RESPONSE=$(api_call GET /domain/image "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /domain/image → HTTP 200"
else
    _test_fail "GET /domain/image" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: POST /domain/set_image - Stocker une image (base64 minimal)
# =============================================================================
log_info "Test: POST /domain/set_image - admin"
# Image PNG 1×1 pixel en base64
TINY_PNG="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg=="
RESPONSE=$(api_call POST /domain/set_image "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"image\":\"${TINY_PNG}\"}")

assert_http_status 200 "POST /domain/set_image → HTTP 200"

IMAGE_IN_DB=$(db_query "SELECT IF(image IS NOT NULL AND image != '', 'set', 'null') FROM domains WHERE domain_uuid='${TEST_DOMAIN_UUID}';" master)
_test_start
if [[ "${IMAGE_IN_DB}" == "set" ]]; then
    _test_pass "POST /domain/set_image image stockée en BD"
else
    _test_fail "POST /domain/set_image image absente de la BD"
fi

# Remettre image à NULL
db_query "UPDATE domains SET image=NULL WHERE domain_uuid='${TEST_DOMAIN_UUID}';" master >/dev/null 2>&1 || true

log_info "Test: POST /domain/set_image - readonly (accès insuffisant)"
RESPONSE=$(api_call POST /domain/set_image "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"image\":\"${TINY_PNG}\"}")
assert_http_status 403 "POST /domain/set_image readonly → HTTP 403"

# =============================================================================
# TEST: DELETE /domain/delete - Suppression du domaine créé
# =============================================================================
if [[ -n "${NEW_DOMAIN_UUID}" ]]; then
    log_info "Test: DELETE /domain/delete - suppression du domaine créé"
    RESPONSE=$(api_call DELETE /domain/delete "${ADMIN_TOKEN}" "${NEW_DOMAIN_UUID}" \
        "{\"domain_uuid\":\"${NEW_DOMAIN_UUID}\"}")

    assert_http_status 200 "DELETE /domain/delete → HTTP 200"

    # Vérifier la suppression en base
    DELETED_COUNT=$(db_query "SELECT COUNT(*) FROM domains WHERE domain_uuid='${NEW_DOMAIN_UUID}';" master)
    _test_start
    if [[ "${DELETED_COUNT}" == "0" ]]; then
        _test_pass "DELETE /domain/delete a supprimé le domaine en BD"
    else
        _test_fail "DELETE /domain/delete n'a pas supprimé le domaine en BD" \
            "COUNT=${DELETED_COUNT}"
    fi
fi

# =============================================================================
# TEST: POST /domain/transfer - Transfert de propriété entre utilisateurs
# =============================================================================
log_info "Test: POST /domain/transfer - admin"
# Créer un domaine temporaire pour le test de transfert
RESP_TRANSFER=$(api_call POST /domain/add "${ADMIN_TOKEN}" "" '{"domain_name":"Domaine Transfer Test"}')
TRANSFER_DOMAIN_UUID=$(echo "${RESP_TRANSFER}" | jq -r '.domain_uuid // empty' 2>/dev/null)

if [[ -n "${TRANSFER_DOMAIN_UUID}" ]]; then
    RESPONSE=$(api_call POST /domain/transfer "${ADMIN_TOKEN}" "${TRANSFER_DOMAIN_UUID}" \
        "{\"domain_uuid\":\"${TRANSFER_DOMAIN_UUID}\",\"new_owner_email\":\"user@test.abls-habitat.fr\"}")

    _test_start
    if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
        _test_pass "POST /domain/transfer → HTTP 200"
    else
        _test_fail "POST /domain/transfer" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
    fi

    assert_master_db_field "users_grants" "access_level" "9" \
        "POST /domain/transfer donne le grant au nouveau propriétaire" \
        "domain_uuid='${TRANSFER_DOMAIN_UUID}' AND user_uuid='${TEST_USER_UUID}'"
    OLD_OWNER_GRANTS=$(db_query "SELECT COUNT(*) FROM users_grants WHERE domain_uuid='${TRANSFER_DOMAIN_UUID}' AND user_uuid='${TEST_ADMIN_UUID}';" master)
    _test_start
    if [[ "${OLD_OWNER_GRANTS}" == "0" ]]; then
        _test_pass "POST /domain/transfer retire le grant de l'ancien propriétaire"
    else
        _test_fail "POST /domain/transfer conserve le grant de l'ancien propriétaire" "COUNT=${OLD_OWNER_GRANTS}"
    fi

    # Nettoyage du domaine de transfert
    api_call DELETE /domain/delete "${USER_TOKEN}" "${TRANSFER_DOMAIN_UUID}" \
        "{\"domain_uuid\":\"${TRANSFER_DOMAIN_UUID}\"}" >/dev/null || true
else
    log_warn "POST /domain/transfer ignoré: création du domaine temporaire échouée"
fi

print_suite_summary "Suite 03 - Domain CRUD"
[[ ${TESTS_FAILED} -eq 0 ]]
