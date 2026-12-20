/******************************************************************************************************************************/
/* Include/Domains.h        Déclaration structure internes des domaines                                                       */
/* Projet Abls-Habitat                   Gestion d'habitat                                                19.02.2022 20:58:23 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * Domains.h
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


#ifndef _DOMAIN_H_
 #define _DOMAIN_H_

 struct DOMAIN                                                                                           /* Zone des domaines */
  { JsonNode *config;
    gchar *uuid;
    GMutex database_cleanup_mutex;
    GCond database_cleanup_cond;
    gboolean database_cleanup_running;
    struct
     { MYSQL *db_mysql;
       GMutex db_mutex;                                                                   /* Bit de synchronisation processus */
     } db_slot[DATABASE_POOL_SIZE];
    struct
     { MYSQL *db_mysql;
       GMutex db_mutex;                                                                   /* Bit de synchronisation processus */
     } arch_db_slot[DATABASE_POOL_SIZE];
    gchar mysql_last_error[256];
    guint64 cache_generation;                     /* Préfixe des clés de cache, incrémenté pour invalider le cache du domaine */
    gint cache_hits, cache_misses, cache_errors;           /* Compteurs d'usage du cache DB, manipulés en atomique sans mutex */
    GTree *Visuels;
    GRWLock Visuels_sync;                                    /* Protège l'arbre Visuels et le contenu de ses JsonNode */
    GHashTable *Dls_monitor_watchers;/* tech_id -> table des navigateurs observant les bits internes (watcher_id -> last_seen) */
    GRWLock Dls_monitor_watchers_sync;
  };

/*************************************************** Définitions des prototypes ***********************************************/
 extern gint DOMAIN_Comparer_tree_clef_for_bit ( JsonNode *node1, JsonNode *node2, gpointer user_data );
 extern struct DOMAIN *DOMAIN_tree_get ( gchar *domain_uuid );
 extern gint DOMAIN_get_count ( void );
 extern void DOMAIN_foreach ( GTraverseFunc callback, gpointer user_data );
 extern void DOMAIN_Load_one ( JsonNode *domaine_config );
 extern void DOMAIN_Load_all ( void );
 extern void DOMAIN_Unload_all( void );
 extern gboolean DOMAIN_Archiver_status ( gpointer key, gpointer value, gpointer data );

 #endif
/*----------------------------------------------------------------------------------------------------------------------------*/
