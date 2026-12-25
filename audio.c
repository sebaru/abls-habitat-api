/******************************************************************************************************************************/
/* audio.c                      Gestion des audio dans l'API HTTP WebService                                                  */
/* Projet Abls-Habitat                   Gestion d'habitat                                                14.06.2022 21:02:40 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * audio.c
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
/* Audio_load: Charge la configuration d'un agent audio                                                                       */
/* Entrées: le domaine, les headers d'agent et le node de reponse                                                             */
/* Sortie : FALSE si l'agent n'a pas été trouvé                                                                               */
/******************************************************************************************************************************/
 gboolean Audio_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL, "SELECT * FROM agent_audio WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    if (!Json_has_member ( DstNode, "agent_tech_id" )) return(FALSE);

    DB_Read ( domain, DstNode, "audio_zones",
              "SELECT z.audio_zone_name "
              "FROM agent_audio_zone_map AS m "
              "INNER JOIN agent_audio_zones AS z USING (audio_zone_id) "
              "WHERE m.agent_tech_id='%s' "
              "ORDER BY z.audio_zone_name",
              abls_headers->agent_tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* AUDIO_ADD_request_post: Crée un agent audio et son plugin DLS                                                              */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;
    gboolean queued = FALSE;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid"   ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "language"      ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "device"        ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description"   ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "volume"        ))  return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid    = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *agent_tech_id  = Normaliser_chaine ( Json_get_string( request, "agent_tech_id" ) );
    gchar *language       = Normaliser_chaine ( Json_get_string( request, "language" ) );
    gchar *device         = Normaliser_chaine ( Json_get_string( request, "device" ) );
    gchar *description    = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gint   volume         = Json_get_int( request, "volume" );

    if (!server_uuid || !agent_tech_id || !language || !device || !description)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( agent_tech_id );
       g_free ( language );
       g_free ( device );
       g_free ( description );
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
                                "package='Agent_audio', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish_add;
    if (!DB_Transaction_Write ( domain, slot, "INSERT INTO agent_audio SET server_uuid='%s', agent_tech_id=UPPER('%s'), language='%s', device='%s', "
                                "description='%s', volume=%d",
                                server_uuid, agent_tech_id, language, device, description, volume )) goto finish_add;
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
    g_free(device);
    g_free(language);

    if (!retour) return;

    Audit_log ( domain, token, "AUDIO", "Audio thread configured: thread=%s, device=%s, language=%s, volume=%d",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "device" ),
                Json_get_string( request, "language" ), volume );
    AGENT_send_restart_request ( domain, Json_get_string ( request, "agent_tech_id" ) );
    Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Thread audio '%s' configured", Json_get_string( request, "agent_tech_id" ) );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* AUDIO_SET_request_post: Modifie l'agent; apres commit, STOP ancien serveur si migration puis RESTART destination            */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void AUDIO_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid"   ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "language"      ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "device"        ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description"   ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "volume"        ))  return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid    = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *language       = Normaliser_chaine ( Json_get_string( request, "language" ) );
    gchar *device         = Normaliser_chaine ( Json_get_string( request, "device" ) );
    gchar *description    = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gint   volume         = Json_get_int( request, "volume" );

    if (!server_uuid || !language || !device || !description)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( language );
       g_free ( device );
       g_free ( description );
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
                               "SELECT agent_tech_id, server_uuid, description FROM agent_audio WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish_set;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish_set; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "audio", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish_set; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot, "UPDATE agent_audio SET server_uuid='%s', language='%s', device='%s', "
                        "description='%s', volume=%d WHERE agent_tech_id=UPPER('%s')",
                        server_uuid, language, device, description, volume, Json_get_string ( request, "agent_tech_id" ) )) goto finish_set;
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
    g_free(device);
    g_free(language);

    if (!retour) return;

    Audit_log ( domain, token, "AUDIO", "Audio thread configured: thread=%s, device=%s, language=%s, volume=%d",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "device" ),
                Json_get_string( request, "language" ), volume );
    Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Thread audio '%s' configured", Json_get_string( request, "agent_tech_id" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* AUDIO_ZONES_LIST_request_get: Liste les zones audio du domaine                                                             */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONES_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    /*gint user_access_level = Json_get_int ( token, "access_level" );*/

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read_with_cache ( domain, DB_CACHE_TTL_STATIC, RootNode, "audio_zones",
                                           "SELECT * FROM agent_audio_zones ORDER BY audio_zone_name" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* AUDIO_ZONES_SET_request_post: Appelé depuis libsoup pour éditer ou creer une zone audio                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONES_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, request, "audio_zone_name" ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description"     ))  return;

    gchar *audio_zone_name = Normaliser_chaine ( Json_get_string( request, "audio_zone_name" ) );
    gchar *description     = Normaliser_chaine ( Json_get_string( request, "description" ) );
    if (! (audio_zone_name && description))
     { Info ( __func__, "audio", domain->uuid, LOG_ERR, "Memory error normalizing audio zone fields" );
       Http_Send_json_response ( msg, FALSE, "Memory error", NULL );
       goto end;
   }

    if (Json_has_member ( request, "audio_zone_id" ) )                                          /* Si modification de la zone */
     { gint audio_zone_id = Json_get_int ( request, "audio_zone_id" );
       gboolean retour = DB_Read ( domain, request, NULL,
                                  "SELECT audio_zone_name AS old_audio_zone_name, description AS old_description "
                                  "FROM agent_audio_zones WHERE audio_zone_id='%d'", audio_zone_id );
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

       if (!Json_has_member ( request, "old_audio_zone_name" ))
        { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Zone Audio unknown", NULL ); goto end; }

       retour = DB_Write ( domain, "UPDATE agent_audio_zones SET audio_zone_name='%s', description='%s' WHERE audio_zone_id='%d'",
                           audio_zone_name, description, audio_zone_id );
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

       Audit_log ( domain, token, "AUDIO", "Audio zone updated: zone=%s", Json_get_string( request, "audio_zone_name" ) );
       DB_Cache_invalidate ( domain );

       JsonNode *RenameNode = Json_create ();
       if (RenameNode)
        { Json_add_string ( RenameNode, "old_audio_zone_name", Json_get_string ( request, "old_audio_zone_name" ) );
          Json_add_string ( RenameNode, "audio_zone_name", audio_zone_name );
          Json_add_string ( RenameNode, "description", description );
          MQTT_Send_to_domain ( domain, RenameNode, "DLS/AUDIO_ZONE/RENAME" );
          Json_unref ( RenameNode );
        }
       else Info ( __func__, "audio", domain->uuid, LOG_ERR, "Memory error, DLS/AUDIO_ZONE/RENAME not sent" );

       Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone Audio updated", NULL );
       Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Zone Audio '%s' updated", Json_get_string( request, "audio_zone_name" ) );
     }
    else                                                                                            /* Si creation d'une zone */
     { gboolean retour = DB_Write ( domain, "INSERT INTO agent_audio_zones SET audio_zone_name='%s', description='%s'",
                                    audio_zone_name, description );                                               /* Création */
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); }
       else { Audit_log ( domain, token, "AUDIO", "Audio zone created: zone=%s", Json_get_string( request, "audio_zone_name" ) );
              DB_Cache_invalidate ( domain );
              Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Zone Audio '%s' created", Json_get_string( request, "audio_zone_name" ) );
              Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone Audio created", NULL );
            }
     }

