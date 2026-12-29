/******************************************************************************************************************************/
/* agent.c                      Gestion des agents dans l'API HTTP WebService                                                 */
/* Projet Abls-Habitat                   Gestion d'habitat                                                16.02.2022 09:42:50 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * agent.c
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
/* Check_agent_classe: Vérifie qu'une classe d'agent existe                                                                   */
/* Entrées: la classe a controler                                                                                             */
/* Sortie : NULL si erreur, sinon la classe elle meme                                                                         */
/******************************************************************************************************************************/
 static gchar *Check_agent_classe ( gchar *agent_classe )
  { if (!agent_classe) return(NULL);
         if (!strcasecmp ( agent_classe, "modbus"      )) return ("modbus");
    else if (!strcasecmp ( agent_classe, "assistant"   )) return ("assistant");
    else if (!strcasecmp ( agent_classe, "audio"       )) return ("audio");
    else if (!strcasecmp ( agent_classe, "imsg"        )) return ("imsg");
    else if (!strcasecmp ( agent_classe, "sms"         )) return ("sms");
    else if (!strcasecmp ( agent_classe, "ups"         )) return ("ups");
    else if (!strcasecmp ( agent_classe, "teleinfoedf" )) return ("teleinfoedf");
    else if (!strcasecmp ( agent_classe, "meteo"       )) return ("meteo");
    else if (!strcasecmp ( agent_classe, "gpiod"       )) return ("gpiod");
    else if (!strcasecmp ( agent_classe, "shelly"      )) return ("shelly");
    else if (!strcasecmp ( agent_classe, "phidget"     )) return ("phidget");
    else if (!strcasecmp ( agent_classe, "server"      )) return ("server");
    else if (!strcasecmp ( agent_classe, "dls"         )) return ("dls");
    return(NULL);
  }
/******************************************************************************************************************************/
/* AGENT_get_classe: Retourne la classe d'un agent a partir de son agent_tech_id                                              */
/* Entrees: le domain et l'agent_tech_id                                                                                      */
/* Sortie : une chaine statique                                                                                               */
/******************************************************************************************************************************/
 gchar *AGENT_get_classe ( struct DOMAIN *domain, gchar *agent_tech_id )
  { if (!domain || !String_is_valid_tech_id ( agent_tech_id )) return(NULL);
    gboolean retour = FALSE;

    JsonNode *RootNode = Json_create();
    if (!RootNode) return(NULL);

    retour = DB_Read_with_cache ( domain, DB_CACHE_TTL_SHORT, RootNode, NULL,
                                  "SELECT agent_classe FROM agents WHERE agent_tech_id='%s' LIMIT 1",
                                  agent_tech_id );
    if (!retour || !Json_has_member ( RootNode, "agent_classe" ))
     { Json_unref ( RootNode );
       return(NULL);
     }

    gchar *agent_classe = Check_agent_classe ( Json_get_string ( RootNode, "agent_classe" ) );
    Json_unref ( RootNode );
    return(agent_classe);
  }
/******************************************************************************************************************************/
/* AGENT_get_config: Retourne la configuration d'un agent a partir de son agent_tech_id                                       */
/* Entrees: le domain et l'agent_tech_id                                                                                      */
/* Sortie : un JsonNode contenant la configuration de l'agent                                                                 */
/******************************************************************************************************************************/
 JsonNode *AGENT_get_config ( struct DOMAIN *domain, gchar *agent_tech_id )
  { if (!domain || !String_is_valid_tech_id ( agent_tech_id )) return(NULL);
    gboolean retour = FALSE;

    JsonNode *RootNode = Json_create();
    if (!RootNode)
     { Info ( __func__, "agent", domain->uuid, LOG_ERR, "Unable to allocate agent configuration" ); return(NULL); }

    retour = DB_Read ( domain, RootNode, NULL,
                       "SELECT a.agent_tech_id, a.agent_classe, a.description, a.server_uuid, s.agent_tech_id AS server_tech_id "
                       "FROM agents AS a "
                       "INNER JOIN agent_server AS s USING(server_uuid) "
                        "WHERE a.agent_tech_id='%s' LIMIT 1",
                       agent_tech_id );

    if (!retour || !Json_has_member ( RootNode, "agent_tech_id" )
        || Check_agent_classe ( Json_get_string ( RootNode, "agent_classe" ) ) == FALSE)
     { Json_unref ( RootNode );
       return(NULL);
     }
    return(RootNode);
  }
