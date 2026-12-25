/******************************************************************************************************************************/
/* gpiod.c                      Gestion des gpiod dans l'API HTTP WebService                                                  */
/* Projet Abls-Habitat                   Gestion d'habitat                                                13.05.2025 20:28:04 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * gpiod.c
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
/* Gpiod_load: Charge la configuration d'un agent GPIOD                                                                       */
/* Entrées: le domaine, les headers d'agent et le node de réponse                                                             */
/* Sortie : FALSE si l'agent n'a pas été trouvé                                                                               */
/******************************************************************************************************************************/
 gboolean Gpiod_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL, "SELECT * FROM agent_gpiod WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    if (!Json_has_member ( DstNode, "agent_tech_id" )) return(FALSE);
    DB_Read ( domain, DstNode, "IO", "SELECT * FROM agent_gpiod_IO WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Gpiod_Apply_mapping: Pousse la description des IO gpiod vers les mnemos_DI/DO mappés                                       */
/* Entrées: le domaine                                                                                                        */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void Gpiod_Apply_mapping ( struct DOMAIN *domain )
  { DB_Write ( domain,
               "UPDATE mnemos_DI AS dest "
               "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
               "INNER JOIN agent_gpiod_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
               "SET dest.agent_description = src.description "
               "WHERE src.mode_inout=0" );

    DB_Write ( domain,
               "UPDATE mnemos_DO AS dest "
               "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
               "INNER JOIN agent_gpiod_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
               "SET dest.agent_description = src.description "
               "WHERE src.mode_inout=1" );
  }
/******************************************************************************************************************************/
/* GPIOD_ADD_request_post: Crée un agent gpiod et son plugin DLS                                                             */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void GPIOD_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;
    gboolean queued = FALSE;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))   return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))   return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid_safe   = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *description_safe   = Normaliser_chaine ( Json_get_string( request, "description" ) );

    if (!server_uuid_safe || !description_safe)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid_safe );
       g_free ( description_safe );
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
                                "package='Agent_gpiod', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish_add;
    if (!DB_Transaction_Write ( domain, slot, "INSERT INTO agent_gpiod SET server_uuid='%s', agent_tech_id=UPPER('%s'), description='%s'",
                        server_uuid_safe, Json_get_string( request, "agent_tech_id" ), description_safe )) goto finish_add;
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

    g_free(server_uuid_safe);
    g_free(description_safe);

    if (!retour) return;

    Audit_log ( domain, token, "GPIO", "GPIO thread configured: agent=%s, description=%s",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "description" ) );
    AGENT_send_restart_request ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* GPIOD_SET_request_post: Modifie l'agent; apres commit, STOP ancien serveur si migration puis RESTART destination            */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void GPIOD_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))   return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))   return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid_safe   = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *description_safe   = Normaliser_chaine ( Json_get_string( request, "description" ) );

    if (!server_uuid_safe || !description_safe)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid_safe );
       g_free ( description_safe );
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
                               "SELECT agent_tech_id, server_uuid, description FROM agent_gpiod WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish_set;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish_set; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "gpiod", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish_set; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot, "UPDATE agent_gpiod SET server_uuid='%s', description='%s' WHERE "
                        "agent_tech_id=UPPER('%s')",
                        server_uuid_safe, description_safe, Json_get_string ( request, "agent_tech_id" ) )) goto finish_set;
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

    g_free(server_uuid_safe);
    g_free(description_safe);

    if (!retour) return;

    Audit_log ( domain, token, "GPIO", "GPIO thread configured: agent=%s, description=%s",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "description" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* GPIOD_LIST_request_get: Appelé depuis libsoup pour l'URI gpiod/list                                                        */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void GPIOD_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, url_param, "classe"  )) return;

    gchar *classe = Json_get_string ( url_param, "classe" );
    if (strcasecmp ( classe, "IO" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unknown classe", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "IO",
                                "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, dico.libelle FROM agent_gpiod_IO AS m "
                                "LEFT JOIN mappings AS map ON m.agent_tech_id = map.agent_tech_id AND m.agent_acronyme = map.agent_acronyme "
                                "LEFT JOIN dictionnaire AS dico ON dico.tech_id = map.tech_id AND dico.acronyme = map.acronyme "
                              );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* GPIOD_SET_IO_request_post: Change les données d'une I/O GPIOD                                                              */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void GPIOD_SET_IO_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "gpiod_io_id"    )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description"    )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "mode_inout"     )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "mode_activelow" )) return;

    gchar *description    = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gint   gpiod_io_id    = Json_get_int( request, "gpiod_io_id" );
    gint   mode_inout     = Json_get_int( request, "mode_inout" );
    gint   mode_activelow = Json_get_int( request, "mode_activelow" );

    retour = DB_Write ( domain,
                        "UPDATE agent_gpiod_IO SET mode_inout='%d', mode_activelow='%d', description='%s' "
                        "WHERE gpiod_io_id=%d", mode_inout, mode_activelow, description, gpiod_io_id );

    g_free(description);
    Gpiod_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "GPIO", "GPIO IO configured: mode_inout=%d, mode_activelow=%d", mode_inout, mode_activelow );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT 'gpiod' AS agent_classe, agent_gpiod.agent_tech_id, agent_gpiod.server_uuid "
              "FROM agent_gpiod_IO INNER JOIN agent_gpiod USING (agent_tech_id) WHERE gpiod_io_id='%d'", gpiod_io_id );
    AGENT_send_restart_request ( domain, Json_get_string ( RootNode, "agent_tech_id" ) );
    Json_unref(RootNode);

    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Gpiod_IO set", NULL );
  }
/******************************************************************************************************************************/
/* RUN_GPIOD_ADD_IO_request_post: Ajoute des I/O pour un thread GPIOD                                                         */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_GPIOD_ADD_IO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_has_not ( domain, path, msg, request, "nbr_lignes" )) return;

    gint nbr_lignes = Json_get_int ( request, "nbr_lignes" );

    Info ( __func__, "gpio", domain->uuid, LOG_INFO, "%s: Add %d IO", abls_headers->agent_tech_id, nbr_lignes );
    gboolean retour = TRUE;
    for (gint cpt=0; cpt<nbr_lignes; cpt++)
     { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_gpiod_IO SET "
                                    "agent_tech_id='%s', "
                                    "agent_acronyme='IO%02d', "
                                    "num='%d', mode_inout='0', mode_activelow='0', "
                                    "description='Entrée/Sortie GPIOD N°%d' ",
                                    abls_headers->agent_tech_id, cpt, cpt, cpt );
       retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='IO%02d'",
                                    abls_headers->agent_tech_id, cpt );
     }
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
