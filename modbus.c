/******************************************************************************************************************************/
/* modbus.c                      Gestion des modbus dans l'API HTTP WebService                                                */
/* Projet Abls-Habitat                   Gestion d'habitat                                                29.04.2022 20:46:47 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * modbus.c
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
/* Modbus_load: Charge la configuration d'un agent modbus                                                                     */
/* Entrées: le domaine, les headers d'agent et le node de reponse                                                             */
/* Sortie : FALSE si l'agent n'a pas été trouvé                                                                               */
/******************************************************************************************************************************/
 gboolean Modbus_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL, "SELECT * FROM agent_modbus WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    if (!Json_has_member ( DstNode, "agent_tech_id" )) return(FALSE);
    DB_Read ( domain, DstNode, "AI", "SELECT * FROM agent_modbus_AI WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    DB_Read ( domain, DstNode, "AO", "SELECT * FROM agent_modbus_AO WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    DB_Read ( domain, DstNode, "DI", "SELECT * FROM agent_modbus_DI WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    DB_Read ( domain, DstNode, "DO", "SELECT * FROM agent_modbus_DO WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Modbus_Apply_mapping: Pousse description, unite et archivage des IO modbus vers les mnemos_xx mappés            */
/* Entrées: le domaine                                                                                                        */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void Modbus_Apply_mapping ( struct DOMAIN *domain )
  { gchar requete[512];

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_AI AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_modbus_AI AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.unite = src.unite, dest.agent_description = src.description " );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_AO AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_modbus_AO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.unite = src.unite, dest.agent_description = src.description " );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_DI AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_modbus_DI AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.agent_description = src.description " );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_DO AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_modbus_DO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET mono=0, dest.archivage = src.archivage, dest.agent_description = src.description " );
    DB_Write ( domain, requete );
  }