/******************************************************************************************************************************/
/* AGENT_send_restart_request: Envoie une demande de redémarrage au serveur propriétaire de l'agent                           */
/* Entrées: le domaine et l'agent_tech_id                                                                                      */
/* Sortie : néant                                                                                                              */
/******************************************************************************************************************************/
 void AGENT_send_restart_request ( struct DOMAIN *domain, gchar *agent_tech_id )
  { JsonNode *Agent_node = AGENT_get_config ( domain, agent_tech_id );
    if (!Agent_node)
     { Info ( __func__, "agent", domain ? domain->uuid : NULL, LOG_ERR,
              "Unable to load configuration for agent '%s' to request restart", agent_tech_id ? agent_tech_id : "(null)" );
       return;
     }

    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );
    gchar *configured_agent_tech_id = Json_get_string ( Agent_node, "agent_tech_id" );
    if (!server_tech_id || !configured_agent_tech_id)
     { Info ( __func__, "agent", domain->uuid, LOG_ERR,
              "Incomplete configuration for agent '%s' to request restart", agent_tech_id );
       Json_unref ( Agent_node );
       return;
     }

    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/RESTART/%s", server_tech_id, configured_agent_tech_id );
    Json_unref ( Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_prepare_config_restart: Prepare les configurations MQTT avant modification transactionnelle                        */
/* Entrees: domaine, slot, ancienne ligne verrouillee, requete, classe et node de destination a allouer                      */
/* Sortie: statut HTTP; les nodes restent a liberer par l'appelant, aucune commande n'est publiee                            */
/******************************************************************************************************************************/
 guint AGENT_prepare_config_restart ( struct DOMAIN *domain, gint slot, JsonNode *existing, JsonNode *request,
                                     gchar *classe, JsonNode **updated )
  { *updated = Json_create();
    if (!*updated) return(SOUP_STATUS_INTERNAL_SERVER_ERROR);
    if (!DB_Transaction_Read ( domain, slot, *updated, NULL,
                               "SELECT server_uuid, agent_tech_id AS server_tech_id FROM agent_server "
                               "WHERE server_uuid='%s' LOCK IN SHARE MODE", Json_get_string ( request, "server_uuid" ) ))
       return(SOUP_STATUS_INTERNAL_SERVER_ERROR);
    if (!Json_has_member ( *updated, "server_tech_id" )) return(SOUP_STATUS_NOT_FOUND);

    if (!DB_Transaction_Read ( domain, slot, existing, NULL,
                               "SELECT agent_tech_id AS server_tech_id FROM agent_server "
                               "WHERE server_uuid='%s' LOCK IN SHARE MODE", Json_get_string ( existing, "server_uuid" ) ))
       return(SOUP_STATUS_INTERNAL_SERVER_ERROR);
    if (!Json_has_member ( existing, "server_tech_id" ))
     { Info ( __func__, "agent", domain->uuid, LOG_ERR, "Owner server missing for '%s'", Json_get_string ( existing, "agent_tech_id" ) );
       return(SOUP_STATUS_CONFLICT);
     }
    Json_add_string ( existing, "agent_classe", classe );
    Json_add_string ( *updated, "agent_classe", classe );
    Json_add_string ( *updated, "agent_tech_id", Json_get_string ( existing, "agent_tech_id" ) );
    Json_add_string ( *updated, "description", Json_get_string ( request, "description" ) );
    return(SOUP_STATUS_OK);
  }
/******************************************************************************************************************************/
/* AGENT_send_config_restart: Publie STOP a l'ancien serveur si migration, puis RESTART au serveur destination               */
/* Entrees: domaine et configurations preparees avant un commit reussi                                                       */
/* Sortie: TRUE si les publications sont acceptees localement; FALSE interrompt la sequence sans annuler le commit           */
/******************************************************************************************************************************/
 gboolean AGENT_send_config_restart ( struct DOMAIN *domain, JsonNode *existing, JsonNode *updated )
  { if (g_ascii_strcasecmp ( Json_get_string ( existing, "server_uuid" ), Json_get_string ( updated, "server_uuid" ) ))
     { if (!MQTT_Send_to_domain ( domain, existing, "AGENT/%s/STOP/%s",
                                 Json_get_string ( existing, "server_tech_id" ), Json_get_string ( existing, "agent_tech_id" ) ))
          return(FALSE);
     }
    return MQTT_Send_to_domain ( domain, updated, "AGENT/%s/RESTART/%s",
                                Json_get_string ( updated, "server_tech_id" ), Json_get_string ( updated, "agent_tech_id" ) );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_CONFIG_request_post: Donne la config d'un agent lors de son demarrage                                            */
/* Entrees: les elements libsoup                                                                                              */
/* Sortie : neant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_CONFIG_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_string ( domain, path, msg, request, "agent_classe" ))  return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "version" ))       return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "start_time" ))    return;

    gchar *agent_classe  = Json_get_string ( request, "agent_classe" );
    agent_classe = Check_agent_classe ( agent_classe );
    if (!agent_classe)
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "Unknown agent class '%s'", Json_get_string ( request, "agent_classe" ) );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unknown agent class", NULL );
       return;
     }

    gint start_time    = Json_get_int    ( request, "start_time" );
    JsonNode *RootNode = Json_create();
    if (!RootNode)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Not enought Memory", NULL ); return; }

    gboolean found = FALSE;
    if ( !strcasecmp ( agent_classe, "phidget" ) )                                         /* Chargement des infos de l'agent */
     { found = Phidget_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "modbus" ) )
     { found = Modbus_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "imsg" ) )
     { found = Imsg_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "sms" ) )
     { found = Sms_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "audio" ) )
     { found = Audio_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "assistant" ) )
     { found = Assistant_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "shelly" ) )
     { found = Shelly_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "meteo" ) )
     { found = Meteo_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "gpiod" ) )
     { found = Gpiod_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "teleinfoedf" ) )
     { found = Teleinfoedf_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "ups" ) )
     { found = Ups_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "server" ) )
     { found = Server_load ( domain, abls_headers, RootNode ); }
    else if ( !strcasecmp ( agent_classe, "dls" ) )
    { found = Dls_load ( domain, abls_headers, RootNode ); }
    else
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unknown agent class", RootNode ); return; }

    if (!found)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", RootNode ); return; }

    gchar *version_safe = Normaliser_chaine ( Json_get_string ( request, "version" ) );
    DB_Write ( domain, "UPDATE agent_%s SET start_time=FROM_UNIXTIME(%d), version='%s', "
                       "agent_status='Initializing' WHERE agent_tech_id='%s'",
                       agent_classe, start_time, version_safe, abls_headers->agent_tech_id );
    g_free(version_safe);

    gboolean retour = DB_Read ( DOMAIN_tree_get ( "master" ), RootNode, NULL,
                               "SELECT mqtt_password FROM domains WHERE domain_uuid='%s'",
                                domain->uuid );
    if (!retour)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", RootNode ); return; }

