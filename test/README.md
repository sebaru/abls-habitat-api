# Tests fonctionnels API - ABLS Habitat

Suite de tests fonctionnels Bash/curl pour l'API ABLS Habitat. Les tests vérifient le comportement HTTP des endpoints **et** la cohérence de la base de données MariaDB.

## Prérequis

| Outil  | Version min | Usage |
|--------|------------|-------|
| `bash` | 4.x        | Interpréteur des tests |
| `curl` | 7.x        | Appels HTTP vers l'API |
| `jq`   | 1.6        | Parsing JSON |
| `mariadb`| client 11  | Requêtes directes MariaDB |
| `podman` | v4+ | Base de données de test (compose si disponible, sinon mode direct) |
| `flock` | util-linux | Verrou exclusif de l'environnement de test |

Installation des outils client sur Debian/Ubuntu :

```bash
sudo apt install curl jq mariadb-client podman podman-compose util-linux
```

Note: si `podman compose` n'est pas disponible, les scripts utilisent automatiquement `podman run` en mode direct.

## Architecture

Le dossier [tests/](tests/) contient une suite Bash par catégorie. Les catégories couvertes actuellement sont:

| Fichier | Catégorie |
|---|---|
| [tests/01-unauthenticated.sh](tests/01-unauthenticated.sh) | Endpoints sans authentification |
| [tests/02-user-auth.sh](tests/02-user-auth.sh) | Authentification et endpoints utilisateurs |
| [tests/03-domain-crud.sh](tests/03-domain-crud.sh) | Domain CRUD |
| [tests/04-camera-crud.sh](tests/04-camera-crud.sh) | Camera CRUD |
| [tests/05-dls.sh](tests/05-dls.sh) | DLS (programmes logiques) |
| [tests/06-data-integrity.sh](tests/06-data-integrity.sh) | Intégrité des données |
| [tests/07-error-handling.sh](tests/07-error-handling.sh) | Gestion des erreurs |
| [tests/08-syn.sh](tests/08-syn.sh) | Synoptiques |
| [tests/09-agent.sh](tests/09-agent.sh) | Agents |
| [tests/11-modbus.sh](tests/11-modbus.sh) | Modbus |
| [tests/12-phidget.sh](tests/12-phidget.sh) | Endpoints Phidget |
| [tests/13-gpiod.sh](tests/13-gpiod.sh) | GPIOd |
| [tests/14-audio.sh](tests/14-audio.sh) | Audio |
| [tests/15-archive.sh](tests/15-archive.sh) | Archive |
| [tests/16-histo.sh](tests/16-histo.sh) | Historique |
| [tests/17-mapping-mnemos.sh](tests/17-mapping-mnemos.sh) | Mapping et Mnémos |
| [tests/18-tableau.sh](tests/18-tableau.sh) | Tableau de bord |
| [tests/19-messages.sh](tests/19-messages.sh) | Messages |
| [tests/20-connectors.sh](tests/20-connectors.sh) | Connecteurs |
| [tests/21-misc.sh](tests/21-misc.sh) | Divers |
| [tests/22-run-agent.sh](tests/22-run-agent.sh) | Endpoints `/run/*` (Agent HMAC) |
| [tests/23-dls-compil-pool.sh](tests/23-dls-compil-pool.sh) | Pool de compilation DLS, filtres et concurrence |
| [tests/25-ia-ollama.sh](tests/25-ia-ollama.sh) | Assistant IA : contextes, actions, SSE, erreurs avant/après le flux, annulation et verrou Ollama |
| [tests/26-database-cleanup.sh](tests/26-database-cleanup.sh) | Cycle de vie du nettoyage SQL détaché |
| [tests/26-agent-add-set.sh](tests/26-agent-add-set.sh) | Création/modification des dix classes, commandes MQTT, migrations aller/retour et rollback |

Les scripts partagent [lib/test-utils.sh](lib/test-utils.sh), tandis que [run-all-tests.sh](run-all-tests.sh) orchestre l’exécution de tous les fichiers `tests/*.sh` et écrit les rapports dans [results/](results/).
Le lanceur et les suites lancées directement verrouillent l'environnement de test : deux exécutions concurrentes sont refusées afin d'éviter les collisions de fixtures. Les codes HTTP et corps de réponse sont enregistrés dans un répertoire temporaire propre à l'exécution.
La suite 26 compile un test isolé et nécessite les outils et bibliothèques de développement utilisés pour compiler l'API.
La suite `26-agent-add-set.sh` compile également un test isolé des rejets MQTT
locaux et nécessite `mosquitto_sub` et `stdbuf` pour capturer les commandes
publiées. Elle vérifie l'ordre STOP ancien serveur puis RESTART destination,
sans garantir l'arrêt effectif du processus sur l'ancien serveur.

## Démarrage rapide

### 1. Mode par défaut (API démarrée/arrêtée automatiquement)

