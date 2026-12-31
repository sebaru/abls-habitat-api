#!/usr/bin/env bash
# =============================================================================
# 05-dls.sh - Tests des endpoints DLS (programmes logiques)
# =============================================================================
# Endpoints testés: GET /dls/list, GET /dls/source, POST /dls/add, POST /dls/set,
#                   POST /dls/enable, POST /dls/delete, POST /dls/params,
#                   GET /dls/monitor
#
# Droits requis: access_level ≥ 6 (endpoints /dls/*)
#                Signature HMAC-SHA256 (endpoints /run/*)
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 05 - DLS (programmes logiques)"

ADMIN_TOKEN=$(make_admin_token)
USER_TOKEN=$(make_user_token)
READONLY_TOKEN=$(make_readonly_token)

# =============================================================================
# TEST: GET /dls/list
# =============================================================================
log_info "Test: GET /dls/list"
RESPONSE=$(api_call GET /dls/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /dls/list → HTTP 200"
assert_json_array_not_empty "${RESPONSE}" "dls" "GET /dls/list retourne des programmes"

# Cohérence avec la BD
DLS_IN_DB=$(db_domain_query "SELECT COUNT(*) FROM dls;")
DLS_IN_API=$(echo "${RESPONSE}" | jq '.dls | length' 2>/dev/null)
_test_start
if [[ "${DLS_IN_API}" == "${DLS_IN_DB}" ]]; then
    _test_pass "GET /dls/list nombre cohérent avec BD (${DLS_IN_DB})"
else
    _test_fail "GET /dls/list nombre incohérent" "API=${DLS_IN_API}, BD=${DLS_IN_DB}"
fi

# Le DLS de test doit être présent
TEST_DLS_FOUND=$(echo "${RESPONSE}" | jq -r '.dls[] | select(.tech_id == "TEST_DLS") | .tech_id' 2>/dev/null)
_test_start
if [[ "${TEST_DLS_FOUND}" == "TEST_DLS" ]]; then
    _test_pass "GET /dls/list contient TEST_DLS"
else
    _test_fail "GET /dls/list ne contient pas TEST_DLS (tech_id)" "${RESPONSE}"
fi

# =============================================================================
# TEST: Etat d'execution MQTT -> base -> REST et navigateur
# =============================================================================
_test_start
if echo "${RESPONSE}" | jq -e '.dls[] | select(.tech_id == "TEST_DLS") | .running_status == "never started"' >/dev/null; then
    _test_pass "GET /dls/list exposes the initial running_status"
else
    _test_fail "Missing or incorrect initial running_status" "${RESPONSE}"
fi

dls_status_exchange() {
    local payload="$1" timeout="$2" relay_file sub_pid
    relay_file=$(mktemp)
    mosquitto_sub -V mqttv311 -h 127.0.0.1 -p 11883 \
        -u "${TEST_DOMAIN_UUID}-browser" -P browser_test_001 \
        -t "${TEST_DOMAIN_UUID}/browsers/DLS/STATUS" -C 1 -W "${timeout}" \
        >"${relay_file}" 2>/dev/null &
    sub_pid=$!
    sleep 0.2
    if ! mosquitto_pub -V mqttv311 -h 127.0.0.1 -p 11883 \
        -u "${TEST_DOMAIN_UUID}-agent" -P test_mqtt_pass \
        -t "${TEST_DOMAIN_UUID}/DLS_STATUS/TEST_DLS" -q 1 -m "${payload}"; then
        _test_start
        _test_fail "Publish DLS_STATUS" "${payload}"
    fi
    wait "${sub_pid}" 2>/dev/null
    DLS_STATUS_RELAY=$(cat "${relay_file}")
    rm -f "${relay_file}"
}

if ! command -v mosquitto_pub >/dev/null || ! command -v mosquitto_sub >/dev/null; then
    _test_start
    _test_fail "DLS_STATUS integration" "mosquitto_pub or mosquitto_sub is missing"
else
    DLS_STATUS_RESTORE=$(db_domain_query "SELECT HEX(running_status) FROM dls WHERE tech_id='TEST_DLS';")
    DLS_COMM_RESTORE=$(db_domain_query "SELECT etat FROM mnemos_MONO WHERE tech_id='TEST_DLS' AND acronyme='COMM';")
    if ! db_domain_query "INSERT IGNORE INTO mnemos_MONO (tech_id, acronyme) VALUES ('TEST_DLS', 'COMM');" >/dev/null; then
        _test_start
        _test_fail "Prepare DLS internal status bit" "SQL error"
    fi
    for STATUS in "Running" "not running" "stopped" "ABI mismatch: plugin=4, agent=5" "Can't load <module> & dependencies" "$(printf 'é%.0s' {1..128})"; do
        PAYLOAD=$(jq -cn --arg status "${STATUS}" '{running_status:$status} | if $status == "Running" then . + {COMM:true} else . end')
        dls_status_exchange "${PAYLOAD}" 5
        if [[ "${STATUS}" == "Running" ]]; then
            assert_db_field "mnemos_MONO" "etat" "1" "DLS_STATUS applies internal bits alongside running_status" "tech_id='TEST_DLS' AND acronyme='COMM'"
        fi
        assert_db_field "dls" "running_status" "${STATUS}" "DLS_STATUS persists reported state" "tech_id='TEST_DLS'"
        _test_start
        if echo "${DLS_STATUS_RELAY}" | jq -e --arg status "${STATUS}" \
            '.tech_id == "TEST_DLS" and .running_status == $status' >/dev/null 2>&1; then
            _test_pass "DLS_STATUS relays the persisted state to browsers"
        else
            _test_fail "DLS_STATUS browser relay" "${DLS_STATUS_RELAY}"
        fi
        RESPONSE=$(api_call GET /dls/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
        _test_start
        if echo "${RESPONSE}" | jq -e --arg status "${STATUS}" \
            '.dls[] | select(.tech_id == "TEST_DLS") | .running_status == $status' >/dev/null; then
            _test_pass "GET /dls/list immediately returns the reported state"
        else
            _test_fail "Stale running_status in GET /dls/list" "${RESPONSE}"
        fi
    done

    dls_status_exchange '{"COMM":false}' 2
    assert_db_field "mnemos_MONO" "etat" "0" "Legacy DLS_STATUS still applies internal bits" "tech_id='TEST_DLS' AND acronyme='COMM'"
    assert_db_field "dls" "running_status" "${STATUS}" "Legacy bit snapshot preserves running_status" "tech_id='TEST_DLS'"

    for PAYLOAD in '{}' '{"running_status":null}' '{"running_status":42}' '{"running_status":""}' \
        "$(jq -cn --arg status "$(printf 'x%.0s' {1..129})" '{running_status:$status}')"; do
        dls_status_exchange "${PAYLOAD}" 2
        _test_start
        if [[ -z "${DLS_STATUS_RELAY}" ]]; then
            _test_pass "Missing or invalid running_status is not relayed"
        else
            _test_fail "Invalid running_status relayed" "${DLS_STATUS_RELAY}"
        fi
        assert_db_field "dls" "running_status" "${STATUS}" "Missing or invalid status preserves the previous state" "tech_id='TEST_DLS'"
    done

    RETAINED_STATUS=$(mosquitto_sub -V mqttv311 -h 127.0.0.1 -p 11883 \
        -u "${TEST_DOMAIN_UUID}-browser" -P browser_test_001 \
        -t "${TEST_DOMAIN_UUID}/browsers/DLS/STATUS" --retained-only -C 1 -W 1 2>/dev/null)
    _test_start
    if [[ -z "${RETAINED_STATUS}" ]]; then
        _test_pass "DLS_STATUS browser relay is not retained"
    else
        _test_fail "Unexpected retained DLS_STATUS relay" "${RETAINED_STATUS}"
    fi
    if ! db_domain_query "UPDATE dls SET running_status=UNHEX('${DLS_STATUS_RESTORE}') WHERE tech_id='TEST_DLS';" >/dev/null; then
        _test_start
        _test_fail "Restore DLS running_status" "SQL error"
    fi
    if [[ -z "${DLS_COMM_RESTORE}" ]]; then
        DLS_COMM_CLEANUP="DELETE FROM mnemos_MONO WHERE tech_id='TEST_DLS' AND acronyme='COMM';"
    else
        DLS_COMM_CLEANUP="UPDATE mnemos_MONO SET etat=${DLS_COMM_RESTORE} WHERE tech_id='TEST_DLS' AND acronyme='COMM';"
    fi
    if ! db_domain_query "${DLS_COMM_CLEANUP}" >/dev/null; then
        _test_start
        _test_fail "Restore DLS internal status bit" "SQL error"
    fi
fi

# =============================================================================
# TEST: GET /dls/list - readonly (access insuffisant)
# =============================================================================
log_info "Test: GET /dls/list - readonly"
RESPONSE=$(api_call GET /dls/list "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 403 "GET /dls/list readonly → HTTP 403"

# =============================================================================
# TEST: GET /dls/source - Récupérer le code source
# =============================================================================
log_info "Test: GET /dls/source?tech_id=TEST_DLS"
RESPONSE=$(api_call GET "/dls/source?tech_id=TEST_DLS" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /dls/source → HTTP 200"
assert_json_field "${RESPONSE}" "tech_id" "TEST_DLS" "GET /dls/source tech_id correct"
assert_json_field "${RESPONSE}" "sourcecode" "not_empty" "GET /dls/source contient sourcecode"

# Cohérence avec la BD
SOURCE_DB=$(db_domain_query "SELECT sourcecode FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
SOURCE_API=$(echo "${RESPONSE}" | jq -r '.sourcecode // empty' 2>/dev/null)
_test_start
if [[ "${SOURCE_API}" == "${SOURCE_DB}" ]]; then
    _test_pass "GET /dls/source cohérent avec BD"
else
    _test_fail "GET /dls/source incohérent avec BD" \
        "API='${SOURCE_API}', BD='${SOURCE_DB}'"
fi

# =============================================================================
# TEST: POST /dls/compil - Dry run sans persistance
# =============================================================================
log_info "Test: POST /dls/compil - dry run sans persistance"
DRY_RUN_SOURCE=$'#define DRYRUN_DI <-> _DI (libelle="Dry run");\n#define DRYRUN_MSG <-> _MSG (libelle="$TEST_DLS:DRYRUN_DI");\n#param DRYRUN_PARAM (defaut=1);\n-DRYRUN_DI -> DRYRUN_MSG;\n'
DRY_RUN_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DRY_RUN_SOURCE}" \
    '{tech_id:$tech_id,sourcecode:$sourcecode,dry_run:true}')
DRY_RUN_BEFORE=$(db_domain_query "SELECT CONCAT_WS('|', nbr_compil, compil_date, compil_time,
    compil_user, error_count, warning_count, MD5(sourcecode), MD5(codec), MD5(error_log),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_DI'),
    (SELECT COUNT(*) FROM msgs WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_MSG'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_PARAM'),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_DI'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_PARAM'),
    (SELECT COALESCE(SUM(used),0) FROM mnemos_DI WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM msgs WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM syns_motifs WHERE dls_id=d.dls_id))
    FROM dls AS d WHERE tech_id='TEST_DLS';")
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DRY_RUN_PAYLOAD}")
assert_http_status 200 "POST /dls/compil dry_run valide → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.dry_run == true and .error_count == 0' >/dev/null 2>&1; then
    _test_pass "Dry run valide aussi un libellé dynamique vers un mnémonique local"
else
    _test_fail "Dry run valide retourne une erreur" "${RESPONSE}"
fi
DRY_RUN_AFTER=$(db_domain_query "SELECT CONCAT_WS('|', nbr_compil, compil_date, compil_time,
    compil_user, error_count, warning_count, MD5(sourcecode), MD5(codec), MD5(error_log),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_DI'),
    (SELECT COUNT(*) FROM msgs WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_MSG'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_PARAM'),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_DI'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_PARAM'),
    (SELECT COALESCE(SUM(used),0) FROM mnemos_DI WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM msgs WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM syns_motifs WHERE dls_id=d.dls_id))
    FROM dls AS d WHERE tech_id='TEST_DLS';")
_test_start
if [[ "${DRY_RUN_AFTER}" == "${DRY_RUN_BEFORE}" ]]; then
    _test_pass "Dry run ne modifie ni résultat compilé, ni mnémoniques, ni paramètres"
else
    _test_fail "Dry run a modifié la base" "avant='${DRY_RUN_BEFORE}', après='${DRY_RUN_AFTER}'"
fi

INVALID_DRY_RUN_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" '{tech_id:$tech_id,dry_run:"true"}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${INVALID_DRY_RUN_PAYLOAD}")
assert_http_status 400 "POST /dls/compil refuse un dry_run non booléen"

