/******************************************************************************************************************************/
/* ups.c                      Gestion des ups dans l'API HTTP WebService                                                      */
/* Projet Abls-Habitat                   Gestion d'habitat                                                19.06.2022 09:24:49 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * ups.c
 * This file is part of Abls-Habitat
 *
 * Copyright (C) 1988-2026 - Sébastien LEFÈVRE
 *
 * Watchdog is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Watchdog is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Watchdog; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor,
 * Boston, MA  02110-1301  USA
 */

/************************************************** Prototypes de fonctions ***************************************************/
 #include "Http.h"

 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

/******************************************************************************************************************************/
/* Ups_load: Charge la configuration d'un agent ups                                                                           */
/* Entrées: le domaine, les headers d'agent et le node de reponse                                                             */
/* Sortie : FALSE si l'agent n'a pas été trouvé                                                                               */
/******************************************************************************************************************************/
 gboolean Ups_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL, "SELECT * FROM agent_ups WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    if (!Json_has_member ( DstNode, "agent_tech_id" )) return(FALSE);
    return(TRUE);
  }
/******************************************************************************************************************************/
/* UPS_LIST_request_get: Donne la liste des agents ups                                                                        */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void UPS_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, "ups",
                                "SELECT u.*, s.agent_tech_id AS server_hostname "
                                "FROM `agent_ups` AS u INNER JOIN `agent_server` AS s USING (`server_uuid`) "
                                "ORDER BY s.agent_tech_id, u.agent_tech_id" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* UPS_GET_request_get: Donne la configuration et les mnemoniques d'un agent ups                                              */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void UPS_GET_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "agent_tech_id" )) return;

    gchar *agent_tech_id = Normaliser_chaine ( Json_get_string ( url_param, "agent_tech_id" ) );
    if (!agent_tech_id) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Normalize error for agent_tech_id", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { g_free(agent_tech_id); Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT u.*, s.agent_tech_id AS server_hostname "
                                "FROM `agent_ups` AS u INNER JOIN `agent_server` AS s USING (`server_uuid`) "
                                "WHERE u.agent_tech_id='%s' LIMIT 1", agent_tech_id );

    if (!retour)
     { g_free(agent_tech_id);
       Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode );
       return;
     }
    if (!Json_has_member ( RootNode, "agent_tech_id" ))
     { g_free(agent_tech_id);
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Ups agent not found", RootNode );
       return;
     }

    retour &= DB_Read ( domain, RootNode, "DI",
              "SELECT mnemo_di_id, tech_id, acronyme, libelle, agent_description, "
              "       etat AS valeur, archivage FROM `mnemos_DI` WHERE tech_id='%s' ORDER BY acronyme", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "DO",
              "SELECT mnemo_do_id, tech_id, acronyme, libelle, agent_description, "
              "       etat AS valeur, archivage FROM `mnemos_DO` WHERE tech_id='%s' ORDER BY acronyme", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "AI",
              "SELECT mnemo_ai_id, tech_id, acronyme, libelle, agent_description, unite, "
              "       valeur, archivage FROM `mnemos_AI` WHERE tech_id='%s' ORDER BY acronyme", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "AO",
              "SELECT mnemo_ao_id, tech_id, acronyme, libelle, agent_description, unite, "
              "       valeur, archivage FROM `mnemos_AO` WHERE tech_id='%s' ORDER BY acronyme", agent_tech_id );
    g_free ( agent_tech_id );

    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* UPS_ADD_request_post: Crée un agent ups et son plugin DLS                                                                 */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void UPS_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;
    gboolean queued = FALSE;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "host" ))           return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "name" ))           return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "admin_username" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "admin_password" )) return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid    = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *agent_tech_id  = Normaliser_chaine ( Json_get_string( request, "agent_tech_id" ) );
    gchar *description    = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gchar *host           = Normaliser_chaine ( Json_get_string( request, "host" ) );
    gchar *name           = Normaliser_chaine ( Json_get_string( request, "name" ) );
    gchar *admin_username = Normaliser_chaine ( Json_get_string( request, "admin_username" ) );
    gchar *admin_password = Normaliser_chaine ( Json_get_string( request, "admin_password" ) );

    if (!server_uuid || !agent_tech_id || !description || !host || !name || !admin_username || !admin_password)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( agent_tech_id );
       g_free ( description );
       g_free ( host );
       g_free ( name );
       g_free ( admin_username );
       g_free ( admin_password );
       return;
     }

    gchar *request_id = Json_get_string ( request, "agent_tech_id" );
    JsonNode *existing = Json_create();
    gint slot = -1;
    gboolean commit = FALSE;
    guint status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    gchar *error = "Database error";
    gchar *plugin_description = Json_get_string ( request, "description" );
    gchar *plugin_name = Normaliser_chaine ( plugin_description && *plugin_description ? plugin_description : request_id );
    if (!existing || !plugin_name) { error = "Memory error"; goto finish_add; }
    slot = DB_Transaction_begin ( domain );
    if (slot < 0) { error = "Cannot start transaction"; goto finish_add; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT agent_tech_id FROM agents WHERE agent_tech_id=UPPER('%s') LIMIT 1", request_id )) goto finish_add;
    if (Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_CONFLICT; error = "Agent already exists"; goto finish_add; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT tech_id FROM dls WHERE tech_id=UPPER('%s') LIMIT 1", request_id )) goto finish_add;
    if (Json_has_member ( existing, "tech_id" ))
     { status = SOUP_STATUS_CONFLICT; error = "DLS plugin already exists"; goto finish_add; }
    if (!DB_Transaction_Write ( domain, slot,
                                "INSERT INTO dls SET tech_id=UPPER('%s'), shortname='%s', name='%s', "
                                "package='Agent_ups', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish_add;
    if (!DB_Transaction_Write ( domain, slot, "INSERT INTO agent_ups SET server_uuid='%s', agent_tech_id=UPPER('%s'), description='%s', host='%s', "
                        "name='%s', admin_username='%s', admin_password='%s'",
                        server_uuid, agent_tech_id, description, host, name, admin_username, admin_password )) goto finish_add;
    commit = TRUE;
finish_add:
    if (slot >= 0 && !DB_Transaction_end ( domain, slot, commit ))
     { error = commit ? "Commit failed; transaction outcome may be unknown" : "Rollback failed";
       status = SOUP_STATUS_INTERNAL_SERVER_ERROR; commit = FALSE; DB_Cache_invalidate ( domain );
     }
    else if (commit) DB_Cache_invalidate ( domain );
    if (commit)
     { JsonNode *plugin = Json_create();
       if (plugin)
        { gchar *upper_id = g_ascii_strup ( request_id, -1 );
          Json_add_string ( plugin, "tech_id", upper_id );
          g_free ( upper_id );
          queued = Dls_compil_pool_push ( domain, NULL, plugin );
          Json_unref ( plugin );
        }
       else Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to allocate compilation task for '%s'", request_id );
     }
    g_free ( plugin_name );
    if (existing) Json_unref ( existing );
    if (!commit) Http_Send_json_response ( msg, status, error, NULL );
    retour = commit;

    g_free(server_uuid);
    g_free(agent_tech_id);
    g_free(description);
    g_free(host);
    g_free(name);
    g_free(admin_username);
    g_free(admin_password);

    if (!retour) return;

    Audit_log ( domain, token, "UPS", "UPS configuration updated: agent=%s, host=%s",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "host" ) );
    AGENT_send_restart_request ( domain, Json_get_string ( request, "agent_tech_id" ) );
    Info ( __func__, "ups", domain->uuid, LOG_NOTICE, "Agent ups '%s' configured", Json_get_string( request, "agent_tech_id" ) );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* UPS_SET_request_post: Modifie l'agent; apres commit, STOP ancien serveur si migration puis RESTART destination              */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void UPS_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "host" ))           return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "name" ))           return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "admin_username" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "admin_password" )) return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid    = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *description    = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gchar *host           = Normaliser_chaine ( Json_get_string( request, "host" ) );
    gchar *name           = Normaliser_chaine ( Json_get_string( request, "name" ) );
    gchar *admin_username = Normaliser_chaine ( Json_get_string( request, "admin_username" ) );
    gchar *admin_password = Normaliser_chaine ( Json_get_string( request, "admin_password" ) );

    if (!server_uuid || !description || !host || !name || !admin_username || !admin_password)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( description );
       g_free ( host );
       g_free ( name );
       g_free ( admin_username );
       g_free ( admin_password );
       return;
     }

    gchar *request_id = Json_get_string ( request, "agent_tech_id" );
    JsonNode *existing = Json_create();
    gint slot = -1;
    gboolean commit = FALSE;
    guint status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    gchar *error = "Database error";
    JsonNode *updated = NULL;
    if (!existing) { error = "Memory error"; goto finish_set; }
    slot = DB_Transaction_begin ( domain );
    if (slot < 0) { error = "Cannot start transaction"; goto finish_set; }
    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT agent_tech_id, server_uuid, description FROM agent_ups WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish_set;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish_set; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "ups", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish_set; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot, "UPDATE agent_ups SET server_uuid='%s', description='%s', host='%s', "
                        "name='%s', admin_username='%s', admin_password='%s' WHERE agent_tech_id=UPPER('%s')",
                        server_uuid, description, host, name, admin_username, admin_password, Json_get_string ( request, "agent_tech_id" ) )) goto finish_set;
    commit = TRUE;
finish_set:
    if (slot >= 0 && !DB_Transaction_end ( domain, slot, commit ))
     { error = commit ? "Commit failed; transaction outcome may be unknown" : "Rollback failed";
       status = SOUP_STATUS_INTERNAL_SERVER_ERROR; commit = FALSE; DB_Cache_invalidate ( domain );
     }
    else if (commit) DB_Cache_invalidate ( domain );
    gboolean published = commit && AGENT_send_config_restart ( domain, existing, updated );
    if (existing) Json_unref ( existing );
    if (updated) Json_unref ( updated );
    if (!commit) Http_Send_json_response ( msg, status, error, NULL );
    else if (!published) Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR,
                                                  "Configuration saved; MQTT commands could not all be published", NULL );
    retour = commit && published;

    g_free(server_uuid);
    g_free(description);
    g_free(host);
    g_free(name);
    g_free(admin_username);
    g_free(admin_password);

    if (!retour) return;

    Audit_log ( domain, token, "UPS", "UPS configuration updated: agent=%s, host=%s",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "host" ) );
    Info ( __func__, "ups", domain->uuid, LOG_NOTICE, "Agent ups '%s' configured", Json_get_string( request, "agent_tech_id" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