/**************************************************** Ajout de l'agent Master *************************************************/
    retour = DB_Read_with_cache  ( domain, DB_CACHE_TTL_SHORT, RootNode, NULL,
                                   "SELECT agent_tech_id AS master_hostname "
                                   "FROM agent_server WHERE is_master=1 LIMIT 1" );
    if (!Json_has_member ( RootNode, "master_hostname" ))           /* Si pas de master, le premier agent connecté le devient */
     { Json_add_bool ( RootNode, "is_master", TRUE );
       DB_Write ( domain, "UPDATE agent_server SET is_master = 1 WHERE server_uuid = '%s'", abls_headers->server_uuid );
     }
    if (!retour)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", RootNode ); return; }
/**************************************************** Ajout des logs facilities ***********************************************/
    retour = FACILITY_add_agent_facilities ( domain, RootNode, abls_headers->agent_tech_id );
    if (!retour)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", RootNode ); return; }

    Json_add_string ( RootNode, "mqtt_hostname", Json_get_string ( Global.config, "mqtt_hostname" ) );
    Json_add_int    ( RootNode, "mqtt_port",     Json_get_int    ( Global.config, "mqtt_port" ) );
    Json_add_bool   ( RootNode, "mqtt_over_ssl", Json_get_bool   ( Global.config, "mqtt_over_ssl" ) );
    Json_add_int    ( RootNode, "mqtt_qos",      Json_get_int    ( Global.config, "mqtt_qos" ) );
    Json_add_bool   ( RootNode, "api_cache", TRUE );

    Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent config '%s/%s' loaded (v%s, start_time=%d)",
           agent_classe, abls_headers->agent_tech_id, Json_get_string ( request, "version" ), Json_get_int ( request, "start_time" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent Config loaded", RootNode );
  }