DRY_RUN_INVALID_SOURCE=$'#define DRYRUN_ERROR_DI <-> _DI (libelle="Dry run error");\n#param DRYRUN_ERROR_PARAM (defaut=1);\n@\n'
DRY_RUN_INVALID_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DRY_RUN_INVALID_SOURCE}" \
    '{tech_id:$tech_id,sourcecode:$sourcecode,dry_run:true}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DRY_RUN_INVALID_PAYLOAD}")
assert_http_status 200 "POST /dls/compil dry_run syntaxe invalide → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.dry_run == true and .error_count > 0' >/dev/null 2>&1; then
    _test_pass "Dry run retourne les erreurs de syntaxe"
else
    _test_fail "Dry run n'a pas signalé l'erreur de syntaxe" "${RESPONSE}"
fi

DRY_RUN_ERROR_AFTER=$(db_domain_query "SELECT CONCAT_WS('|', nbr_compil, compil_date, compil_time,
    compil_user, error_count, warning_count, MD5(sourcecode), MD5(codec), MD5(error_log),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_DI'),
    (SELECT COUNT(*) FROM msgs WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_MSG'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_PARAM'),
    (SELECT COUNT(*) FROM mnemos_DI WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_DI'),
    (SELECT COUNT(*) FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='DRYRUN_ERROR_PARAM'),
    (SELECT COALESCE(SUM(used),0) FROM mnemos_DI WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM msgs WHERE tech_id='TEST_DLS'),
    (SELECT COALESCE(SUM(used),0) FROM syns_motifs WHERE dls_id=d.dls_id))
    FROM dls AS d WHERE tech_id='TEST_DLS';")
_test_start
if [[ "${DRY_RUN_ERROR_AFTER}" == "${DRY_RUN_BEFORE}" ]]; then
    _test_pass "Une erreur après des déclarations partielles ne modifie pas la base"
else
    _test_fail "Le dry run en erreur a modifié la base" "avant='${DRY_RUN_BEFORE}', après='${DRY_RUN_ERROR_AFTER}'"
fi

log_info "Test: POST /dls/compil - options rw/ro des visuels"
RW_DECLARATIONS=$'#define REG <-> _R;\n#define MES <-> _AI;\n'
rw_dry_run() {
    local payload
    payload=$(jq -cn --arg sourcecode "${RW_DECLARATIONS}$1" '{tech_id:"TEST_DLS",sourcecode:$sourcecode,dry_run:true}')
    api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}"
}
for RW_OPTION in rw rw=1 rw=true ro rw=0 rw=false; do
    RESPONSE=$(rw_dry_run $'#define CADRAN <-> _I(input=REG, '"${RW_OPTION}"$');\n- _TRUE -> CADRAN('"${RW_OPTION}"$');\n')
    _test_start
    if echo "${RESPONSE}" | jq -e '.error_count == 0 and (.error_log | test("\\b(rw|ro)\\b") | not)' >/dev/null 2>&1; then
        _test_pass "Option visuel '${RW_OPTION}' acceptée en déclaration et en action"
    else
        _test_fail "Option visuel '${RW_OPTION}' refusée" "${RESPONSE}"
    fi
done
RESPONSE=$(rw_dry_run $'#define CADRAN_AI <-> _I(input=MES, rw=false);\n- _TRUE -> CADRAN_AI(ro);\n')
_test_start
if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null 2>&1; then
    _test_pass "ro accepté sur un visuel dont l'entrée n'est pas un _REGISTRE"