/******************************************************************************************************************************/
/* MODBUS_ADD_request_post: Crée un agent modbus et son plugin DLS                                                           */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void MODBUS_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;
    gboolean queued = FALSE;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))         return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "hostname" ))            return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))         return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "watchdog" ))            return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid         = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *agent_tech_id       = Normaliser_chaine ( Json_get_string( request, "agent_tech_id" ) );
    gchar *hostname            = Normaliser_chaine ( Json_get_string( request, "hostname" ) );
    gchar *description         = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gint   watchdog            = Json_get_int( request, "watchdog" );

    if (!server_uuid || !agent_tech_id || !hostname || !description)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( agent_tech_id );
       g_free ( hostname );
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
                                "package='Agent_modbus', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish_add;
    if (!DB_Transaction_Write ( domain, slot, "INSERT INTO agent_modbus SET server_uuid='%s', agent_tech_id=UPPER('%s'), hostname='%s', "
                        "description='%s', watchdog='%d'",
                        server_uuid, agent_tech_id, hostname, description, watchdog )) goto finish_add;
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
    g_free(hostname);
    g_free(description);

    if (!retour) return;

    Audit_log ( domain, token, "MODBUS", "Modbus thread configured: agent=%s, hostname=%s",
                Json_get_string( request, "agent_tech_id" ),
                Json_get_string( request, "hostname" ) );
    AGENT_send_restart_request ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* MODBUS_SET_request_post: Modifie l'agent; apres commit, STOP ancien serveur si migration puis RESTART destination           */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void MODBUS_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))         return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "hostname" ))            return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))         return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "watchdog" ))            return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    gchar *server_uuid         = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *hostname            = Normaliser_chaine ( Json_get_string( request, "hostname" ) );
    gchar *description         = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gint   watchdog            = Json_get_int( request, "watchdog" );

    if (!server_uuid || !hostname || !description)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid );
       g_free ( hostname );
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
                               "SELECT agent_tech_id, server_uuid, description FROM agent_modbus WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish_set;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish_set; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "modbus", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish_set; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot, "UPDATE agent_modbus SET server_uuid='%s', hostname='%s', "
                        "description='%s', watchdog='%d' WHERE agent_tech_id=UPPER('%s')",
                        server_uuid, hostname, description, watchdog, Json_get_string ( request, "agent_tech_id" ) )) goto finish_set;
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
    g_free(hostname);
    g_free(description);

    if (!retour) return;

    Audit_log ( domain, token, "MODBUS", "Modbus thread configured: agent=%s, hostname=%s",
                Json_get_string( request, "agent_tech_id" ),
                Json_get_string( request, "hostname" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* MODBUS_LIST_request_get: Appelé depuis libsoup pour l'URI modbus/list                                                      */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "modbus",
            "SELECT m.*, s.agent_tech_id AS server_hostname "
            "FROM agent_modbus AS m INNER JOIN agent_server AS s USING(server_uuid) "
            "ORDER BY s.agent_tech_id, m.agent_tech_id" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* MODBUS_GET_request_get: Donne la configuration et les I/O d'un agent modbus                                               */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_GET_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "agent_tech_id" )) return;
    gchar *agent_tech_id = Normaliser_chaine ( Json_get_string ( url_param, "agent_tech_id" ) );
    if (!agent_tech_id) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Normalize error for agent_tech_id", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { g_free(agent_tech_id); Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL, "SELECT * FROM agent_modbus WHERE agent_tech_id='%s' LIMIT 1", agent_tech_id );
    if (!retour)
     { g_free(agent_tech_id);
       Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode );
       return;
     }
    if (!Json_has_member ( RootNode, "agent_tech_id" ))
     { g_free(agent_tech_id);
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Modbus agent not found", RootNode );
       return;
     }

    retour &= DB_Read ( domain, RootNode, "AI",
                        "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, ai.libelle "
                        "FROM agent_modbus_AI AS m LEFT JOIN mappings AS map ON m.agent_tech_id=map.agent_tech_id AND m.agent_acronyme=map.agent_acronyme "
                        "LEFT JOIN mnemos_AI AS ai ON ai.tech_id=map.tech_id AND ai.acronyme=map.acronyme "
                        "WHERE m.agent_tech_id='%s'", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "AO",
                        "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, ao.libelle "
                        "FROM agent_modbus_AO AS m LEFT JOIN mappings AS map ON m.agent_tech_id=map.agent_tech_id AND m.agent_acronyme=map.agent_acronyme "
                        "LEFT JOIN mnemos_AO AS ao ON ao.tech_id=map.tech_id AND ao.acronyme=map.acronyme "
                        "WHERE m.agent_tech_id='%s'", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "DI",
                        "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, di.libelle "
                        "FROM agent_modbus_DI AS m LEFT JOIN mappings AS map ON m.agent_tech_id=map.agent_tech_id AND m.agent_acronyme=map.agent_acronyme "
                        "LEFT JOIN mnemos_DI AS di ON di.tech_id=map.tech_id AND di.acronyme=map.acronyme "
                        "WHERE m.agent_tech_id='%s'", agent_tech_id );
    retour &= DB_Read ( domain, RootNode, "DO",
                        "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, do.libelle "
                        "FROM agent_modbus_DO AS m LEFT JOIN mappings AS map ON m.agent_tech_id=map.agent_tech_id AND m.agent_acronyme=map.agent_acronyme "
                        "LEFT JOIN mnemos_DO AS do ON do.tech_id=map.tech_id AND do.acronyme=map.acronyme "
                        "WHERE m.agent_tech_id='%s'", agent_tech_id );
    g_free(agent_tech_id);

    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* MODBUS_SET_AI_request_post: Change les données d'une analogInput                                                           */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_SET_AI_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "modbus_ai_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "min" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "max" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "unite" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "type_borne" ))   return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "borne" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "ea" ))           return;

    gint   modbus_ai_id = Json_get_int( request, "modbus_ai_id" );
    gint   archivage    = Json_get_int( request, "archivage" );
    gdouble min         = Json_get_double ( request, "min" );
    gdouble max         = Json_get_double ( request, "max" );
    gint   type_borne   = Json_get_int( request, "type_borne" );
    gchar *borne        = Normaliser_chaine ( Json_get_string( request, "borne" ) );
    gchar *ea           = Normaliser_chaine ( Json_get_string( request, "ea" ) );
    gchar *unite        = Normaliser_chaine ( Json_get_string( request, "unite" ) );
    gchar *description  = Normaliser_chaine ( Json_get_string( request, "description" ) );

    retour = DB_Write ( domain,
                       "UPDATE agent_modbus_AI SET archivage=%d, min='%f', max='%f', type_borne=%d, borne='%s', ea='%s', unite='%s', description='%s' "
                       "WHERE modbus_ai_id=%d", archivage, min, max, type_borne, borne, ea, unite, description, modbus_ai_id );

    g_free(description);
    g_free(unite);
    g_free(borne);
    g_free(ea);
    Modbus_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "MODBUS", "Modbus AI configured: min=%f, max=%f, archivage=%d", min, max, archivage );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT agent_tech_id FROM agent_modbus_AI WHERE modbus_ai_id='%d'", modbus_ai_id );
    AGENT_send_restart_request ( domain, Json_get_string ( RootNode, "agent_tech_id" ) );
    Json_unref(RootNode);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Modbus_AI set", NULL );
  }