/******************************************************************************************************************************/
/* AGENT_LIST_request_get: Repond aux requests depuis les browsers                                                            */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

      gchar *agent_classe = Check_agent_classe ( Json_get_string ( url_param, "classe" ) );
      if (Json_has_member ( url_param, "classe" ) && !agent_classe)
       { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unknown agent class", RootNode ); return; }

      gboolean retour;
      if (agent_classe)
       { retour = DB_Read ( domain, RootNode, "agents",
                            "SELECT agent.*, agent_server.agent_tech_id AS server_hostname "
                            "FROM agents AS agent INNER JOIN agent_server USING(server_uuid) "
                            "WHERE agent.agent_classe='%s'", agent_classe );
       }
      else
       { retour = DB_Read ( domain, RootNode, "agents",
                            "SELECT agent.*, agent_server.agent_tech_id AS server_hostname "
                            "FROM agents AS agent INNER JOIN agent_server USING(server_uuid)" );
       }
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* AGENT_GET_request_get: Repond aux requests depuis les browsers                                                             */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_GET_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "agent_tech_id" )) return;

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT a.*, s.agent_tech_id AS server_hostname "
                                "FROM agents AS a INNER JOIN agent_server AS s USING (server_uuid) "
                                "WHERE a.agent_tech_id='%s' LIMIT 1",
                                Json_get_string ( url_param, "agent_tech_id" ) );

    if (!retour)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, RootNode ); return; }

    if (!Json_has_member ( RootNode, "agent_tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", RootNode ); return; }

    Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode );
  }
/******************************************************************************************************************************/
/* AGENT_UPGRADE_request_post: Envoi une demande d'upgrade à un agent                                                         */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_UPGRADE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id")) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );
    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/UPGRADE/%s", server_tech_id, agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Upgrade '%s' requested on '%s'", agent_tech_id, server_tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent is upgrading", Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_RESTART_request_post: Envoi une demande de redémarrage à un agent                                                    */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_RESTART_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id")) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );
    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/RESTART/%s", server_tech_id, agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Restart for '%s' requested on '%s'", agent_tech_id, server_tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent is restarting", Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_START_request_post: Envoi une demande de démarrage à un agent                                                        */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_START_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id")) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );
    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/START/%s", server_tech_id, agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Start for '%s' requested on '%s'", agent_tech_id, server_tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent is starting", Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_STOP_request_post: Envoi une demande d'arrêt à un agent                                                              */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_STOP_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id")) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );
    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/STOP/%s", server_tech_id, agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Stop for '%s' requested on '%s'", agent_tech_id, server_tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent is stopping", Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_TEST_request_post: Envoi un requete de test à un agent                                                               */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_TEST_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id")) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_tech_id = Json_get_string ( Agent_node, "agent_tech_id" );
    JsonNode *RootNode = Json_create ();
    if (!RootNode)
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "Memory error for agent_tech_id '%s'", agent_tech_id );
       Json_unref ( Agent_node );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL );
       return;
     }
    Json_add_string ( RootNode, "agent_classe", Json_get_string ( Agent_node, "agent_classe" ) );
    MQTT_Send_to_domain ( domain, RootNode, "AGENT/%s/TEST", agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Test sent to agent '%s'", agent_tech_id );
    Json_unref ( Agent_node );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Command sent", RootNode );
  }
