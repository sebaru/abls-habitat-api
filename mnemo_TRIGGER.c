/******************************************************************************************************************************/
/* mnemo_TRIGGER.c         Déclaration des fonctions pour la gestion des triggers DLS                                         */
/* Projet Abls-Habitat                   Gestion d'habitat                                                20.12.2026 10:54:59 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * mnemo_TRIGGER.c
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

/******************************************************************************************************************************/
/* Mnemo_auto_create_TRIGGER_from_dls: Crée ou met à jour un trigger à partir du DLS                                          */
/* Entrée: le domaine, le tech_id, l'acronyme, le libellé et la commande texte (absente ou vide : NULL en base)                */
/* Sortie: TRUE en cas de succès, FALSE si erreur                                                                             */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_TRIGGER_from_dls ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *libelle_src, gchar *map_sms_src )
  { if (!String_is_valid_acronyme ( acronyme ))
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Invalid acronyme '%s'", acronyme ? acronyme : "null" );
       return FALSE;
     }
    gchar *libelle = Normaliser_chaine ( libelle_src );
    if (!libelle)
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for libelle" ); return FALSE; }

    gchar *map_sms = Normaliser_chaine ( map_sms_src ? map_sms_src : "" );
    if (!map_sms)
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for map_sms" );
       g_free ( libelle );
       return FALSE;
     }
    gboolean result = DB_Write ( domain,
        "INSERT INTO mnemos_TRIGGER SET deletable=1, used=1, tech_id=UPPER('%s'), acronyme='%s', libelle='%s', map_sms=NULLIF(UPPER(TRIM('%s')),'') "
        "ON DUPLICATE KEY UPDATE used=1, libelle=VALUES(libelle), map_sms=VALUES(map_sms)",
        tech_id, acronyme, libelle, map_sms );
    g_free ( libelle );
    g_free ( map_sms );
    return result;
  }
/******************************************************************************************************************************/
/* RUN_TRIGGER_SEARCH_TXT_request_post: Recherche une commande texte exacte, puis une sous-chaîne littérale                   */
/* Entrée: le domaine, le chemin, les en-têtes agent, le message HTTP et la requête contenant texte                           */
/* Sortie: réponse JSON results/nbr_results avec tech_id, acronyme, libelle et map_sms                                        */
/******************************************************************************************************************************/
 void RUN_TRIGGER_SEARCH_TXT_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_string ( domain, path, msg, request, "texte" )) return;
    gchar *texte = g_strdup ( Json_get_string ( request, "texte" ) );
    if (!texte) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    g_strstrip ( texte );
    if (!*texte || g_utf8_strlen ( texte, -1 ) > 64)
     { g_free ( texte );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "texte must contain 1 to 64 characters", NULL );
       return;
     }
    gchar *normalized = Normaliser_chaine ( texte );
    g_free ( texte );
    if (!normalized) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) { g_free ( normalized ); return; }
    gboolean result = DB_Read ( domain, RootNode, "results",
                               "SELECT tech_id, acronyme, libelle, map_sms FROM mnemos_TRIGGER WHERE map_sms=UPPER('%s') "
                               "ORDER BY map_sms, tech_id, acronyme", normalized );
    if (result && Json_get_int ( RootNode, "nbr_results" ) == 0)
     { result = DB_Read ( domain, RootNode, "results",
                          "SELECT tech_id, acronyme, libelle, map_sms FROM mnemos_TRIGGER WHERE map_sms<>'' AND LOCATE(UPPER('%s'),map_sms)>0 "
                          "ORDER BY map_sms, tech_id, acronyme", normalized );
     }
    g_free ( normalized );
    if (!result) { Http_Send_json_response ( msg, result, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Triggers sent", RootNode );
  }
/******************************************************************************************************************************/
/* TRIGGER_LIST_request_get: Liste les commandes texte déclarées dans les triggers accessibles à l'utilisateur              */
/* Entrée: le domaine, le token, le chemin, le message HTTP et les paramètres URL                                            */
/* Sortie: réponse JSON triggers/nbr_triggers                                                                                */
/******************************************************************************************************************************/
 void TRIGGER_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;
    gboolean result = DB_Read ( domain, RootNode, "triggers",
        "SELECT t.tech_id, t.acronyme, t.libelle, t.map_sms FROM mnemos_TRIGGER t "
        "INNER JOIN dls d ON d.tech_id=t.tech_id INNER JOIN syns s ON s.syn_id=d.syn_id "
        "WHERE t.map_sms<>'' AND s.access_level<=%d ORDER BY t.map_sms, t.tech_id, t.acronyme",
        Json_get_int ( token, "access_level" ) );
    if (!result) { Http_Send_json_response ( msg, result, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Triggers sent", RootNode );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
