#!/usr/bin/env bash
# Création et modification des agents configurables et de leurs plugins DLS.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"
source "${SCRIPT_DIR}/../lib/mqtt-test-utils.sh"

log_suite "Suite 26 - Création et modification des agents"
ADMIN_TOKEN=$(make_admin_token)
READONLY_TOKEN=$(make_readonly_token)

_test_start
if (
    TEST_BINARY=$(mktemp "${TMPDIR:-/tmp}/abls-migration-test.XXXXXX") || exit 1
    trap 'rm -f "${TEST_BINARY}"' EXIT
    gcc -g -ffunction-sections -fdata-sections -Wno-discarded-qualifiers \
        -I"${SCRIPT_DIR}/../../Include" \
        $(pkg-config --cflags abls-libs libsoup-3.0 json-glib-1.0 libmemcached libmosquitto openssl libjwt) \
        $(mariadb_config --cflags) \
        "${SCRIPT_DIR}/../../agent.c" "${SCRIPT_DIR}/../../mqtt.c" "${SCRIPT_DIR}/../agent-migration.c" \
        -Wl,--gc-sections -Wl,--wrap=mosquitto_publish \
        $(pkg-config --libs abls-libs libsoup-3.0 json-glib-1.0 libmosquitto) -o "${TEST_BINARY}" &&
        timeout 15s "${TEST_BINARY}"
); then
    _test_pass "Migration MQTT: ordre, payloads et interruption après rejet local"
else
    _test_fail "Migration MQTT isolée" "Échec de compilation ou du test"
fi

trap 'mqtt_capture_cleanup; test_run_cleanup_state' EXIT
if ! command -v mosquitto_sub >/dev/null || ! command -v stdbuf >/dev/null; then
    _test_start
    _test_fail "Prérequis MQTT" "mosquitto_sub et stdbuf sont nécessaires"
    print_suite_summary "Suite 26 - Création et modification des agents"
    exit 1
fi

OLD_SERVER=$(db_domain_query "SELECT agent_tech_id FROM agent_server WHERE server_uuid='${TEST_AGENT_UUID}';")
NEW_SERVER_UUID="ffffffff-0000-0000-0000-000000000026"
NEW_SERVER="TEST_SERVER_MIGRATION_26"
if [[ -z "${OLD_SERVER}" ]] || \
   ! db_domain_query "INSERT INTO agent_server (server_uuid, agent_tech_id, description) VALUES ('${NEW_SERVER_UUID}', '${NEW_SERVER}', 'Serveur de migration de test');" >/dev/null; then
    _test_start
    _test_fail "Préparation des serveurs MQTT" "Serveur initial absent ou création du serveur temporaire impossible"
    print_suite_summary "Suite 26 - Création et modification des agents"
    exit 1
fi

# cleanup_agent_add_set: supprime les agents, plugins et serveur temporaires de la suite.
cleanup_agent_add_set() {
    mqtt_capture_cleanup
    for classe in modbus phidget gpiod ups sms meteo audio imsg teleinfoedf shelly assistant; do
        tech_id="ADD_${classe^^}"
        db_domain_query "DELETE FROM agent_${classe} WHERE agent_tech_id='${tech_id}';" >/dev/null
        db_domain_query "DELETE FROM dls WHERE tech_id='${tech_id}';" >/dev/null
    done
    db_domain_query "DELETE FROM agent_server WHERE server_uuid='${NEW_SERVER_UUID}';" >/dev/null
    test_run_cleanup_state
}
trap cleanup_agent_add_set EXIT