/******************************************************************************************************************************/
/* AGENT_LOG_LEVEL_request_post: Met a jour le niveau de log d'un agent via son agent_tech_id                                 */
/* Entrees: domaine, jeton, chemin, message HTTP et requete JSON avec agent_tech_id et log_level entier (0 a 7)               */
/* Sortie : reponse HTTP et commande MQTT si la mise a jour reussit                                                           */
/******************************************************************************************************************************/
 void AGENT_LOG_LEVEL_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_int ( domain, path, msg, request, "log_level" )) return;

    gint log_level = Json_get_int ( request, "log_level" );
    if (log_level < LOG_EMERG || log_level > LOG_DEBUG)
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Mauvais niveau de log", NULL );
       return;
     }

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_classe  = Json_get_string ( Agent_node, "agent_classe" );
    gchar *agent_tech_id = Json_get_string ( Agent_node, "agent_tech_id" );


    gboolean retour = DB_Write ( domain, "UPDATE agent_%s SET log_level=%d WHERE agent_tech_id='%s'",
                                 agent_classe, log_level, agent_tech_id );
    if (!retour)
     { Http_Send_json_response ( msg, retour, domain->mysql_last_error, Agent_node );
       return;
     }

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode)
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Memory error", Agent_node );
       return;
     }

    Json_add_int ( RootNode, "log_level", log_level );

    MQTT_Send_to_domain ( domain, RootNode, "AGENT/%s/LOG", agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Agent '%s' log_level set to %d", agent_tech_id, log_level );
    Json_unref ( Agent_node );

    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent log level updated", RootNode );
  }
