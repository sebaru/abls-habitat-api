#!/usr/bin/env bash
# Création et modification des agents configurables et de leurs plugins DLS.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 26 - Création et modification des agents"
ADMIN_TOKEN=$(make_admin_token)
READONLY_TOKEN=$(make_readonly_token)

for classe in modbus phidget gpiod ups sms meteo audio imsg teleinfoedf shelly; do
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
    esac
    tech_id="ADD_${classe^^}"
    db_domain_query "DELETE FROM agent_${classe} WHERE agent_tech_id='${tech_id}';" >/dev/null
    db_domain_query "DELETE FROM dls WHERE tech_id='${tech_id}';" >/dev/null
    payload=$(jq -cn --argjson fields "${fields}" --arg server "${TEST_AGENT_UUID}" --arg tech_id "${tech_id}" \
        '$fields + {server_uuid:$server, agent_tech_id:$tech_id, description:"Agent créé"}')

    RESPONSE=$(api_call POST "/${classe}/add" "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 403 "${classe}/add refuse un accès insuffisant"
    RESPONSE=$(api_call POST "/${classe}/add" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 200 "${classe}/add crée l'agent"
    assert_db_count "agent_${classe}" 1 "${classe}/add insère l'agent" "agent_tech_id='${tech_id}'"
    assert_db_field dls name "Agent créé" "${classe}/add crée le plugin" "tech_id='${tech_id}'"
    assert_db_field dls package "Agent_${classe}" "${classe}/add attribue le package" "tech_id='${tech_id}'"

    RESPONSE=$(api_call POST "/${classe}/add" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${payload}")
    assert_http_status 409 "${classe}/add refuse un doublon"
    changed=$(echo "${payload}" | jq -c '.description = "Agent modifié"')
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${changed}")
    assert_http_status 200 "${classe}/set modifie l'agent"
    assert_db_field "agent_${classe}" description "Agent modifié" "${classe}/set met à jour l'agent" "agent_tech_id='${tech_id}'"
    assert_db_field dls name "Agent créé" "${classe}/set préserve le plugin" "tech_id='${tech_id}'"
    missing=$(echo "${payload}" | jq -c '.agent_tech_id = "NO_SUCH_AGENT"')
    RESPONSE=$(api_call POST "/${classe}/set" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${missing}")
    assert_http_status 404 "${classe}/set refuse un agent inconnu"
    assert_db_count "agent_${classe}" 0 "${classe}/set ne crée pas d'agent" "agent_tech_id='NO_SUCH_AGENT'"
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

for classe in modbus phidget gpiod ups sms meteo audio imsg teleinfoedf shelly; do
    tech_id="ADD_${classe^^}"
    db_domain_query "DELETE FROM agent_${classe} WHERE agent_tech_id='${tech_id}';" >/dev/null
    db_domain_query "DELETE FROM dls WHERE tech_id='${tech_id}';" >/dev/null
done

print_suite_summary "Suite 26 - Création et modification des agents"
[[ ${TESTS_FAILED} -eq 0 ]]
