/******************************************************************************************************************************/
/* histo.c              Déclaration des fonctions pour la gestion des historiques                                             */
/* Projet Abls-Habitat                   Gestion d'habitat                                                06.11.2022 15:22:49 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * message.c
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
/* HISTO_ACQUIT_request_post: Acquitte un dls depuis un message alive                                                         */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void HISTO_ACQUIT_request_post ( struct DOMAIN *domain, JsonNode *token, gchar *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id")) return;

    gchar *tech_id = Normaliser_chaine ( Json_get_string ( request, "tech_id" ) );
    gchar *name    = Normaliser_chaine ( Json_get_string ( token, "given_name" ) );

    gboolean retour = DB_Write ( domain, "UPDATE histo_msgs SET date_fixe=NOW(), nom_ack='%s' "
                                 "WHERE tech_id='%s' AND date_fin IS NULL AND nom_ack IS NULL ",
                                 name, tech_id );

    g_free(tech_id);
    g_free(name);
    MQTT_Send_to_domain ( domain, request, "DLS/ACQUIT" );
    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, NULL ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S acquitté", NULL );
  }
/******************************************************************************************************************************/
/* HISTO_ALIVE_request_get: Renvoi les historiques vivant au user                                                             */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void HISTO_ALIVE_request_get ( struct DOMAIN *domain, JsonNode *token, gchar *path, SoupServerMessage *msg, JsonNode *url_param )
  { gchar chaine[256];
    if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    g_snprintf( chaine, sizeof(chaine), "SELECT * FROM histo_msgs WHERE date_fin IS NULL " );
    if (Json_has_member ( url_param, "syn_page" ) )
     { gchar *syn_page = Normaliser_chaine ( Json_get_string ( url_param, "syn_page" ) );
       gchar complement[64];
       g_snprintf ( complement, sizeof(complement), "AND syn_page='%s' ", syn_page );
       g_free(syn_page);
       g_strlcat ( chaine, complement, sizeof(chaine) );
     }

    g_strlcat ( chaine, "ORDER BY date_create DESC", sizeof(chaine) );
    gboolean retour = DB_Read ( domain, RootNode, "histo_msgs", chaine );

    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "you have histo alives", RootNode );
  }
/******************************************************************************************************************************/
/* HISTO_SEARCH_request_get: Renvoi les messages historiques selon un critère de recherche                                    */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void HISTO_SEARCH_request_get ( struct DOMAIN *domain, JsonNode *token, gchar *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, url_param, "search")) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, url_param, "period")) return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *search = Normaliser_chaine ( Json_get_string ( url_param, "search" ) );
    if (!search) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", RootNode ); return; }

    gchar *period = Json_get_string ( url_param, "period" );
    if      (!strcasecmp(period, "1d"))  period = "1 DAY";
    else if (!strcasecmp(period, "1w"))  period = "1 WEEK";
    else if (!strcasecmp(period, "1m"))  period = "1 MONTH";
    else if (!strcasecmp(period, "3m"))  period = "3 MONTH";
    else if (!strcasecmp(period, "6m"))  period = "6 MONTH";
    else if (!strcasecmp(period, "12m")) period = "12 MONTH";
    else                                   period = "1 DAY";

    gboolean retour = DB_Read ( domain, RootNode, "histo_msgs", "SELECT *, "
                                "MATCH ( tech_id, acronyme, libelle, syn_page, dls_shortname, nom_ack ) "
                                "AGAINST ('%s' IN BOOLEAN MODE ) "
                                "AS score "
                                "FROM histo_msgs WHERE "
                                "date_create >= DATE_SUB(NOW(), INTERVAL %s) "
                                "AND MATCH ( tech_id, acronyme, libelle, syn_page, dls_shortname, nom_ack ) "
                                "AGAINST ('%s' IN BOOLEAN MODE ) LIMIT 1000",
                                search, period, search );

    g_free(search);

    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "you have histo alives", RootNode );
  }