/******************************************************************************************************************************/
/* MODBUS_SET_AO_request_post: Change les données d'une analogInput                                                           */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_SET_AO_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "modbus_ao_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "min" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "max" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "unite" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "type_borne" ))   return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "borne" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "sa" ))           return;

    gint   modbus_ao_id = Json_get_int( request, "modbus_ao_id" );
    gint   archivage    = Json_get_int( request, "archivage" );
    gdouble min         = Json_get_double ( request, "min" );
    gdouble max         = Json_get_double ( request, "max" );
    gint   type_borne   = Json_get_int( request, "type_borne" );
    gchar *borne        = Normaliser_chaine ( Json_get_string( request, "borne" ) );
    gchar *sa           = Normaliser_chaine ( Json_get_string( request, "sa" ) );
    gchar *unite        = Normaliser_chaine ( Json_get_string( request, "unite" ) );
    gchar *description  = Normaliser_chaine ( Json_get_string( request, "description" ) );

    retour = DB_Write ( domain,
                        "UPDATE agent_modbus_AO SET archivage=%d, min='%f', max='%f', type_borne=%d, borne='%s', sa='%s', unite='%s', description='%s' "
                        "WHERE modbus_ao_id=%d", archivage, min, max, type_borne, borne, sa, unite, description, modbus_ao_id );

    g_free(description);
    g_free(unite);
    g_free(borne);
    g_free(sa);
    Modbus_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "MODBUS", "Modbus AO configured: min=%g, max=%g, archivage=%d", min, max, archivage );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT agent_tech_id FROM agent_modbus_AO WHERE modbus_ao_id='%d'", modbus_ao_id );
    AGENT_send_restart_request ( domain, Json_get_string ( RootNode, "agent_tech_id" ) );
    Json_unref(RootNode);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Modbus_AO set", NULL );
  }
