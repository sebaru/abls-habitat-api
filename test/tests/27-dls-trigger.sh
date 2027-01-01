#!/usr/bin/env bash
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 27 - DLS TRIGGER"
ADMIN_TOKEN=$(make_admin_token)
ORIGINAL_SOURCE=$(db_domain_query "SELECT REPLACE(TO_BASE64(sourcecode), CHAR(10), '') FROM dls WHERE tech_id='TEST_DLS';")
SOURCE='#define REQUEST <-> _TRIGGER(libelle="Demande");
#define INPUT <-> _DI;
#define GATE <-> _DI;
#define LOCAL <-> _DI;
#define OUTPUT <-> _DI;
#define SWITCH_OUT <-> _DO;
- REQUEST -> INPUT;
- LOCAL -> REQUEST;
- (REQUEST + GATE) -> OUTPUT;
switch
 | - REQUEST -> SWITCH_OUT;
 | - -> /SWITCH_OUT;
'
PAYLOAD=$(jq -cn --arg sourcecode "${SOURCE}" '{tech_id:"TEST_DLS",sourcecode:$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${PAYLOAD}")
assert_http_status 200 "Compilation TRIGGER"
ERRORS=$(db_domain_query "SELECT error_count FROM dls WHERE tech_id='TEST_DLS';")
CODEC=$(db_domain_query "SELECT codec FROM dls WHERE tech_id='TEST_DLS';")
ROWS=$(db_domain_query "SELECT COUNT(*) FROM dictionnaire WHERE tech_id='TEST_DLS' AND classe='TRIGGER' AND acronyme='REQUEST';")
_test_start
if [[ "${ERRORS}" == "0" && "${ROWS}" == "1" &&
      "${CODEC}" == *"Dls_data_TRIGGER_lookup("* &&
      "${CODEC}" == *"Dls_data_TRIGGER_get ( _TEST_DLS_REQUEST )"* &&
      "${CODEC}" == *"Dls_data_TRIGGER_set_pulse ( plugin, _TEST_DLS_REQUEST )"* &&
      "${CODEC}" != *"trigger_enabled"* &&
      "${CODEC}" != *"trigger_baseline"* &&
      "${CODEC}" != *"switch_epoch"* &&
      "${CODEC}" != *"last_selected"* ]]; then
    _test_pass "TRIGGER déclaré et généré dans une instruction et un switch"
else
    _test_fail "Compilation TRIGGER incorrecte" "errors=${ERRORS}, rows=${ROWS}, codec=${CODEC}"
fi

for TARGET in REQUEST TEST_DLS:REQUEST test_dls:REQUEST; do
    OWNER_PAYLOAD=$(jq -cn --arg target "${TARGET}" \
        '{tech_id:"TEST_DLS",sourcecode:("#define REQUEST <-> _TRIGGER;\n- _TRUE -> " + $target + ";"),dry_run:true}')
    RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${OWNER_PAYLOAD}")
    _test_start
    if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null; then
        _test_pass "L'action du propriétaire sur ${TARGET} est acceptée"
    else
        _test_fail "L'action du propriétaire sur ${TARGET} a été refusée" "${RESPONSE}"
    fi
done

NEGATED_PAYLOAD=$(jq -cn '{tech_id:"TEST_DLS",sourcecode:"#define REQUEST <-> _TRIGGER;\n- /REQUEST -> _NOP;",dry_run:true}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${NEGATED_PAYLOAD}")
assert_http_status 200 "Vérification d'une condition TRIGGER inversée"
_test_start
if echo "${RESPONSE}" | jq -e '.error_count > 0 and (.error_log | contains("Use of / is forbidden in front of TRIGGER"))' >/dev/null; then
    _test_pass "La négation directe d'un TRIGGER est refusée"
else
    _test_fail "La négation directe d'un TRIGGER n'a pas été refusée" "${RESPONSE}"
fi

RESPONSE=$(api_call_agent POST /run/dls/load "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" SYS "${TEST_DOMAIN_SECRET}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "Chargement des définitions TRIGGER par l'agent"
_test_start
if echo "${RESPONSE}" | jq -e '[.mnemos_TRIGGER[] | select(.acronyme == "REQUEST" and (has("etat") | not))] | length == 1' >/dev/null; then
    _test_pass "La définition est transmise sans état sauvegardé"
else
    _test_fail "Définition TRIGGER absente ou état persisté" "${RESPONSE}"
fi

run_generated_codec() {
    local tech_id="$1" mode="$2" tmp_dir result
    tmp_dir=$(mktemp -d)
    mkdir "${tmp_dir}/abls-agent-dls"
    ln -s "${DLS_AGENT_SOURCE}/include/dls_plugin.h" "${tmp_dir}/abls-agent-dls/dls_plugin.h"
    db_domain_query "SELECT REPLACE(TO_BASE64(codec), CHAR(10), '') FROM dls WHERE tech_id='${tech_id}';" | base64 -d > "${tmp_dir}/codec.c"
    if gcc -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I"${tmp_dir}" -I"${DLS_AGENT_SOURCE}/include" \
        $(pkg-config --cflags glib-2.0 json-glib-1.0 abls-libs abls-agent-libs) \
        -D"${mode}" -DGENERATED_CODEC="\"${tmp_dir}/codec.c\"" \
        "${SCRIPT_DIR}/../trigger-codec.c" "${DLS_AGENT_SOURCE}/src/The_dls_TRIGGER.c" \
        $(pkg-config --libs glib-2.0) -o "${tmp_dir}/trigger-codec" &&
        "${tmp_dir}/trigger-codec"; then result=0; else result=1; fi
    rm -f "${tmp_dir}/trigger-codec" "${tmp_dir}/codec.c" "${tmp_dir}/abls-agent-dls/dls_plugin.h"
    rmdir "${tmp_dir}/abls-agent-dls" "${tmp_dir}"
    return "${result}"
}

if [[ -n "${DLS_AGENT_SOURCE:-}" ]]; then
    _test_start
    if run_generated_codec TEST_DLS TEST_TRIGGER_OWNER; then
        _test_pass "Code généré et runtime : impulsions successives, OU et switch"
    else
        _test_fail "Exécution du code TRIGGER généré"
    fi
else
    log_info "Exécution du code généré non testée : définir DLS_AGENT_SOURCE vers ABLS-AGENT-DLS"
fi

db_domain_query "INSERT INTO dls (tech_id, syn_id, name, shortname) VALUES ('TRIGGER_SENDER', 1, 'Trigger sender', 'Trigger sender');" >/dev/null
SENDER_SOURCE='- _TRUE -> TEST_DLS:REQUEST;'
SENDER_PAYLOAD=$(jq -cn --arg sourcecode "${SENDER_SOURCE}" '{tech_id:"TRIGGER_SENDER",sourcecode:$sourcecode}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${SENDER_PAYLOAD}")
assert_http_status 200 "Compilation d'un émetteur externe"
SENDER_ERRORS=$(db_domain_query "SELECT error_count FROM dls WHERE tech_id='TRIGGER_SENDER';")
SENDER_CODEC=$(db_domain_query "SELECT codec FROM dls WHERE tech_id='TRIGGER_SENDER';")
_test_start
if [[ "${SENDER_ERRORS}" == "0" &&
      "${SENDER_CODEC}" == *'Dls_data_TRIGGER_lookup("TEST_DLS", "REQUEST")'* &&
      "${SENDER_CODEC}" == *'Dls_data_TRIGGER_set_pulse ( plugin, _TEST_DLS_REQUEST )'* &&
      "${SENDER_CODEC}" != *'if(prev_state!=1) Dls_data_TRIGGER_set_pulse'* ]]; then
    _test_pass "La demande externe n'est pas filtrée par prev_state"
else
    _test_fail "Compilation de la demande externe incorrecte" "errors=${SENDER_ERRORS}, codec=${SENDER_CODEC}"
fi

if [[ -n "${DLS_AGENT_SOURCE:-}" ]]; then
    _test_start
    if run_generated_codec TRIGGER_SENDER TEST_TRIGGER_SENDER; then
        _test_pass "Une condition maintenue vraie demande une impulsion à chaque run"
    else
        _test_fail "Une condition maintenue vraie n'émet pas à chaque run"
    fi
fi

READ_PAYLOAD=$(jq -cn '{tech_id:"TRIGGER_SENDER",sourcecode:"- TEST_DLS:REQUEST -> _NOP;"}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${READ_PAYLOAD}")
assert_http_status 200 "Compilation d'un lecteur externe"
READER_CODEC=$(db_domain_query "SELECT codec FROM dls WHERE tech_id='TRIGGER_SENDER';")
_test_start
if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null &&
    [[ "${READER_CODEC}" == *'Dls_data_TRIGGER_lookup("TEST_DLS", "REQUEST")'* &&
       "${READER_CODEC}" == *"Dls_data_TRIGGER_get ( _TEST_DLS_REQUEST )"* ]]; then
    _test_pass "La lecture d'un trigger externe est générée"
else
    _test_fail "Compilation de la lecture externe incorrecte" "${RESPONSE}"
fi
db_domain_query "DELETE FROM dls WHERE tech_id='TRIGGER_SENDER';" >/dev/null

SYS_ORIGINAL_SOURCE=$(db_domain_query "SELECT REPLACE(TO_BASE64(sourcecode), CHAR(10), '') FROM dls WHERE tech_id='SYS';")
SYS_SOURCE='#define TOP_1MIN  <-> _TRIGGER(libelle="Impulsion toutes les minutes");
#define TOP_1SEC  <-> _TRIGGER(libelle="Impulsion toutes les secondes");
#define TOP_5SEC  <-> _TRIGGER(libelle="Impulsion toutes les 5 secondes");
#define TOP_10SEC <-> _TRIGGER(libelle="Impulsion toutes les 10 secondes");
#define TOP_2HZ   <-> _TRIGGER(libelle="Impulsion toutes les demi-secondes");
#define TOP_5HZ   <-> _TRIGGER(libelle="Impulsion toutes les 1/5 secondes");
#define TOP_ALERTE_1 <-> _TRIGGER(libelle="Demande d'"'"'alerte priorité 1");
#define TOP_ALERTE_2 <-> _TRIGGER(libelle="Demande d'"'"'alerte priorité 2");
'
SYS_PAYLOAD=$(jq -cn --arg sourcecode "${SYS_SOURCE}" '{tech_id:"SYS",sourcecode:$sourcecode}')
for PASS in 1 2; do
    RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${SYS_PAYLOAD}")
    assert_http_status 200 "Compilation ${PASS} de SYS avec les TOP en TRIGGER"
    assert_db_count "mnemos_TRIGGER" "6" "Les six SYS:TOP_* sont des TRIGGER après la compilation ${PASS}" \
        "tech_id='SYS' AND acronyme IN ('TOP_5HZ','TOP_2HZ','TOP_1SEC','TOP_5SEC','TOP_10SEC','TOP_1MIN')"
done

for TARGET in SYS:TOP_1SEC TOP_1SEC; do
    TOP_READ_PAYLOAD=$(jq -cn --arg target "${TARGET}" '{tech_id:"TEST_DLS",sourcecode:("- " + $target + " -> _NOP;"),dry_run:true}')
    RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${TOP_READ_PAYLOAD}")
    _test_start
    if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null; then
        _test_pass "Un module tiers lit ${TARGET}"
    else
        _test_fail "La lecture de ${TARGET} par un module tiers est refusée" "${RESPONSE}"
    fi
done

TOP_NEGATED_PAYLOAD=$(jq -cn '{tech_id:"TEST_DLS",sourcecode:"- /SYS:TOP_1SEC -> _NOP;",dry_run:true}')
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${TOP_NEGATED_PAYLOAD}")
_test_start
if echo "${RESPONSE}" | jq -e '.error_count > 0 and (.error_log | contains("Use of / is forbidden in front of TRIGGER"))' >/dev/null; then
    _test_pass "La négation de SYS:TOP_1SEC est refusée"
else
    _test_fail "La négation de SYS:TOP_1SEC n'a pas été refusée" "${RESPONSE}"
fi

for CASE in "TEST_DLS|SYS:TOP_1SEC" "TEST_DLS|TOP_1SEC" "SYS|TOP_1SEC"; do
    IFS='|' read -r WRITER TARGET <<< "${CASE}"
    SOURCE_PREFIX=""
    [[ "${WRITER}" == "SYS" ]] && SOURCE_PREFIX="${SYS_SOURCE}"
    TOP_WRITE_PAYLOAD=$(jq -cn --arg tech_id "${WRITER}" --arg source "${SOURCE_PREFIX}- _TRUE -> ${TARGET};" \
        '{tech_id:$tech_id,sourcecode:$source,dry_run:true}')
    RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${TOP_WRITE_PAYLOAD}")
    _test_start
    if echo "${RESPONSE}" | jq -e '.error_count > 0 and (.error_log | contains("TRIGGER '"'"'SYS:TOP_1SEC'"'"' is read-only"))' >/dev/null; then
        _test_pass "${WRITER} ne peut pas déclencher ${TARGET}"
    else
        _test_fail "${WRITER} a pu déclencher ${TARGET}" "${RESPONSE}"
    fi
done

assert_db_count "mnemos_TRIGGER" "2" "Les SYS:TOP_ALERTE_* sont des TRIGGER" \
    "tech_id='SYS' AND acronyme IN ('TOP_ALERTE_1','TOP_ALERTE_2')"

for TARGET in SYS:TOP_ALERTE_1 TOP_ALERTE_2; do
    ALERTE_WRITE_PAYLOAD=$(jq -cn --arg source "- _TRUE -> ${TARGET};" '{tech_id:"TEST_DLS",sourcecode:$source,dry_run:true}')
    RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${ALERTE_WRITE_PAYLOAD}")
    _test_start
    if echo "${RESPONSE}" | jq -e '.error_count == 0' >/dev/null; then
        _test_pass "Un module tiers déclenche ${TARGET}"
    else
        _test_fail "Le déclenchement de ${TARGET} par un module tiers est refusé" "${RESPONSE}"
    fi
done

db_domain_query "UPDATE dls SET sourcecode=FROM_BASE64('${SYS_ORIGINAL_SOURCE}') WHERE tech_id='SYS';" >/dev/null
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"SYS"}')
assert_http_status 200 "Restauration de SYS après test des TOP"

db_domain_query "UPDATE dls SET sourcecode=FROM_BASE64('${ORIGINAL_SOURCE}') WHERE tech_id='TEST_DLS';" >/dev/null
RESPONSE=$(api_call POST /dls/compil "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"tech_id":"TEST_DLS"}')
assert_http_status 200 "Restauration après test TRIGGER"
assert_db_count "mnemos_TRIGGER" "0" "Suppression des définitions retirées" "tech_id='TEST_DLS'"
print_suite_summary "Suite 27 - DLS TRIGGER"
[[ ${TESTS_FAILED} -eq 0 ]]