/******************************************************************************************************************************/
/* HISTO_Handle_one: Traite un historique recu du Master                                                                      */
/* Entrées: le jsonnode représentant le bit interne et sa valeur                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void HISTO_Handle_one ( struct DOMAIN *domain, JsonNode *source )
  { if (!Json_has_member(source, "alive"))    return;
    if (!Json_has_member(source, "tech_id"))  return;
    if (!Json_has_member(source, "acronyme")) return;

    if (Json_get_bool ( source, "alive" ) == FALSE)
     { if (!Json_has_member(source, "date_fin")) return; }
    else
     { if (!Json_has_member(source, "libelle"))     return;
       if (!Json_has_member(source, "date_create")) return;
     }

    gchar *tech_id  = Json_get_string ( source, "tech_id");
    gchar *acronyme = Json_get_string ( source, "acronyme");
    if (! (String_is_valid_tech_id ( tech_id ) && String_is_valid_acronyme ( acronyme )) )
     { Info ( __func__, "histo", domain->uuid, LOG_WARNING, "Invalid tech_id/acronyme '%s:%s', dropping",
              (tech_id ? tech_id : "null"), (acronyme ? acronyme : "null") );
       return;
     }
    if (Json_get_bool ( source, "alive" ) == TRUE)                                                      /* Apparition message */
     { Info ( __func__, "histo", domain->uuid, LOG_DEBUG, "Received MSG '%s:%s' = 1", tech_id, acronyme );
                                                                    /* Met a zero toutes les instances précédentes du message */
       DB_Write ( domain, "UPDATE histo_msgs SET date_fin=NOW() WHERE tech_id='%s' AND acronyme='%s' AND date_fin IS NULL", tech_id, acronyme );

       gchar *libelle     = Normaliser_chaine ( Json_get_string ( source, "libelle") );                     /* Ajoute en base */
       gchar *date_create = Normaliser_chaine ( Json_get_string ( source, "date_create") );
       DB_Write ( domain, "INSERT INTO histo_msgs SET tech_id='%s', acronyme='%s', date_create='%s', libelle='%s',"
                          "syn_page = (SELECT page FROM syns INNER JOIN dls USING (`syn_id`) WHERE dls.tech_id='%s'), "
                          "dls_shortname = (SELECT shortname FROM dls WHERE dls.tech_id='%s'), "
                          "typologie = (SELECT typologie FROM msgs WHERE msgs.tech_id='%s' AND msgs.acronyme='%s')",
                           tech_id, acronyme, date_create, libelle, tech_id, tech_id, tech_id, acronyme );
       DB_Read ( domain, source, NULL,                        /* Pour récupérer l'histo_msg_id, le syn_page, le dls_shortname */
                 "SELECT histo_msg_id, syn_page, dls_shortname, typologie FROM histo_msgs "
                 "WHERE tech_id='%s' AND acronyme='%s' AND date_fin IS NULL", tech_id, acronyme );
       g_free(date_create);
       g_free(libelle);
     }
    else
     { Info ( __func__, "histo", domain->uuid, LOG_DEBUG, "Received MSG '%s:%s' = 0", tech_id, acronyme );
       gchar *date_fin = Normaliser_chaine ( Json_get_string ( source, "date_fin") );
       DB_Write ( domain, "UPDATE histo_msgs SET date_fin='%s' WHERE tech_id='%s' AND acronyme='%s' AND date_fin IS NULL",
                  date_fin, tech_id, acronyme );
       DB_Read ( domain, source, NULL,
                 "SELECT histo_msg_id, syn_page FROM histo_msgs "
                 "WHERE tech_id='%s' AND acronyme='%s' ORDER BY date_fin DESC LIMIT 1", tech_id, acronyme );
       g_free(date_fin);
     }
    MQTT_Send_to_browsers ( domain, "DLS_HISTO", Json_get_string ( source, "syn_page" ), source );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
