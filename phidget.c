/******************************************************************************************************************************/
/* phidget.c                      Gestion des phidget dans l'API HTTP WebService                                              */
/* Projet Abls-Habitat                   Gestion d'habitat                                                23.04.2023 08:08:46 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * phidget.c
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
 #include "phidget.h"

 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

/******************************************************************************************************************************/
/* Phidget_load: Charge la configuration d'un phidget                                                                         */
/* Entrées: le domaine, l'agent_tech_id et le node de reponse                                                                 */
/* Sortie : FALSE si l'agent_tech_id n'a pas été trouvé                                                                       */
/******************************************************************************************************************************/
 gboolean Phidget_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL, "SELECT * FROM agent_phidget WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    if (!Json_has_member ( DstNode, "agent_tech_id" )) return(FALSE);
    DB_Read ( domain, DstNode, "IO", "SELECT * FROM agent_phidget_IO WHERE agent_tech_id='%s'", abls_headers->agent_tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Phidget_Apply_mapping: Pousse description, unite et archivage des IO phidget vers les mnemos_xx mappés                     */
/* Entrées: le domaine                                                                                                        */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void Phidget_Apply_mapping ( struct DOMAIN *domain )
  { gchar requete[512];

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_AI AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_phidget_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.unite = src.unite, dest.agent_description = src.description "
                 "WHERE src.classe='AI'" );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_AO AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_phidget_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.unite = src.unite, dest.agent_description = src.description "
                 "WHERE src.classe='AO'" );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_DI AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_phidget_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.agent_description = src.description "
                 "WHERE src.classe='DI'" );
    DB_Write ( domain, requete );

    g_snprintf ( requete, sizeof(requete),
                 "UPDATE mnemos_DO AS dest "
                 "INNER JOIN mappings AS map ON dest.tech_id = map.tech_id AND dest.acronyme=map.acronyme "
                 "INNER JOIN agent_phidget_IO AS src ON src.agent_tech_id=map.agent_tech_id AND src.agent_acronyme=map.agent_acronyme "
                 "SET dest.archivage = src.archivage, dest.agent_description = src.description "
                 "WHERE src.classe='DO'" );
    DB_Write ( domain, requete );
  }
/******************************************************************************************************************************/
/* Capteur_to_classe: Retourne la classe associée à un capteur donné                                                          */
/* Entrée: Le capteur                                                                                                         */
/* Sortie: la classe, ou NULL si erreur                                                                                       */
/******************************************************************************************************************************/
 static gchar *Capteur_to_classe ( gchar *capteur )
  { if (!capteur)   { return(NULL); }
    if (!strcasecmp ( capteur, "ADP1000-PH"           )) { return("AI"); }
    if (!strcasecmp ( capteur, "ADP1000-ORP"          )) { return("AI"); }
    if (!strcasecmp ( capteur, "TMP1200_0-PT100-3850" )) { return("AI"); }
    if (!strcasecmp ( capteur, "TMP1200_0-PT100-3920" )) { return("AI"); }
    if (!strcasecmp ( capteur, "AC-CURRENT-10A"       )) { return("AI"); }
    if (!strcasecmp ( capteur, "AC-CURRENT-25A"       )) { return("AI"); }
    if (!strcasecmp ( capteur, "AC-CURRENT-50A"       )) { return("AI"); }
    if (!strcasecmp ( capteur, "AC-CURRENT-100A"      )) { return("AI"); }
    if (!strcasecmp ( capteur, "TEMP_1124_0"          )) { return("AI"); }
    if (!strcasecmp ( capteur, "1130-PH"              )) { return("AI"); }
    if (!strcasecmp ( capteur, "1130-ORP"             )) { return("AI"); }
    if (!strcasecmp ( capteur, "DIGITAL-INPUT"        )) { return("DI"); }
    if (!strcasecmp ( capteur, "REL2001_0"            )) { return("DO"); }
    return(NULL);
  }
