/******************************************************************************************************************************/
/* mnemos.c                      Gestion des mnemoss dans l'API HTTP WebService                                               */
/* Projet Abls-Habitat version 4.7       Gestion d'habitat                                                16.02.2022 09:42:50 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * mnemos.c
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
/* MNEMOS_SET_request_post: Appelé depuis libsoup pour éditer oun mnemonique                                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MNEMOS_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "classe" ))    return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))   return;
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "archivage" )) return;

    gchar *table, *classe = Json_get_string( request, "classe" );
         if (!strcasecmp( classe, "CI" ))       table = "mnemos_CI";
    else if (!strcasecmp( classe, "CH" ))       table = "mnemos_CH";
    else if (!strcasecmp( classe, "R" ))        table = "mnemos_REGISTRE";
    else { Info ( __func__, "mnemo", domain->uuid, LOG_WARNING, "MNEMOS_SET: unknown classe '%s'", classe );
           Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Class not found", NULL ); 
           return;
       }

    gchar *tech_id = Json_get_string( request, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id is not a valid tech ID", NULL ); return; }

    gchar *acronyme  = Json_get_string( request, "acronyme" );
    gint   archivage = Json_get_int( request, "archivage" );

    retour = DB_Write ( domain,
                       "UPDATE %s SET archivage=%d WHERE tech_id='%s' AND acronyme='%s' ",
                        table, archivage, tech_id, acronyme );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
    Audit_log ( domain, token, "MNEMO", "Mnemonics archivage updated: tech_id=%s, acronyme=%s, archivage=%d", 
                Json_get_string( request, "tech_id" ), Json_get_string( request, "acronyme" ), 
                Json_get_int( request, "archivage" ) );
    Dls_Send_Reload_to_master ( domain, Json_get_string( request, "tech_id" ) );
    Info ( __func__, "mnemo", domain->uuid, LOG_NOTICE, "Mnemo %s:%s archivage=%d updated", Json_get_string( request, "tech_id" ), Json_get_string( request, "acronyme" ), Json_get_int( request, "archivage" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Menmo changed", NULL );
  }
/******************************************************************************************************************************/
/* MNEMOS_TECH_IDS_request_get: Recherche les tech_id sur la base d'un parametre                                              */
/* Entrées: la connexion browser                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void MNEMOS_TECH_IDS_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "tech_ids", "SELECT DISTINCT tech_id FROM dictionnaire" );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "List done", RootNode );
  }
/******************************************************************************************************************************/
/* MNEMOS_VALIDATE_request_get: Valide les tech_id acronyme an parametre                                                      */
/* Entrées: la connexion browser                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void MNEMOS_VALIDATE_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, url_param, "classe" ))   return;
    if (Http_fail_if_has_not ( domain, path, msg, url_param, "tech_id" ))  return;
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, url_param, "acronyme" )) return;

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gchar *tech_id  = Json_get_string( url_param, "tech_id" );
    gchar *acronyme = Json_get_string( url_param, "acronyme" );
    gchar *classe   = Json_get_string( url_param, "classe" );
    /* Motifs de recherche LIKE: une sous-chaine (éventuellement vide) d'acronyme/tech_id reste alphanumérique */
    if (! (String_is_valid_tech_id ( tech_id ) && String_is_alphanum ( classe )) )
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id, acronyme or classe is not alphanum", RootNode ); return; }

    gboolean retour = DB_Read ( domain, RootNode, "tech_ids_found",
                               "SELECT tech_id, name FROM dls WHERE tech_id LIKE '%%%s%%' ORDER BY tech_id", tech_id );

            retour &= DB_Read ( domain, RootNode, "acronymes_found",
                               "SELECT acronyme,libelle FROM dictionnaire WHERE tech_id='%s' AND acronyme LIKE '%%%s%%' "
                               "AND classe='%s' ORDER BY acronyme",
                                tech_id, acronyme, classe );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "List done", RootNode );
  }
