/******************************************************************************************************************************/
/* mnemo_REGISTRE.c              Déclaration des fonctions pour la gestion des registre.c                                     */
/* Projet Abls-Habitat                   Gestion d'habitat                                                22.03.2017 10:29:53 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * mnemo_REGISTRE.c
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
/* Mnemo_auto_create_REGISTRE: Ajout ou modifie le mnemo en parametre                                                         */
/* Entrée: un mnemo, et un flag d'edition ou d'ajout                                                                          */
/* Sortie: -1 si erreur, ou le nouvel id si ajout, ou 0 si modification OK                                                    */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_REGISTRE ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *libelle_src, gchar *unite_src )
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

    gchar *unite = Normaliser_chaine ( unite_src );                                          /* Formatage correct des chaines */
    if ( !unite )
      { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for unite." );
        g_free(libelle);
        return(FALSE);
      }

    gboolean retour = DB_Write ( domain,
                                 "INSERT INTO mnemos_REGISTRE SET used=1, tech_id='%s',acronyme='%s',libelle='%s',unite='%s' "
                                 "ON DUPLICATE KEY UPDATE used=1, libelle=VALUES(libelle), unite=VALUES(unite) ",
                                 tech_id, acronyme, libelle, unite );
    g_free(libelle);
    g_free(unite);
    return (retour);
  }
/******************************************************************************************************************************/
/* Mnemo_sauver_un_REGISTRE: Sauve un registre en base de données                                                             */
/* Entrée: le tech_id, l'acronyme, valeur, dans element                                                                       */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 void Mnemo_sauver_un_REGISTRE ( struct DOMAIN *domain, JsonNode *element )
  { if ( !Json_has_member ( element, "tech_id" ) ) return;
    if ( !Json_has_member ( element, "acronyme" ) ) return;
    if ( !Json_has_member ( element, "valeur" ) ) return;
    gchar *tech_id  = Json_get_string ( element, "tech_id" );
    gchar *acronyme = Json_get_string ( element, "acronyme" );
    if (! (String_is_valid_tech_id ( tech_id ) && String_is_valid_acronyme ( acronyme )) )
     { Info ( __func__, "mnemo", domain->uuid, LOG_WARNING, "Invalid tech_id/acronyme '%s:%s', dropping",
              (tech_id ? tech_id : "null"), (acronyme ? acronyme : "null") );
       return;
     }
    DB_Write ( domain, "UPDATE mnemos_REGISTRE as m SET valeur='%f' "
                       "WHERE m.tech_id='%s' AND m.acronyme='%s'",
                       Json_get_double ( element, "valeur" ), tech_id, acronyme );
  }
/******************************************************************************************************************************/
/* Mnemo_sauver_un_REGISTRE_by_array: Sauve un bit en base de données                                                         */
/* Entrée: le tech_id, l'acronyme, valeur, dans element                                                                       */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 void Mnemo_sauver_un_REGISTRE_by_array (JsonArray *array, guint index, JsonNode *element, gpointer user_data)
  { struct DOMAIN *domain = user_data;
    Mnemo_sauver_un_REGISTRE ( domain, element );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