/******************************************************************************************************************************/
/* MODBUS_SET_DI_request_post: Change les données d'une DigitalInput                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_SET_DI_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "modbus_di_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))    return;
    if (Http_fail_if_invalid_bool ( domain, path, msg, request, "flip" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "borne" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "ed" ))           return;

    gint   modbus_di_id = Json_get_int( request, "modbus_di_id" );
    gboolean flip       = Json_get_bool( request, "flip" );
    gint   archivage    = Json_get_int( request, "archivage" );
    gchar *borne        = Normaliser_chaine ( Json_get_string( request, "borne" ) );
    gchar *ed           = Normaliser_chaine ( Json_get_string( request, "ed" ) );
    gchar *description  = Normaliser_chaine ( Json_get_string( request, "description" ) );

    retour = DB_Write ( domain, "UPDATE agent_modbus_DI SET archivage=%d, borne='%s', ed='%s', description='%s', flip='%d' "
                                "WHERE modbus_di_id=%d", archivage, borne, ed, description, flip, modbus_di_id );

    g_free(description);
    g_free(borne);
    g_free(ed);
    Modbus_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "MODBUS", "Modbus DI configured: archivage=%d, flip=%d", archivage, flip );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT agent_tech_id FROM agent_modbus_DI WHERE modbus_di_id='%d'", modbus_di_id );
    AGENT_send_restart_request ( domain, Json_get_string ( RootNode, "agent_tech_id" ) );
    Json_unref(RootNode);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Modbus_DI set", NULL );
  }
/******************************************************************************************************************************/
/* MODBUS_SET_DO_request_post: Change les données d'une DigitalInput                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MODBUS_SET_DO_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "modbus_do_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "borne" ))        return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "sd" ))           return;

    gint   modbus_do_id = Json_get_int( request, "modbus_do_id" );
    gint   archivage    = Json_get_int( request, "archivage" );
    gchar *borne        = Normaliser_chaine ( Json_get_string( request, "borne" ) );
    gchar *sd           = Normaliser_chaine ( Json_get_string( request, "sd" ) );
    gchar *description  = Normaliser_chaine ( Json_get_string( request, "description" ) );

    retour = DB_Write ( domain, "UPDATE agent_modbus_DO SET archivage=%d, borne='%s', sd='%s', description='%s' "
                                "WHERE modbus_do_id=%d", archivage, borne, sd, description, modbus_do_id );

    g_free(description);
    g_free(borne);
    g_free(sd);
    Modbus_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "MODBUS", "Modbus DO configured: archivage=%d", archivage );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT agent_tech_id FROM agent_modbus_DO WHERE modbus_do_id='%d'", modbus_do_id );
    AGENT_send_restart_request ( domain, Json_get_string ( RootNode, "agent_tech_id" ) );
    Json_unref(RootNode);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Modbus_DO set", NULL );
  }
/******************************************************************************************************************************/
/* RUN_MODBUS_ADD_IO_request_post: Ajoute des I/O pour un wago détecté                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_MODBUS_ADD_IO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_has_not ( domain, path, msg, request, "nbr_entree_ana" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "nbr_entree_tor" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "nbr_sortie_ana" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "nbr_sortie_tor" )) return;

    gint nbr_entree_ana = Json_get_int ( request, "nbr_entree_ana" );
    gint nbr_entree_tor = Json_get_int ( request, "nbr_entree_tor" );
    gint nbr_sortie_ana = Json_get_int ( request, "nbr_sortie_ana" );
    gint nbr_sortie_tor = Json_get_int ( request, "nbr_sortie_tor" );
    Info ( __func__, "modbus", domain->uuid, LOG_INFO, "Get %03d DI, %03d DO, %03d AI, %03d AO",
               nbr_entree_tor, nbr_sortie_tor, nbr_entree_ana, nbr_sortie_ana );
    gboolean retour = TRUE;
    for (gint cpt=0; cpt<nbr_entree_ana; cpt++)
    { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_modbus_AI SET agent_tech_id='%s', agent_acronyme='AI%03d', num=%d",
               abls_headers->agent_tech_id, cpt, cpt );
      retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='AI%03d'",
               abls_headers->agent_tech_id, cpt );
     }
    for (gint cpt=0; cpt<nbr_sortie_ana; cpt++)
    { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_modbus_AO SET agent_tech_id='%s', agent_acronyme='AO%03d', num=%d",
               abls_headers->agent_tech_id, cpt, cpt );
      retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='AO%03d'",
               abls_headers->agent_tech_id, cpt );
     }
    for (gint cpt=0; cpt<nbr_entree_tor; cpt++)
    { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_modbus_DI SET agent_tech_id='%s', agent_acronyme='DI%03d', num=%d",
               abls_headers->agent_tech_id, cpt, cpt );
      retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='DI%03d'",
               abls_headers->agent_tech_id, cpt );
     }
    for (gint cpt=0; cpt<nbr_sortie_tor; cpt++)
    { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_modbus_DO SET agent_tech_id='%s', agent_acronyme='DO%03d', num=%d",
               abls_headers->agent_tech_id, cpt, cpt );
      retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='DO%03d'",
               abls_headers->agent_tech_id, cpt );
     }
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
