/******************************************************************************************************************************/
/* synoptiques.c                      Gestion des synoptiquess dans l'API HTTP WebService                                     */
/* Projet Abls-Habitat                   Gestion d'habitat                                                17.06.2022 08:32:36 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * synoptiques.c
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
 #include <math.h>
 #include "Http.h"
 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

 static gchar *SYN_STATUS_acronymes[] =
  { "COMM", "MEMSA_OK", "MEMSA_DEFAUT", "MEMSA_DEFAUT_FIXE",
    "MEMSA_ALARME", "MEMSA_ALARME_FIXE", "MEMSSB_VEILLE", "MEMSSB_ALERTE",
    "MEMSSB_ALERTE_FIXE", "MEMSSP_OK", "MEMSSP_DERANGEMENT",
    "MEMSSP_DERANGEMENT_FIXE", "MEMSSP_DANGER", "MEMSSP_DANGER_FIXE",
    NULL
  };
/******************************************************************************************************************************/
/* SYNOPTIQUE_Update_status: Appeller quand on souhaite mettre a jour le statut du synoptique en paramètre                    */
/* Entrées: néant                                                                                                             */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 static gboolean SYNOPTIQUE_Update_status_for_syn ( struct DOMAIN *domain, gint syn_id, gchar *target_bit )
  { JsonNode *RootNode = Json_create ();
    DB_Read ( domain, RootNode, NULL,
              "SELECT BIT_OR(etat) AS new_etat, s.%s AS old_etat "
              "FROM syns AS s "
              "INNER JOIN dls AS d USING(`syn_id`) "
              "INNER JOIN mnemos_MONO USING(`tech_id`) "
              "WHERE syn_id=%d AND acronyme='%s'", target_bit, syn_id, target_bit );
    gboolean old_etat = Json_get_bool ( RootNode, "old_etat" );
    gboolean new_etat = Json_get_bool ( RootNode, "new_etat" );
    DB_Read ( domain, RootNode, "fils",                       /* Parcours complet: chaque fils doit être mis à jour */
              "SELECT syn_id FROM syns WHERE parent_id ='%d' AND syn_id!=1", syn_id );
    for (guint i = 0; i < Json_array_get_length ( RootNode, "fils" ); i++)
     { JsonNode *element = Json_array_get_element_at ( RootNode, "fils", i );
       new_etat |= SYNOPTIQUE_Update_status_for_syn ( domain, Json_get_int ( element, "syn_id" ), target_bit );
     }
    JsonNode *ResultNode = Json_create ();
    Json_add_int  ( ResultNode, "syn_id", syn_id );
    Json_add_bool ( ResultNode, "etat", new_etat );
    DB_Write ( domain, "UPDATE syns SET %s='%d' WHERE syn_id = '%d'", target_bit, (new_etat ? TRUE : FALSE), syn_id );
    MQTT_Send_to_browsers ( domain, "SYN_STATUS", target_bit, ResultNode );
    Json_unref( ResultNode );
    Json_unref( RootNode );
    return(new_etat);
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_Update_status: Appeller quand on souhaite mettre a jour le statut des synoptiques                               */
/* Entrées: néant                                                                                                             */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_Update_status ( struct DOMAIN *domain, gchar *target_bit )
  { SYNOPTIQUE_Update_status_for_syn ( domain, 1, target_bit );
    DB_Cache_invalidate ( domain );      /* Les états (MEMSA_*) sont servis via le cache (ex: child_syns) */
  }

/******************************************************************************************************************************/
/* SYNOPTIQUE_RECALC_STATUS_request_post: Recalcule l'arbre des bits internes de status de tous les synoptiques               */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_RECALC_STATUS_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    for (gint cpt=0; SYN_STATUS_acronymes[cpt]; cpt++)
     { SYNOPTIQUE_Update_status ( domain, SYN_STATUS_acronymes[cpt] ); }

    Audit_log ( domain, token, "SYNOPTIQUE", "Recalcul des status" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Synoptiques status recalculated", NULL );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_Apply_dls_status: applique les bits internes d'un plugin aux statuts des synoptiques                            */
/* Entrées: le domain, le tech_id, la request JSON contenant le snapshot des bits internes du plugin DLS                      */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_Apply_dls_status ( struct DOMAIN *domain, gchar *tech_id, JsonNode *request )
  { gchar **acronymes = SYN_STATUS_acronymes;
    if (!(domain && tech_id && request)) return;

    JsonNode *RootNode = Json_create ();
    if (!RootNode)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "DLS_STATUS '%s': memory error", tech_id ); return; }
    Json_add_string ( RootNode, "tech_id", tech_id );

    gint cpt = 0;
    for (cpt=0; acronymes[cpt]; cpt++)
     { if (Json_has_member ( request, acronymes[cpt] ))
        { Json_add_string ( RootNode, "acronyme", acronymes[cpt] );
          Json_add_bool ( RootNode, "etat", Json_get_bool ( request, acronymes[cpt] ) );
          Mnemo_sauver_un_MONO ( domain, RootNode );
          SYNOPTIQUE_Update_status ( domain, acronymes[cpt] );
        }
     }
    Json_unref ( RootNode );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_ACK_request_post: Appeller quand l'utilisateur clique Acquitter un ynoptique                                    */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_ACK_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "syn_page" ))  return;

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gchar *syn_page = Normaliser_chaine ( Json_get_string ( request, "syn_page" ) );
    gchar *name     = Normaliser_chaine ( Json_get_string ( token, "given_name" ) );

    DB_Read ( domain, RootNode, NULL, "SELECT syns.access_level FROM syns WHERE syns.page='%s'", syn_page );
    DB_Read ( domain, RootNode, "tech_ids", "SELECT dls.tech_id FROM dls "
                                            "INNER JOIN syns USING(syn_id) WHERE syns.page='%s'", syn_page );
    g_free(syn_page);

    if (Json_has_member ( RootNode, "access_level" ))
     { gint access_level = Json_get_int ( RootNode, "access_level" );
       if (Http_is_authorized ( domain, token, path, msg, access_level ))
        { Audit_log ( domain, token, "SYNOPTIQUE", "Acquitter" );
          for (guint i = 0; i < Json_array_get_length ( RootNode, "tech_ids" ); i++)
           { JsonNode *element = Json_array_get_element_at ( RootNode, "tech_ids", i );
             gchar *tech_id  = Json_get_string ( element, "tech_id" );
             DB_Write ( domain, "UPDATE histo_msgs SET date_fixe=NOW(), nom_ack='%s' "
                                "WHERE tech_id='%s' AND date_fin IS NULL AND nom_ack IS NULL ",
                                name, tech_id );
             MQTT_Send_to_domain ( domain, element, "DLS/ACQUIT" );
             Audit_log ( domain, token, "DLS", "'%s' acquitté", tech_id );
           }
          Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn ACK", NULL );
        } else Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "Access denied", NULL );
     } else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Unknown synoptique", NULL );
    g_free(name);
    Json_unref(RootNode);
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_CLIC_request_post: Appeller quand l'utilisateur clique sur un motif                                             */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_CLIC_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    if (Json_has_member ( request, "long" ) &&
        Http_fail_if_invalid_bool ( domain, path, msg, request, "long" )) return;
    gchar *tech_id = Json_get_string ( request, "tech_id" );
    gchar *acronyme = Json_get_string ( request, "acronyme" );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    DB_Read ( domain, RootNode, NULL, "SELECT syns.access_level, v.libelle FROM mnemos_VISUEL AS v "
                                      "INNER JOIN dls USING(tech_id) "
                                      "INNER JOIN syns USING(syn_id) "
                                      "WHERE v.tech_id='%s' AND v.acronyme='%s'", tech_id, acronyme );
    if (Json_has_member ( RootNode, "access_level" ))
     { gint access_level = Json_get_int ( RootNode, "access_level" );
       if (Http_is_authorized ( domain, token, path, msg, access_level ))
        { gchar target[128];
          if ( Json_has_member ( request, "long" ) && Json_get_bool ( request, "long" ) == TRUE )
               { g_snprintf( target, sizeof(target), "%s_LONGCLIC", Json_get_string(request, "acronyme") );
                 Audit_log ( domain, token, "SYNOPTIQUE", "Clic long sur '%s'", Json_get_string ( RootNode, "libelle" ) );
               }
          else { g_snprintf( target, sizeof(target), "%s_CLIC", Json_get_string(request, "acronyme") );
                 Audit_log ( domain, token, "SYNOPTIQUE", "Clic sur '%s'", Json_get_string ( RootNode, "libelle" ) );
               }
          Json_add_string ( request, "acronyme", target );            /* Ecrase l'acronyme de base en le suffixant _CLIC */
          MQTT_Send_to_domain ( domain, request, "SYNOPTIQUE/CLIC" );
          Http_Send_json_response ( msg, SOUP_STATUS_OK, "Clic sent", NULL );
        } else Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "Access denied", NULL );
     } else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Unknown visuel", NULL );
    Json_unref(RootNode);
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_SET_CADRAN_request_post: Saisie IHM d'un cadran rw, publiée vers l'agent DLS sur                               */
/*                                     SYNOPTIQUE/SET_CADRAN/<tech_id>/<acronyme> du registre cible                           */
/* Entrées: les elements libsoup. Le cadran doit cibler un _REGISTRE et être rw, ni disable ni noshow dans son état courant.  */
/*          La valeur (nombre fini) est écrêtée entre minimum et maximum                                                     */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_SET_CADRAN_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" ))   return;
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "acronyme" )) return;

    gboolean checked;
    gdouble valeur = Json_check_and_get_double ( request, "valeur", &checked );
    if (!checked) valeur = 1.0 * Json_check_and_get_int ( request, "valeur", &checked );
    if (!checked || !isfinite ( valeur ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "valeur must be a finite number", NULL ); return; }

    gchar *tech_id  = Json_get_string ( request, "tech_id" );
    gchar *acronyme = Json_get_string ( request, "acronyme" );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    if (!DB_Read ( domain, RootNode, NULL,
                   "SELECT syns.access_level, v.libelle, v.minimum, v.maximum, v.input_tech_id, v.input_acronyme, "
                   "(r.acronyme IS NOT NULL) AS is_registre FROM mnemos_VISUEL AS v "
                   "INNER JOIN dls USING(tech_id) "
                   "INNER JOIN syns USING(syn_id) "
                   "LEFT JOIN mnemos_REGISTRE AS r ON (r.tech_id = v.input_tech_id AND r.acronyme = v.input_acronyme) "
                   "WHERE v.tech_id='%s' AND v.acronyme='%s'", tech_id, acronyme ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", NULL ); goto end; }

    if (!Json_has_member ( RootNode, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Unknown visuel", NULL ); goto end; }

    if (!Http_is_authorized ( domain, token, path, msg, Json_get_int ( RootNode, "access_level" ) )) goto end;

    if (!Json_get_int ( RootNode, "is_registre" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Cadran input is not a REGISTRE", NULL ); goto end; }

    if (!VISUEL_is_writable ( domain, tech_id, acronyme ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Cadran is not writable", NULL ); goto end; }

    gdouble minimum = Json_get_double ( RootNode, "minimum" );
    gdouble maximum = Json_get_double ( RootNode, "maximum" );
    if (valeur < minimum) valeur = minimum;                                                          /* Écrêtage côté serveur */
    if (valeur > maximum) valeur = maximum;

    gchar *input_tech_id  = Json_get_string ( RootNode, "input_tech_id" );
    gchar *input_acronyme = Json_get_string ( RootNode, "input_acronyme" );

    JsonNode *MqttNode = Json_create();
    if (!MqttNode)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL ); goto end; }
    Json_add_double ( MqttNode, "valeur", valeur );
    gboolean published = MQTT_Send_to_domain ( domain, MqttNode, "SYNOPTIQUE/SET_CADRAN/%s/%s", input_tech_id, input_acronyme );
    Json_unref(MqttNode);
    if (!published)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to publish to DLS agent", NULL ); goto end; }

    Audit_log ( domain, token, "SYNOPTIQUE", "Set cadran '%s' à %g", Json_get_string ( RootNode, "libelle" ), valeur );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Cadran set", NULL );
end:
    Json_unref(RootNode);
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_SAVE_request_post: Sauvegarde les elemens d'un synoptique en base de données                                    */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_SAVE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "syn_id" ))  return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "visuels" )) return;
    gint syn_id = Json_get_int ( request, "syn_id" );

    JsonNode *Syn = Json_create();
    if (!Syn)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL ); return; }
    DB_Read ( domain, Syn, NULL, "SELECT syn_id, page, access_level FROM syns WHERE syn_id='%d'", syn_id );

    if (!Json_has_member ( Syn, "syn_id" ))
     { Json_unref ( Syn ); Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Syn not found", NULL ); return; }

    if ( user_access_level < Json_get_int ( Syn, "access_level" ))
     { Json_unref ( Syn ); Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access Denied", NULL ); return; }
    gchar page[32];
    g_snprintf( page, sizeof(page), "%s", Json_get_string ( Syn, "page" ) );

    Json_unref ( Syn );

/*-------------------------------------------------------- Save Motifs -------------------------------------------------------*/
    for (guint i = 0; i < Json_array_get_length ( request, "visuels" ); i++)
     { JsonNode *element = Json_array_get_element_at ( request, "visuels", i );
       DB_Write ( domain, "UPDATE syns_motifs "
                          "INNER JOIN dls USING (dls_id) "
                          "INNER JOIN syns USING (syn_id) "
                          "SET posx='%d', posy='%d', angle='%d', scale='%f', layer='%d' "
                          "WHERE syns.syn_id='%d' AND syn_motif_id=%d",
                          Json_get_int ( element, "posx" ),
                          Json_get_int ( element, "posy" ),
                          Json_get_int ( element, "angle" ),
                          Json_get_double ( element, "scale" ),
                          Json_get_int ( element, "layer" ),
                          syn_id, Json_get_int ( element, "syn_motif_id" )
                );
     }

    Audit_log ( domain, token, "SYNOPTIQUE", "Sauvegarde du synoptique '%s'", page );
    DB_Cache_invalidate ( domain );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn saved", NULL );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_SET_request_post: Ajoute ou modifie un synoptique                                                               */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean valid = FALSE;
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if ( Json_has_member ( request, "syn_id" ) )                                                      /* Edition de synptique */
     { gint syn_id = Json_get_int ( request, "syn_id" );
       if (Json_has_member ( request, "mode_affichage" ) &&
           Http_fail_if_invalid_bool ( domain, path, msg, request, "mode_affichage" )) return;

       if (syn_id == 1)
           { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Le synoptique racine ne peut être modifié directement", NULL ); return; }

       gint parent_id = Json_check_and_get_int ( request, "parent_id", &valid );
       if (!valid)
        { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid parent_id", NULL ); return; }

       JsonNode *SynNode = Json_create ();
       if (!SynNode)
        { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL ); return; }
       gboolean checked = DB_Read ( domain, SynNode, NULL,
                                   "SELECT syn_id FROM syns WHERE syn_id=%d AND access_level<=%d",
                                   syn_id, user_access_level );
       gboolean found = checked && Json_has_member ( SynNode, "syn_id" );
       Json_unref ( SynNode );
       if (!checked)
        { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", NULL ); return; }
       if (!found)
        { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Syn unknown or denied", NULL ); return; }

       if ( parent_id )                                      /* Changement de parent ? */
        { JsonNode *ParentNode = Json_create ();
          if (!ParentNode)
           { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL ); return; }
          checked = DB_Read ( domain, ParentNode, NULL,
                              "SELECT syn_id FROM syns WHERE syn_id=%d AND access_level<=%d",
                              parent_id, user_access_level );
          found = checked && Json_has_member ( ParentNode, "syn_id" );
          Json_unref ( ParentNode );
          if (!checked)
           { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", NULL ); return; }
          if (!found)
           { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Parent unknown or denied", NULL ); return; }

          JsonNode *Ancestors = Json_create ();
          if (!Ancestors)
           { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory error", NULL ); return; }
          checked = DB_Read ( domain, Ancestors, NULL,
            "WITH RECURSIVE ancestors AS (SELECT syn_id,parent_id FROM syns WHERE syn_id=%d UNION DISTINCT "
            "SELECT s.syn_id,s.parent_id FROM syns s INNER JOIN ancestors a ON s.syn_id=a.parent_id WHERE a.syn_id<>a.parent_id) "
            "SELECT COUNT(*) AS found FROM ancestors WHERE syn_id=%d", parent_id, syn_id );
          gboolean cycle = checked && Json_get_int ( Ancestors, "found" ) > 0;
          Json_unref ( Ancestors );
          if (!checked)
           { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Database error", NULL ); return; }
          if (cycle)
           { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Un synoptique ne peut pas être déplacé sous lui-même ou sous un de ses descendants", NULL ); return; }

          gboolean retour = DB_Write ( domain, "UPDATE syns SET parent_id='%d' WHERE syn_id='%d' AND access_level<='%d'",
                                       parent_id, syn_id, user_access_level );
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       if (Json_has_member ( request, "image" ) )
        { gchar *chaine = Normaliser_chaine ( Json_get_string ( request, "image" ) );
          gboolean retour = DB_Write ( domain, "UPDATE syns SET image='%s' WHERE syn_id='%d' AND access_level<='%d'",
                                       chaine, syn_id, user_access_level );
          g_free(chaine);
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       if ( Json_has_member ( request, "libelle" ) )
        { gchar *chaine = Normaliser_chaine ( Json_get_string ( request, "libelle" ) );
          gboolean retour = DB_Write ( domain, "UPDATE syns SET libelle='%s' WHERE syn_id='%d' AND access_level<='%d'",
                                       chaine, syn_id, user_access_level );
          g_free(chaine);
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       if ( Json_has_member ( request, "page" ) )
        { gchar *chaine = Normaliser_chaine ( Json_get_string ( request, "page" ) );
          gboolean retour = DB_Write ( domain, "UPDATE syns SET page='%s' WHERE syn_id='%d' AND access_level<='%d'",
                                       chaine, syn_id, user_access_level );
          g_free(chaine);
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       if ( Json_has_member ( request, "mode_affichage" ) )
        { gboolean retour = DB_Write ( domain, "UPDATE syns SET mode_affichage='%d' WHERE syn_id='%d' AND access_level<='%d'",
                                       Json_get_bool ( request, "mode_affichage" ), syn_id, user_access_level );
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       if ( Json_has_member ( request, "access_level" ) )
        { gboolean retour = DB_Write ( domain, "UPDATE syns SET access_level='%d' WHERE syn_id='%d' AND access_level<='%d'",
                                       Json_get_int ( request, "access_level" ), syn_id, user_access_level );
          if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
        }

       DB_Cache_invalidate ( domain );
       Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn updated", NULL );
       Audit_log ( domain, token, "SYNOPTIQUE", "Synoptique id=%d updated", Json_get_int ( request, "syn_id" ) );
       return;
     }

    if (Http_fail_if_invalid_string ( domain, path, msg, request, "libelle" ))      return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "page" ))         return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "parent_id" ))    return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "access_level" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "image" ))        return;

    gint access_level = Json_get_int ( request, "access_level" );
    if (access_level>user_access_level)
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Permission Denied", NULL ); return; }

    g_strcanon ( Json_get_string( request, "page" ), "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghijklmnopqrstuvwxyz_", '_' );
    gint   parent_id   = Json_get_int ( request, "parent_id" );
    gchar *libelle     = Normaliser_chaine ( Json_get_string( request, "libelle" ) );
    gchar *page        = Normaliser_chaine ( Json_get_string( request, "page" ) );
    gchar *image       = Normaliser_chaine ( Json_get_string( request, "image" ) );

    JsonNode *MaxNode = Json_create();
    DB_Read ( domain, MaxNode, NULL, "SELECT COALESCE(MAX(place),0) AS max_place FROM syns WHERE parent_id='%d'", parent_id );
    gint max_place = Json_get_int ( MaxNode, "max_place" );
    Json_unref( MaxNode );

    gboolean retour = DB_Write ( domain, "INSERT INTO syns SET libelle='%s', parent_id=%d, page='%s', image='%s', "
                                         "access_level='%d', place='%d'", libelle, parent_id, page, image, access_level, max_place + 1 );

    g_free(image);
    g_free(page);
    g_free(libelle);

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, NULL ); return; }
    Audit_log ( domain, token, "SYNOPTIQUE", "Synoptique '%s' created (parent_id=%d)",
                Json_get_string ( request, "page" ), Json_get_int ( request, "parent_id" ) );
    DB_Cache_invalidate ( domain );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn added", NULL );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_DELETE_request: Retire un synoptique                                                                            */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_DELETE_request ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "syn_id" ))     return;

    gint user_access_level = Json_get_int ( token, "access_level" );
    gint syn_id            = Json_get_int ( request, "syn_id" );

    if (syn_id<10000)
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Synoptique cannot be deleted", NULL ); return; }

    JsonNode *SynNode = Json_create();
    if (!SynNode)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }

    gint slot = DB_Transaction_begin ( domain );
    if (slot < 0)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Cannot start transaction", SynNode ); return; }

    gboolean commit     = FALSE;
    gint   parent_id    = 0;
    guint  http_status  = SOUP_STATUS_INTERNAL_SERVER_ERROR;
    gchar *http_message = "Database error";

    if (!DB_Transaction_Read ( domain, slot, SynNode, NULL,
                               "SELECT syn_id, parent_id, page FROM syns WHERE syn_id=%d AND access_level<=%d FOR UPDATE",
                               syn_id, user_access_level )) goto end;
    if (!Json_has_member ( SynNode, "syn_id" ))
     { http_status = SOUP_STATUS_NOT_FOUND; http_message = "Syn unknown"; goto end; }

    parent_id = Json_get_int ( SynNode, "parent_id" );
    if (parent_id == syn_id) { http_message = "Invalid syn parent"; goto end; }

    if (!DB_Transaction_Write ( domain, slot, "UPDATE syns SET parent_id=%d WHERE parent_id=%d", parent_id, syn_id ) ||
        !DB_Transaction_Write ( domain, slot, "UPDATE dls SET syn_id=%d WHERE syn_id=%d", parent_id, syn_id ) ||
        !DB_Transaction_Write ( domain, slot, "UPDATE tableau SET syn_id=%d WHERE syn_id=%d", parent_id, syn_id ) ||
        !DB_Transaction_Write ( domain, slot, "INSERT INTO syn_cameras (syn_id, camera_id, date_create) "
                               "SELECT %d, camera_id, date_create FROM syn_cameras WHERE syn_id=%d "
                               "ON DUPLICATE KEY UPDATE camera_id=VALUES(camera_id)", parent_id, syn_id ) ||
        !DB_Transaction_Write ( domain, slot, "DELETE FROM syns WHERE syn_id=%d AND access_level<=%d",
                                syn_id, user_access_level )) goto end;

    JsonNode *AffectedNode = Json_create ();
    if (!AffectedNode) { http_message = "Memory Error"; goto end; }
    gboolean read_ok = DB_Transaction_Read ( domain, slot, AffectedNode, NULL, "SELECT ROW_COUNT() AS affected_rows" );
    gboolean deleted = read_ok && Json_has_member ( AffectedNode, "affected_rows" ) && Json_get_int ( AffectedNode, "affected_rows" ) == 1;
    Json_unref ( AffectedNode );
    if (!read_ok) goto end;
    if (!deleted)
     { Info ( __func__, "synoptique", domain->uuid, LOG_ERR, "Synoptique %d was not deleted", syn_id ); goto end; }

    commit       = TRUE;
    http_status  = SOUP_STATUS_OK;
    http_message = "Synoptique deleted";

end:
    if (!DB_Transaction_end ( domain, slot, commit ))
     { Info ( __func__, "synoptique", domain->uuid, LOG_ERR, "Synoptique %d transaction failed", syn_id );
       http_status  = SOUP_STATUS_INTERNAL_SERVER_ERROR;
       http_message = commit ? "Commit failed; transaction outcome may be unknown" : "Rollback failed";
       DB_Cache_invalidate ( domain );
     }
    else if (commit) DB_Cache_invalidate ( domain );
    if (http_status == SOUP_STATUS_OK)
     { Audit_log ( domain, token, "SYNOPTIQUE", "Synoptique id=%d ('%s') deleted", syn_id, Json_get_string(SynNode, "page") ); }
    Http_Send_json_response ( msg, http_status, http_message, SynNode );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_MOVE_request_post: Deplace un synoptique (haut/bas) dans le group                                               */
/* Entrees: les elements libsoup                                                                                              */
/* Sortie : neant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_MOVE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_invalid_string ( domain, path, msg, request, "page" ))      return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "direction" )) return;

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gchar *syn_page  = Normaliser_chaine ( Json_get_string ( request, "page" ) );
    gchar *direction = Json_get_string ( request, "direction" );

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT syn_id, parent_id, place FROM syns WHERE page='%s'",
                                syn_page );
    g_free(syn_page);

    if (!retour || !Json_has_member ( RootNode, "syn_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Syn unknown", RootNode );
       return;
     }

    gint syn_id    = Json_get_int ( RootNode, "syn_id"    );
    gint parent_id = Json_get_int ( RootNode, "parent_id" );
    gint place     = Json_get_int ( RootNode, "place"     );

/*---------------------------------------------- Direction up ou down ------------------------------------------------------- */
    if (!strcasecmp ( direction, "up" ) || !strcasecmp ( direction, "down" ))
     { JsonNode *NeighborNode = Json_create();
       if (!NeighborNode)
        { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode );
          return;
        }

       if (!strcasecmp ( direction, "up" ))
        { retour = DB_Read ( domain, NeighborNode, NULL,
                             "SELECT syn_id, place FROM syns "
                             "WHERE parent_id='%d' AND place < '%d' AND syn_id!='1' "
                             "ORDER BY place DESC LIMIT 1",
                             parent_id, place );
        }
       else
        { retour = DB_Read ( domain, NeighborNode, NULL,
                             "SELECT syn_id, place FROM syns "
                             "WHERE parent_id='%d' AND place > '%d' AND syn_id!='1' "
                             "ORDER BY place ASC LIMIT 1",
                             parent_id, place );
        }

       if (!retour || !Json_has_member ( NeighborNode, "syn_id" ))
        { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn already at limit", RootNode );
          Json_unref(NeighborNode); return;
        }

       gint neighbor_syn_id = Json_get_int ( NeighborNode, "syn_id" );
       gint neighbor_place  = Json_get_int ( NeighborNode, "place"  );
       Json_unref(NeighborNode);

       /* Echange des places */
       retour = DB_Write ( domain, "UPDATE syns SET place='%d' WHERE syn_id='%d'", neighbor_place, syn_id );
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }

       retour = DB_Write ( domain, "UPDATE syns SET place='%d' WHERE syn_id='%d'", place, neighbor_syn_id );
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
     }
/*---------------------------------------------- Direction top ou bottom ---------------------------------------------------- */
    else if (!strcasecmp ( direction, "top" ) || !strcasecmp ( direction, "bottom" ))
     { JsonNode *LimitNode = Json_create();
       if (!LimitNode)
        { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode );
          return;
        }

       if (!strcasecmp ( direction, "top" ))
        { retour = DB_Read ( domain, LimitNode, NULL,
                             "SELECT MIN(place) AS target_place FROM syns "
                             "WHERE parent_id='%d' AND syn_id!='1'",
                             parent_id );
        }
       else
        { retour = DB_Read ( domain, LimitNode, NULL,
                             "SELECT MAX(place) AS target_place FROM syns "
                             "WHERE parent_id='%d' AND syn_id!='1'",
                             parent_id );
        }

       if (!retour || !Json_has_member ( LimitNode, "target_place" ))
        { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn already at limit", RootNode );
          Json_unref(LimitNode); return;
        }

       gint target_place = Json_get_int ( LimitNode, "target_place" );
       Json_unref(LimitNode);

       if (target_place == place)
        { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn already at limit", RootNode );
          return;
        }

       if (!strcasecmp ( direction, "top" ))                      /* Place + 1 pour tout le monde entre target_place et place */
        { retour = DB_Write ( domain,
                              "UPDATE syns SET place = place + 1 "
                              "WHERE parent_id='%d' AND syn_id!='1' AND syn_id!='%d' AND place < '%d'",
                              parent_id, syn_id, place );
         if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }

        }
       else                                                       /* Place - 1 pour tout le monde entre target_place et place */
        { retour = DB_Write ( domain,
                              "UPDATE syns SET place = place - 1 "
                              "WHERE parent_id='%d' AND syn_id!='1' AND syn_id!='%d' AND place > '%d'",
                              parent_id, syn_id, place );
         if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
        }
       retour = DB_Write ( domain, "UPDATE syns SET place='%d' WHERE syn_id='%d'", target_place, syn_id );
       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
     }
    else
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unknown direction", RootNode ); return; }

    DB_Cache_invalidate ( domain );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn moved", RootNode );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_LIST_request_get: Liste les synoptiques accessibles                                                             */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "synoptiques",
                                "SELECT syn.*, psyn.page as ppage, psyn.libelle AS plibelle, psyn.syn_id AS pid, "
                                        "(SELECT COUNT(*) FROM dls WHERE dls.syn_id=syn.syn_id) AS dls_count, "
                                        "(SELECT COUNT(*) FROM syns AS sub_syn WHERE syn.syn_id=sub_syn.parent_id) AS subsyn_count "
                                "FROM syns AS syn "
                                "INNER JOIN syns AS psyn ON psyn.syn_id=syn.parent_id "
                                "WHERE syn.access_level<='%d' ORDER BY syn.page", Json_get_int ( token, "access_level" ) );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn list done", RootNode );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_CHILD_request_get: Liste les synoptiques enfants directs                                                        */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_CHILD_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    if (Http_fail_if_invalid_string ( domain, path, msg, url_param, "page" )) return;
    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *syn_page = Normaliser_chaine ( Json_get_string ( url_param, "page" ) );
    gboolean retour = DB_Read ( domain, RootNode, NULL,/* Ne pas mettre de cache pour gérer correctement les move synoptiques */
                                "SELECT parent.page AS parent_page, syns.parent_id, syns.syn_id "
                                "FROM syns "
                                "INNER JOIN syns AS parent ON parent.syn_id = syns.parent_id "
                                "WHERE syns.page='%s' AND syns.access_level<='%d'",
                                syn_page, user_access_level );
    g_free(syn_page);

    if (!retour || !Json_has_member ( RootNode, "syn_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Syn unknown or denied", RootNode ); return; }

    gint parent_syn_id = Json_get_int ( RootNode, "syn_id" );

    retour = DB_Read ( domain, RootNode, "children",      /* Récupération des fils directs, ne pas mettre de cache pour place */
                       "SELECT syn_id, parent_id, libelle, image, page, access_level, place FROM syns "
                       "WHERE parent_id = %d AND access_level <= %d AND syn_id != 1 ORDER BY place", parent_syn_id, user_access_level );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn child done", RootNode );
  }
/******************************************************************************************************************************/
/* SYNOPTIQUE_SHOW_request_get: Envoie les composants d'un synoptique                                                         */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void SYNOPTIQUE_SHOW_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { gboolean retour = FALSE;
    if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );

    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    if (Json_has_member ( url_param, "syn_page" ) )                                /* Récupération du synoptique via syn_page */
     { gchar *syn_page = Normaliser_chaine ( Json_get_string ( url_param, "syn_page" ) );
       retour = DB_Read_with_cache ( domain, DB_CACHE_TTL_SHORT, RootNode, NULL,
                                     "SELECT syn_id, access_level, libelle FROM syns WHERE page='%s'", syn_page );
       g_free(syn_page);
     }
    else                                                                              /* Sinon récupération du synoptique n°1 */
     { retour = DB_Read_with_cache ( domain, DB_CACHE_TTL_SHORT, RootNode, NULL,
                                     "SELECT syn_id, access_level, libelle FROM syns WHERE syn_id=1" );
     }

    if ( !Json_has_member ( RootNode, "syn_id" ))                                                            /* Si pas trouvé */
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Syn unknown", RootNode ); return; }

    gint syn_access_level = Json_get_int ( RootNode, "access_level" );
    if ( user_access_level < syn_access_level )                                                                /* Si interdit */
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Syn denied", RootNode ); return; }


    gint syn_id = Json_get_int ( RootNode, "syn_id" );
/*---------------------------------------------- Lit les données du syn lui-meme ---------------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, NULL, "SELECT * FROM syns WHERE syn_id='%d'", syn_id );

/*---------------------------------------------- Envoi les données des synoptiques parents -----------------------------------*/
    JsonArray *parents = Json_add_array ( RootNode, "parent_syns" );
    gint cur_syn_id = syn_id;
    while ( cur_syn_id > 1 )                                                    /* Tant que n'est pas au top level synoptique */
     { JsonNode *cur_syn = Json_create();
       if (!cur_syn) break;
       DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, cur_syn, NULL,
                            "SELECT syn_id, parent_id, page, image, libelle FROM syns WHERE syn_id=%d", cur_syn_id );
       Json_array_add_element ( parents, cur_syn );
       if (Json_has_member ( cur_syn, "parent_id" )) cur_syn_id = Json_get_int ( cur_syn, "parent_id" ); else break; /* si error */
     }

/*-------------------------------------- Envoi les data des passerelles (synoptiques fils) -----------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "child_syns",
                         "SELECT syn_id, page, libelle, image, "
                         "MEMSA_DEFAUT, MEMSA_DEFAUT_FIXE, MEMSA_ALARME, MEMSA_ALARME_FIXE, "
                         "MEMSSB_ALERTE, MEMSSB_ALERTE_FIXE, MEMSSB_VEILLE, "
                         "MEMSSP_DANGER, MEMSSP_DANGER_FIXE, MEMSSP_DERANGEMENT, MEMSSP_DERANGEMENT_FIXE "
                         "FROM syns "
                         "WHERE parent_id='%d' AND syn_id!=1 AND access_level<='%d' ORDER BY place",
                         syn_id, user_access_level);

/*-------------------------------------------------- Envoi les tableaux de la page -------------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "tableaux",
                         "SELECT t.tableau_id, t.titre, t.mode, t.periode, t.period_lock FROM tableau AS t "
                         "INNER JOIN syns AS syn USING(syn_id) "
                         "WHERE t.syn_id=%d AND syn.access_level<=%d",
                         syn_id, user_access_level );
/*-------------------------------------------------- Envoi les tableaux_map de la page ---------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "tableaux_map",
                         "SELECT tableau_map.* FROM tableau_map "
                         "INNER JOIN tableau USING(`tableau_id`) "
                         "INNER JOIN syns AS syn USING(`syn_id`) "
                         "WHERE tableau.syn_id=%d AND syn.access_level<=%d",
                         syn_id, user_access_level );

/*-------------------------------------------------- Envoi les visuels de la page --------------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "visuels",
                         "SELECT m.*,v.*,i.*,dls.tech_id AS dls_tech_id, "
                         "       dls.shortname AS dls_shortname, dls_owner.shortname AS dls_owner_shortname, "
                         "       dico.unite, dico.libelle AS input_libelle "
                         "FROM syns_motifs AS m "
                         "INNER JOIN mnemos_VISUEL AS v USING(mnemo_visuel_id) "                        /* du motif au visuel */
                         "INNER JOIN dls USING(dls_id) "                                  /* recup du DLS hébergeant le motif */
                         "INNER JOIN syns AS s USING(syn_id) "                              /* Recup du syn hebergeant le dls */
                         "INNER JOIN dls AS dls_owner ON dls_owner.tech_id=v.tech_id "       /* Recup du DLS source du visuel */
                         "INNER JOIN master.icons AS i USING(forme) "                                   /* Lien avec la forme */
                         "LEFT JOIN dictionnaire AS dico ON (v.input_tech_id = dico.tech_id AND v.input_acronyme = dico.acronyme) "
                         "WHERE s.syn_id='%d' AND s.access_level<=%d "
                         "ORDER BY %s",
                         syn_id, user_access_level,
                         (Json_get_bool(RootNode,"mode_affichage") ? "layer" : "dls.name, place") );

/*------------------------------------------------- Envoi l'état de tous les visuels du synoptique ---------------------------*/
    VISUEL_Add_etats_to_json ( domain, RootNode, "visuels" );

/*-------------------------------------------------- Envoi les horloges de la page -------------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "horloges",
                         "SELECT DISTINCT horloge.tech_id, dls.name as dls_name FROM mnemos_HORLOGE AS horloge "
                         "INNER JOIN dls ON dls.tech_id=horloge.tech_id "
                         "INNER JOIN syns as syn ON dls.syn_id=syn.syn_id "
                         "WHERE dls.syn_id=%d AND syn.access_level<=%d",
                         syn_id, user_access_level );

/*-------------------------------------------------- Envoi les cameras de la page --------------------------------------------*/
    DB_Read_with_cache ( domain, DB_CACHE_TTL_CONFIG, RootNode, "cameras",
                         "SELECT sc.syn_camera_id, c.name AS camera_name, c.url FROM syn_cameras AS sc "
                         "INNER JOIN cameras AS c USING(camera_id) "
                         "WHERE sc.syn_id=%d AND c.access_level<=%d AND c.enable=1",
                         syn_id, user_access_level );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Syn showed", RootNode );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