else
    _test_fail "ro refusé hors _REGISTRE" "${RESPONSE}"
fi
while IFS='|' read -r RW_LABEL RW_SOURCE RW_ERROR; do
    RESPONSE=$(rw_dry_run "$(printf '%b' "${RW_SOURCE}")")
    _test_start
    if echo "${RESPONSE}" | jq -e --arg error "${RW_ERROR}" '.error_count > 0 and (.error_log | contains($error))' >/dev/null 2>&1; then
        _test_pass "${RW_LABEL} refusé"
    else
        _test_fail "${RW_LABEL} accepté" "${RESPONSE}"
    fi
done <<'EOF'
rw=2|#define CADRAN <-> _I(input=REG, rw=2);\n|rw must be 0, 1, true or false
rw et ro dans la déclaration|#define CADRAN <-> _I(input=REG, rw, ro);\n|rw/ro must be given only once
rw et ro dans une action|#define CADRAN <-> _I(input=REG);\n- _TRUE -> CADRAN(rw, ro);\n|rw/ro must be given only once
rw déclaré sur une _AI|#define CADRAN <-> _I(input=MES, rw);\n|rw needs an 'input' _REGISTRE
rw déclaré sans input|#define CADRAN <-> _I(rw);\n|rw needs an 'input' _REGISTRE
rw en action sur une _AI|#define CADRAN <-> _I(input=MES);\n- _TRUE -> CADRAN(rw=true);\n|rw needs an 'input' _REGISTRE
EOF

# =============================================================================
# TEST: POST /dls/set - Modification meta avec paramètres obligatoires
# =============================================================================
log_info "Test: POST /dls/set - modification metadata avec paramètres obligatoires"