```bash
cd test/
./run-all-tests.sh
```

### 2. Avec une API déjà lancée manuellement

```bash
# Lancer l'API avec la config de test (depuis la racine du projet API)
ABLS_CONFIG_FILE=test/config/abls-habitat-api.test.conf ./build/abls-habitat-api &

# Initialiser la BD et lancer les tests
cd test/
./run-all-tests.sh --skip-setup --skip-teardown
```

### 3. Désactiver le démarrage automatique de l'API

```bash
cd test/
./run-all-tests.sh --no-start-api
```

### 4. Lancer une seule suite

```bash
cd test/
./setup.sh                         # Démarrer la BD
bash tests/04-camera-crud.sh       # Exécuter la suite 04 uniquement
./teardown.sh                      # Arrêter la BD
```

## Options de `run-all-tests.sh`

| Option | Description |
|--------|-------------|
| `--skip-setup` | Ne pas relancer `setup.sh` (BD déjà démarrée) |
| `--skip-teardown` | Conserver la BD après les tests (pour déboguer) |
| `--no-start-api` | Ne lance pas l'API automatiquement |
| `--start-api` | Compatibilité: force le lancement auto |
| `--tests PATTERN` | Exécuter seulement les suites correspondant au pattern (ex: `"0[12]-*"`) |
| `--output FILE` | Chemin du rapport (défaut: `results/report-<timestamp>.txt`) |
| `-h, --help` | Afficher l'aide |

## Configuration de test

Le fichier [config/abls-habitat-api.test.conf](config/abls-habitat-api.test.conf) configure l'API pour les tests :

- **`idp_token_check: false`** — La signature des JWT n'est pas vérifiée (les tests génèrent des JWT factices)
- **Port MariaDB : 13306** — Évite les conflits avec une instance locale
- **Port API : 15562** — Port dédié aux tests
- **`db_hostname: 127.0.0.1`** — La BD est exposée sur localhost via Podman
- **`dls_compil_pool_thread_nbr: 2`** — Deux workers pour vérifier la limite globale du pool

## Données de test

Les fixtures sont définies dans [config/test-data.sql](config/test-data.sql) :

| Rôle | UUID (début) | Email | access_level |
|------|-------------|-------|--------------|
| Admin | `bbbbbbbb-…-001` | `admin@test.abls-habitat.fr` | 9 |
| Utilisateur | `cccccccc-…-001` | `user@test.abls-habitat.fr` | 6 |
| Lecture seule | `dddddddd-…-001` | `readonly@test.abls-habitat.fr` | 1 |
| Désactivé | `eeeeeeee-…-001` | `disabled@test.abls-habitat.fr` | 1 (enable=0) |