/******************************************************************************************************************************/
/* PHIDGET_ADD_request_post: Crée un agent phidget et son plugin DLS                                                         */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void PHIDGET_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;
    gboolean queued = FALSE;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))    return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "hostname" ))       return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "password" ))       return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "serial" ))         return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    gchar *agent_tech_id = Json_get_string ( request, "agent_tech_id" );
    gchar *server_uuid_safe   = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *hostname_safe      = Normaliser_chaine ( Json_get_string( request, "hostname" ) );
    gchar *description_safe   = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gchar *password_safe      = Normaliser_chaine ( Json_get_string( request, "password" ) );
    gint  serial              = Json_get_int( request, "serial" );

    if (!server_uuid_safe || !hostname_safe || !description_safe || !password_safe)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid_safe );
       g_free ( hostname_safe );
       g_free ( description_safe );
       g_free ( password_safe );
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
                                "package='Agent_phidget', enable=1, syn_id=2",
                                request_id, plugin_name, plugin_name )) goto finish_add;
    if (!DB_Transaction_Write ( domain, slot, "INSERT INTO agent_phidget SET server_uuid='%s', agent_tech_id='%s', hostname='%s', description='%s', "
                        "password='%s', serial='%d'",
                        server_uuid_safe, agent_tech_id, hostname_safe, description_safe, password_safe, serial )) goto finish_add;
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
    g_free(hostname_safe);
    g_free(description_safe);
    g_free(password_safe);

    if (!retour) return;

    Audit_log ( domain, token, "PHIDGET", "Phidget thread configured: agent=%s, description=%s, hostname=%s, serial=%d",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "description" ), Json_get_string( request, "hostname" ), serial );
    AGENT_send_restart_request ( domain, agent_tech_id );
    if (!queued)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Agent and plugin created; compilation could not be queued", NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* PHIDGET_SET_request_post: Modifie l'agent; apres commit, STOP ancien serveur si migration puis RESTART destination          */
/* Entrée: Les paramètres libsoup                                                                                            */
/* Sortie: néant                                                                                                             */
/******************************************************************************************************************************/
 void PHIDGET_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "server_uuid" ))    return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "hostname" ))       return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "password" ))       return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "serial" ))         return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    gchar *agent_tech_id = Json_get_string ( request, "agent_tech_id" );
    gchar *server_uuid_safe   = Normaliser_chaine ( Json_get_string( request, "server_uuid" ) );
    gchar *hostname_safe      = Normaliser_chaine ( Json_get_string( request, "hostname" ) );
    gchar *description_safe   = Normaliser_chaine ( Json_get_string( request, "description" ) );
    gchar *password_safe      = Normaliser_chaine ( Json_get_string( request, "password" ) );
    gint  serial              = Json_get_int( request, "serial" );

    if (!server_uuid_safe || !hostname_safe || !description_safe || !password_safe)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       g_free ( server_uuid_safe );
       g_free ( hostname_safe );
       g_free ( description_safe );
       g_free ( password_safe );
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
                               "SELECT agent_tech_id, server_uuid, description FROM agent_phidget WHERE agent_tech_id=UPPER('%s') FOR UPDATE",
                               request_id )) goto finish_set;
    if (!Json_has_member ( existing, "agent_tech_id" ))
     { status = SOUP_STATUS_NOT_FOUND; error = "Agent not found"; goto finish_set; }
    status = AGENT_prepare_config_restart ( domain, slot, existing, request, "phidget", &updated );
    if (status != SOUP_STATUS_OK)
     { error = "Cannot prepare restart: destination or owner server unavailable"; goto finish_set; }
    status = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    if (!DB_Transaction_Write ( domain, slot, "UPDATE agent_phidget SET server_uuid='%s', hostname='%s', description='%s', "
                        "password='%s', serial='%d' WHERE agent_tech_id=UPPER('%s')",
                        server_uuid_safe, hostname_safe, description_safe, password_safe, serial, Json_get_string ( request, "agent_tech_id" ) )) goto finish_set;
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
    g_free(hostname_safe);
    g_free(description_safe);
    g_free(password_safe);

    if (!retour) return;

    Audit_log ( domain, token, "PHIDGET", "Phidget thread configured: agent=%s, description=%s, hostname=%s, serial=%d",
                Json_get_string( request, "agent_tech_id" ), Json_get_string( request, "description" ), Json_get_string( request, "hostname" ), serial );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Thread changed", NULL );
  }
