#!/usr/bin/env bash
# Capture des messages MQTT du domaine de test, après acquittement de l'abonnement.

# mqtt_capture_start: ouvre la capture des commandes pour l'identifiant d'agent fourni.
# Retourne 1 si l'abonnement MQTT ne peut pas être confirmé.
mqtt_capture_start() {
    mqtt_capture_start_topic "AGENT/+/+/$1"
}

# mqtt_capture_start_topic: ouvre la capture sur un filtre de topic relatif au domaine de test
# (sans le préfixe UUID). Retourne 1 si l'abonnement MQTT ne peut pas être confirmé.
mqtt_capture_start_topic() {
    local filter="$1" attempt
    MQTT_CAPTURE_FILE=$(mktemp) || return 1
    stdbuf -oL -eL mosquitto_sub -V mqttv311 -h 127.0.0.1 -p "${MQTT_PORT:-11883}" \
        -R -d -v -t "${TEST_DOMAIN_UUID}/${filter}" \
        >"${MQTT_CAPTURE_FILE}" 2>&1 &
    MQTT_CAPTURE_PID=$!
    for ((attempt=0; attempt<100; attempt++)); do
        if grep -q '^Subscribed (mid: [0-9]*): 0$' "${MQTT_CAPTURE_FILE}"; then
            return 0
        fi
        kill -0 "${MQTT_CAPTURE_PID}" 2>/dev/null || break
        sleep 0.05
    done
    _test_start
    _test_fail "Abonnement MQTT pour ${filter}" "$(cat "${MQTT_CAPTURE_FILE}")"
    mqtt_capture_cleanup
    return 1
}

# mqtt_capture_cleanup: arrête l'abonné et supprime son fichier temporaire.
mqtt_capture_cleanup() {
    if [[ -n "${MQTT_CAPTURE_PID:-}" ]]; then
        kill "${MQTT_CAPTURE_PID}" 2>/dev/null || true
        wait "${MQTT_CAPTURE_PID}" 2>/dev/null || true
        MQTT_CAPTURE_PID=""
    fi
    if [[ -n "${MQTT_CAPTURE_FILE:-}" ]]; then
        rm -f "${MQTT_CAPTURE_FILE}"
        MQTT_CAPTURE_FILE=""
    fi
}

# mqtt_capture_assert: vérifie l'ordre des topics et les champs attendus des payloads.
# Arguments: libellé et tableau JSON des commandes attendues.
mqtt_capture_assert() {
    local label="$1" expected="$2" messages
    sleep 0.5
    if ! kill -0 "${MQTT_CAPTURE_PID}" 2>/dev/null; then
        _test_start
        _test_fail "${label}" "Le client MQTT s'est arrêté: $(cat "${MQTT_CAPTURE_FILE}")"
        mqtt_capture_cleanup
        return 1
    fi
    kill "${MQTT_CAPTURE_PID}" 2>/dev/null || true
    wait "${MQTT_CAPTURE_PID}" 2>/dev/null || true
    MQTT_CAPTURE_PID=""
    messages=$(jq -Rsc --arg prefix "${TEST_DOMAIN_UUID}/" '
        split("\n") | map(select(startswith($prefix)) |
        capture("^(?<topic>[^ ]+)( (?<raw>.*))?$") |
        {topic, payload: (try (.raw | fromjson) catch null)})
    ' "${MQTT_CAPTURE_FILE}")
    _test_start
    if [[ -n "${messages}" ]] && echo "${messages}" | jq -e --argjson expected "${expected}" '
        . as $actual | length == ($expected | length) and
        all(range(0; length); . as $i |
            $actual[$i].topic == $expected[$i].topic and
            ($actual[$i].payload | type == "object") and
            all($expected[$i].payload | to_entries[]; . as $field |
                $actual[$i].payload[$field.key] == $field.value))
    ' >/dev/null 2>&1; then
        _test_pass "${label}"
    else
        _test_fail "${label}" "Attendu: ${expected}; reçu: ${messages}"
    fi
    mqtt_capture_cleanup
}

# mqtt_expected_command: construit une commande attendue avec son topic et son payload.
# Arguments: identifiant serveur, action, identifiant agent, classe, UUID serveur.
mqtt_expected_command() {
    jq -cn --arg domain "${TEST_DOMAIN_UUID}" --arg server "$1" --arg action "$2" \
        --arg agent "$3" --arg classe "$4" --arg uuid "$5" \
        '{topic:($domain + "/AGENT/" + $server + "/" + $action + "/" + $agent),
          payload:{server_tech_id:$server, agent_tech_id:$agent, agent_classe:$classe, server_uuid:$uuid}}'
}
