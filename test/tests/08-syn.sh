#!/usr/bin/env bash
# =============================================================================
# 08-syn.sh - Tests des synoptiques
# =============================================================================
# Endpoints testés: GET /syn/list, GET /syn/child, GET /syn/show,
#                   POST /syn/set, POST /syn/save, POST /syn/clic,
#                   POST /syn/ack, POST /syn/move, POST /syn/set_cadran,
#                   DELETE /syn/delete,
#                   GET /syn/camera/list, POST /syn/camera/add,
#                   DELETE /syn/camera/delete
# =============================================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 08 - Synoptiques"

ADMIN_TOKEN=$(make_admin_token)
USER_TOKEN=$(make_user_token)
READONLY_TOKEN=$(make_readonly_token)

# =============================================================================
# TEST: GET /syn/list
# =============================================================================
log_info "Test: GET /syn/list"
RESPONSE=$(api_call GET /syn/list "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /syn/list → HTTP 200"
assert_json_array_not_empty "${RESPONSE}" "synoptiques" "GET /syn/list retourne des synoptiques"

# HOME doit être dans la liste
HOME_FOUND=$(echo "${RESPONSE}" | jq -r '.synoptiques[] | select(.page == "HOME") | .page' 2>/dev/null)
_test_start
if [[ "${HOME_FOUND}" == "HOME" ]]; then
    _test_pass "GET /syn/list contient le synoptique HOME"
else
    _test_fail "GET /syn/list ne contient pas le synoptique HOME" "${RESPONSE}"
fi

# Cohérence avec la BD
SYNS_IN_DB=$(db_domain_query "SELECT COUNT(*) FROM syns;")
SYNS_IN_API=$(echo "${RESPONSE}" | jq '.synoptiques | length' 2>/dev/null)
_test_start
if [[ "${SYNS_IN_API}" == "${SYNS_IN_DB}" ]]; then
    _test_pass "GET /syn/list nombre cohérent avec BD (${SYNS_IN_DB})"
else
    _test_fail "GET /syn/list nombre incohérent" "API=${SYNS_IN_API}, BD=${SYNS_IN_DB}"
fi

log_info "Test: POST /syn/set_cadran - réglage d'un visuel de test"
db_domain_query "INSERT INTO mnemos_VISUEL (tech_id, acronyme, forme, libelle, used) \
    VALUES ('TEST_DLS', 'TEST_VISUEL', 'rectangle', 'Mnémo VISUEL de test', 1) \
    ON DUPLICATE KEY UPDATE used=1;" >/dev/null
RESPONSE=$(api_call POST /syn/set_cadran "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","acronyme":"TEST_VISUEL","valeur":50}')
assert_http_status 200 "POST /syn/set_cadran → HTTP 200"

# =============================================================================
# TEST: GET /syn/child
# =============================================================================
log_info "Test: GET /syn/child?page=HOME"
RESPONSE=$(api_call GET "/syn/child?page=HOME" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /syn/child → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.' >/dev/null 2>&1; then
    _test_pass "GET /syn/child retourne du JSON valide"
else
    _test_fail "GET /syn/child ne retourne pas du JSON valide" "${RESPONSE}"
fi

# =============================================================================
# TEST: GET /syn/show
# =============================================================================
log_info "Test: GET /syn/show?page=HOME"
RESPONSE=$(api_call GET "/syn/show?page=HOME" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /syn/show → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.' >/dev/null 2>&1; then
    _test_pass "GET /syn/show retourne du JSON valide"
else
    _test_fail "GET /syn/show ne retourne pas du JSON valide" "${RESPONSE}"
fi

# =============================================================================
# TEST: POST /syn/set - Modifier le libellé du synoptique TEST_SYN
# =============================================================================
log_info "Test: POST /syn/set - modification libellé"
TEST_SYN_ID=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SYN' LIMIT 1;")
[[ -z "${TEST_SYN_ID}" ]] && TEST_SYN_ID=2

RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"libelle\":\"Synoptique Test Modifié\",\"page\":\"TEST_SYN\",\"access_level\":6,\"place\":0}")

assert_http_status 200 "POST /syn/set → HTTP 200"

LIB_DB=$(db_domain_query "SELECT libelle FROM syns WHERE syn_id=${TEST_SYN_ID} LIMIT 1;")
_test_start
if [[ "${LIB_DB}" == "Synoptique Test Modifié" ]]; then
    _test_pass "POST /syn/set libellé mis à jour en BD"
else
    _test_fail "POST /syn/set libellé non mis à jour en BD" "BD='${LIB_DB}'"
fi

# Restaurer
api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"libelle\":\"Synoptique Test\",\"page\":\"TEST_SYN\",\"access_level\":6,\"place\":0}" >/dev/null

log_info "Test: POST /syn/set - readonly (accès insuffisant)"
RESPONSE=$(api_call POST /syn/set "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"libelle\":\"Tentative\",\"page\":\"TEST_SYN\",\"access_level\":0,\"place\":0}")
assert_http_status 403 "POST /syn/set readonly → HTTP 403"

# =============================================================================
# TEST: POST /syn/set - validation et atomicité
# =============================================================================
log_info "Test: POST /syn/set - validation transactionnelle"
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (1,'Parent IA','TEST_SET_PARENT',0);" >/dev/null
SET_PARENT=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SET_PARENT';")
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (${SET_PARENT},'Fils IA','TEST_SET_CHILD',0);" >/dev/null
SET_CHILD=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SET_CHILD';")
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${SET_CHILD}}")
assert_http_status 400 "POST /syn/set refuse un cycle"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${SET_PARENT}}")
assert_http_status 400 "POST /syn/set refuse son propre parent"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":99999999,\"libelle\":\"Absent\"}")
assert_http_status 404 "POST /syn/set refuse une cible inconnue"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":99999999,\"libelle\":\"Incorrect\"}")
assert_http_status 404 "POST /syn/set refuse un parent inconnu"
assert_db_field syns libelle "Parent IA" "POST /syn/set ne modifie pas le libellé si le parent est inconnu" "syn_id=${SET_PARENT}"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${TEST_SYN_ID},\"libelle\":null}")
assert_http_status 400 "POST /syn/set refuse un libellé null"
assert_db_field syns parent_id 1 "POST /syn/set ne déplace pas un synoptique si le libellé est invalide" "syn_id=${SET_PARENT}"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":4294967297}")
assert_http_status 400 "POST /syn/set refuse un parent hors plage"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":\"1\"}")
assert_http_status 400 "POST /syn/set refuse un parent non entier"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":null}")
assert_http_status 400 "POST /syn/set refuse un parent null"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"syn_id":4294967297,"libelle":"Incorrect"}')
assert_http_status 400 "POST /syn/set refuse une cible hors plage"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"syn_id":null,"libelle":"Incorrect"}')
assert_http_status 400 "POST /syn/set refuse une cible null"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"mode_affichage\":true}")
assert_http_status 200 "POST /syn/set accepte un mode d'affichage booléen"
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"mode_affichage\":1}")
assert_http_status 400 "POST /syn/set exige un mode d'affichage booléen"
db_domain_query "UPDATE syns SET access_level=9 WHERE syn_id=${SET_CHILD};" >/dev/null
RESPONSE=$(api_call POST /syn/set "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${SET_CHILD}}")
assert_http_status 404 "POST /syn/set refuse un parent inaccessible"
RESPONSE=$(api_call POST /syn/set "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${TEST_SYN_ID}}")
assert_http_status 403 "POST /syn/set refuse le déplacement d'un sous-arbre inaccessible"
db_domain_query "UPDATE syns SET access_level=0 WHERE syn_id=${SET_CHILD};" >/dev/null
RESPONSE=$(api_call POST /syn/set "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"parent_id\":${TEST_SYN_ID}}")
assert_http_status 200 "POST /syn/set accepte un changement de parent"
assert_db_field syns parent_id "${TEST_SYN_ID}" "POST /syn/set met à jour le parent" "syn_id=${SET_PARENT}"
db_domain_query "UPDATE syns SET parent_id=1 WHERE syn_id=${SET_PARENT};" >/dev/null
RESPONSE=$(api_call POST /syn/set "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${SET_PARENT},\"libelle\":\"Incorrect\",\"page\":\"HOME\"}")
assert_http_status 409 "POST /syn/set refuse une page déjà utilisée"
assert_db_field syns libelle "Parent IA" "POST /syn/set ne modifie aucun champ en cas d'erreur" "syn_id=${SET_PARENT}"
db_domain_query "DELETE FROM syns WHERE syn_id=${SET_PARENT};" >/dev/null

