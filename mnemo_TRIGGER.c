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
/* Entrée: le domaine, le tech_id, l'acronyme et le libellé                                                                   */
/* Sortie: TRUE en cas de succès, FALSE si erreur                                                                             */
/******************************************************************************************************************************/
 gboolean Mnemo_auto_create_TRIGGER_from_dls ( struct DOMAIN *domain, gchar *tech_id, gchar *acronyme, gchar *libelle_src )
  { if (!String_is_valid_acronyme ( acronyme ))
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Invalid acronyme '%s'", acronyme ? acronyme : "null" );
       return FALSE;
     }
    gchar *libelle = Normaliser_chaine ( libelle_src );
    if (!libelle)
     { Info ( __func__, "mnemo", domain->uuid, LOG_ERR, "Normalize error for libelle" ); return FALSE; }
    gboolean result = DB_Write ( domain,
        "INSERT INTO mnemos_TRIGGER SET deletable=1, used=1, tech_id=UPPER('%s'), acronyme='%s', libelle='%s' "
        "ON DUPLICATE KEY UPDATE used=1, libelle=VALUES(libelle)",
        tech_id, acronyme, libelle );
    g_free ( libelle );
    return result;
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