/******************************************************************************************************************************/
/* AGENT_ENABLE_request_post: Active/desactive un agent via son agent_tech_id                                                 */
/* Entrees: la connexion Websocket                                                                                            */
/* Sortie : neant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_ENABLE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;
    if (Http_fail_if_invalid_bool ( domain, path, msg, request, "enable" ))   return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_classe   = Json_get_string ( Agent_node, "agent_classe" );
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );

    gboolean enable = Json_get_bool ( request, "enable" );
    gboolean retour = DB_Write ( domain, "UPDATE agent_%s SET enable=%d WHERE agent_tech_id='%s'",
                                 agent_classe, enable, agent_tech_id );
    if (!retour)
     { Http_Send_json_response ( msg, retour, domain->mysql_last_error, Agent_node );
       return;
     }

    if (enable) MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/START/%s", server_tech_id, agent_tech_id );
           else MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/STOP/%s",  server_tech_id, agent_tech_id );

    Audit_log ( domain, token, "AGENT", "Agent '%s' %s", agent_tech_id, enable ? "enabled" : "disabled" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent enable set", Agent_node );
  }
/******************************************************************************************************************************/
/* AGENT_DELETE_request: supprime un agent de la base de données                                                              */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void AGENT_DELETE_request ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "agent_tech_id" )) return;

    JsonNode *Agent_node = AGENT_get_config ( domain, Json_get_string ( request, "agent_tech_id" ) );
    if (!Agent_node)
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Agent not found", NULL );
       return;
     }
    gchar *agent_classe   = Json_get_string ( Agent_node, "agent_classe" );
    gchar *agent_tech_id  = Json_get_string ( Agent_node, "agent_tech_id" );
    gchar *server_tech_id = Json_get_string ( Agent_node, "server_tech_id" );

    if (!strcasecmp ( agent_classe, "dls" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Cannot delete DLS agent", Agent_node );
       return;
     }

    if (Json_has_member ( request, "expected_agent_classe" ))
     { gchar *expected_classe = Json_get_string ( request, "expected_agent_classe" );
       gchar *expected_server = Json_get_string ( request, "expected_server_tech_id" );
       if (!expected_classe || !expected_server || !strcmp ( agent_classe, "server" ) ||
           strcmp ( expected_classe, agent_classe ) || strcmp ( expected_server, server_tech_id ))
        { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Agent changed; request a new proposal", Agent_node ); return; }
       JsonNode *impact = Json_create ();
       if (!impact || !DB_Read ( domain, impact, NULL,
           "SELECT (SELECT COUNT(*) FROM dls WHERE tech_id='%s') AS dls_count, "
           "(SELECT COUNT(*) FROM mappings WHERE agent_tech_id='%s' OR tech_id='%s') AS mappings_count, "
           "(SELECT COUNT(*) FROM dls WHERE tech_id<>'%s' AND LOCATE(CONCAT('%s', ':'), sourcecode)>0) AS references_count, "
           "(SELECT COUNT(*) FROM dls d INNER JOIN syns s USING(syn_id) WHERE d.tech_id='%s' AND s.access_level>%d) AS denied",
           agent_tech_id, agent_tech_id, agent_tech_id, agent_tech_id, agent_tech_id,
           agent_tech_id, Json_get_int ( token, "access_level" ) ))
        { if (impact) Json_unref ( impact );
          Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, Agent_node ); return; }
       gboolean denied = Json_get_int ( impact, "denied" ) != 0;
       gboolean changed = !Json_has_member ( request, "dls_count" ) || !Json_has_member ( request, "mappings_count" ) ||
                          !Json_has_member ( request, "references_count" ) ||
                          Json_get_int ( request, "dls_count" ) != Json_get_int ( impact, "dls_count" ) ||
                          Json_get_int ( request, "mappings_count" ) != Json_get_int ( impact, "mappings_count" ) ||
                          Json_get_int ( request, "references_count" ) != Json_get_int ( impact, "references_count" );
       Json_unref ( impact );
       if (denied)
        { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Associated DLS access denied", Agent_node ); return; }
       if (changed)
        { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Dependencies changed; request a new proposal", Agent_node ); return; }
     }

    gboolean retour = DB_Write ( domain, "DELETE FROM agent_%s WHERE agent_tech_id='%s'", agent_classe, agent_tech_id );
    retour &= Dls_remove_plugin ( domain, agent_tech_id );
    if (!retour)
     { Http_Send_json_response ( msg, retour, domain->mysql_last_error, Agent_node );
       return;
     }

    MQTT_Send_to_domain ( domain, Agent_node, "AGENT/%s/STOP/%s", server_tech_id, agent_tech_id );
    Audit_log ( domain, token, "AGENT", "Agent '%s' (class '%s') deleted", agent_tech_id, agent_classe );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Agent deleted", Agent_node );
  }
/******************************************************************************************************************************/
/* Agent_add_mapping: Cree le mapping par defaut d'une I/O d'agent                                                            */
/* Entrees: le domaine, l'agent_tech_id (deja controle) et l'acronyme agent                                                   */
/* Sortie : FALSE si erreur                                                                                                   */
/******************************************************************************************************************************/
 static gboolean Agent_add_mapping ( struct DOMAIN *domain, gchar *agent_tech_id, gchar *agent_acronyme )
  { if (!String_is_valid_acronyme ( agent_acronyme ))
     { Info ( __func__, "agent", domain->uuid, LOG_ERR, "Invalid agent_acronyme '%s'", (agent_acronyme ? agent_acronyme : "null") );
       return(FALSE);
     }
    return ( DB_Write ( domain, "INSERT IGNORE INTO mappings SET agent_tech_id='%s', agent_acronyme='%s'",
                        agent_tech_id, agent_acronyme ) );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_MONO_request_post: Cree un monostable interne pour l'agent, sans archivage ni mapping                        */
/* Entrees: domaine, chemin, en-tetes agent, message HTTP et JSON (agent_acronyme, description)                               */
/* Sortie : reponse JSON HTTP indiquant le resultat de la creation                                                            */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_MONO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;

    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );

    gboolean retour = Mnemo_auto_create_MONO ( domain, FALSE, abls_headers->agent_tech_id, agent_acronyme, description );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit MONO '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_BI_request_post: Cree un bistable interne pour l'agent, groupe 0, sans archivage ni mapping                    */
/* Entrees: domaine, chemin, en-tetes agent, message HTTP et JSON (agent_acronyme, description)                                */
/* Sortie : reponse JSON HTTP indiquant le resultat de la creation                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_BI_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;

    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );

    gboolean retour = Mnemo_auto_create_BI ( domain, FALSE, abls_headers->agent_tech_id, agent_acronyme, description, 0 );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit BI '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }

/******************************************************************************************************************************/
/* RUN_AGENT_ADD_AI_request_post: Cree une entree analogique pour l'agent et son mapping                                       */
/* Entrees: domaine, chemin, en-tetes agent, message HTTP et JSON (agent_acronyme, description, unite, archivage)               */
/* Sortie : reponse JSON HTTP indiquant le resultat de la creation                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_AI_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "unite" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))      return;

    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );
    gchar *unite          = Json_get_string ( request, "unite" );
    gint   archivage      = Json_get_int    ( request, "archivage" );

    gboolean retour = Mnemo_auto_create_AI_from_agent ( domain, abls_headers->agent_tech_id, agent_acronyme, description, unite, archivage );
    if (retour) retour = Agent_add_mapping ( domain, abls_headers->agent_tech_id, agent_acronyme );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit AI '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_AO_request_post: Repond aux requests AGENT des agents                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_AO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "unite" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))      return;

    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );
    gchar *unite          = Json_get_string ( request, "unite" );
    gint   archivage      = Json_get_int    ( request, "archivage" );

    gboolean retour = Mnemo_auto_create_AO_from_agent ( domain, abls_headers->agent_tech_id, agent_acronyme, description, unite, archivage );
    if (retour) retour = Agent_add_mapping ( domain, abls_headers->agent_tech_id, agent_acronyme );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit AO '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_DI_request_post: Repond aux requests AGENT des agents                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_DI_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;
    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );

    gboolean retour = Mnemo_auto_create_DI_from_agent( domain, abls_headers->agent_tech_id, agent_acronyme, description );
    if (retour) retour = Agent_add_mapping ( domain, abls_headers->agent_tech_id, agent_acronyme );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit DI '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_CI_request_post: Repond aux requests AGENT des agents                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_CI_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "unite" ))          return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" ))      return;
    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );
    gchar *unite          = Json_get_string ( request, "unite" );
    gint   archivage      = Json_get_int    ( request, "archivage" );

    gboolean retour = Mnemo_auto_create_CI_from_agent ( domain, abls_headers->agent_tech_id, agent_acronyme, description, unite, archivage );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit CI '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_WATCHDOG_request_post: Repond aux requests AGENT des agents                                                  */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_WATCHDOG_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;
    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );

    gboolean retour = Mnemo_auto_create_WATCHDOG_from_agent( domain, abls_headers->agent_tech_id, agent_acronyme, description );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit WATCHDOG '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_HORLOGE_request_post: Repond aux requests AGENT des agents                                                   */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_HORLOGE_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" )) return;
    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );

    gboolean retour = Mnemo_auto_create_HORLOGE_from_agent( domain, abls_headers->agent_tech_id, agent_acronyme, description );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit HORLOGE '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_AGENT_ADD_DO_request_post: Repond aux requests AGENT des agents                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_AGENT_ADD_DO_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  {
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "agent_acronyme" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "description" ))    return;
    if (Http_fail_if_invalid_bool ( domain, path, msg, request, "mono" )) return;
    gchar *agent_acronyme = Json_get_string ( request, "agent_acronyme" );
    gchar *description    = Json_get_string ( request, "description" );
    gboolean mono         = Json_get_bool   ( request, "mono" );

    gboolean retour = Mnemo_auto_create_DO_from_agent ( domain, abls_headers->agent_tech_id, agent_acronyme, description, mono );
    if (retour) retour = Agent_add_mapping ( domain, abls_headers->agent_tech_id, agent_acronyme );
    if (retour) Info ( __func__, "agent", domain->uuid, LOG_INFO, "Agent created bit DO '%s/%s'", abls_headers->agent_tech_id, agent_acronyme );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