end:
    if (audio_zone_name) g_free(audio_zone_name);
    if (description)     g_free(description);
  }
/******************************************************************************************************************************/
/* AUDIO_ZONES_DELETE_request: Supprime une zone audio                                                                        */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONES_DELETE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, request, "audio_zone_name" )) return;

    gchar *audio_zone_name = Normaliser_chaine ( Json_get_string ( request, "audio_zone_name" ) );
    if (!audio_zone_name) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, request, NULL, "SELECT audio_zone_id FROM agent_audio_zones WHERE audio_zone_name='%s'", audio_zone_name );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

    if ( !Json_has_member ( request, "audio_zone_id" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Zone Audio not found", NULL ); goto end; }

    if ( Json_get_int ( request, "audio_zone_id" ) == 1 )
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Zone Audio non supprimable", NULL ); goto end; }

    retour &= DB_Read ( domain, request, NULL, "SELECT description AS zd_none_description FROM agent_audio_zones WHERE audio_zone_name='ZD_NONE'" );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

    retour &= DB_Write ( domain, "UPDATE msgs SET audio_zone_name = 'ZD_NONE' WHERE audio_zone_name='%s'", audio_zone_name );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

    retour &= DB_Write ( domain, "DELETE FROM agent_audio_zones WHERE audio_zone_name='%s'", audio_zone_name );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

    Audit_log ( domain, token, "AUDIO", "Audio zone deleted: zone=%s", Json_get_string( request, "audio_zone_name" ) );
    DB_Cache_invalidate ( domain );

    JsonNode *RenameNode = Json_create ();
    if (RenameNode)
     { Json_add_string ( RenameNode, "old_audio_zone_name", audio_zone_name );
       Json_add_string ( RenameNode, "audio_zone_name", "ZD_NONE" );
       Json_add_string ( RenameNode, "description", (Json_has_member ( request, "zd_none_description" ) ?
                                                     Json_get_string ( request, "zd_none_description" ) : "") );
       MQTT_Send_to_domain ( domain, RenameNode, "DLS/AUDIO_ZONE/RENAME" );
       Json_unref ( RenameNode );
     }
    else Info ( __func__, "audio", domain->uuid, LOG_ERR, "Memory error, DLS/AUDIO_ZONE/RENAME not sent" );
    Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Zone Audio '%s' deleted", Json_get_string( request, "audio_zone_name" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone audio deleted", NULL );

end:
    if (audio_zone_name) g_free(audio_zone_name);
  }