# =============================================================================
# TEST: POST /syn/save - Sauvegarder l'image d'un synoptique
# =============================================================================
log_info "Test: POST /syn/save - sauvegarde image synoptique"
TINY_PNG="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg=="
RESPONSE=$(api_call POST /syn/save "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"visuels\":[]}")

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "POST /syn/save → HTTP 200"
else
    _test_fail "POST /syn/save" "attendu: 200, reçu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: POST /syn/clic - Clic sur un élément du synoptique
# =============================================================================
log_info "Test: POST /syn/clic - action clic"
RESPONSE=$(api_call POST /syn/clic "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"tech_id\":\"TEST_DLS\",\"acronyme\":\"TEST_VISUEL\"}")

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" || "${LAST_HTTP_CODE}" == "400" || "${LAST_HTTP_CODE}" == "404" ]]; then
    _test_pass "POST /syn/clic → HTTP ${LAST_HTTP_CODE} (pas d'erreur 500)"
else
    _test_fail "POST /syn/clic" "code HTTP inattendu: ${LAST_HTTP_CODE}"
fi
RESPONSE=$(api_call POST /syn/clic "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"tech_id\":\"TEST_DLS\",\"acronyme\":\"TEST_VISUEL\",\"long\":\"true\"}")
assert_http_status 400 "POST /syn/clic refuse un long non booléen"

