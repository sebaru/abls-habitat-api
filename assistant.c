/******************************************************************************************************************************/
/* assistant.c: Gestion des agents assistant                                                                                  */
/* Projet Abls-Habitat                   Gestion d'habitat                                                                     */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * Copyright (C) 1988-2026 - Sebastien LEFEVRE
 *
 * This file is part of Abls-Habitat and is distributed under the GNU General
 * Public License, version 2 or (at your option) any later version.
 */

 #include "Http.h"

/******************************************************************************************************************************/
/* Assistant_load: Charge la configuration d'un agent assistant                                                               */
/* Entrees: domaine, en-tetes d'agent et node de reponse                                                                      */
/* Sortie: TRUE si l'agent appartenant au serveur existe                                                                      */
/******************************************************************************************************************************/
 gboolean Assistant_load ( struct DOMAIN *domain, struct ABLS_HEADERS *headers, JsonNode *destination )
  { if (!DB_Read ( domain, destination, NULL,
                    "SELECT * FROM agent_assistant WHERE server_uuid='%s' AND agent_tech_id='%s'",
                    headers->server_uuid, headers->agent_tech_id )) return(FALSE);
    return(Json_has_member ( destination, "agent_tech_id" ));
  }
/******************************************************************************************************************************/
/* ASSISTANT_AGENT_ADD_request_post: Cree un agent assistant et son plugin DLS                                               */
/* Entrees: domaine, jeton, chemin, message HTTP et configuration                                                             */
/* Sortie: reponse HTTP et demande de demarrage apres creation                                                                */
/******************************************************************************************************************************/
 void ASSISTANT_AGENT_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" )) return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;

    gchar *request_id = Json_get_string ( request, "agent_tech_id" );
    gchar *description = Json_get_string ( request, "description" );
    gchar *server_safe = Normaliser_chaine ( Json_get_string ( request, "server_uuid" ) );
    gchar *description_safe = Normaliser_chaine ( description );
    gchar *plugin_name = Normaliser_chaine ( *description ? description : request_id );
    JsonNode *existing = Json_create();
    gint slot = -1;
    gboolean commit = FALSE;
    guint status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    gchar *error = "Database error";

    if (!server_safe || !description_safe || !plugin_name || !existing)
     { error = "Memory error"; goto finish; }
    slot = DB_Transaction_begin ( domain );
    if (slot < 0) { error = "Cannot start transaction"; goto finish; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT agent_tech_id FROM agents WHERE agent_tech_id=UPPER('%s') LIMIT 1", request_id )) goto finish;
    if (Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_CONFLICT; error = "Agent already exists"; goto finish; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT tech_id FROM dls WHERE tech_id=UPPER('%s') LIMIT 1", request_id )) goto finish;
    if (Json_has_member ( existing, "tech_id" ))
     { status = SOUP_STATUS_CONFLICT; error = "DLS plugin already exists"; goto finish; }
    if (!DB_Transaction_Write ( domain, slot,
                                "INSERT INTO dls SET tech_id=UPPER('%s'), shortname='%s', name='%s', "
                                "package='Agent_assistant', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish;
    if (!DB_Transaction_Write ( domain, slot,
                                "INSERT INTO agent_assistant SET server_uuid='%s', agent_tech_id=UPPER('%s'), description='%s'",
                                server_safe, request_id, description_safe )) goto finish;
    commit = TRUE;
finish:
    if (slot >= 0 && !DB_Transaction_end ( domain, slot, commit ))
     { error = commit ? "Commit failed; transaction outcome may be unknown" : "Rollback failed";
       status = SOUP_STATUS_INTERNAL_SERVER_ERROR; commit = FALSE; DB_Cache_invalidate ( domain );
     }
    else if (commit) DB_Cache_invalidate ( domain );
    if (existing) Json_unref ( existing );
    g_free ( server_safe );
    g_free ( description_safe );
    g_free ( plugin_name );
    if (!commit) { Http_Send_json_response ( msg, status, error, NULL ); return; }

    gboolean queued = FALSE;
    JsonNode *plugin = Json_create();
    if (plugin)
     { gchar *upper_id = g_ascii_strup ( request_id, -1 );
       Json_add_string ( plugin, "tech_id", upper_id );
       g_free ( upper_id );
       queued = Dls_compil_pool_push ( domain, NULL, plugin );
       Json_unref ( plugin );
     }
    else Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to allocate compilation task for '%s'", request_id );
    Audit_log ( domain, token, "ASSISTANT", "Assistant agent configured: agent=%s, description=%s", request_id, description );
    AGENT_send_restart_request ( domain, request_id );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent created", NULL );
  }
/******************************************************************************************************************************/
/* ASSISTANT_AGENT_SET_request_post: Modifie l'agent et redemarre sur le serveur choisi                                       */
/* Entrees: domaine, jeton, chemin, message HTTP et configuration                                                             */
/* Sortie: reponse HTTP et commandes MQTT apres modification                                                                  */
/******************************************************************************************************************************/
 void ASSISTANT_AGENT_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" )) return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;

    gchar *request_id = Json_get_string ( request, "agent_tech_id" );
    gchar *server_safe = Normaliser_chaine ( Json_get_string ( request, "server_uuid" ) );
    gchar *description_safe = Normaliser_chaine ( Json_get_string ( request, "description" ) );
    JsonNode *existing = Json_create();
    JsonNode *updated = NULL;
    gint slot = -1;
    gboolean commit = FALSE;
    guint status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    gchar *error = "Database error";
    if (!server_safe || !description_safe || !existing) { error = "Memory error"; goto finish; }
    slot = DB_Transaction_begin ( domain );
    if (slot < 0) { error = "Cannot start transaction"; goto finish; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT agent_tech_id, server_uuid, description FROM agent_assistant WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "assistant", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot,
                                "UPDATE agent_assistant SET server_uuid='%s', description='%s' WHERE agent_tech_id=UPPER('%s')",
                                server_safe, description_safe, request_id )) goto finish;
    commit = TRUE;
finish:
    if (slot >= 0 && !DB_Transaction_end ( domain, slot, commit ))
     { error = commit ? "Commit failed; transaction outcome may be unknown" : "Rollback failed";
       status = SOUP_STATUS_INTERNAL_SERVER_ERROR; commit = FALSE; DB_Cache_invalidate ( domain );
     }
    else if (commit) DB_Cache_invalidate ( domain );
    gboolean published = commit && AGENT_send_config_restart ( domain, existing, updated );
    if (existing) Json_unref ( existing );
    if (updated) Json_unref ( updated );
    g_free ( server_safe );
    g_free ( description_safe );
    if (!commit) { Http_Send_json_response ( msg, status, error, NULL ); return; }
    if (!published)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR,
                                 "Configuration saved; MQTT commands could not all be published", NULL ); return; }
    Audit_log ( domain, token, "ASSISTANT", "Assistant agent configured: agent=%s, description=%s",
                request_id, Json_get_string ( request, "description" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent changed", NULL );
  }