/******************************************************************************************************************************/
/* AUDIO_LIST_request_get: Donne la liste des configurations audio                                                            */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, "audio",
                       "SELECT a.*, s.agent_tech_id AS server_hostname "
                       "FROM `agent_audio` AS a INNER JOIN `agent_server` AS s USING (`server_uuid`) "
                       "ORDER BY s.agent_tech_id, a.agent_tech_id" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* AUDIO_ZONE_GET_request_get: Donne les agent_tech_id associés à une zone de diffusion                                       */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONE_GET_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { gchar *audio_zone_name = NULL, *agent_tech_id = NULL;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    /*gint user_access_level = Json_get_int ( token, "access_level" );*/

    gboolean by_zone = Json_has_member ( url_param, "audio_zone_name" );     /* Sinon, filtrage sur l'agent (page /io/audio) */
    if (!by_zone && Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "agent_tech_id" )) return;

    if (by_zone) audio_zone_name = Normaliser_chaine ( Json_get_string ( url_param, "audio_zone_name" ) );
    else         agent_tech_id   = Normaliser_chaine ( Json_get_string ( url_param, "agent_tech_id" ) );
    if (!(audio_zone_name || agent_tech_id)) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); goto end; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, FALSE, "Memory error", RootNode ); goto end; }

    gboolean retour = DB_Read ( domain, RootNode, "audio_zone_map",
                                "SELECT m.audio_zone_map_id, m.agent_tech_id, "
                                "       z.audio_zone_id, z.audio_zone_name, z.description AS audio_zone_description, "
                                "       a.description AS agent_description, s.agent_tech_id AS server_hostname "
                                "FROM `agent_audio_zone_map` AS m "
                                "INNER JOIN `agent_audio_zones` AS z USING (`audio_zone_id`) "
                                "INNER JOIN `agent_audio` AS a USING (`agent_tech_id`) "
                                "INNER JOIN `agent_server` AS s USING (`server_uuid`) "
                                "WHERE %s='%s' ORDER BY z.audio_zone_name",
                                (by_zone ? "z.audio_zone_name" : "m.agent_tech_id"),
                                (by_zone ? audio_zone_name : agent_tech_id) );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); goto end; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone audio sent", RootNode );

end:
    if (audio_zone_name) g_free(audio_zone_name);
    if (agent_tech_id)   g_free(agent_tech_id);
  }
