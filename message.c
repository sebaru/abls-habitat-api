/******************************************************************************************************************************/
/* message.c        Déclaration des fonctions pour la gestion des messages                                                    */
/* Projet Abls-Habitat version 4.7       Gestion d'habitat                                     jeu. 29 déc. 2011 14:55:42 CET */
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
/* Mnemo_auto_create_MSG: Ajout ou edition d'un message                                                                       */
/* Entrée: les parametres du message                                                                                          */
/* Sortie: false si probleme                                                                                                  */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_MSG ( struct DOMAIN *domain, gboolean deletable, gchar *tech_id, gchar *acronyme,
                                  gchar *libelle_src, gint typologie, gint groupe, gint notif_sms, gint notif_chat, gint freeze, gchar *audio_zone )
  {
    gchar *libelle = Normaliser_chaine ( libelle_src );                                      /* Formatage correct des chaines */
    if (!libelle)
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for libelle." );
       return(FALSE);
     }

    gboolean retour = DB_Write ( domain,
                                 "INSERT INTO msgs SET deletable='%d', used=1, tech_id='%s', acronyme='%s', libelle='%s', "
                                 "audio_libelle='%s', typologie='%d', groupe='%d', freeze='%d', "
                                 "notif_sms='-1', notif_sms_by_dls='%d', "
                                 "notif_chat='-1', notif_chat_by_dls='%d', "
                                 "audio_zone_by_dls='%s' "
                                 " ON DUPLICATE KEY UPDATE used=1, libelle=VALUES(libelle), "
                                 "typologie=VALUES(typologie), groupe=VALUES(groupe), freeze=VALUES(freeze),"
                                 "notif_sms_by_dls=VALUES(notif_sms_by_dls), "
                                 "notif_chat_by_dls=VALUES(notif_chat_by_dls), "
                                 "audio_zone_by_dls=VALUES(audio_zone_by_dls) ",
                                 deletable, tech_id, acronyme, libelle, libelle, typologie, groupe, freeze, notif_sms, notif_chat, audio_zone
                               );
    g_free(libelle);
    return(retour);
  }
/******************************************************************************************************************************/
/* Mnemo_sauver_un_MESSAGE_by_array: Sauve l'état et le libellé converti d'un message en base de données                     */
/* Entrée: le tech_id, l'acronyme, l'etat et optionnellement le libelle_converted, dans element                               */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Mnemo_sauver_un_MESSAGE_by_array (JsonArray *array, guint index, JsonNode *element, gpointer user_data)
  { struct DOMAIN *domain = user_data;
    if ( !Json_has_member ( element, "tech_id" ) ) return;
    if ( !Json_has_member ( element, "acronyme" ) ) return;
    if ( !Json_has_member ( element, "etat" ) ) return;

    gchar *tech_id  = Json_get_string ( element, "tech_id" );
    gchar *acronyme = Json_get_string ( element, "acronyme" );
    if (! (String_is_valid_tech_id ( tech_id ) && String_is_valid_acronyme ( acronyme )) )
     { Info ( __func__, "mnemo", domain->uuid, LOG_WARNING, "Invalid tech_id/acronyme '%s:%s', dropping",
              (tech_id ? tech_id : "null"), (acronyme ? acronyme : "null") );
       return;
     }
    if (Json_has_member ( element, "libelle_converted" ))
     { gchar *libelle_converted = Normaliser_chaine ( Json_get_string ( element, "libelle_converted" ) );
       if (libelle_converted)
        { DB_Write ( domain, "UPDATE msgs SET etat='%d', libelle_converted='%s' WHERE tech_id='%s' AND acronyme='%s'",
                     Json_get_bool ( element, "etat" ), libelle_converted, tech_id, acronyme );
          g_free(libelle_converted);
        }
       else Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for message." );
     }
    else                                             /* Ancien agent DLS: pas de libelle_converted, on ne met à jour que l'état */
     { DB_Write ( domain, "UPDATE msgs SET etat='%d' WHERE tech_id='%s' AND acronyme='%s'",
                  Json_get_bool ( element, "etat" ), tech_id, acronyme );
     }
  }
/******************************************************************************************************************************/
/* MESSAGE_LIST_request_get: Liste les messages du domaine                                                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MESSAGE_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar requete[512];
    g_snprintf ( requete, sizeof(requete),
                 "SELECT m.* FROM msgs AS m "
                 "INNER JOIN dls USING(`tech_id`) "
                 "INNER JOIN syns AS s USING(`syn_id`) "
                 "WHERE s.access_level<='%d' ", user_access_level );

    if (Json_has_member ( url_param, "tech_id" ))
     { gchar *tech_id = Normaliser_chaine ( Json_get_string ( url_param, "tech_id" ) );
       if(tech_id)
        { g_strlcat ( requete, "AND tech_id='", sizeof(requete) );
          g_strlcat ( requete, tech_id, sizeof(requete) );
          g_strlcat ( requete, "' ", sizeof(requete) );
          g_free(tech_id);
        }
     }

    g_strlcat ( requete, "ORDER BY m.tech_id, m.acronyme", sizeof(requete) );
    gboolean retour = DB_Read ( domain, RootNode, "messages", requete );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "List of Messages", RootNode );
  }
/******************************************************************************************************************************/
/* MESSAGE_SET_request_post: Appelé depuis libsoup pour éditer un message                                                     */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void MESSAGE_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))          return;
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "rate_limit" ))       return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "audio_libelle" ))    return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "audio_zone_name" ))  return;

    if (Http_fail_if_has_not ( domain, path, msg, request, "notif_sms" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "notif_chat" )) return;

    gchar *tech_id = Json_get_string( request, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id is not a valid tech ID", NULL ); return; }
    gchar *acronyme        = Json_get_string( request, "acronyme" );
    gchar *audio_libelle   = Normaliser_chaine ( Json_get_string( request, "audio_libelle" ) );
    gchar *audio_zone_name = Normaliser_chaine ( Json_get_string( request, "audio_zone_name" ) );
    gint  notif_sms        = Json_get_int( request, "notif_sms" );
    gint  notif_chat       = Json_get_int( request, "notif_chat" );
    gint  rate_limit       = Json_get_int( request, "rate_limit" );

    retour = DB_Write ( domain,
                        "UPDATE msgs SET audio_libelle='%s', notif_sms=%d, notif_chat=%d, "
                        "rate_limit=%d, audio_zone_name='%s' "
                        "WHERE tech_id='%s' AND acronyme='%s'",
                        audio_libelle, notif_sms, notif_chat, rate_limit, audio_zone_name, tech_id, acronyme );

    g_free(audio_libelle);
    g_free(audio_zone_name);

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "MESSAGE", "Message configuration updated: tech_id=%s, acronyme=%s, rate_limit=%d", Json_get_string( request, "tech_id" ), Json_get_string( request, "acronyme" ), rate_limit );
    Dls_Send_Reload_to_master ( domain, Json_get_string( request, "tech_id" ) );
    JsonNode *RootNode = Json_create ();
    if (!RootNode) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    Json_add_string ( RootNode, "tech_id", Json_get_string( request, "tech_id" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Message changed", RootNode );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