for classe in modbus phidget gpiod ups sms meteo audio imsg teleinfoedf shelly assistant; do
    case "${classe}" in
        modbus)      fields='{"hostname":"add-modbus-test","watchdog":600}' ;;
        phidget)     fields='{"hostname":"add-phidget-test","password":"","serial":123}' ;;
        gpiod)       fields='{}' ;;
        ups)         fields='{"host":"localhost","name":"test","admin_username":"test","admin_password":"test"}' ;;
        sms)         fields='{"ovh_service_name":"test","ovh_consumer_key":"test","ovh_application_key":"test","ovh_application_secret":"test"}' ;;
        meteo)       fields='{"code_insee":"12345","token":"test"}' ;;
        audio)       fields='{"language":"fr","device":"default","volume":50}' ;;
        imsg)        fields='{"jabber_id":"test@example.invalid","jabber_password":"test"}' ;;
        teleinfoedf) fields='{"port":"/dev/test","standard":false}' ;;
        shelly)      fields='{"hostname":"add-shelly-test","string_id":"test"}' ;;
        assistant)   fields='{}' ;;
    esac
    tech_id="ADD_${classe^^}"
    db_domain_query "DELETE FROM agent_${classe} WHERE agent_tech_id='${tech_id}';" >/dev/null
    db_domain_query "DELETE FROM dls WHERE tech_id='${tech_id}';" >/dev/null
    payload=$(jq -cn --argjson fields "${fields}" --arg server "${TEST_AGENT_UUID}" --arg tech_id "${tech_id}" \
        '$fields + {server_uuid:$server, agent_tech_id:$tech_id, description:"Agent créé"}')

    invalid=$(echo "${payload}" | jq -c 'del(.description)')
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/add" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${invalid}")
    assert_http_status 400 "${classe}/add refuse une description manquante"
    mqtt_capture_assert "${classe}/add invalide ne publie aucune commande" '[]'
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/add" "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 403 "${classe}/add refuse un accès insuffisant"
    mqtt_capture_assert "${classe}/add refusé ne publie aucune commande" '[]'
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/add" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 200 "${classe}/add crée l'agent"
    expected=$(mqtt_expected_command "${OLD_SERVER}" RESTART "${tech_id}" "${classe}" "${TEST_AGENT_UUID}")
    mqtt_capture_assert "${classe}/add publie RESTART au serveur initial" "[${expected}]"
    assert_db_count "agent_${classe}" 1 "${classe}/add insère l'agent" "agent_tech_id='${tech_id}'"
    assert_db_field dls name "Agent créé" "${classe}/add crée le plugin" "tech_id='${tech_id}'"
    assert_db_field dls package "Agent_${classe}" "${classe}/add attribue le package" "tech_id='${tech_id}'"
    if [[ "${classe}" == "assistant" ]]; then
        RESPONSE=$(api_call GET "/agent/list?classe=assistant" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
        assert_http_status 200 "Liste des agents assistant"
        assert_json_array_not_empty "${RESPONSE}" "agents" "Assistant présent dans la vue agents"
        RESPONSE=$(api_call_agent POST /run/agent/config "${TEST_DOMAIN_UUID}" "${TEST_AGENT_UUID}" "${tech_id}" \
            "${TEST_DOMAIN_SECRET}" '{"agent_classe":"assistant","version":"test-assistant","start_time":1}')
        assert_http_status 200 "Configuration runtime assistant chargée"
        assert_json_field "${RESPONSE}" "agent_tech_id" "${tech_id}" "Identité assistant chargée"
        assert_db_field agent_assistant version "test-assistant" "Version assistant enregistrée" "agent_tech_id='${tech_id}'"
        RESPONSE=$(api_call_agent POST /run/agent/config "${TEST_DOMAIN_UUID}" "00000000-0000-0000-0000-000000000000" "${tech_id}" \
            "${TEST_DOMAIN_SECRET}" '{"agent_classe":"assistant","version":"test-assistant","start_time":1}')
        assert_http_status 404 "Configuration assistant refusée sur un autre serveur"
    fi

    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/add" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 409 "${classe}/add refuse un doublon"
    mqtt_capture_assert "${classe}/add doublon ne publie aucune commande" '[]'
    changed=$(echo "${payload}" | jq -c '.description = "Agent modifié"')
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${changed}")
    assert_http_status 200 "${classe}/set modifie l'agent"
    mqtt_capture_assert "${classe}/set publie RESTART au serveur initial" "[${expected}]"
    assert_db_field "agent_${classe}" description "Agent modifié" "${classe}/set met à jour l'agent" "agent_tech_id='${tech_id}'"
    assert_db_field dls name "Agent créé" "${classe}/set préserve le plugin" "tech_id='${tech_id}'"
    missing=$(echo "${payload}" | jq -c '.agent_tech_id = "NO_SUCH_AGENT"')
    mqtt_capture_start "NO_SUCH_AGENT" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${missing}")
    assert_http_status 404 "${classe}/set refuse un agent inconnu"
    mqtt_capture_assert "${classe}/set inconnu ne publie aucune commande" '[]'
    assert_db_count "agent_${classe}" 0 "${classe}/set ne crée pas d'agent" "agent_tech_id='NO_SUCH_AGENT'"

    migrated=$(echo "${changed}" | jq -c --arg server "${NEW_SERVER_UUID}" '.server_uuid = $server')
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${migrated}")
    assert_http_status 200 "${classe}/set migre l'agent"
    assert_db_field "agent_${classe}" server_uuid "${NEW_SERVER_UUID}" "${classe}/set enregistre le nouveau serveur" "agent_tech_id='${tech_id}'"
    stop_old=$(mqtt_expected_command "${OLD_SERVER}" STOP "${tech_id}" "${classe}" "${TEST_AGENT_UUID}")
    restart_new=$(mqtt_expected_command "${NEW_SERVER}" RESTART "${tech_id}" "${classe}" "${NEW_SERVER_UUID}")
    mqtt_capture_assert "${classe}/set arrête l'ancien serveur avant de redémarrer sur le nouveau" "[${stop_old},${restart_new}]"

    for action in start stop restart; do
        mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
        RESPONSE=$(api_call POST "/agent/${action}" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
            "{\"agent_tech_id\":\"${tech_id}\"}")
        assert_http_status 200 "${classe} /agent/${action} après migration"
        expected_new=$(mqtt_expected_command "${NEW_SERVER}" "${action^^}" "${tech_id}" "${classe}" "${NEW_SERVER_UUID}")
        mqtt_capture_assert "${classe} /agent/${action} cible le nouveau serveur" "[${expected_new}]"
    done

    invalid=$(echo "${migrated}" | jq -c '.server_uuid = "invalide"')
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${invalid}")
    assert_http_status 400 "${classe}/set refuse un serveur invalide"
    mqtt_capture_assert "${classe}/set invalide ne publie aucune commande" '[]'
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" "${changed}")
    assert_http_status 403 "${classe}/set refuse un accès insuffisant"
    mqtt_capture_assert "${classe}/set refusé ne publie aucune commande" '[]'
    assert_db_field "agent_${classe}" server_uuid "${NEW_SERVER_UUID}" "${classe}/set refusé conserve le serveur" "agent_tech_id='${tech_id}'"

    missing_server=$(echo "${changed}" | jq -c '.server_uuid = "ffffffff-0000-0000-0000-000000000099"')
    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${missing_server}")
    assert_http_status 404 "${classe}/set refuse un serveur inexistant"
    mqtt_capture_assert "${classe}/set serveur inexistant ne publie aucune commande" '[]'
    assert_db_field "agent_${classe}" server_uuid "${NEW_SERVER_UUID}" "${classe}/set serveur inexistant conserve la configuration" "agent_tech_id='${tech_id}'"

    mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${changed}")
    assert_http_status 200 "${classe}/set migre vers le serveur initial"
    stop_new=$(mqtt_expected_command "${NEW_SERVER}" STOP "${tech_id}" "${classe}" "${NEW_SERVER_UUID}")
    mqtt_capture_assert "${classe}/set migration retour publie STOP puis RESTART" "[${stop_new},${expected}]"
    assert_db_field "agent_${classe}" server_uuid "${TEST_AGENT_UUID}" "${classe}/set restaure le serveur initial" "agent_tech_id='${tech_id}'"
    if [[ "${classe}" == "assistant" ]]; then
        mqtt_capture_start "${tech_id}" || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
        RESPONSE=$(api_call DELETE /agent/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "{\"agent_tech_id\":\"${tech_id}\"}")
        assert_http_status 200 "Suppression de l'assistant"
        mqtt_capture_assert "Suppression assistant publie STOP" "[${stop_old}]"
        assert_db_count agent_assistant 0 "Suppression de l'agent assistant" "agent_tech_id='${tech_id}'"
        assert_db_count dls 0 "Suppression du plugin assistant" "tech_id='${tech_id}'"
    fi
done

payload=$(jq -cn --arg server "${TEST_AGENT_UUID}" \
    '{server_uuid:$server, agent_tech_id:"ADD_MODBUS", description:"Autre classe"}')
RESPONSE=$(api_call POST /gpiod/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
assert_http_status 409 "Un identifiant existant dans une autre classe est refusé"
assert_db_count agent_gpiod 0 "Le doublon interclasse ne crée aucun agent" "agent_tech_id='ADD_MODBUS'"

db_domain_query "INSERT INTO dls SET tech_id='ADD_COLLISION', name='Existant', shortname='Existant', syn_id=2;" >/dev/null
payload=$(jq -cn --arg server "${TEST_AGENT_UUID}" \
    '{server_uuid:$server, agent_tech_id:"ADD_COLLISION", description:"Collision"}')
RESPONSE=$(api_call POST /gpiod/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
assert_http_status 409 "Un plugin DLS existant est refusé"
assert_db_count agent_gpiod 0 "La collision DLS ne crée aucun agent" "agent_tech_id='ADD_COLLISION'"
assert_db_field dls name "Existant" "La collision DLS ne modifie pas le plugin" "tech_id='ADD_COLLISION'"
db_domain_query "DELETE FROM dls WHERE tech_id='ADD_COLLISION';" >/dev/null

payload=$(jq -cn --arg server "${TEST_AGENT_UUID}" \
    '{server_uuid:$server, agent_tech_id:"ADD_ROLLBACK", description:"Rollback", hostname:"add-modbus-test", watchdog:600}')
RESPONSE=$(api_call POST /modbus/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
assert_http_status 500 "Une erreur SQL annule la création"
assert_db_count dls 0 "L'erreur SQL annule aussi le plugin" "tech_id='ADD_ROLLBACK'"

# Un UPDATE refuse par SQL ne doit publier ni STOP ni RESTART.
mqtt_capture_start ADD_MODBUS || { print_suite_summary "Suite 26 - Création et modification des agents"; exit 1; }
RESPONSE=$(api_call POST /modbus/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"server_uuid\":\"${NEW_SERVER_UUID}\",\"agent_tech_id\":\"ADD_MODBUS\",\"description\":\"Rollback\",\"hostname\":\"192.168.1.200\",\"watchdog\":600}")
assert_http_status 500 "Une erreur SQL annule la migration"
mqtt_capture_assert "La migration annulée ne publie aucune commande" '[]'
assert_db_field agent_modbus server_uuid "${TEST_AGENT_UUID}" "La migration annulée conserve le serveur initial" "agent_tech_id='ADD_MODBUS'"

print_suite_summary "Suite 26 - Création et modification des agents"
[[ ${TESTS_FAILED} -eq 0 ]]