- **Domaine de test** : `aaaaaaaa-0000-0000-0000-000000000001` ("Domaine de Test Principal")
- **BD domaine** : `abls_test_aaaaaaaa_0000_0000_0000_000000000001`
- **Version DB fixture** : `101`
- **Agent de test** : `ffffffff-0000-0000-0000-000000000001` (`TEST_AGENT_UUID`), hostname `test-agent-host`
- **Secret du domaine** : `test-domain-secret-001` (`TEST_DOMAIN_SECRET`) — utilisé pour la signature des appels agent
- **Caméras** : `Camera-Test-01` (rtsp://192.168.1.100), `Camera-Test-02`
- **DLS** : `SYS` (système), `TEST_DLS` (test)
- **Phidget** : `TEST_PHIDGET` et ses I/O associées (`PHI_IO_01`, etc.)

## Ajouter une suite de tests

1. Créer `tests/08-mon-endpoint.sh` (respecter le préfixe numérique pour l'ordre)
2. Sourcer les utilitaires en début de fichier :

```bash
#!/usr/bin/env bash
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/../lib/test-utils.sh"

log_suite "Suite 08 - Mon endpoint"

ADMIN_TOKEN=$(make_admin_token)

log_info "Test: GET /mon/endpoint → 200"
RESPONSE=$(api_call GET /mon/endpoint "${ADMIN_TOKEN}" "${TEST_DOMAIN_UUID}")
_test_start
if [[ "${LAST_HTTP_CODE}" == "200" ]]; then
    _test_pass "GET /mon/endpoint → 200"
else
    _test_fail "GET /mon/endpoint a échoué" "HTTP=${LAST_HTTP_CODE}"
fi

print_suite_summary "Suite 08 - Mon endpoint"
[[ ${TESTS_FAILED} -eq 0 ]]
```

## Fonctions utilitaires

Voir [lib/test-utils.sh](lib/test-utils.sh) pour la liste complète. Les principales :

| Fonction | Description |
|----------|-------------|
| `make_admin_token` | JWT admin (access_level=9) |
| `make_user_token` | JWT utilisateur standard |
| `make_readonly_token` | JWT lecture seule |
| `make_disabled_token` | JWT utilisateur désactivé |
| `api_call METHOD PATH TOKEN DOMAIN [DATA]` | Appel curl avec JWT, positionne `LAST_HTTP_CODE` |
| `api_call_agent METHOD PATH DOMAIN SERVER_UUID AGENT_TECH_ID SECRET [DATA]` | Appel curl avec signature HMAC-SHA256 agent (`/run/*`) |
| `api_call_no_auth METHOD PATH` | Appel curl sans authentification |
| `db_query SQL [DB]` | Requête SQL directe (défaut: `abls_master`) |
| `db_domain_query SQL` | Requête sur la BD du domaine de test |
| `assert_http_status EXPECTED NAME` | Vérifie `LAST_HTTP_CODE` |
| `assert_json_field JSON FIELD EXPECTED NAME` | Vérifie un champ JSON via `jq` |
| `assert_db_count TABLE EXPECTED NAME [WHERE]` | Vérifie `COUNT(*)` en BD |
| `assert_db_field TABLE FIELD EXPECTED NAME [WHERE]` | Vérifie une valeur en BD |

## Authentification agent (`/run/*`)

Les endpoints `/run/*` ne sont pas protégés par JWT mais par une signature HMAC-SHA256 calculée par l'agent Watchdogd :

```
SHA256(domain_uuid + server_uuid + agent_tech_id + domain_secret + request_body + timestamp)
```

Le résultat est encodé en base64 standard et transmis dans le header `X-ABLS-SIGNATURE`. Les tests utilisent `api_call_agent` qui recalcule automatiquement cette signature à partir du `TEST_DOMAIN_SECRET` défini dans les fixtures.

Headers requis : `Origin`, `X-ABLS-DOMAIN`, `X-ABLS-SERVER`, `X-ABLS-AGENT`, `X-ABLS-TIMESTAMP`, `X-ABLS-SIGNATURE`.

`X-ABLS-AGENT` doit être un tech_id valide (`String_is_valid_tech_id` : 1 à 32 caractères `[A-Za-z0-9_]`), sinon l'API répond HTTP 400 avant même de vérifier la signature.
`X-ABLS-DOMAIN` et `X-ABLS-SERVER` doivent respecter le format UUID `8-4-4-4-12` hexadécimal (majuscules et minuscules acceptées), sinon l'API répond HTTP 400. La valeur réservée `master` pour `X-ABLS-DOMAIN` reste refusée par sa garde dédiée (HTTP 401 ou 403).

La même validation est appliquée directement aux `agent_tech_id` des connecteurs (`*/add`, `*/set`, `/agent/get`, `/phidget/get`, log facilities), au `tech_id` de `/dls/add`, `/dls/set`, `/dls/delete` et `/dls/monitor`, et au `new_tech_id` de `/dls/rename`. Les valeurs invalides sont refusées avec HTTP 400, sans remplacement silencieux des caractères par `_`. Plus aucun tech_id ou acronyme n'est échappé via `Normaliser_chaine` : ils sont validés puis injectés tels quels.
Les `server_uuid` des endpoints `*/add`, `*/set` et `/server/*` sont également refusés avec HTTP 400 lorsqu'ils ne respectent pas ce format.
Les acronymes sont validés par `String_is_valid_acronyme` (1 à 64 caractères `[A-Za-z0-9_]`) : les handlers console (`/mnemos/set`, `/tableau/map/*`, `/message/set`, `/synoptique/clic`, `/synoptique/set_cadran`, `/dls/rename/bit`, `/mapping/set`, courbes de `/archive/get`) et agents (`/run/agent/add/*`, `/run/horloge/*`) répondent HTTP 400, tandis que les flux MQTT/`/run/mnemos/save` ignorent l'élément invalide avec un log WARNING. L'`agent_acronyme` des mappings `_COMMAND_TEXT` reste un texte libre (échappé via `Normaliser_chaine`).

## Dépannage

### La BD ne démarre pas

```bash
podman compose -f test/docker-compose.yml logs mariadb
```

### Les tests échouent avec "connexion refusée"

Vérifier que l'API est bien lancée et écoute sur le port 15562 :

```bash
curl http://127.0.0.1:15562/ping
```

### Inspecter la BD de test après un échec

```bash
./run-all-tests.sh --skip-teardown
# puis :
mariadb -u abls_test -pabls_test_password -h 127.0.0.1 -P 13306 abls_master
mariadb -u abls_test -pabls_test_password -h 127.0.0.1 -P 13306 abls_test_aaaaaaaa_0000_0000_0000_000000000001
```

### Réinitialiser la BD sans tout relancer

```bash
./teardown.sh --keep-db  # Arrête l'API mais garde Podman
# Recharger les fixtures uniquement :
mariadb -u root -prootpass -h 127.0.0.1 -P 13306 < config/test-data.sql
```
