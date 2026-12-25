#!/usr/bin/env bash

test_run_acquire_lock() {
    local results_dir="$1"

    if [[ "${TEST_RUN_LOCK_HELD:-false}" == "true" ]]; then
        return 0
    fi

    if ! command -v flock >/dev/null 2>&1; then
        echo "[FAIL] Prérequis manquant: flock (util-linux)" >&2
        return 1
    fi

    mkdir -p "${results_dir}" || return 1
    exec {TEST_RUN_LOCK_FD}>"${results_dir}/.test-run.lock" || return 1
    if ! flock -n "${TEST_RUN_LOCK_FD}"; then
        echo "[FAIL] Une autre exécution des tests utilise déjà l'environnement de test." >&2
        return 1
    fi

    TEST_RUN_LOCK_HELD=true
    export TEST_RUN_LOCK_HELD
}

test_run_create_state() {
    local results_dir="$1"

    export -n TEST_STATE_DIR_OWNED 2>/dev/null || true
    if [[ -n "${TEST_STATE_DIR:-}" ]]; then
        TEST_STATE_DIR_OWNED=false
        [[ -d "${TEST_STATE_DIR}" && -w "${TEST_STATE_DIR}" ]] || return 1
        return 0
    fi

    TEST_STATE_DIR="$(mktemp -d "${results_dir}/.test-state.XXXXXX")" || return 1
    TEST_STATE_DIR_OWNED=true
    export TEST_STATE_DIR
}

test_run_cleanup_state() {
    if [[ "${TEST_STATE_DIR_OWNED:-false}" != "true" ||
          -z "${TEST_STATE_DIR:-}" ||
          ! -d "${TEST_STATE_DIR}" ]]; then
        return 0
    fi

    case "${TEST_STATE_DIR}" in
        */results/.test-state.*)
            rm -rf -- "${TEST_STATE_DIR}"
            ;;
        *)
            echo "[WARN] Répertoire temporaire de test inattendu, conservé: ${TEST_STATE_DIR}" >&2
            return 1
            ;;
    esac
}
