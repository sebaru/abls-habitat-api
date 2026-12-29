#!/usr/bin/env bash
# =============================================================================
# 25-ia-ollama.sh - Tests du fournisseur IA local Ollama
# =============================================================================
# Endpoints testés: GET /status (ollama_url), POST /domain/set (ia_provider/ia_model), POST /assistant/chat
# Un faux serveur Ollama (python3) écoute sur le port de ollama_url de la config test.
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 25 - IA / Ollama"

ADMIN_TOKEN=$(make_admin_token)
OLLAMA_URL=$(jq -r '.ollama_url' "${SCRIPT_DIR}/../config/abls-habitat-api.test.conf")
OLLAMA_PORT=$(echo "${OLLAMA_URL}" | sed -E 's#^https?://[^:/]+:([0-9]+).*#\1#')
TMP_DIR=$(mktemp -d)
restore_provider() {
    api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"ia_provider\":\"mistral\",\"ia_model\":\"\"}" >/dev/null
}
trap 'restore_provider; [[ -n "${OLLAMA_PID:-}" ]] && kill "${OLLAMA_PID}" 2>/dev/null; rm -rf "${TMP_DIR}"; test_run_cleanup_state' EXIT

# Faux serveur Ollama en streaming SSE: refuse toute requête avec Authorization, vérifie le modèle et stream=true.
# Le mode est choisi par un mot-clé dans le dernier message: MODE_SOURCE, MODE_SLOW (12s de silence), MODE_HANG (sans fin),
# "MODE_ACTION <action> <old> <new>" (bloc abls-action), MODE_LIST (indique si TEST_DLS figure dans le contexte),
# MODE_SNIPPET (court extrait ```dls cité dans une explication), MODE_LOOSE (barrière "  ```DLS " indentée),
# MODE_UNTAGGED (bloc ``` sans langage), "MODE_JSON <objet>" (bloc abls-action contenant l'objet tel quel)
cat > "${TMP_DIR}/ollama.py" <<'EOF'
import sys, json, time, os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
class H(BaseHTTPRequestHandler):
    def chunk(self, text, finish=None):
        data = {"choices": [{"index": 0, "delta": {"content": text}, "finish_reason": finish}]}
        self.wfile.write(("data: " + json.dumps(data) + "\n\n").encode())
        self.wfile.flush()
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        ok = (self.path == "/v1/chat/completions" and "Authorization" not in self.headers and
              body.get("model") == "qwen2.5:7b" and body.get("stream") is True and "response_format" not in body)
        if not ok:
            payload = json.dumps({"error": {"message": "bad request"}}).encode()
            self.send_response(400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
            return
        prompt = body["messages"][-1]["content"]
        if prompt == "MODE_HTTP_ERROR":
            payload = json.dumps({"error": {"message": "simulated rejection"}}).encode()
            self.send_response(429)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        try:
            if "MODE_HANG" in prompt:
                while True:
                    time.sleep(1)
                    self.wfile.write(b": keepalive\n\n")
                    self.wfile.flush()
            if "MODE_SLOW" in prompt:
                time.sleep(12)
            if prompt == "MODE_STREAM_ERROR":
                self.chunk("Début de réponse.")
                self.wfile.write(b'data: {"error":{"message":"simulated stream failure"}}\n\n')
                self.wfile.flush()
            elif prompt == "MODE_TRUNCATED":
                self.chunk("Réponse partielle.", "length")
            elif prompt.startswith("MODE_JSON "):
                self.chunk("Je propose une action.\n```abls-action\n" + prompt[len("MODE_JSON "):] + "\n```\n", "stop")
            elif prompt.startswith("MODE_ACTION "):
                _, action, old, new = prompt.split()
                self.chunk("Je propose le renommage.\n```abls-action\n")
                self.chunk(json.dumps({"action": action, "old_tech_id": old, "new_tech_id": new}) + "\n```\n", "stop")
            elif "MODE_LIST" in prompt:
                listed = any("\nTEST_DLS | " in m["content"] for m in body["messages"][:-1])
                self.chunk("listed" if listed else "missing", "stop")
            elif "MODE_AGENT_CONTEXT" in prompt:
                context = "\n".join(m["content"] for m in body["messages"][:-1])
                self.chunk("safe" if "TEST_PHIDGET" in context and "SENTINEL_PASSWORD_9821" not in context else "unsafe", "stop")
            elif "MODE_SYN_CONTEXT" in prompt:
                system = body["messages"][0]["content"]
                self.chunk("supported" if '"action":"syn_create"' in system and
                           "sans aucun module D.L.S associé" in system else "missing", "stop")
            elif "MODE_GENERAL_SYN" in prompt:
                system = body["messages"][0]["content"]
                self.chunk("redirect" if "liste des synoptiques" in system and
                           "sans aucun module D.L.S associé" in system and '"action":"syn_create"' not in system else "missing", "stop")
            elif "MODE_LOOSE" in prompt:
                self.chunk("Voici le module corrigé :\n  ```DLS \n/* module corrige, assez long pour etre complet */\n  ```\nFin.", "stop")
            elif "MODE_UNTAGGED" in prompt:
                self.chunk("Voici :\n```\n/* module corrige, assez long pour etre complet */\n```", "stop")
            elif "MODE_SNIPPET" in prompt:
                self.chunk("Cette ligne:\n```dls\nA;\n```\nlit une entrée.", "stop")
            elif "MODE_SOURCE" in prompt:
                self.chunk("Voici la correction.\n```dls-source\n")
                self.chunk("/* corrige */\n")
                self.chunk("```\n")
                self.chunk("Fin.", "stop")
            else:
                self.chunk("Module ")
                self.chunk("de test.", "stop")
            self.wfile.write(b"data: [DONE]\n\n")
        except (BrokenPipeError, ConnectionResetError):
            open(os.path.join(sys.argv[2], "cancelled"), "w").close()
    def log_message(self, *args): pass
ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
EOF
python3 "${TMP_DIR}/ollama.py" "${OLLAMA_PORT}" "${TMP_DIR}" &
OLLAMA_PID=$!
sleep 1

EDITOR_SOURCE="/* Module de test de l'assistant, source actuel */"
# chat_request <type de contexte> <message> [tech_id]: requête POST /assistant/chat
chat_request() {
    jq -cn --arg type "$1" --arg message "$2" --arg tech_id "${3:-TEST_DLS}" --arg source "${EDITOR_SOURCE}" \
       '{message:$message, context:(if $type == "dls_editor" then {type:$type, tech_id:$tech_id, sourcecode:$source}
                                    elif $type == "agent_detail" then {type:$type, agent_tech_id:$tech_id}
                                    else {type:$type} end)}'
}
# stream_call <fichier entêtes> <max-time> <requête>: corps SSE sur stdout
stream_call() {
    curl -s -N --max-time "$2" -D "$1" -X POST "${API_URL}/assistant/chat" \
        -H "Content-Type: application/json" -H "Authorization: Bearer ${ADMIN_TOKEN}" \
        -H "X-ABLS-DOMAIN: ${TEST_DOMAIN_UUID}" -d "$3"
}
# done_call <requête>: données JSON de l'événement 'done'
done_call() { done_event "$(stream_call "${TMP_DIR}/h" 30 "$1")"; }
# done_event <corps SSE>: données JSON de l'événement 'done'
done_event() { echo "$1" | sed -n '/^event: done$/{n;s/^data: //p}'; }
# check <code retour> <nom du test>
check() {
    _test_start
    if [[ "$1" -eq 0 ]]; then _test_pass "$2"; else _test_fail "$2" "condition fausse"; fi
}
CHAT_REQUEST=$(chat_request dls_editor "Explique ce module")

