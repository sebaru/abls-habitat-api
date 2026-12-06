/******************************************************************************************************************************/
/* mnemo_HORLOGE.c        Déclaration des fonctions pour la gestion des Horloges                                              */
/* Projet Abls-Habitat version 4.7       Gestion d'habitat                                                03.07.2018 21:25:00 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * mnemo_HORLOGE.c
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
/* Mnemo_auto_create_HORLOGE_from_agent: Ajoute un mnemonique dans la base via le tech_id depuis une demande d'un thread      */
/* Entrée: le tech_id, l'acronyme, le libelle et l'unite et l'archivage                                                       */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_HORLOGE_from_agent ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *description_src )
  {
/******************************************** Préparation de la base du mnemo *************************************************/
    if (!String_is_valid_acronyme ( acronyme ))
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Invalid acronyme '%s'", (acronyme ? acronyme : "null") );
       return(FALSE);
     }

    gchar *description = Normaliser_chaine ( description_src );                              /* Formatage correct des chaines */
    if ( !description )
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for description." );
       return(FALSE);
     }

    gboolean retour = DB_Write ( domain,                                                                     /* Requete SQL */
                                 "INSERT INTO mnemos_HORLOGE SET deletable=0, used=1, tech_id='%s', acronyme='%s', "
                                 "libelle='%s', agent_description='%s' "
                                 "ON DUPLICATE KEY UPDATE used=1, agent_description=VALUES(agent_description)",
                                 tech_id, acronyme, description, description );
    g_free(description);
    return (retour);
  }
/******************************************************************************************************************************/
/* Mnemo_auto_create_HORLOGE_from_dls: Ajoute un mnemonique dans la base via le tech_id depuis une demande dls                */
/* Entrée: le tech_id, l'acronyme, le libelle                                                                                 */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_HORLOGE_from_dls ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *libelle_src )
  {
/******************************************** Préparation de la base du mnemo *************************************************/
    if (!String_is_valid_acronyme ( acronyme ))
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Invalid acronyme '%s'", (acronyme ? acronyme : "null") );
       return(FALSE);
     }

    gchar *libelle = Normaliser_chaine ( libelle_src );                                      /* Formatage correct des chaines */
    if ( !libelle )
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for libelle." );
       return(FALSE);
     }

    gboolean retour = DB_Write ( domain,                                                                     /* Requete SQL */
                                 "INSERT INTO mnemos_HORLOGE SET deletable=1, used=1, tech_id='%s', acronyme='%s', libelle='%s' "
                                 "ON DUPLICATE KEY UPDATE used=1, libelle=IF(deletable=1, VALUES(libelle), libelle)",
                                 tech_id, acronyme, libelle );
    g_free(libelle);
    return (retour);
  }
/******************************************************************************************************************************/
/* RUN_HORLOGES_LOAD_request_get: Repond aux requests du domain                                                               */
/* Entrées: les éléments libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_HORLOGES_LOAD_request_get ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *url_param )
  { JsonNode *RootNode = Http_json_node_create(msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "horloges",
                                "SELECT * "
                                "FROM mnemos_HORLOGE as m "
                                "INNER JOIN mnemos_HORLOGE_ticks AS t ON m.mnemo_horloge_id = t.horloge_id" );

    if (retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "These are Horloges", RootNode );
  }
/******************************************************************************************************************************/
/* RUN_HORLOGE_ADD_request_post: Repond aux requests Thread des agents                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_HORLOGE_ADD_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "acronyme" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "libelle" ))  return;
    gchar *tech_id  = Json_get_string ( request, "tech_id" );
    gchar *acronyme = Json_get_string ( request, "acronyme" );
    gchar *libelle         = Json_get_string ( request, "libelle" );

    gboolean retour = Mnemo_auto_create_HORLOGE_from_agent( domain, tech_id, acronyme, libelle );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_HORLOGE_DEL_TICK_request_post: Repond aux requests Thread des agents                                                   */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_HORLOGE_DEL_TICK_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "acronyme" )) return;
    gchar *tech_id  = Json_get_string ( request, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id is not a valid tech ID", NULL ); return; }
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;
    gchar *acronyme = Json_get_string ( request, "acronyme" );

    gboolean retour = DB_Write ( domain, "DELETE t FROM mnemos_HORLOGE_ticks AS t INNER JOIN mnemos_HORLOGE AS h ON t.horloge_id = h.mnemo_horloge_id "
                                         " WHERE h.tech_id='%s' AND h.acronyme='%s'", tech_id, acronyme );
    MQTT_Send_to_domain ( domain, NULL, "DLS/RELOAD_HORLOGE_TICK" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/******************************************************************************************************************************/
/* RUN_HORLOGE_ADD_TICK_request_post: Repond aux requests Thread des agents                                                   */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_HORLOGE_ADD_TICK_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "acronyme" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "heure" ))           return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "minute" ))          return;
    gchar *tech_id  = Json_get_string ( request, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id is not a valid tech ID", NULL ); return; }
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;
    gchar *acronyme = Json_get_string ( request, "acronyme" );
    gint heure             = Json_get_int    ( request, "heure" );
    gint minute            = Json_get_int    ( request, "minute" );

    gboolean retour = DB_Write ( domain, "INSERT INTO mnemos_HORLOGE_ticks SET "
                                         "horloge_id=(SELECT mnemo_HORLOGE_id FROM mnemos_HORLOGE WHERE tech_id='%s' AND acronyme='%s'),"
                                         "heure=%d, minute=%d",
                                 tech_id, acronyme, heure, minute );
    MQTT_Send_to_domain ( domain, NULL, "DLS/RELOAD_HORLOGE_TICK" );
    Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