/******************************************************************************************************************************/
/* RUN_MNEMOS_SAVE_request_post: Enregistre les mnemos en base de données                                                     */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_MNEMOS_SAVE_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { if (Json_has_member ( request, "mnemos_BI" ))
     { Json_foreach_array_element ( request, "mnemos_BI", Mnemo_sauver_un_BI_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_MONO" ))
     { Json_foreach_array_element ( request, "mnemos_MONO", Mnemo_sauver_un_MONO_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_DI" ))
     { Json_foreach_array_element ( request, "mnemos_DI", Mnemo_sauver_un_DI_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_DO" ))
     { Json_foreach_array_element ( request, "mnemos_DO", Mnemo_sauver_un_DO_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_AI" ))
     { Json_foreach_array_element ( request, "mnemos_AI", Mnemo_sauver_un_AI_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_AO" ))
     { Json_foreach_array_element ( request, "mnemos_AO", Mnemo_sauver_un_AO_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_REGISTRE" ))
     { Json_foreach_array_element ( request, "mnemos_REGISTRE", Mnemo_sauver_un_REGISTRE_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_CI" ))
     { Json_foreach_array_element ( request, "mnemos_CI", Mnemo_sauver_un_CI_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_CH" ))
     { Json_foreach_array_element ( request, "mnemos_CH", Mnemo_sauver_un_CH_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_MESSAGE" ))
     { Json_foreach_array_element ( request, "mnemos_MESSAGE", Mnemo_sauver_un_MESSAGE_by_array, domain ); }
    if (Json_has_member ( request, "mnemos_WATCHDOG" ))
     { Json_foreach_array_element ( request, "mnemos_WATCHDOG", Mnemo_sauver_un_WATCHDOG_by_array, domain ); }

    Info ( __func__, "mnemo", domain->uuid, LOG_INFO, "Mnemos saved from agent" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Mnemos Saved", NULL );
  }
/******************************************************************************************************************************/
/* MNEMOS_LIST_request_get: Liste les mnemoniques du domaine                                                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MNEMOS_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    if (Http_fail_if_has_not ( domain, path, msg, url_param, "classe" )) return;
    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *table, *classe = Json_get_string ( url_param, "classe" );
         if (!strcasecmp( classe, "CI" ))       table = "mnemos_CI";
    else if (!strcasecmp( classe, "CH" ))       table = "mnemos_CH";
    else if (!strcasecmp( classe, "B" ))        table = "mnemos_BISTABLE";
    else if (!strcasecmp( classe, "M" ))        table = "mnemos_MONO";
    else if (!strcasecmp( classe, "R" ))        table = "mnemos_REGISTRE";
    else if (!strcasecmp( classe, "WATCHDOG" )) table = "mnemos_WATCHDOG";
    else if (!strcasecmp( classe, "HORLOGE" ))  table = "mnemos_HORLOGE";
    else if (!strcasecmp( classe, "TEMPO" ))    table = "mnemos_TEMPO";
    else { Info ( __func__, "mnemo", domain->uuid, LOG_WARNING, "MNEMOS_LIST: unknown classe '%s'", classe );
           Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Class not found", RootNode ); return; }

    gchar chaine[256];
    g_snprintf ( chaine, sizeof ( chaine ) ,
                 "SELECT m.* FROM %s AS m "
                 "INNER JOIN dls USING(`tech_id`) "
                 "INNER JOIN syns AS s USING(`syn_id`) "
                 "WHERE s.access_level<='%d' ", table, user_access_level );
    if (Json_has_member ( url_param, "tech_id" ))
     { gchar *tech_id = Normaliser_chaine ( Json_get_string ( url_param, "tech_id" ) );
       if (tech_id)
        { gchar complement[128];
          g_snprintf ( complement, sizeof(complement), "AND tech_id='%s' ", tech_id );
          g_strlcat ( chaine, complement, sizeof(chaine) );
          g_free(tech_id);
        }
     }
    g_strlcat ( chaine, "ORDER BY m.tech_id, m.acronyme", sizeof(chaine) );

    gboolean retour = DB_Read ( domain, RootNode, table, chaine );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "List of Mnemos", RootNode );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