# =============================================================================
# TEST: GET /status expose ollama_url
# =============================================================================
log_info "Test: GET /status ollama_url"
RESPONSE=$(api_call GET /status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /status → HTTP 200"
assert_json_field "${RESPONSE}" "ollama_url" "${OLLAMA_URL}" "GET /status ollama_url correct"

# =============================================================================
# TEST: GET /assistant/status avant configuration: défauts Mistral, non configuré
# =============================================================================
log_info "Test: GET /assistant/status défauts Mistral"
RESPONSE=$(api_call GET /assistant/status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /assistant/status → HTTP 200"
assert_json_field "${RESPONSE}" "ia_provider" "mistral" "GET /assistant/status fournisseur mistral par défaut"
assert_json_field "${RESPONSE}" "ia_model" "devstral-medium-latest" "GET /assistant/status modèle mistral par défaut"
[[ $(jq -r '.ia_configured' <<< "${RESPONSE}") == false ]]; check $? "GET /assistant/status non configuré sans clé Mistral"

# =============================================================================
# TEST: POST /domain/set ia_provider=ollama et modèle avec ':'
# =============================================================================
log_info "Test: POST /domain/set ia_provider ollama"
RESPONSE=$(api_call POST /domain/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"domain_uuid\":\"${TEST_DOMAIN_UUID}\",\"ia_provider\":\"ollama\",\"ia_model\":\"qwen2.5:7b\"}")
assert_http_status 200 "POST /domain/set ia_provider ollama → HTTP 200"
assert_master_db_field "domains" "ia_provider" "ollama" "ia_provider ollama en BD" "domain_uuid='${TEST_DOMAIN_UUID}'"
assert_master_db_field "domains" "ia_model" "qwen2.5:7b" "ia_model qwen2.5:7b en BD" "domain_uuid='${TEST_DOMAIN_UUID}'"

# =============================================================================
# TEST: GET /assistant/status reflète le fournisseur et le modèle configurés
# =============================================================================
log_info "Test: GET /assistant/status fournisseur Ollama"
RESPONSE=$(api_call GET /assistant/status "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
assert_http_status 200 "GET /assistant/status ollama → HTTP 200"
assert_json_field "${RESPONSE}" "ia_provider" "ollama" "GET /assistant/status fournisseur ollama"
assert_json_field "${RESPONSE}" "ia_model" "qwen2.5:7b" "GET /assistant/status modèle qwen2.5:7b"
[[ $(jq -r '.ia_configured' <<< "${RESPONSE}") == true ]]; check $? "GET /assistant/status ollama configuré"

# =============================================================================
# TEST: POST /assistant/chat via Ollama, sans clé d'API, en SSE
# =============================================================================
log_info "Test: POST /assistant/chat via Ollama (SSE)"
BODY=$(stream_call "${TMP_DIR}/h1" 30 "${CHAT_REQUEST}")
grep -q '^HTTP/1.1 200' "${TMP_DIR}/h1"; check $? "POST /assistant/chat ollama → HTTP 200"
grep -qi '^Content-Type: text/event-stream' "${TMP_DIR}/h1"; check $? "POST /assistant/chat → text/event-stream"
[[ $(grep -c '^event: delta$' <<< "${BODY}") -eq 2 ]]; check $? "POST /assistant/chat relaie les 2 fragments"
DONE=$(done_event "${BODY}")
assert_json_field "${DONE}" "provider" "ollama" "POST /assistant/chat provider ollama"
assert_json_field "${DONE}" "model" "qwen2.5:7b" "POST /assistant/chat modèle qwen2.5:7b"
assert_json_field "${DONE}" "reply" "Module de test." "POST /assistant/chat réponse Ollama"
[[ $(jq -r '.sourcecode' <<< "${DONE}") == null ]]; check $? "POST /assistant/chat sans source proposé"
[[ $(jq -r '.action' <<< "${DONE}") == null ]]; check $? "POST /assistant/chat sans action proposée"

# =============================================================================
# TEST: extraction du bloc dls-source
# =============================================================================
log_info "Test: POST /assistant/chat bloc dls-source"
BODY=$(stream_call "${TMP_DIR}/h2" 30 "$(chat_request dls_editor MODE_SOURCE)")
DONE=$(done_event "${BODY}")
assert_json_field "${DONE}" "sourcecode" "/* corrige */" "POST /assistant/chat source extrait du bloc"
[[ "$(jq -r '.reply' <<< "${DONE}")" == $'Voici la correction.\n\nFin.' ]]; check $? "POST /assistant/chat réponse sans le bloc"
DONE=$(done_call "$(chat_request dls_editor MODE_SNIPPET)")
[[ $(jq -r '.sourcecode' <<< "${DONE}") == null ]]; check $? "POST /assistant/chat extrait dls court non pris pour le source"
[[ "$(jq -r '.reply' <<< "${DONE}")" == *'A;'* ]]; check $? "POST /assistant/chat extrait conservé dans la réponse"
DONE=$(done_call "$(chat_request dls_editor MODE_LOOSE)")
assert_json_field "${DONE}" "sourcecode" "/* module corrige, assez long pour etre complet */" "POST /assistant/chat barrière DLS indentée extraite"
[[ "$(jq -r '.reply' <<< "${DONE}")" == $'Voici le module corrigé :\n\nFin.' ]]; check $? "POST /assistant/chat réponse sans le source (barrière libre)"
DONE=$(done_call "$(chat_request dls_editor MODE_UNTAGGED)")
assert_json_field "${DONE}" "sourcecode" "/* module corrige, assez long pour etre complet */" "POST /assistant/chat bloc sans langage extrait"
assert_json_field "${DONE}" "reply" "Voici :" "POST /assistant/chat réponse sans le bloc sans langage"

# =============================================================================
# TEST: ping SSE pendant un silence du fournisseur, puis 429 si Ollama est occupé
# =============================================================================
log_info "Test: POST /assistant/chat ping et verrou Ollama"
stream_call "${TMP_DIR}/h3" 40 "$(chat_request general MODE_SLOW)" > "${TMP_DIR}/slow.txt" &
SLOW_PID=$!
sleep 2
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${CHAT_REQUEST}")
assert_http_status 429 "POST /assistant/chat pendant une génération → HTTP 429"
wait "${SLOW_PID}"
grep -q '^: ping$' "${TMP_DIR}/slow.txt"; check $? "POST /assistant/chat ping pendant le silence"
assert_json_field "$(done_event "$(cat "${TMP_DIR}/slow.txt")")" "reply" "Module de test." "POST /assistant/chat réponse après le silence"

# =============================================================================
# TEST: déconnexion du client → appel Ollama annulé et verrou libéré
# =============================================================================
log_info "Test: POST /assistant/chat annulé à la déconnexion du client"
stream_call "${TMP_DIR}/h4" 3 "$(chat_request general MODE_HANG)" >/dev/null
for _ in $(seq 1 30); do [[ -f "${TMP_DIR}/cancelled" ]] && break; sleep 1; done
[[ -f "${TMP_DIR}/cancelled" ]]; check $? "POST /assistant/chat connexion Ollama fermée"
sleep 1
BODY=$(stream_call "${TMP_DIR}/h5" 30 "${CHAT_REQUEST}")
assert_json_field "$(done_event "${BODY}")" "reply" "Module de test." "POST /assistant/chat verrou libéré après annulation"

# =============================================================================
# TEST: erreurs avant et après le début du SSE, puis finalisation d'une réponse tronquée
# =============================================================================
log_info "Test: POST /assistant/chat contrats d'erreur et finalisation"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "$(chat_request general MODE_HTTP_ERROR)")
assert_http_status 429 "Erreur fournisseur avant SSE → HTTP 429"
assert_json_field "${RESPONSE}" "api_error" "IA provider rate limit reached (ollama HTTP 429: simulated rejection)" \
    "Erreur fournisseur avant SSE → réponse JSON détaillée"
BODY=$(stream_call "${TMP_DIR}/h-error" 30 "$(chat_request general MODE_STREAM_ERROR)")
grep -q '^event: delta$' <<< "${BODY}"; check $? "Un delta précède l'erreur en cours de flux"
ERROR_EVENT=$(sed -n '/^event: error$/{n;s/^data: //p}' <<< "${BODY}")
assert_json_field "${ERROR_EVENT}" "api_status" "502" "Erreur après un delta → événement SSE error"
assert_json_field "${ERROR_EVENT}" "api_error" "IA provider request failed (ollama: simulated stream failure)" \
    "L'erreur SSE conserve les détails du fournisseur"
[[ -z $(done_event "${BODY}") ]]; check $? "Une erreur SSE n'est pas suivie d'un événement done"
DONE=$(done_call "$(chat_request general MODE_TRUNCATED)")
[[ $(jq -r '.reply' <<< "${DONE}") == *'Réponse partielle.'* && $(jq -r '.reply' <<< "${DONE}") == *'Réponse tronquée'* ]]
check $? "Le verrou est libéré après erreur et la réponse tronquée est signalée"

# =============================================================================
# TEST: contexte dls_list - action proposée et validée, jamais exécutée
# =============================================================================
log_info "Test: POST /assistant/chat contexte dls_list"
DONE=$(done_call "$(chat_request dls_list MODE_LIST)")
assert_json_field "${DONE}" "reply" "listed" "dls_list transmet la liste des DLS"
DONE=$(done_call "$(chat_request dls_list "MODE_ACTION dls_rename TEST_DLS TEST_DLS_IA")")
assert_json_field "${DONE}" "reply" "Je propose le renommage." "dls_list réponse sans le bloc"
assert_json_field "${DONE}" "action.action" "dls_rename" "dls_list action dls_rename"
assert_json_field "${DONE}" "action.old_tech_id" "TEST_DLS" "dls_list old_tech_id"
assert_json_field "${DONE}" "action.new_tech_id" "TEST_DLS_IA" "dls_list new_tech_id"
[[ $(jq -r '.sourcecode' <<< "${DONE}") == null ]]; check $? "dls_list sans source proposé"
[[ $(jq -r 'has("action_error")' <<< "${DONE}") == false ]]; check $? "dls_list sans action_error"
assert_db_count dls 1 "dls_list ne renomme pas" "tech_id='TEST_DLS'"
assert_db_count dls 0 "dls_list ne crée pas la cible" "tech_id='TEST_DLS_IA'"
for CASE in "dls_rename NO_SUCH_DLS TEST_DLS_IA" "dls_rename TEST_DLS SYS" "dls_rename SYS TEST_DLS_IA" \
            "dls_rename TEST_DLS BAD-ID" "dls_delete TEST_DLS TEST_DLS_IA"; do
    DONE=$(done_call "$(chat_request dls_list "MODE_ACTION ${CASE}")")
    [[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
    check $? "dls_list refuse '${CASE}'"
done

# =============================================================================
# TEST: contexte dls_editor - seul le module ouvert peut être renommé
# =============================================================================
log_info "Test: POST /assistant/chat contexte dls_editor"
DONE=$(done_call "$(chat_request dls_editor "MODE_ACTION dls_rename TEST_DLS TEST_DLS_IA")")
assert_json_field "${DONE}" "action.old_tech_id" "TEST_DLS" "dls_editor renommage du module ouvert"
DONE=$(done_call "$(chat_request dls_editor "MODE_ACTION dls_rename TEST_DLS TEST_DLS_IA" SYS)")
[[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
check $? "dls_editor refuse le renommage d'un autre module"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "$(chat_request dls_editor test NO_SUCH_DLS)")
assert_http_status 404 "dls_editor module inconnu → HTTP 404"

# =============================================================================
# TEST: actions dls_enable, dls_restart et dls_set - validées, jamais exécutées
# =============================================================================
log_info "Test: POST /assistant/chat actions dls_enable, dls_restart, dls_set"
db_domain_query "UPDATE dls SET enable=0 WHERE tech_id='TEST_DLS';" >/dev/null
db_domain_query "INSERT IGNORE INTO syns (parent_id, libelle, page, access_level) VALUES (1, 'Syn IA', 'TEST_SYN_IA', 0);" >/dev/null
TEST_SYN_IA_ID=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SYN_IA' LIMIT 1;")
DLS_ROW_BEFORE=$(db_domain_query "SELECT CONCAT_WS('|', syn_id, shortname, name, enable) FROM dls WHERE tech_id='TEST_DLS';")
# json_action <contexte> <objet JSON> [tech_id ouvert]: données de l'événement done
json_action() { done_call "$(chat_request "$1" "MODE_JSON $2" "${3:-TEST_DLS}")"; }
# refused <données done>: aucune action et une raison de refus
refused() { [[ $(jq -r '.action' <<< "$1") == null && -n $(jq -r '.action_error // empty' <<< "$1") ]]; }

DONE=$(json_action dls_list '{"action":"dls_enable","tech_id":"TEST_DLS","enable":true}')
assert_json_field "${DONE}" "action.action" "dls_enable" "dls_list action dls_enable"
assert_json_field "${DONE}" "action.shortname" "TestDLS" "dls_enable renvoie le nom court"
[[ $(jq -r '.action.enable' <<< "${DONE}") == true ]]; check $? "dls_enable enable=true"
DONE=$(json_action dls_editor '{"action":"dls_restart","tech_id":"TEST_DLS"}')
assert_json_field "${DONE}" "action.action" "dls_restart" "dls_editor action dls_restart du module ouvert"
DONE=$(json_action dls_list "{\"action\":\"dls_set\",\"tech_id\":\"TEST_DLS\",\"name\":\"Nouveau nom\",\"page\":\"TEST_SYN_IA\"}")
assert_json_field "${DONE}" "action.action" "dls_set" "dls_list action dls_set"
assert_json_field "${DONE}" "action.syn_id" "${TEST_SYN_IA_ID}" "dls_set syn_id de la page cible"
assert_json_field "${DONE}" "action.page" "TEST_SYN_IA" "dls_set page cible"
assert_json_field "${DONE}" "action.name" "Nouveau nom" "dls_set nouveau nom"
assert_json_field "${DONE}" "action.shortname" "TestDLS" "dls_set nom court conservé"
assert_json_field "${DONE}" "action.old_page" "HOME" "dls_set ancienne page"
[[ $(jq -r '.action.dls_id' <<< "${DONE}") == 10000 ]]; check $? "dls_set dls_id du module"

for CASE in '{"action":"dls_enable","tech_id":"TEST_DLS","enable":false}' \
            '{"action":"dls_enable","tech_id":"TEST_DLS","enable":"true"}' \
            '{"action":"dls_enable","tech_id":"SYS","enable":false}' \
            '{"action":"dls_restart","tech_id":"NO_SUCH_DLS"}' \
            '{"action":"dls_set","tech_id":"TEST_DLS"}' \
            '{"action":"dls_set","tech_id":"TEST_DLS","shortname":"TestDLS"}' \
            '{"action":"dls_set","tech_id":"TEST_DLS","page":"NO_SUCH_PAGE"}' \
            '{"action":"dls_set","tech_id":"TEST_DLS","name":""}' \
            '{"action":"dls_delete","tech_id":"TEST_DLS"}'; do
    DONE=$(json_action dls_list "${CASE}")
    refused "${DONE}"; check $? "dls_list refuse ${CASE}"
done
for CASE in '{"action":"dls_enable","tech_id":"SYS","enable":true}' '{"action":"dls_restart","tech_id":"SYS"}' \
            '{"action":"dls_set","tech_id":"SYS","name":"x"}'; do
    DONE=$(json_action dls_editor "${CASE}")
    refused "${DONE}"; check $? "dls_editor refuse ${CASE} (autre module)"
done
DONE=$(json_action general '{"action":"dls_restart","tech_id":"TEST_DLS"}')
[[ $(jq -r '.action' <<< "${DONE}") == null ]]; check $? "general ignore dls_restart"
[[ $(db_domain_query "SELECT CONCAT_WS('|', syn_id, shortname, name, enable) FROM dls WHERE tech_id='TEST_DLS';") == "${DLS_ROW_BEFORE}" ]]
check $? "Les actions proposées ne modifient pas le module"
db_domain_query "DELETE FROM syns WHERE page='TEST_SYN_IA';" >/dev/null

# =============================================================================
# TEST: contexte agents et actions sans exécution
# =============================================================================
log_info "Test: assistant contexte et actions agents"
db_domain_query "UPDATE agent_phidget SET password='SENTINEL_PASSWORD_9821' WHERE agent_tech_id='TEST_PHIDGET';" >/dev/null
DONE=$(done_call "$(chat_request agent_list MODE_AGENT_CONTEXT)")
assert_json_field "${DONE}" "reply" "safe" "Le contexte inclut l'agent mais pas son mot de passe"
db_domain_query "UPDATE agent_phidget SET password='' WHERE agent_tech_id='TEST_PHIDGET';" >/dev/null
DONE=$(done_call "$(chat_request agent_list 'MODE_JSON {"action":"agent_restart","agent_tech_id":"TEST_PHIDGET"}')")
assert_json_field "${DONE}" "action.action" "agent_restart" "agent_list propose le redémarrage"
assert_json_field "${DONE}" "action.agent_tech_id" "TEST_PHIDGET" "agent_list identifie l'agent"
assert_json_field "${DONE}" "action.agent_classe" "phidget" "agent_list renvoie la classe"
DONE=$(done_call "$(chat_request agent_detail 'MODE_JSON {"action":"agent_log_level","agent_tech_id":"TEST_PHIDGET","log_level":7}' TEST_PHIDGET)")
assert_json_field "${DONE}" "action.log_level" "7" "agent_detail propose le niveau de log"
for CASE in '{"action":"agent_enable","agent_tech_id":"TEST_PHIDGET","enable":"true"}' \
            '{"action":"agent_log_level","agent_tech_id":"TEST_PHIDGET","log_level":"7"}' \
            '{"action":"agent_restart","agent_tech_id":"NO_SUCH_AGENT"}' \
            '{"action":"agent_create","agent_tech_id":"TEST_PHIDGET","classe":"phidget"}' \
            '{"action":"agent_create","agent_tech_id":"NEW_AGENT","classe":"gpiod","server_tech_id":"NO_SUCH_SERVER"}' \
            '{"action":"agent_create","agent_tech_id":"NEW_AGENT","classe":"server"}'; do
    DONE=$(done_call "$(chat_request agent_list "MODE_JSON ${CASE}")")
    [[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
    check $? "agent_list refuse ${CASE}"
done
DONE=$(done_call "$(chat_request agent_detail 'MODE_JSON {"action":"agent_restart","agent_tech_id":"SYS"}' TEST_PHIDGET)")
[[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
check $? "agent_detail refuse un autre agent"
DONE=$(done_call "$(chat_request agent_list 'MODE_JSON {"action":"agent_create","agent_tech_id":"NEW_AGENT","classe":"gpiod"}')")
assert_json_field "${DONE}" "action.classe" "gpiod" "agent_list propose le formulaire de création"
DONE=$(done_call "$(chat_request agent_list 'MODE_JSON {"action":"agent_create","agent_tech_id":"NEW_AGENT","classe":"assistant"}')")
assert_json_field "${DONE}" "action.classe" "assistant" "agent_list propose le formulaire assistant"
db_domain_query "INSERT INTO agent_server (server_uuid, agent_tech_id, description) VALUES ('ffffffff-0000-0000-0000-0000000000bb', 'TEST_ASSIST_SERVER', 'Serveur IA');" >/dev/null
DONE=$(done_call "$(chat_request agent_list 'MODE_JSON {"action":"agent_create","agent_tech_id":"NEW_AGENT","classe":"gpiod","server_tech_id":"TEST_ASSIST_SERVER"}')")
assert_json_field "${DONE}" "action.server_uuid" "ffffffff-0000-0000-0000-0000000000bb" "agent_create préremplit le serveur vérifié"
db_domain_query "DELETE FROM agent_server WHERE agent_tech_id='TEST_ASSIST_SERVER';" >/dev/null
assert_db_count agents 0 "La proposition ne crée pas d'agent" "agent_tech_id='NEW_AGENT'"
DONE=$(done_call "$(chat_request agent_list 'MODE_JSON {"action":"agent_delete","agent_tech_id":"TEST_PHIDGET"}')")
assert_json_field "${DONE}" "action.action" "agent_delete" "agent_list propose une suppression"
[[ $(jq -r '.action | has("dls_count") and has("mappings_count") and has("references_count")' <<< "${DONE}") == true ]]
check $? "Suppression : aperçu des dépendances"
assert_db_count agents 1 "La proposition ne supprime pas l'agent" "agent_tech_id='TEST_PHIDGET'"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "$(chat_request agent_detail test NO_SUCH_AGENT)")
assert_http_status 404 "agent_detail inconnu → HTTP 404"

# =============================================================================
# TEST: contexte synoptiques et actions sans exécution
# =============================================================================
log_info "Test: assistant contexte et actions synoptiques"
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (1,'IA parent','TEST_IA_SYN',0);" >/dev/null
IA_SYN=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_IA_SYN';")
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (${IA_SYN},'IA fils','TEST_IA_CHILD',0);" >/dev/null
IA_CHILD=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_IA_CHILD';")
IA_DEST=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SYN';")
DONE=$(done_call "$(chat_request syn_list MODE_SYN_CONTEXT)")
assert_json_field "${DONE}" "reply" "supported" "syn_list transmet la création sans prérequis DLS au fournisseur"
DONE=$(done_call "$(chat_request general MODE_GENERAL_SYN)")
assert_json_field "${DONE}" "reply" "redirect" "Le contexte général oriente vers les synoptiques sans imposer de DLS"
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Onduleur OZOFW1\",\"page\":\"ONDULEUR_OZOFW1\"}")")
assert_json_field "${DONE}" "action.action" "syn_create" "syn_list propose la création d'un synoptique"
assert_json_field "${DONE}" "action.parent_id" "${IA_DEST}" "syn_create résout le parent accessible"
assert_json_field "${DONE}" "action.parent_page" "TEST_SYN" "syn_create retourne la page du parent vérifié"
assert_json_field "${DONE}" "action.libelle" "Onduleur OZOFW1" "syn_create conserve le libellé demandé"
assert_db_count syns 0 "La proposition ne crée pas de synoptique" "page='ONDULEUR_OZOFW1'"
IA_CREATE=$(jq -c '.action | {parent_id,libelle,page,access_level:0,image:"syn_maison.png"}' <<< "${DONE}")
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${IA_CREATE}")
assert_http_status 200 "Le formulaire peut créer le synoptique proposé sans DLS"
assert_db_count syns 1 "Le synoptique proposé est créé" "page='ONDULEUR_OZOFW1' AND parent_id=${IA_DEST}"
assert_db_count dls 0 "La création ne crée aucun DLS associé" "syn_id=(SELECT syn_id FROM syns WHERE page='ONDULEUR_OZOFW1')"
DONE=$(done_call "$(chat_request syn_list "MODE_JSON $(jq -cn --argjson parent "${IA_DEST}" \
    '{action:"syn_create",parent_id:$parent,libelle:("é"*128),page:("x"*32)}')")")
[[ $(jq -r '.action.libelle | length' <<< "${DONE}") == 128 && $(jq -r '.action.page | length' <<< "${DONE}") == 32 ]]
check $? "syn_create accepte les limites de 128 caractères UTF-8 et 32 caractères de page"
for CASE in "$(jq -cn --argjson parent "${IA_DEST}" '{action:"syn_create",parent_id:$parent,libelle:"",page:"NEW_SYN"}')" \
            "$(jq -cn --argjson parent "${IA_DEST}" '{action:"syn_create",parent_id:$parent,libelle:("x"*129),page:"NEW_SYN"}')" \
            "$(jq -cn --argjson parent "${IA_DEST}" '{action:"syn_create",parent_id:$parent,libelle:"Test",page:("x"*33)}')" \
            "{\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Test\",\"page\":\"test_syn\"}" \
            "{\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Test\",\"page\":\"bad page\"}" \
            "{\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Test\",\"page\":\"bad'page\"}" \
            "{\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Test\",\"page\":42}" \
            '{"action":"syn_create","parent_id":"1","libelle":"Test","page":"NEW_SYN"}' \
            '{"action":"syn_create","parent_id":0,"libelle":"Test","page":"NEW_SYN"}' \
            '{"action":"syn_create","parent_id":99999999,"libelle":"Test","page":"NEW_SYN"}' \
            '{"action":"syn_create","libelle":"Test","page":"NEW_SYN"}'; do
    DONE=$(done_call "$(chat_request syn_list "MODE_JSON ${CASE}")")
    [[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
    check $? "syn_create refuse ${CASE}"
done
DONE=$(done_call "$(chat_request dls_list "MODE_JSON {\"action\":\"syn_create\",\"parent_id\":${IA_DEST},\"libelle\":\"Test\",\"page\":\"NEW_SYN\"}")")
[[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
check $? "syn_create reste limité à la liste des synoptiques"
db_domain_query "DELETE FROM syns WHERE page='ONDULEUR_OZOFW1';" >/dev/null
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_set\",\"syn_id\":${IA_SYN},\"parent_id\":${IA_DEST}}")")
assert_json_field "${DONE}" "action.new_parent_id" "${IA_DEST}" "syn_list valide le changement de parent"
db_domain_query "UPDATE syns SET access_level=9 WHERE syn_id=${IA_CHILD};" >/dev/null
SAVED_ADMIN_TOKEN="${ADMIN_TOKEN}"
ADMIN_TOKEN=$(make_user_token)
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_create\",\"parent_id\":${IA_CHILD},\"libelle\":\"Test\",\"page\":\"NEW_SYN\"}")")
[[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
check $? "syn_create refuse un parent inaccessible"
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_set\",\"syn_id\":${IA_SYN},\"parent_id\":${IA_DEST}}")")
[[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
check $? "syn_list refuse le déplacement d'un sous-arbre inaccessible"
ADMIN_TOKEN="${SAVED_ADMIN_TOKEN}"
db_domain_query "UPDATE syns SET access_level=0 WHERE syn_id=${IA_CHILD};" >/dev/null
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_set\",\"syn_id\":${IA_SYN},\"libelle\":\"Nouveau\"}")")
assert_json_field "${DONE}" "action.action" "syn_set" "syn_list propose une modification"
assert_json_field "${DONE}" "action.new_libelle" "Nouveau" "syn_list retourne le libellé proposé"
assert_db_field syns libelle "IA parent" "La proposition ne modifie pas le synoptique" "syn_id=${IA_SYN}"
IA_SET=$(jq -c '.action | {syn_id, libelle:.new_libelle}' <<< "${DONE}")
db_domain_query "UPDATE syns SET page='TEST_IA_SYN_CURRENT' WHERE syn_id=${IA_SYN};" >/dev/null
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${IA_SET}")
assert_http_status 200 "syn_set applique la commande à l'état courant"
assert_db_field syns libelle "Nouveau" "syn_set modifie le libellé" "syn_id=${IA_SYN}"
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_delete\",\"syn_id\":${IA_SYN}}")")
assert_json_field "${DONE}" "action.action" "syn_delete" "syn_list propose une suppression"
[[ $(jq -r '.action | has("children_count") or has("impact_hash")' <<< "${DONE}") == false ]]
check $? "syn_delete ne calcule pas d'aperçu des dépendances"
assert_db_count syns 1 "La proposition ne supprime pas le synoptique" "syn_id=${IA_SYN}"
for CASE in "{\"action\":\"syn_set\",\"syn_id\":${IA_SYN},\"parent_id\":${IA_CHILD}}" \
            '{"action":"syn_delete","syn_id":1}' \
            '{"action":"syn_delete","syn_id":"10001"}' \
            '{"action":"syn_set","syn_id":99999999,"libelle":"Nouveau"}'; do
    DONE=$(done_call "$(chat_request syn_list "MODE_JSON ${CASE}")")
    [[ $(jq -r '.action' <<< "${DONE}") == null && -n $(jq -r '.action_error // empty' <<< "${DONE}") ]]
    check $? "syn_list refuse ${CASE}"
done
DONE=$(done_call "$(chat_request syn_list "MODE_JSON {\"action\":\"syn_delete\",\"syn_id\":${IA_SYN}}")")
IA_DELETE=$(jq -c '.action | {syn_id}' <<< "${DONE}")
db_domain_query "DELETE FROM syns WHERE syn_id=${IA_CHILD};
    INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (${IA_SYN},'Autre fils','TEST_IA_CHILD2',0);" >/dev/null
RESPONSE=$(api_call DELETE /syn/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${IA_DELETE}")
assert_http_status 200 "syn_delete applique la commande aux dépendances actuelles"
assert_db_field syns parent_id 1 "syn_delete rattache le fils au parent" "page='TEST_IA_CHILD2'"
db_domain_query "DELETE FROM syns WHERE page='TEST_IA_CHILD2';" >/dev/null

# =============================================================================
# TEST: contexte general - ni action ni source
# =============================================================================
log_info "Test: POST /assistant/chat contexte general"
DONE=$(done_call "$(chat_request general "MODE_ACTION dls_rename TEST_DLS TEST_DLS_IA")")
[[ $(jq -r '.action' <<< "${DONE}") == null && $(jq -r 'has("action_error")' <<< "${DONE}") == false ]]
check $? "general n'interprète pas les actions"
DONE=$(done_call "$(chat_request general MODE_SOURCE)")
[[ $(jq -r '.sourcecode' <<< "${DONE}") == null ]]; check $? "general ne propose pas de source"

# =============================================================================
# TEST: requêtes invalides
# =============================================================================
log_info "Test: POST /assistant/chat requêtes invalides"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"message":"","context":{"type":"general"}}')
assert_http_status 400 "message vide → HTTP 400"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"message":"test","context":{"type":"nope"}}')
assert_http_status 400 "contexte inconnu → HTTP 400"
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"message":"test"}')
assert_http_status 400 "contexte absent → HTTP 400"

# =============================================================================
# TEST: POST /assistant/chat avec Ollama indisponible
# =============================================================================
log_info "Test: POST /assistant/chat Ollama indisponible"
kill "${OLLAMA_PID}" 2>/dev/null; wait "${OLLAMA_PID}" 2>/dev/null; OLLAMA_PID=""
RESPONSE=$(api_call POST /assistant/chat "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "${CHAT_REQUEST}")
assert_http_status 502 "POST /assistant/chat ollama indisponible → HTTP 502"
[[ "$(jq -r '.api_error' <<< "${RESPONSE}")" == "IA provider request failed (ollama:"* ]]; check $? "POST /assistant/chat ollama indisponible → erreur JSON"

print_suite_summary "Suite 25 - IA / Ollama"
[[ ${TESTS_FAILED} -eq 0 ]]