/******************************************************************************************************************************/
/* PHIDGET_LIST_request_get: Appelé depuis libsoup pour l'URI phidget/list                                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void PHIDGET_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "phidgets",
                                "SELECT p.*, s.agent_tech_id AS server_hostname "
                                "FROM `agent_phidget` AS p INNER JOIN `agent_server` AS s USING (`server_uuid`) "
                                "ORDER BY s.agent_tech_id, p.agent_tech_id" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* PHIDGET_GET_request_get: Donne la configuration et les I/O d'un agent phidget                                              */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void PHIDGET_GET_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "agent_tech_id" )) return;
    gchar *agent_tech_id = Json_get_string ( url_param, "agent_tech_id" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, FALSE, "Memory error", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT * FROM agent_phidget WHERE agent_tech_id='%s' LIMIT 1", agent_tech_id );
    if (!retour)
     { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
       return;
     }
    if (!Json_has_member ( RootNode, "agent_tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Phidget agent not found", RootNode );
       return;
     }

    retour = DB_Read ( domain, RootNode, "IO",
                        "SELECT m.*, map.tech_id, map.acronyme, map.mapping_id, io.libelle FROM agent_phidget_IO AS m "
                        "LEFT JOIN mappings AS map ON m.agent_tech_id = map.agent_tech_id AND m.agent_acronyme = map.agent_acronyme "
                        "LEFT JOIN dictionnaire AS io ON io.classe = m.classe AND io.tech_id = map.tech_id AND io.acronyme = map.acronyme "
                        "WHERE m.agent_tech_id='%s' ORDER BY m.port",
                        agent_tech_id );

    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* PHIDGET_SET_IO_request_post: Change les données d'une I/O Phidget                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void PHIDGET_SET_IO_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "phidget_io_id" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "capteur" ))       return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "intervalle" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))   return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))     return;

    gchar *capteur = Json_get_string( request, "capteur" );
    gchar *classe  = Capteur_to_classe ( capteur );

    if (!classe) { Http_Send_json_response ( msg, FALSE, "Capteur non pris en charge", NULL ); return; }

    gint   phidget_io_id    = Json_get_int( request, "phidget_io_id" );
    gint   intervalle       = Json_get_int( request, "intervalle" );
    gint   archivage        = Json_get_int( request, "archivage" );
    gchar *description_safe = Normaliser_chaine ( Json_get_string( request, "description" ) );

    retour = DB_Write ( domain,
              "UPDATE agent_phidget_IO SET classe='%s', agent_acronyme=CONCAT(classe,LPAD(port,2,'0')), "
              "capteur='%s', description='%s', intervalle=%d, archivage='%d' "
              "WHERE phidget_io_id=%d", classe, capteur, description_safe, intervalle, archivage, phidget_io_id );
    g_free(description_safe);

    if (Json_has_member ( request, "unite" ))
     { gchar *unite_safe = Normaliser_chaine ( Json_get_string( request, "unite" ) );
       retour &= DB_Write ( domain, "UPDATE agent_phidget_IO SET unite='%s' WHERE phidget_io_id=%d", unite_safe, phidget_io_id );
       g_free(unite_safe);
     }

    Phidget_Apply_mapping ( domain );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "PHIDGET", "Phidget IO configured: capteur=%s, intervalle=%d", Json_get_string( request, "capteur" ), intervalle );
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, NULL, "SELECT agent_tech_id FROM agent_phidget_IO WHERE phidget_io_id='%d'", phidget_io_id );
    MQTT_Send_to_domain ( domain, RootNode, "RELOAD/AGENT/%s", Json_get_string( RootNode, "agent_tech_id" ) );/* Stop sent to all agents */
    Json_unref(RootNode);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Phidget_IO set", NULL );
  }
/******************************************************************************************************************************/
/* RUN_PHIDGET_ADD_IO_request_post: Ajoute des I/O pour un hub phidget                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_PHIDGET_ADD_IO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { gchar *agent_tech_id = abls_headers->agent_tech_id;

    Info ( __func__, "phidget", domain->uuid, LOG_INFO, "%s: Add 6 IO", agent_tech_id );
    gboolean retour = TRUE;
    for (gint cpt=0; cpt<6; cpt++)
     { retour &= DB_Write ( domain, "INSERT IGNORE INTO agent_phidget_IO SET "
                                    "agent_tech_id='%s', classe='DI', port='%d', "
                                    "agent_acronyme=CONCAT(classe,LPAD(port,2,'0')), "
                                    "capteur='DIGITAL-INPUT', "
                                    "description='Capteur type DIGITAL-INPUT sur port %d' ",
                                    abls_headers->agent_tech_id, cpt, cpt );
      retour &= DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='DI%02d'",
               abls_headers->agent_tech_id, cpt );
     }
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