CURRENT_DLS_ID=$(db_domain_query "SELECT dls_id FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
CURRENT_SYN_ID=$(db_domain_query "SELECT syn_id FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
CURRENT_NAME=$(db_domain_query "SELECT name FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
CURRENT_SHORTNAME=$(db_domain_query "SELECT shortname FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
CURRENT_PACKAGE=$(db_domain_query "SELECT package FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")

# Evite une erreur jq --argjson si la base ne renvoie pas de valeur
[[ -z "${CURRENT_DLS_ID}" ]] && CURRENT_DLS_ID=0
[[ -z "${CURRENT_SYN_ID}" ]] && CURRENT_SYN_ID=0

UPDATED_NAME="${CURRENT_NAME} (test set)"
UPDATED_SHORTNAME="${CURRENT_SHORTNAME}_set"

SET_PAYLOAD=$(jq -cn \
    --argjson dls_id "${CURRENT_DLS_ID}" \
    --arg tech_id "TEST_DLS" \
    --argjson syn_id "${CURRENT_SYN_ID}" \
    --arg name "${UPDATED_NAME}" \
    --arg shortname "${UPDATED_SHORTNAME}" \
    --arg package "${CURRENT_PACKAGE}" \
    '{"dls_id":$dls_id,"tech_id":$tech_id,"syn_id":$syn_id,"name":$name,"shortname":$shortname,"package":$package}')

RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${SET_PAYLOAD}")

assert_http_status 200 "POST /dls/set → HTTP 200"

# Vérifier la mise à jour des champs meta en BD
NAME_UPDATED=$(db_domain_query "SELECT name FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
SHORTNAME_UPDATED=$(db_domain_query "SELECT shortname FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
_test_start
if [[ "${NAME_UPDATED}" == "${UPDATED_NAME}" && "${SHORTNAME_UPDATED}" == "${UPDATED_SHORTNAME}" ]]; then
    _test_pass "POST /dls/set metadonnées mises à jour en BD"
else
    _test_fail "POST /dls/set metadonnées non mises à jour en BD" \
        "name attendu='${UPDATED_NAME}', actual='${NAME_UPDATED}' ; shortname attendu='${UPDATED_SHORTNAME}', actual='${SHORTNAME_UPDATED}'"
fi

# Restaurer les champs initiaux
RESTORE_PAYLOAD=$(jq -cn \
    --argjson dls_id "${CURRENT_DLS_ID}" \
    --arg tech_id "TEST_DLS" \
    --argjson syn_id "${CURRENT_SYN_ID}" \
    --arg name "${CURRENT_NAME}" \
    --arg shortname "${CURRENT_SHORTNAME}" \
    --arg package "${CURRENT_PACKAGE}" \
    '{"dls_id":$dls_id,"tech_id":$tech_id,"syn_id":$syn_id,"name":$name,"shortname":$shortname,"package":$package}')

RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${RESTORE_PAYLOAD}")
assert_http_status 200 "POST /dls/set restore → HTTP 200"

# Vérifier qu'un payload incomplet est refusé
log_info "Test: POST /dls/set - paramètres obligatoires manquants"
RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS"}')

assert_http_status 400 "POST /dls/set incomplet → HTTP 400"

RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","syn_id":1,"name":"Ne pas créer","shortname":"test","package":"custom"}')
assert_http_status 400 "POST /dls/set sans dls_id → HTTP 400"

log_info "Test: POST /dls/set - validation stricte du tech_id"
VALID_TECH_ID_32="Test_DLS_$(printf 'a%.0s' {1..23})"
INVALID_TECH_IDS=('""' '"BAD-DLS"' "\"${VALID_TECH_ID_32}X\"" 'null' '42')
for INVALID_TECH_ID in "${INVALID_TECH_IDS[@]}"; do
    PAYLOAD=$(jq -cn --argjson tech_id "${INVALID_TECH_ID}" \
        '{tech_id:$tech_id,syn_id:1,name:"Invalid tech ID regression",shortname:"InvalidID",package:""}')
    RESPONSE=$(api_call POST /dls/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 400 "DLS creation rejects tech_id=${INVALID_TECH_ID}"
    assert_db_count dls 0 "Invalid tech_id creates no DLS" "name='Invalid tech ID regression'"

    PAYLOAD=$(echo "${PAYLOAD}" | jq -c --argjson dls_id "${CURRENT_DLS_ID}" '. + {dls_id:$dls_id}')
    RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 400 "DLS update rejects tech_id=${INVALID_TECH_ID}"
    assert_db_field dls name "${CURRENT_NAME}" "Invalid tech_id leaves DLS unchanged" "dls_id=${CURRENT_DLS_ID}"
done

for VALID_TECH_ID in v "${VALID_TECH_ID_32}"; do
    PAYLOAD=$(jq -cn --arg tech_id "${VALID_TECH_ID}" \
        '{tech_id:$tech_id,syn_id:1,name:"Valid tech ID regression",shortname:"ValidID",package:""}')
    RESPONSE=$(api_call POST /dls/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 200 "DLS creation accepts ${#VALID_TECH_ID}-character tech_id"
    assert_db_count dls 1 "DLS creation preserves tech_id case" "BINARY tech_id='${VALID_TECH_ID}'"
    db_domain_query "DELETE FROM dls WHERE tech_id='${VALID_TECH_ID}';" >/dev/null
done

# =============================================================================
# TEST: POST /dls/enable - Modification enable/disable
# =============================================================================
log_info "Test: POST /dls/enable - activation du DLS"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","enable":true}')

assert_http_status 200 "POST /dls/enable enable → HTTP 200"
assert_db_field "dls" "enable" "1" \
    "POST /dls/enable enable=1 en BD" "tech_id='TEST_DLS'"

# Désactiver
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","enable":false}')

assert_http_status 200 "POST /dls/enable disable → HTTP 200"
assert_db_field "dls" "enable" "0" \
    "POST /dls/enable enable=0 en BD" "tech_id='TEST_DLS'"

log_info "Test: POST /dls/enable, /dls/restart et /dls/set - existence et droits"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
assert_http_status 400 "POST /dls/enable refuse un enable manquant"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS","enable":"yes"}')
assert_http_status 400 "POST /dls/enable enable non booléen → HTTP 400"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS","enable":1}')
assert_http_status 400 "POST /dls/enable refuse un enable numérique"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"NO_SUCH_DLS","enable":true}')
assert_http_status 404 "POST /dls/enable module inconnu → HTTP 404"
RESPONSE=$(api_call POST /dls/enable "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"SYS","enable":false}')
assert_http_status 403 "POST /dls/enable désactivation de SYS → HTTP 403"
RESPONSE=$(api_call POST /dls/restart "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"NO_SUCH_DLS"}')
assert_http_status 404 "POST /dls/restart module inconnu → HTTP 404"
RESPONSE=$(api_call POST /dls/restart "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"BAD-DLS"}')
assert_http_status 400 "POST /dls/restart tech_id invalide → HTTP 400"
RESPONSE=$(api_call POST /dls/restart "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "POST /dls/restart → HTTP 200"

db_domain_query "INSERT IGNORE INTO syns (parent_id, libelle, page, access_level) VALUES (1, 'Syn admin', 'TEST_SYN_ADMIN', 9);" >/dev/null
ADMIN_SYN_ID=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SYN_ADMIN' LIMIT 1;")
db_domain_query "INSERT IGNORE INTO dls (syn_id, name, shortname, tech_id, enable) VALUES (${ADMIN_SYN_ID}, 'Module admin', 'Admin', 'TEST_DLS_ADMIN', 0);" >/dev/null
RESPONSE=$(api_call POST /dls/enable "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS_ADMIN","enable":true}')
assert_http_status 403 "POST /dls/enable module hors de portée → HTTP 403"
assert_db_field "dls" "enable" "0" "Module hors de portée non activé" "tech_id='TEST_DLS_ADMIN'"
RESPONSE=$(api_call POST /dls/restart "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS_ADMIN"}')
assert_http_status 403 "POST /dls/restart module hors de portée → HTTP 403"

MOVE_PAYLOAD=$(jq -cn --argjson dls_id "${CURRENT_DLS_ID}" --argjson syn_id "${ADMIN_SYN_ID}" \
    --arg name "${CURRENT_NAME}" --arg shortname "${CURRENT_SHORTNAME}" --arg package "${CURRENT_PACKAGE}" \
    '{dls_id:$dls_id,tech_id:"TEST_DLS",syn_id:$syn_id,name:$name,shortname:$shortname,package:$package}')
RESPONSE=$(api_call POST /dls/set "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" "${MOVE_PAYLOAD}")
assert_http_status 403 "POST /dls/set vers un synoptique hors de portée → HTTP 403"
assert_db_field "dls" "syn_id" "${CURRENT_SYN_ID}" "Module non déplacé" "tech_id='TEST_DLS'"
MOVE_PAYLOAD=$(echo "${MOVE_PAYLOAD}" | jq -c '.syn_id = 999999')
RESPONSE=$(api_call POST /dls/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${MOVE_PAYLOAD}")
assert_http_status 404 "POST /dls/set vers un synoptique inconnu → HTTP 404"
db_domain_query "DELETE FROM dls WHERE tech_id='TEST_DLS_ADMIN';" >/dev/null
db_domain_query "DELETE FROM syns WHERE page='TEST_SYN_ADMIN';" >/dev/null

# =============================================================================
# Préparer un paramètre de test: l'API expose la lecture et la mise à jour,
# pas de route de création de paramètre.
db_domain_query "INSERT INTO dls_params (tech_id, acronyme, libelle, valeur) VALUES ('TEST_DLS','PARAM_TEST','Paramètre de test','42') ON DUPLICATE KEY UPDATE libelle=VALUES(libelle), valeur=VALUES(valeur);" >/dev/null

PARAM_VALUE=$(db_domain_query "SELECT valeur FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='PARAM_TEST' LIMIT 1;")
_test_start
if [[ "${PARAM_VALUE}" == "42" ]]; then
    _test_pass "Fixture dls_params créée avec la valeur '42'"
else
    _test_fail "Fixture dls_params incorrecte" "attendu='42', actual='${PARAM_VALUE}'"
fi

# =============================================================================
# TEST: GET /dls/params - Lecture des paramètres
# =============================================================================
log_info "Test: GET /dls/params?tech_id=TEST_DLS"
RESPONSE=$(api_call GET "/dls/params?tech_id=TEST_DLS" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /dls/params → HTTP 200"
PARAM_IN_API=$(echo "${RESPONSE}" | jq -r '.params[] | select(.acronyme == "PARAM_TEST") | .valeur' 2>/dev/null)
_test_start
if [[ "${PARAM_IN_API}" == "42" ]]; then
    _test_pass "GET /dls/params retourne PARAM_TEST avec valeur '42'"
else
    _test_fail "GET /dls/params ne retourne pas PARAM_TEST" "${RESPONSE}"
fi

# =============================================================================
# TEST: DELETE /dls/delete - Vérification que SYS n'est pas supprimable
# =============================================================================
log_info "Test: DELETE /dls/delete - système DLS (SYS, ne doit pas être supprimable)"
DLS_COUNT_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM dls;")
RESPONSE=$(api_call DELETE /dls/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"SYS"}')

# L'API doit refuser la suppression du DLS système (non deletable)
DLS_COUNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM dls;")
_test_start
if [[ "${DLS_COUNT_BEFORE}" == "${DLS_COUNT_AFTER}" ]]; then
    _test_pass "DELETE /dls/delete SYS n'a pas supprimé le DLS système (HTTP ${LAST_HTTP_CODE})"
else
    _test_fail "DELETE /dls/delete SYS a supprimé le DLS système!" \
        "avant=${DLS_COUNT_BEFORE}, après=${DLS_COUNT_AFTER}"
fi

log_info "Test: DELETE /dls/delete - tech_id invalide rejeté en 400"
RESPONSE=$(api_call DELETE /dls/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"BAD'\''; DROP TABLE dls;--"}')
assert_http_status 400 "DELETE /dls/delete tech_id invalide → HTTP 400"

# =============================================================================
# TEST: POST /run/dls/create - Endpoint supprimé
# =============================================================================
log_info "Test: POST /run/dls/create - ancienne route"
RESPONSE=$(api_call_agent POST /run/dls/create \
    "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${TEST_AGENT_TECH_ID}" "${TEST_DOMAIN_SECRET}" '{}')
assert_http_status 404 "POST /run/dls/create supprimé → HTTP 404"

# =============================================================================
# TEST: GET /dls/monitor
# =============================================================================
log_suite "Suite 05.b - DLS run, packages, rename, compil"

log_info "Test: GET /dls/monitor?tech_id=TEST_DLS&classe=AI"
RESPONSE=$(api_call GET "/dls/monitor?tech_id=TEST_DLS&classe=AI" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /dls/monitor → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.' >/dev/null 2>&1; then
    _test_pass "GET /dls/monitor retourne du JSON valide"
else
    _test_fail "GET /dls/monitor ne retourne pas du JSON valide" "${RESPONSE}"
fi

# =============================================================================
# TEST: GET /dls/package/list
# =============================================================================
log_info "Test: GET /dls/package/list"
RESPONSE=$(api_call GET /dls/package/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /dls/package/list → HTTP 200"

PKG_IN_API=$(echo "${RESPONSE}" | jq -r '.dls_packages[] | select(.name == "TEST_PACKAGE") | .name' 2>/dev/null)
_test_start
if [[ "${PKG_IN_API}" == "TEST_PACKAGE" ]]; then
    _test_pass "GET /dls/package/list contient TEST_PACKAGE"
else
    _test_fail "GET /dls/package/list ne contient pas TEST_PACKAGE" "${RESPONSE}"
fi

# =============================================================================
# TEST: GET /dls/package/source
# =============================================================================
log_info "Test: GET /dls/package/source?name=TEST_PACKAGE"
RESPONSE=$(api_call GET "/dls/package/source?name=TEST_PACKAGE" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /dls/package/source → HTTP 200"
assert_json_field "${RESPONSE}" "sourcecode" "not_empty" "GET /dls/package/source sourcecode présent"

# =============================================================================
# TEST: POST /dls/package/set - Mise à jour de la description
# =============================================================================
log_info "Test: POST /dls/package/set - modification description"
TEST_PACKAGE_ID=$(db_domain_query "SELECT dls_package_id FROM dls_packages WHERE name='TEST_PACKAGE' LIMIT 1;")
RESPONSE=$(api_call POST /dls/package/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${TEST_PACKAGE_ID},\"description\":\"Description mise à jour\"}")
assert_http_status 200 "POST /dls/package/set → HTTP 200"

PKG_DESC=$(db_domain_query "SELECT description FROM dls_packages WHERE name='TEST_PACKAGE' LIMIT 1;")
_test_start
if [[ "${PKG_DESC}" == "Description mise à jour" ]]; then
    _test_pass "POST /dls/package/set description mise à jour en BD"
else
    _test_fail "POST /dls/package/set description non mise à jour en BD" "BD='${PKG_DESC}'"
fi
# Restaurer
db_domain_query "UPDATE dls_packages SET description='Package de test fonctionnel' WHERE name='TEST_PACKAGE';" >/dev/null 2>&1 || true

log_info "Test: POST /dls/package/set - readonly (accès insuffisant)"
RESPONSE=$(api_call POST /dls/package/set "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${TEST_PACKAGE_ID},\"description\":\"Tentative\"}")
assert_http_status 403 "POST /dls/package/set readonly → HTTP 403"

log_info "Test: POST /dls/package/set - renommage répercuté sur les DLS, sourcecode non modifiable"
PKG_REN_OLD="PKGREN_$$"
PKG_REN_NEW="PKGREN_NEW_$$"
PKG_REN_ALONE="PKGREN_ALONE_$$"
PKG_REN_DLS="PKGREN_DLS_$$"
db_domain_query "INSERT INTO dls_packages (name, description, sourcecode)
                 VALUES ('${PKG_REN_OLD}', 'Rename test', '/* Rename test */'),
                        ('${PKG_REN_ALONE}', 'Rename alone test', '/* Rename alone */');
                 INSERT INTO dls (tech_id, syn_id, name, shortname, package, sourcecode)
                 VALUES ('${PKG_REN_DLS}', 1, 'Rename', 'Rename', '${PKG_REN_OLD}', '/* Rename test */');" >/dev/null
PKG_REN_ID=$(db_domain_query "SELECT dls_package_id FROM dls_packages WHERE name='${PKG_REN_OLD}';")
RESPONSE=$(api_call POST /dls/package/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${PKG_REN_ID},\"name\":\"${PKG_REN_NEW}\",\"description\":\"Rename test\",\"sourcecode\":\"/* Hacked */\"}")
assert_http_status 200 "POST /dls/package/set renommage → HTTP 200"
_test_start
if [[ "$(db_domain_query "SELECT sourcecode FROM dls_packages WHERE dls_package_id=${PKG_REN_ID};")" == "/* Rename test */" ]]; then
    _test_pass "POST /dls/package/set ne modifie pas le sourcecode"
else
    _test_fail "POST /dls/package/set a modifié le sourcecode" "$(db_domain_query "SELECT sourcecode FROM dls_packages WHERE dls_package_id=${PKG_REN_ID};")"
fi
_test_start
if [[ "$(db_domain_query "SELECT name FROM dls_packages WHERE dls_package_id=${PKG_REN_ID};")" == "${PKG_REN_NEW}" &&
      "$(db_domain_query "SELECT package FROM dls WHERE tech_id='${PKG_REN_DLS}';")" == "${PKG_REN_NEW}" ]]; then
    _test_pass "Renommage du package répercuté sur le DLS utilisateur"
else
    _test_fail "Renommage du package non répercuté" "$(db_domain_query "SELECT package FROM dls WHERE tech_id='${PKG_REN_DLS}';")"
fi
PKG_ALONE_ID=$(db_domain_query "SELECT dls_package_id FROM dls_packages WHERE name='${PKG_REN_ALONE}';")
RESPONSE=$(api_call POST /dls/package/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${PKG_ALONE_ID},\"name\":\"${PKG_REN_ALONE}_X\"}")
assert_http_status 200 "POST /dls/package/set renommage package inutilisé → HTTP 200"
_test_start
if [[ "$(db_domain_query "SELECT name FROM dls_packages WHERE dls_package_id=${PKG_ALONE_ID};")" == "${PKG_REN_ALONE}_X" ]]; then
    _test_pass "Un package inutilisé est bien renommé"
else
    _test_fail "Un package inutilisé n'est pas renommé" "$(db_domain_query "SELECT name FROM dls_packages WHERE dls_package_id=${PKG_ALONE_ID};")"
fi

RESPONSE=$(api_call POST /dls/package/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"dls_package_id":-1,"name":"PKGREN_NONE"}')
assert_http_status 404 "POST /dls/package/set package inexistant → HTTP 404"

db_domain_query "DELETE FROM dls WHERE tech_id='${PKG_REN_DLS}';
                 DELETE FROM dls_packages WHERE dls_package_id IN (${PKG_REN_ID},${PKG_ALONE_ID});" >/dev/null 2>&1 || true

# =============================================================================
# TEST: POST /dls/package/add + DELETE /dls/package/delete
# =============================================================================
log_info "Test: POST /dls/package/add - création"
PKG_COUNT_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM dls_packages;")
RESPONSE=$(api_call POST /dls/package/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"name":"TEST_PKG_TEMP","description":"Package temporaire","sourcecode":"/* temp */"}')
assert_http_status 200 "POST /dls/package/add → HTTP 200"

PKG_COUNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM dls_packages;")
_test_start
if [[ "$((PKG_COUNT_BEFORE + 1))" == "${PKG_COUNT_AFTER}" ]]; then
    _test_pass "POST /dls/package/add a créé 1 package en BD"
else
    _test_fail "POST /dls/package/add n'a pas incrémenté le compteur de packages" \
        "avant=${PKG_COUNT_BEFORE}, après=${PKG_COUNT_AFTER}"
fi

log_info "Test: POST /dls/package/save - mise à jour du sourcecode"
TEMP_PACKAGE_ID=$(db_domain_query "SELECT dls_package_id FROM dls_packages WHERE name='TEST_PKG_TEMP' LIMIT 1;")

assert_temp_package_dls_count() {
    local expected="$1"
    RESPONSE=$(api_call GET /dls/package/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
    assert_http_status 200 "GET /dls/package/list après modification des plugins → HTTP 200"
    _test_start
    if echo "${RESPONSE}" | jq -e --argjson count "${expected}" \
        '[.dls_packages[] | select(.name == "TEST_PKG_TEMP") | .nombre_dls] == [$count]' >/dev/null; then
        _test_pass "TEST_PKG_TEMP contient ${expected} DLS"
    else
        _test_fail "Nombre de DLS incorrect pour TEST_PKG_TEMP (attendu: ${expected})" "${RESPONSE}"
    fi
}

assert_temp_package_dls_count 0
for TECH_ID in TEST_PKG_COUNT_1 TEST_PKG_COUNT_2; do
    RESPONSE=$(api_call POST /dls/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        "{\"tech_id\":\"${TECH_ID}\",\"syn_id\":1,\"name\":\"Package count test\",\"shortname\":\"Count test\",\"package\":\"TEST_PKG_TEMP\"}")
    assert_http_status 200 "POST /dls/add ${TECH_ID} → HTTP 200"
    if [[ "${TECH_ID}" == "TEST_PKG_COUNT_1" ]]; then
        assert_temp_package_dls_count 1
    else
        assert_temp_package_dls_count 2
    fi
done
for TECH_ID in TEST_PKG_COUNT_1 TEST_PKG_COUNT_2; do
    RESPONSE=$(api_call DELETE /dls/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "{\"tech_id\":\"${TECH_ID}\"}")
    assert_http_status 200 "DELETE /dls/delete ${TECH_ID} → HTTP 200"
    if [[ "${TECH_ID}" == "TEST_PKG_COUNT_1" ]]; then
        assert_temp_package_dls_count 1
    else
        assert_temp_package_dls_count 0
    fi
done

RESPONSE=$(api_call POST /dls/package/save "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${TEMP_PACKAGE_ID},\"sourcecode\":\"/* sourcecode mis à jour */\"}")
assert_http_status 200 "POST /dls/package/save → HTTP 200"
PKG_SRC=$(db_domain_query "SELECT sourcecode FROM dls_packages WHERE name='TEST_PKG_TEMP' LIMIT 1;")
_test_start
if [[ "${PKG_SRC}" == "/* sourcecode mis à jour */" ]]; then
    _test_pass "POST /dls/package/save sourcecode mis à jour en BD"
else
    _test_fail "POST /dls/package/save sourcecode non mis à jour en BD" "BD='${PKG_SRC}'"
fi

log_info "Test: DELETE /dls/package/delete - suppression"
RESPONSE=$(api_call DELETE /dls/package/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_package_id\":${TEMP_PACKAGE_ID}}")
assert_http_status 200 "DELETE /dls/package/delete → HTTP 200"

PKG_COUNT_DEL=$(db_domain_query "SELECT COUNT(*) FROM dls_packages WHERE name='TEST_PKG_TEMP';")
_test_start
if [[ "${PKG_COUNT_DEL}" == "0" ]]; then
    _test_pass "DELETE /dls/package/delete: package supprimé de la BD"
else
    _test_fail "DELETE /dls/package/delete: package toujours présent en BD" "count=${PKG_COUNT_DEL}"
fi

# =============================================================================
# TEST: POST /dls/rename + POST /dls/rename/bit
# =============================================================================
log_info "Test: POST /dls/rename - renommage du tech_id"
# Créer un DLS temporaire pour le test de rename
db_domain_query "INSERT IGNORE INTO dls (tech_id, syn_id, name, shortname, enable) VALUES ('TEST_RENAME_SRC', 1, 'DLS Rename Source', 'RenSrc', 0);" >/dev/null 2>&1 || true

RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"new_tech_id":"TEST_RENAME_DST"}')
assert_http_status 400 "DLS rename rejects a missing old_tech_id"
RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"old_tech_id":"TEST_RENAME_SRC"}')
assert_http_status 400 "DLS rename rejects a missing new_tech_id"
RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"old_tech_id":"SYS","new_tech_id":"TEST_RENAME_DST"}')
assert_http_status 403 "DLS rename still rejects SYS"
RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"old_tech_id":"SYS","new_tech_id":"BAD-DLS"}')
assert_http_status 400 "DLS rename validates new_tech_id before rejecting SYS"

for INVALID_TECH_ID in "${INVALID_TECH_IDS[@]}"; do
    PAYLOAD=$(jq -cn --argjson new_tech_id "${INVALID_TECH_ID}" \
        '{old_tech_id:"TEST_RENAME_SRC",new_tech_id:$new_tech_id}')
    RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 400 "DLS rename rejects new_tech_id=${INVALID_TECH_ID}"
    assert_db_count dls 1 "Invalid rename preserves original tech_id" "BINARY tech_id='TEST_RENAME_SRC'"

    PAYLOAD=$(jq -cn --argjson old_tech_id "${INVALID_TECH_ID}" \
        '{old_tech_id:$old_tech_id,new_tech_id:"TEST_RENAME_DST"}')
    RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 400 "DLS rename rejects old_tech_id=${INVALID_TECH_ID}"
    assert_db_count dls 1 "Invalid rename preserves original tech_id" "BINARY tech_id='TEST_RENAME_SRC'"
done

RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"old_tech_id":"NO_SUCH_RENAME_SRC","new_tech_id":"TEST_RENAME_DST"}')
assert_http_status 404 "DLS rename rejects a missing old_tech_id"
RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"old_tech_id":"TEST_RENAME_SRC","new_tech_id":"TEST_RENAME_DST"}')
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /dls/rename → HTTP 200"
else
    _test_fail "POST /dls/rename" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi
RENAME_SOURCE="TEST_RENAME_DST"
for VALID_TECH_ID in v "${VALID_TECH_ID_32}"; do
    PAYLOAD=$(jq -cn --arg old_tech_id "${RENAME_SOURCE}" --arg new_tech_id "${VALID_TECH_ID}" \
        '{old_tech_id:$old_tech_id,new_tech_id:$new_tech_id}')
    RESPONSE=$(api_call POST /dls/rename "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
    assert_http_status 200 "DLS rename accepts ${#VALID_TECH_ID}-character tech_id"
    assert_db_count dls 1 "DLS rename preserves tech_id case" "BINARY tech_id='${VALID_TECH_ID}'"
    assert_db_count dls 0 "DLS rename removes the old tech_id" "tech_id='${RENAME_SOURCE}'"
    RENAME_SOURCE="${VALID_TECH_ID}"
done
# Nettoyage
db_domain_query "DELETE FROM dls WHERE tech_id IN ('TEST_RENAME_SRC','TEST_RENAME_DST','v','${VALID_TECH_ID_32}');" >/dev/null

log_info "Test: POST /dls/rename/bit - renommage d'un bit"
db_domain_query "INSERT INTO syns (parent_id, libelle, page, access_level) VALUES (1, 'Renommage prive', 'TEST_RENAME_PRIVATE', 9);
                 INSERT INTO dls (tech_id, syn_id, name, shortname, package, sourcecode)
                 VALUES ('TEST_BIT_CHECK', 1, 'Bit check', 'Bit check', 'custom', '/* PLAIN_CLIC */'),
                        ('TEST_BIT_PRIVATE', (SELECT syn_id FROM syns WHERE page='TEST_RENAME_PRIVATE'), 'Private bit', 'Private bit', 'custom', '/* TEST_BIT_CHECK:PLAIN_CLIC */'),
                        ('TEST_BIT_CLICK', 1, 'Click bit', 'Click bit', 'custom', '/* VISUAL_CLIC */'),
                        ('TEST_BIT_PARAM', 1, 'Parameter target', 'Parameter target', 'custom', '/* OLD_BIT */'),
                        ('TEST_BIT_MAPPING', 1, 'Mapping target', 'Mapping target', 'custom', '/* OLD_BIT */'),
                        ('TEST_BIT_TABLEAU', 1, 'Dashboard target', 'Dashboard target', 'custom', '/* OLD_BIT */');
                 INSERT INTO mnemos_BI (tech_id, acronyme, libelle) VALUES
                 ('TEST_BIT_CHECK','PLAIN_CLIC','Allowed'),
                 ('TEST_BIT_PRIVATE','PRIVATE_BIT','Private'),
                 ('TEST_BIT_PARAM','OLD_BIT','Parameter target'),
                 ('TEST_BIT_MAPPING','OLD_BIT','Mapping target'),
                 ('TEST_BIT_TABLEAU','OLD_BIT','Dashboard target');
                 INSERT INTO mnemos_VISUEL (tech_id, acronyme, libelle) VALUES
                 ('TEST_BIT_CHECK','VISUAL','Visual'), ('TEST_BIT_CLICK','VISUAL','Visual');
                 INSERT INTO mnemos_DI (tech_id, acronyme, libelle) VALUES
                 ('TEST_BIT_CLICK','VISUAL_CLIC','Click'), ('TEST_BIT_CHECK','COLLISION','Collision');
                 INSERT INTO dls_params (tech_id, acronyme) VALUES ('TEST_BIT_PARAM','TARGET');
                 INSERT INTO mappings (agent_tech_id, agent_acronyme, tech_id, acronyme)
                 VALUES ('TEST_BIT_AGENT','TEST_BIT_MAPPING','TEST_BIT_MAPPING','TARGET');
                 INSERT INTO tableau_map (tableau_id,tech_id,acronyme)
                 SELECT tableau_id,'TEST_BIT_TABLEAU','TARGET' FROM tableau LIMIT 1;" >/dev/null

rename_check() {
    local token="$1" tech="$2" old="$3" new="$4"
    local payload
    payload=$(jq -cn --arg tech "${tech}" --arg old "${old}" --arg new "${new}" \
        '{tech_id:$tech,old_acronyme:$old,new_acronyme:$new}')
    RESPONSE=$(api_call POST /dls/rename/bit "${token}" "${TEST_DOMAIN_UUID}" "${payload}")
}
rename_check "${ADMIN_TOKEN}" NO_SUCH_DLS OLD NEW
assert_http_status 404 "Renommage : module absent"
rename_check "${ADMIN_TOKEN}" TEST_BIT_CHECK MISSING NEW
assert_http_status 404 "Renommage : bit absent"
rename_check "${READONLY_TOKEN}" TEST_BIT_CHECK PLAIN_CLIC NEW
assert_http_status 403 "Renommage : niveau insuffisant"
rename_check "${USER_TOKEN}" TEST_BIT_PRIVATE PRIVATE_BIT NEW
assert_http_status 403 "Renommage : module propriétaire inaccessible"
rename_check "${ADMIN_TOKEN}" TEST_BIT_CHECK VISUAL NEW
assert_http_status 403 "Renommage : visuel refusé"
rename_check "${ADMIN_TOKEN}" TEST_BIT_CHECK PLAIN_CLIC plain_clic
assert_http_status 409 "Renommage : acronymes identiques"
rename_check "${ADMIN_TOKEN}" TEST_BIT_CHECK PLAIN_CLIC COLLISION
assert_http_status 409 "Renommage : cible déjà utilisée dans le dictionnaire"
db_domain_query "UPDATE dls SET package='packaged' WHERE tech_id='TEST_BIT_CHECK';" >/dev/null
rename_check "${ADMIN_TOKEN}" TEST_BIT_CHECK PLAIN_CLIC NEW
assert_http_status 403 "Renommage : bit de package refusé"
assert_db_field "dls" "sourcecode" "/* PLAIN_CLIC */" "Refus sans modification de la source" "tech_id='TEST_BIT_CHECK'"
assert_db_field "dls" "sourcecode" "/* TEST_BIT_CHECK:PLAIN_CLIC */" "Refus sans modification de la source dépendante" "tech_id='TEST_BIT_PRIVATE'"
db_domain_query "UPDATE dls SET package='CuStOm' WHERE tech_id='TEST_BIT_CHECK';" >/dev/null
rename_check "${USER_TOKEN}" test_bit_check plain_clic PLAIN_RENAMED
assert_http_status 200 "Renommage : accès au propriétaire suffisant, même avec une dépendance privée"
assert_db_field "dls" "sourcecode" "/* PLAIN_RENAMED */" "Source propriétaire renommée" "tech_id='TEST_BIT_CHECK'"
assert_db_field "dls" "sourcecode" "/* TEST_BIT_CHECK:PLAIN_RENAMED */" "Source dépendante renommée" "tech_id='TEST_BIT_PRIVATE'"

rename_check "${ADMIN_TOKEN}" TEST_BIT_CLICK VISUAL_CLIC RENAMED_CLIC
assert_http_status 200 "Renommage : clic de classe DI autorisé"
assert_db_field "dls" "sourcecode" "/* RENAMED_CLIC */" "Source du clic renommée" "tech_id='TEST_BIT_CLICK'"

assert_db_count dls_params 1 "Cible de paramètre présente" "tech_id='TEST_BIT_PARAM' AND acronyme='TARGET'"
assert_db_count mappings 1 "Cible de mapping présente" "tech_id='TEST_BIT_MAPPING' AND acronyme='TARGET'"
assert_db_count tableau_map 1 "Cible de tableau présente" "tech_id='TEST_BIT_TABLEAU' AND acronyme='TARGET'"
for tech in TEST_BIT_PARAM TEST_BIT_MAPPING TEST_BIT_TABLEAU; do
    rename_check "${ADMIN_TOKEN}" "${tech}" OLD_BIT TARGET
    assert_http_status 200 "Renommage : cible hors dictionnaire autorisée pour ${tech}"
    assert_db_field "dls" "sourcecode" "/* TARGET */" "Source renommée pour ${tech}" "tech_id='${tech}'"
done

RESPONSE=$(api_call POST /dls/rename/bit "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","old_acronyme":"TEST_DI","new_acronyme":"TEST_DI_RENAMED","classe":"DI"}')
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" || "${LAST_HTTP_CODE}" == "404" ]]; then
    _test_pass "POST /dls/rename/bit → HTTP ${LAST_HTTP_CODE} (pas d'erreur 500)"
else
    _test_fail "POST /dls/rename/bit" "code HTTP inattendu: ${LAST_HTTP_CODE}"
fi
# Restaurer
db_domain_query "UPDATE mnemos_DI SET acronyme='TEST_DI' WHERE tech_id='TEST_DLS' AND acronyme='TEST_DI_RENAMED';" >/dev/null 2>&1 || true

log_info "Test: POST /dls/rename/bit - acronymes invalides rejetés en 400"
RESPONSE=$(api_call POST /dls/rename/bit "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","old_acronyme":"TEST_DI","new_acronyme":"BAD ACRO'\''; DROP TABLE dls;--","classe":"DI"}')
assert_http_status 400 "POST /dls/rename/bit new_acronyme invalide → HTTP 400"
RESPONSE=$(api_call POST /dls/rename/bit "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","old_acronyme":"TEST'\''_DI","new_acronyme":"TEST_DI_OK","classe":"DI"}')
assert_http_status 400 "POST /dls/rename/bit old_acronyme invalide → HTTP 400"
LONG_ACRO=$(printf 'A%.0s' {1..65})
RESPONSE=$(api_call POST /dls/rename/bit "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"tech_id\":\"TEST_DLS\",\"old_acronyme\":\"TEST_DI\",\"new_acronyme\":\"${LONG_ACRO}\",\"classe\":\"DI\"}")
assert_http_status 400 "POST /dls/rename/bit new_acronyme >64 caractères → HTTP 400"

# =============================================================================
# TEST: POST /dls/params/set - Mise à jour d'un paramètre existant
# =============================================================================
log_info "Test: POST /dls/params/set - mise à jour valeur"
PARAM_ID=$(db_domain_query "SELECT dls_param_id FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='PARAM_TEST' LIMIT 1;")
RESPONSE=$(api_call POST /dls/params/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"dls_param_id\":${PARAM_ID},\"valeur\":\"99\"}")
assert_http_status 200 "POST /dls/params/set → HTTP 200"

PARAM_VAL_UPDATED=$(db_domain_query "SELECT valeur FROM dls_params WHERE tech_id='TEST_DLS' AND acronyme='PARAM_TEST' LIMIT 1;")
_test_start
if [[ "${PARAM_VAL_UPDATED}" == "99" ]]; then
    _test_pass "POST /dls/params/set valeur mise à jour en BD"
else
    _test_fail "POST /dls/params/set valeur non mise à jour en BD" "BD='${PARAM_VAL_UPDATED}'"
fi
# Restaurer
db_domain_query "UPDATE dls_params SET valeur='42' WHERE tech_id='TEST_DLS' AND acronyme='PARAM_TEST';" >/dev/null 2>&1 || true

# =============================================================================
# TEST: POST /dls/restart
# =============================================================================
log_info "Test: POST /dls/restart - redémarrage"
RESPONSE=$(api_call POST /dls/restart "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS"}')
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /dls/restart → HTTP 200"
else
    _test_fail "POST /dls/restart" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: POST /dls/remap + POST /dls/reload_horloges_tick
# =============================================================================
log_info "Test: POST /dls/remap - rechargement des mappings"
RESPONSE=$(api_call POST /dls/remap "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 200 "POST /dls/remap → HTTP 200"

log_info "Test: POST /dls/remap - readonly"
RESPONSE=$(api_call POST /dls/remap "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 403 "POST /dls/remap readonly → HTTP 403"

log_info "Test: POST /dls/reload_horloges_tick - rechargement des ticks horloges"
RESPONSE=$(api_call POST /dls/reload_horloges_tick "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 200 "POST /dls/reload_horloges_tick → HTTP 200"

log_info "Test: POST /dls/reload_horloges_tick - readonly"
RESPONSE=$(api_call POST /dls/reload_horloges_tick "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
assert_http_status 403 "POST /dls/reload_horloges_tick readonly → HTTP 403"

# =============================================================================
# TEST: POST /dls/compil + POST /dls/compil_all
# =============================================================================
log_info "Test: POST /dls/compil - compilation d'un DLS"
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS"}')
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /dls/compil → HTTP 200"
else
    _test_fail "POST /dls/compil" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

log_info "Test: action Watchdog - génération du front montant"
DLS_WATCHDOG_ORIGINAL_SOURCE_B64=$(db_domain_query "SELECT REPLACE(TO_BASE64(sourcecode), CHAR(10), '') FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
DLS_WATCHDOG_SOURCE='#define WD_TEST <-> _WATCHDOG(consigne=600);
- _TRUE -> WD_TEST;
- _TRUE -- daa=10, dad=10 -> WD_TEST;
switch
 | - _TRUE -> WD_TEST;
 | - -> WD_TEST;
'
DLS_WATCHDOG_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DLS_WATCHDOG_SOURCE}" \
    '{"tech_id":$tech_id,"sourcecode":$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DLS_WATCHDOG_PAYLOAD}")
assert_http_status 200 "POST /dls/compil Watchdog → HTTP 200"
DLS_WATCHDOG_ERROR_COUNT=$(db_domain_query "SELECT error_count FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
DLS_WATCHDOG_CODEC=$(db_domain_query "SELECT codec FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
DLS_WATCHDOG_ERROR_LOG=$(db_domain_query "SELECT error_log FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")
DLS_WATCHDOG_TRUE_CALLS=$(printf '%s' "${DLS_WATCHDOG_CODEC}" | grep -oF 'Dls_data_WATCHDOG_set ( plugin, _TEST_DLS_WD_TEST, TRUE, 600 )' | wc -l || true)
DLS_WATCHDOG_FALSE_CALLS=$(printf '%s' "${DLS_WATCHDOG_CODEC}" | grep -oF 'Dls_data_WATCHDOG_set ( plugin, _TEST_DLS_WD_TEST, FALSE, 0 )' | wc -l || true)
_test_start
if [[ "${DLS_WATCHDOG_ERROR_COUNT}" == "0" &&
      "${DLS_WATCHDOG_TRUE_CALLS}" -eq 4 &&
      "${DLS_WATCHDOG_FALSE_CALLS}" -eq 3 &&
      "${DLS_WATCHDOG_CODEC}" != *"prev_state!=1) Dls_data_WATCHDOG"* ]]; then
    _test_pass "Watchdog génère les appels TRUE/FALSE sans prev_state, y compris différé et switch racine"
else
    _test_fail "Génération du front montant Watchdog" \
        "error_count=${DLS_WATCHDOG_ERROR_COUNT}, TRUE=${DLS_WATCHDOG_TRUE_CALLS}, FALSE=${DLS_WATCHDOG_FALSE_CALLS}, error_log=${DLS_WATCHDOG_ERROR_LOG}, codec=${DLS_WATCHDOG_CODEC}"
fi
db_domain_query "UPDATE dls SET sourcecode=FROM_BASE64('${DLS_WATCHDOG_ORIGINAL_SOURCE_B64}') WHERE tech_id='TEST_DLS';" >/dev/null
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "Restauration et recompilation de TEST_DLS après test Watchdog → HTTP 200"

log_info "Test: POST /assistant/chat - fournisseur non configuré"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"context":{"type":"dls_editor","tech_id":"TEST_DLS","sourcecode":"/* test */"},"message":"Explique ce module"}')
assert_http_status 400 "POST /assistant/chat sans clé → HTTP 400"
assert_json_field "${RESPONSE}" "api_error" "IA provider is not configured for this domain" "POST /assistant/chat explique l'absence de clé"

log_info "Test: POST /assistant/chat - readonly"
RESPONSE=$(api_call POST /assistant/chat "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"context":{"type":"dls_editor","tech_id":"TEST_DLS","sourcecode":"/* test */"},"message":"Explique ce module"}')
assert_http_status 403 "POST /assistant/chat readonly → HTTP 403"

# =============================================================================
# TEST: Chaînes DLS - échappements, retours ligne et EOF
# =============================================================================
log_info "Test: chaînes DLS - échappements et chaînes inachevées"
DLS_ORIGINAL_SOURCE_B64=$(db_domain_query "SELECT REPLACE(TO_BASE64(sourcecode), CHAR(10), '') FROM dls WHERE tech_id='TEST_DLS' LIMIT 1;")

DLS_ESCAPED_STRING_SOURCE='#define STRING_BI <-> _B(libelle="guillemets: \"texte\"");
@
'
DLS_STRING_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DLS_ESCAPED_STRING_SOURCE}" \
    '{"tech_id":$tech_id,"sourcecode":$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DLS_STRING_PAYLOAD}")
assert_http_status 200 "Guillemets échappés → erreur contrôlée sur le token de la ligne suivante"
_test_start
if echo "${RESPONSE}" | jq -e '.error_count > 0 and (.error_log | contains("Ligne 2:"))' >/dev/null 2>&1; then
    _test_pass "Chaîne DLS conserve les guillemets échappés jusqu'à sa fermeture"
else
    _test_fail "Chaîne DLS n'a pas conservé les guillemets échappés" "${RESPONSE}"
fi

DLS_NEWLINE_STRING_SOURCE='#define STRING_BI <-> _B(libelle="chaine coupée
inachevée");
'
DLS_STRING_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DLS_NEWLINE_STRING_SOURCE}" \
    '{"tech_id":$tech_id,"sourcecode":$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DLS_STRING_PAYLOAD}")
assert_http_status 200 "Retour ligne dans une chaîne → erreur de parsing"
_test_start
if [[ "$(echo "${RESPONSE}" | jq -r '.error_count // 0' 2>/dev/null)" -gt 0 ]]; then
    _test_pass "Chaîne DLS interrompue par un retour ligne rejetée"
else
    _test_fail "Chaîne DLS avec retour ligne acceptée" "${RESPONSE}"
fi

DLS_EOF_STRING_SOURCE='#define STRING_BI <-> _B(libelle="chaine inachevée'
DLS_STRING_PAYLOAD=$(jq -cn --arg tech_id "TEST_DLS" --arg sourcecode "${DLS_EOF_STRING_SOURCE}" \
    '{"tech_id":$tech_id,"sourcecode":$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${DLS_STRING_PAYLOAD}")
assert_http_status 200 "EOF dans une chaîne → erreur de parsing"
_test_start
if [[ "$(echo "${RESPONSE}" | jq -r '.error_count // 0' 2>/dev/null)" -gt 0 ]]; then
    _test_pass "Chaîne DLS non terminée à EOF rejetée"
else
    _test_fail "Chaîne DLS non terminée à EOF acceptée" "${RESPONSE}"
fi

db_domain_query "UPDATE dls SET sourcecode=FROM_BASE64('${DLS_ORIGINAL_SOURCE_B64}') WHERE tech_id='TEST_DLS';" >/dev/null
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "Restauration et recompilation de TEST_DLS → HTTP 200"

log_info "Test: POST /dls/compil_all - compilation de tous les DLS"
RESPONSE=$(api_call POST /dls/compil_all "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{}')
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /dls/compil_all → HTTP 200"
else
    _test_fail "POST /dls/compil_all" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: DELETE /dls/delete - suppression d'un DLS créé pour le test
# =============================================================================
log_info "Test: DELETE /dls/delete - création puis suppression"
db_domain_query "INSERT IGNORE INTO dls (tech_id, syn_id, name, shortname, enable) VALUES ('TEST_DLS_DEL', 1, 'DLS à supprimer', 'DelTest', 0);" >/dev/null 2>&1 || true

DLS_CNT_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM dls;")
RESPONSE=$(api_call DELETE /dls/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS_DEL"}')
assert_http_status 200 "DELETE /dls/delete → HTTP 200"

DLS_CNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM dls;")
_test_start
if [[ "$((DLS_CNT_BEFORE - 1))" == "${DLS_CNT_AFTER}" ]]; then
    _test_pass "DELETE /dls/delete: DLS supprimé de la BD"
else
    _test_fail "DELETE /dls/delete: compteur incohérent" \
        "avant=${DLS_CNT_BEFORE}, après=${DLS_CNT_AFTER}"
fi

print_suite_summary "Suite 05 - DLS"
[[ ${TESTS_FAILED} -eq 0 ]]