/******************************************************************************************************************************/
/* AUDIO_ZONE_MAP_request_post: Appelé depuis libsoup pour ajouter un agent dans une zone de diffusion                        */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONE_MAP_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, request, "audio_zone_name" ))  return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id"  ))  return;

    gchar *audio_zone_name = Normaliser_chaine ( Json_get_string( request, "audio_zone_name" ) );
    gchar *agent_tech_id   = Normaliser_chaine ( Json_get_string( request, "agent_tech_id" ) );
    if (! (audio_zone_name && agent_tech_id) )
     { Info ( __func__, "audio", domain->uuid, LOG_ERR, "Memory error normalizing audio zone map fields" );
       Http_Send_json_response ( msg, FALSE, "Memory error", NULL );
       goto end;
     }

    gboolean retour = DB_Read ( domain, request, NULL, "SELECT audio_zone_id FROM agent_audio_zones WHERE audio_zone_name='%s'", audio_zone_name );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }

    if ( !Json_has_member ( request, "audio_zone_id" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Zone Audio not found", NULL ); goto end; }

    gint audio_zone_id = Json_get_int ( request, "audio_zone_id" );
    if ( audio_zone_id == 1 )                                                          /* Zone 1 non modifiable car zone vide */
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Zone Audio non modifiable", NULL ); goto end; }

    retour &= DB_Write ( domain, "INSERT INTO agent_audio_zone_map SET audio_zone_id=%d, agent_tech_id='%s'",
                   audio_zone_id, agent_tech_id );                                                 /* Création */
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); goto end; }
    Audit_log ( domain, token, "AUDIO", "Thread mapped to audio zone: thread=%s, zone_id=%d",
                Json_get_string( request, "agent_tech_id" ), audio_zone_id );
    Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Thread '%s' added to zone audio_zone_id=%d",
               Json_get_string( request, "agent_tech_id" ), audio_zone_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread added to zone", NULL );
    AGENT_send_restart_request ( domain, agent_tech_id );

end:
    if (audio_zone_name) g_free(audio_zone_name);
    if (agent_tech_id)   g_free(agent_tech_id);
  }
/******************************************************************************************************************************/
/* AUDIO_ZONE_UNMAP_request: Supprime un mapping audio                                                                        */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONE_UNMAP_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "audio_zone_map_id" )) return;

    gint audio_zone_map_id = Json_get_int ( request, "audio_zone_map_id" );
    gboolean retour = DB_Read ( domain, request, NULL,
                                "SELECT agent_tech_id FROM agent_audio_zone_map WHERE audio_zone_map_id='%d'", audio_zone_map_id );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    retour &= DB_Write ( domain, "DELETE FROM agent_audio_zone_map WHERE audio_zone_map_id='%d'", audio_zone_map_id );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "AUDIO", "Thread unmapped from audio zone: audio_zone_map_id=%d", audio_zone_map_id );
    AGENT_send_restart_request ( domain, Json_get_string ( request, "agent_tech_id" ) );
    Info ( __func__, "audio", domain->uuid, LOG_NOTICE, "Thread unmapped from audio_zone_map_id=%d", audio_zone_map_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone audio deleted", NULL );
  }
/******************************************************************************************************************************/
/* AUDIO_ZONE_TEST_request_post: Test une zone audio                                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void AUDIO_ZONE_TEST_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "audio_zone_id" )) return;

    gint audio_zone_id = Json_get_int ( request, "audio_zone_id" );
    gboolean retour = DB_Read ( domain, request, NULL,
                                "SELECT audio_zone_name FROM agent_audio_zones WHERE audio_zone_id='%d'", audio_zone_id );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    if ( !Json_has_member ( request, "audio_zone_name" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Zone Audio not found", NULL ); return; }

    Audit_log ( domain, token, "AUDIO", "Audio zone test requested: zone_id=%s", Json_get_string ( request, "audio_zone_name" ) );
    MQTT_Send_to_domain ( domain, NULL, "AUDIO_ZONE/%s/TEST", Json_get_string ( request, "audio_zone_name" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Zone audio test sent", NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