# =============================================================================
# TEST: POST /syn/ack - Acquittement alarme depuis synoptique
# =============================================================================
log_info "Test: POST /syn/ack - acquittement"
RESPONSE=$(api_call POST /syn/ack "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    '{"tech_id":"TEST_DLS","acronyme":"TEST_MSG"}')

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" || "${LAST_HTTP_CODE}" == "400" ]]; then
    _test_pass "POST /syn/ack → HTTP ${LAST_HTTP_CODE} (pas d'erreur 500)"
else
    _test_fail "POST /syn/ack" "code HTTP inattendu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: POST /syn/move - Déplacer un synoptique enfant en top/bottom
# =============================================================================
log_info "Test: POST /syn/move - move to top/bottom"
HOME_SYN_ID=$(db_domain_query "SELECT syn_id FROM syns WHERE page='HOME' LIMIT 1;")

if [[ -n "${HOME_SYN_ID}" ]]; then
    db_domain_query "DELETE FROM syns WHERE page IN ('TEST_MOVE_TOP_A','TEST_MOVE_TOP_B','TEST_MOVE_TOP_C');" >/dev/null 2>&1 || true
    db_domain_query "INSERT INTO syns (parent_id, libelle, page, access_level, place) VALUES (${HOME_SYN_ID}, 'Move A', 'TEST_MOVE_TOP_A', 0, 1000);" >/dev/null 2>&1
    db_domain_query "INSERT INTO syns (parent_id, libelle, page, access_level, place) VALUES (${HOME_SYN_ID}, 'Move B', 'TEST_MOVE_TOP_B', 0, 1001);" >/dev/null 2>&1
    db_domain_query "INSERT INTO syns (parent_id, libelle, page, access_level, place) VALUES (${HOME_SYN_ID}, 'Move C', 'TEST_MOVE_TOP_C', 0, 1002);" >/dev/null 2>&1

    RESPONSE=$(api_call POST /syn/move "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        '{"page":"TEST_MOVE_TOP_B","direction":"top"}')
    assert_http_status 200 "POST /syn/move top → HTTP 200"

    TOP_PAGE=$(db_domain_query "SELECT page FROM syns WHERE parent_id=${HOME_SYN_ID} AND page IN ('TEST_MOVE_TOP_A','TEST_MOVE_TOP_B','TEST_MOVE_TOP_C') ORDER BY place ASC LIMIT 1;")
    _test_start
    if [[ "${TOP_PAGE}" == "TEST_MOVE_TOP_B" ]]; then
        _test_pass "POST /syn/move top: élément placé en tête"
    else
        _test_fail "POST /syn/move top: ordre inattendu" "top=${TOP_PAGE}"
    fi

    RESPONSE=$(api_call POST /syn/move "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        '{"page":"TEST_MOVE_TOP_B","direction":"bottom"}')
    assert_http_status 200 "POST /syn/move bottom → HTTP 200"

    BOTTOM_PAGE=$(db_domain_query "SELECT page FROM syns WHERE parent_id=${HOME_SYN_ID} AND page IN ('TEST_MOVE_TOP_A','TEST_MOVE_TOP_B','TEST_MOVE_TOP_C') ORDER BY place DESC LIMIT 1;")
    _test_start
    if [[ "${BOTTOM_PAGE}" == "TEST_MOVE_TOP_B" ]]; then
        _test_pass "POST /syn/move bottom: élément placé en fin"
    else
        _test_fail "POST /syn/move bottom: ordre inattendu" "bottom=${BOTTOM_PAGE}"
    fi

    RESPONSE=$(api_call POST /syn/move "${READONLY_TOKEN}" "${TEST_DOMAIN_UUID}" \
        '{"page":"TEST_MOVE_TOP_B","direction":"top"}')
    assert_http_status 403 "POST /syn/move readonly → HTTP 403"

    db_domain_query "DELETE FROM syns WHERE page IN ('TEST_MOVE_TOP_A','TEST_MOVE_TOP_B','TEST_MOVE_TOP_C');" >/dev/null 2>&1 || true
else
    log_warn "Synoptique HOME introuvable, tests move top/bottom ignorés"
fi

# =============================================================================
# TEST: POST /syn/move - Déplacer un élément du synoptique
# =============================================================================
log_info "Test: POST /syn/move - déplacement élément"
RESPONSE=$(api_call POST /syn/move "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
    "{\"syn_id\":${TEST_SYN_ID},\"tech_id\":\"TEST_DLS\",\"acronyme\":\"TEST_DI\",\"posx\":10,\"posy\":20}")

_test_start
if [[ "${LAST_HTTP_CODE}" == "200" || "${LAST_HTTP_CODE}" == "400" ]]; then
    _test_pass "POST /syn/move → HTTP ${LAST_HTTP_CODE} (pas d'erreur 500)"
else
    _test_fail "POST /syn/move" "code HTTP inattendu: ${LAST_HTTP_CODE}"
fi

# =============================================================================
# TEST: GET /syn/camera/list
# =============================================================================
log_info "Test: GET /syn/camera/list?syn_id=1"
RESPONSE=$(api_call GET "/syn/camera/list?syn_id=1" "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")

assert_http_status 200 "GET /syn/camera/list → HTTP 200"
_test_start
if echo "${RESPONSE}" | jq -e '.' >/dev/null 2>&1; then
    _test_pass "GET /syn/camera/list retourne du JSON valide"
else
    _test_fail "GET /syn/camera/list ne retourne pas du JSON valide" "${RESPONSE}"
fi

# =============================================================================
# TEST: POST /syn/camera/add + DELETE /syn/camera/delete
# =============================================================================
log_info "Test: POST /syn/camera/add - ajout caméra au synoptique TEST_SYN"
CAM_ID=$(db_domain_query "SELECT camera_id FROM cameras WHERE name='Camera-Test-02' LIMIT 1;")

if [[ -n "${CAM_ID}" ]]; then
    # Supprimer d'abord si existe déjà
    db_domain_query "DELETE FROM syn_cameras WHERE syn_id=${TEST_SYN_ID} AND camera_id=${CAM_ID};" >/dev/null 2>&1 || true

    SYN_CAM_COUNT_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM syn_cameras WHERE syn_id=${TEST_SYN_ID};")
    RESPONSE=$(api_call POST /syn/camera/add "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        "{\"syn_id\":${TEST_SYN_ID},\"camera_id\":${CAM_ID}}")

    assert_http_status 200 "POST /syn/camera/add → HTTP 200"

    SYN_CAM_COUNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM syn_cameras WHERE syn_id=${TEST_SYN_ID};")
    _test_start
    if [[ "$((SYN_CAM_COUNT_BEFORE + 1))" == "${SYN_CAM_COUNT_AFTER}" ]]; then
        _test_pass "POST /syn/camera/add: association créée en BD"
    else
        _test_fail "POST /syn/camera/add: association non créée en BD" \
            "avant=${SYN_CAM_COUNT_BEFORE}, après=${SYN_CAM_COUNT_AFTER}"
    fi

    log_info "Test: DELETE /syn/camera/delete - suppression association"
    SYN_CAMERA_ID=$(db_domain_query "SELECT syn_camera_id FROM syn_cameras WHERE syn_id=${TEST_SYN_ID} AND camera_id=${CAM_ID} LIMIT 1;")
    RESPONSE=$(api_call DELETE /syn/camera/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        "{\"syn_camera_id\":${SYN_CAMERA_ID}}")

    assert_http_status 200 "DELETE /syn/camera/delete → HTTP 200"

    SYN_CAM_COUNT_DEL=$(db_domain_query "SELECT COUNT(*) FROM syn_cameras WHERE syn_id=${TEST_SYN_ID} AND camera_id=${CAM_ID};")
    _test_start
    if [[ "${SYN_CAM_COUNT_DEL}" == "0" ]]; then
        _test_pass "DELETE /syn/camera/delete: association supprimée de la BD"
    else
        _test_fail "DELETE /syn/camera/delete: association toujours présente en BD"
    fi
else
    log_warn "Camera-Test-02 introuvable, tests syn/camera/add et delete ignorés"
fi

# =============================================================================
# TEST: DELETE /syn/delete - Suppression du synoptique TEST_SYN
# =============================================================================
log_info "Test: DELETE /syn/delete - synoptique TEST_SYN"
# Créer un synoptique temporaire
db_domain_query "INSERT IGNORE INTO syns (parent_id, libelle, page, access_level) VALUES (1, 'Syn Temp Delete', 'TEST_SYN_DEL', 0);" >/dev/null 2>&1 || true
SYN_DEL_ID=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_SYN_DEL' LIMIT 1;")

if [[ -n "${SYN_DEL_ID}" ]]; then
    SYN_CNT_BEFORE=$(db_domain_query "SELECT COUNT(*) FROM syns;")
    RESPONSE=$(api_call DELETE /syn/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" \
        "{\"syn_id\":${SYN_DEL_ID}}")

    assert_http_status 200 "DELETE /syn/delete → HTTP 200"
    assert_json_field "${RESPONSE}" "syn_id" "${SYN_DEL_ID}" "DELETE /syn/delete retourne l'identifiant"
    assert_json_field "${RESPONSE}" "page" "TEST_SYN_DEL" "DELETE /syn/delete retourne la page"
    assert_json_field "${RESPONSE}" "parent_id" "1" "DELETE /syn/delete retourne le parent"

    SYN_CNT_AFTER=$(db_domain_query "SELECT COUNT(*) FROM syns;")
    _test_start
    if [[ "$((SYN_CNT_BEFORE - 1))" == "${SYN_CNT_AFTER}" ]]; then
        _test_pass "DELETE /syn/delete: synoptique supprimé de la BD"
    else
        _test_fail "DELETE /syn/delete: compteur incohérent" \
            "avant=${SYN_CNT_BEFORE}, après=${SYN_CNT_AFTER}"
    fi
else
    log_warn "Création du synoptique temporaire échouée, test delete ignoré"
fi

log_info "Test: DELETE /syn/delete - rattachement des dépendances"
RESPONSE=$(api_call DELETE /syn/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" '{"syn_id":1}')
assert_http_status 403 "DELETE /syn/delete protège la racine"
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES
    (1,'Restricted target','TEST_DEL_RESTRICTED',9);" >/dev/null
DEL_RESTRICTED=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_DEL_RESTRICTED';")
RESPONSE=$(api_call DELETE /syn/delete "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" "{\"syn_id\":${DEL_RESTRICTED}}")
assert_http_status 404 "DELETE /syn/delete refuse une cible inaccessible"
db_domain_query "DELETE FROM syns WHERE syn_id=${DEL_RESTRICTED};" >/dev/null
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level,place) VALUES
    (1,'Delete parent','TEST_DEL_PARENT',0,100),
    (1,'Existing sibling','TEST_DEL_SIBLING',0,101);" >/dev/null
DEL_PARENT=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_DEL_PARENT';")
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level,place) VALUES
    (${DEL_PARENT},'High child','TEST_DEL_HIGH',9,2),
    (${DEL_PARENT},'First child','TEST_DEL_FIRST',0,1);
    INSERT INTO dls (tech_id,syn_id,name,shortname) VALUES ('TEST_DEL_DLS',${DEL_PARENT},'Test','Test');
    INSERT INTO tableau (titre,syn_id) VALUES ('TEST_DEL_TABLEAU',${DEL_PARENT});
    INSERT INTO syn_cameras (syn_id,camera_id) SELECT ${DEL_PARENT},camera_id FROM cameras WHERE name IN ('Camera-Test-01','Camera-Test-02');
    INSERT IGNORE INTO syn_cameras (syn_id,camera_id) SELECT 1,camera_id FROM cameras WHERE name='Camera-Test-01';" >/dev/null
DEL_HIGH=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_DEL_HIGH';")
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (${DEL_HIGH},'Grandchild','TEST_DEL_GRANDCHILD',0);" >/dev/null
RESPONSE=$(api_call DELETE /syn/delete "${USER_TOKEN}" "${TEST_DOMAIN_UUID}" "{\"syn_id\":${DEL_PARENT}}")
assert_http_status 200 "DELETE /syn/delete ignore l'ancien mode cascade"
DEL_STATE=$(db_domain_query "SELECT
    (SELECT COUNT(*) FROM syns WHERE page IN ('TEST_DEL_HIGH','TEST_DEL_FIRST') AND parent_id=1) +
    (SELECT COUNT(*) FROM syns WHERE page='TEST_DEL_GRANDCHILD' AND parent_id=${DEL_HIGH}) +
    (SELECT COUNT(*) FROM dls WHERE tech_id='TEST_DEL_DLS' AND syn_id=1) +
    (SELECT COUNT(*) FROM tableau WHERE titre='TEST_DEL_TABLEAU' AND syn_id=1) +
    (SELECT COUNT(*) FROM syn_cameras sc JOIN cameras c USING(camera_id) WHERE sc.syn_id=1 AND c.name IN ('Camera-Test-01','Camera-Test-02'));")
_test_start
if [[ "${DEL_STATE}" == "7" ]]; then
    _test_pass "DELETE /syn/delete conserve les fils, DLS, tableaux et caméras sans doublon"
else
    _test_fail "DELETE /syn/delete rattachement incorrect" "résultat=${DEL_STATE}"
fi
DEL_ORDER=$(db_domain_query "SELECT GROUP_CONCAT(page ORDER BY place, syn_id) FROM syns WHERE page IN ('TEST_DEL_SIBLING','TEST_DEL_FIRST','TEST_DEL_HIGH');")
_test_start
if [[ "${DEL_ORDER}" == "TEST_DEL_SIBLING,TEST_DEL_FIRST,TEST_DEL_HIGH" ]]; then
    _test_pass "DELETE /syn/delete conserve l'ordre des fils après les frères existants"
else
    _test_fail "DELETE /syn/delete ordre incorrect" "ordre=${DEL_ORDER}"
fi
db_domain_query "DELETE FROM syns WHERE page IN ('TEST_DEL_HIGH','TEST_DEL_FIRST','TEST_DEL_SIBLING');
    DELETE FROM dls WHERE tech_id='TEST_DEL_DLS'; DELETE FROM tableau WHERE titre='TEST_DEL_TABLEAU';
    DELETE sc FROM syn_cameras sc JOIN cameras c USING(camera_id) WHERE sc.syn_id=1 AND c.name IN ('Camera-Test-01','Camera-Test-02');" >/dev/null

log_info "Test: DELETE /syn/delete - annulation en cas d'erreur"
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (1,'Rollback','TEST_ROLLBACK_ROOT',0);" >/dev/null
ROLLBACK_ROOT=$(db_domain_query "SELECT syn_id FROM syns WHERE page='TEST_ROLLBACK_ROOT';")
db_domain_query "INSERT INTO syns (parent_id,libelle,page,access_level) VALUES (${ROLLBACK_ROOT},'Child','TEST_ROLLBACK_CHILD',0);
    INSERT INTO dls (tech_id,syn_id,name,shortname) VALUES ('TEST_ROLLBACK_DLS',${ROLLBACK_ROOT},'Test','Test');
    CREATE TRIGGER test_syn_rollback BEFORE UPDATE ON dls FOR EACH ROW
    SET NEW.syn_id = IF(NEW.tech_id='TEST_ROLLBACK_DLS', NULL, NEW.syn_id);" >/dev/null
RESPONSE=$(api_call DELETE /syn/delete "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}" "{\"syn_id\":${ROLLBACK_ROOT}}")
assert_http_status 500 "DELETE /syn/delete annule si le rattachement DLS échoue"
ROLLBACK_STATE=$(db_domain_query "SELECT
    (SELECT COUNT(*) FROM syns WHERE syn_id=${ROLLBACK_ROOT}) +
    (SELECT COUNT(*) FROM syns WHERE page='TEST_ROLLBACK_CHILD' AND parent_id=${ROLLBACK_ROOT}) +
    (SELECT COUNT(*) FROM dls WHERE tech_id='TEST_ROLLBACK_DLS' AND syn_id=${ROLLBACK_ROOT});")
_test_start
if [[ "${ROLLBACK_STATE}" == "3" ]]; then
    _test_pass "DELETE /syn/delete annule le rattachement déjà effectué"
else
    _test_fail "DELETE /syn/delete rollback incomplet" "résultat=${ROLLBACK_STATE}"
fi
db_domain_query "DROP TRIGGER IF EXISTS test_syn_rollback; DELETE FROM syns WHERE syn_id=${ROLLBACK_ROOT};" >/dev/null

print_suite_summary "Suite 08 - Synoptiques"
[[ ${TESTS_FAILED} -eq 0 ]]
