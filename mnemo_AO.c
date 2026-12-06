/******************************************************************************************************************************/
/* mnemo_AO.c        Déclaration des fonctions pour la gestion des Entrée TOR                                                 */
/* Projet Abls-Habitat version 4.7       Gestion d'habitat                                                25.03.2019 14:16:22 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * mnemo_AO.c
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
/* Mnemo_auto_create_AO_from_agent: Ajoute un mnemonique dans la base via le tech_id depuis une demande d'un agent            */
/* Entrée: le tech_id, l'acronyme, la description agent, l'unite et l'archivage                                               */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_AO_from_agent ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *description_src,
                                             gchar *unite_src, gint archivage )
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

    gchar *unite = Normaliser_chaine ( unite_src );                                          /* Formatage correct des chaines */
    if ( !unite )
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for unite." );
       g_free(description);
       return(FALSE);
     }

    gboolean retour = DB_Write ( domain,                                                                     /* Requete SQL */
                                 "INSERT INTO mnemos_AO SET deletable=0, used=1, tech_id='%s', acronyme='%s', "
                                 "libelle='%s', agent_description='%s', unite='%s', archivage='%d' "
                                 "ON DUPLICATE KEY UPDATE deletable=0, used=1, agent_description=VALUES(agent_description), unite=VALUES(unite)",
                                 tech_id, acronyme, description, description, unite, archivage );
    g_free(unite);
    g_free(description);
    return (retour);
  }
/******************************************************************************************************************************/
/* Mnemo_auto_create_AO_from_dls: Ajoute un mnemonique dans la base via le tech_id depuis une demande dls                     */
/* Entrée: le tech_id, l'acronyme, le libelle                                                                                 */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_AO_from_dls ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *libelle_src )
  {
/******************************************** Préparation de la base du mnemo *************************************************/
    if (!String_is_valid_acronyme ( acronyme ))
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Invalid acronyme '%s'", (acronyme ? acronyme : "null") );
       return(FALSE);
     }

    gboolean retour = DB_Write ( domain,                                                                     /* Requete SQL */
                                 "INSERT INTO mnemos_AO SET deletable=1, used=1, tech_id='%s', acronyme='%s' "
                                 "ON DUPLICATE KEY UPDATE used=1",
                                 tech_id, acronyme );
    if (libelle_src)
     { gchar *libelle = Normaliser_chaine ( libelle_src );                                   /* Formatage correct des chaines */
       if ( !libelle )
        { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for libelle." ); }
       else
        { retour &= DB_Write ( domain,                                                                     /* Requete SQL */
                               "UPDATE mnemos_AO SET libelle='%s' WHERE tech_id='%s' AND acronyme='%s'", libelle, tech_id, acronyme );
          g_free(libelle);
        }
     }

    return (retour);
  }
/******************************************************************************************************************************/
/* Mnemo_sauver_un_AO: Sauve un bit en base de données                                                                        */
/* Entrée: le tech_id, l'acronyme, valeur, dans element                                                                       */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 void Mnemo_sauver_un_AO ( struct DOMAIN *domain, JsonNode *element )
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
    DB_Write ( domain, "UPDATE mnemos_AO as m SET valeur='%f' "
                       "WHERE m.tech_id='%s' AND m.acronyme='%s';",
                       Json_get_double ( element, "valeur" ), tech_id, acronyme );
  }
/******************************************************************************************************************************/
/* Mnemo_sauver_un_AO_by_array: Sauve un bit en base de données                                                               */
/* Entrée: le tech_id, l'acronyme, valeur, dans element                                                                       */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 void Mnemo_sauver_un_AO_by_array (JsonArray *array, guint index, JsonNode *element, gpointer user_data)
  { struct DOMAIN *domain = user_data;
    Mnemo_sauver_un_AO ( domain, element );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
