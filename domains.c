/******************************************************************************************************************************/
/* domains.c                      Gestion des domains dans l'API HTTP WebService                                              */
/* Projet Abls-Habitat                   Gestion d'habitat                                                16.02.2022 09:42:50 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * domains.c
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
 #define DOMAIN_DATABASE_VERSION 139

/******************************************************************************************************************************/
/* DOMAIN_create_histo_bit: Cree la table d'archives principale si elle est absente                                           */
/* Entree: le domaine                                                                                                          */
/* Sortie: TRUE si la table existe ou a ete creee                                                                              */
/******************************************************************************************************************************/
 static gboolean DOMAIN_create_histo_bit ( struct DOMAIN *domain )
  { return(DB_Arch_Write ( domain, "CREATE TABLE IF NOT EXISTS `histo_bit`("
                                   "`tech_id` VARCHAR(32) NOT NULL,"
                                   "`acronyme` VARCHAR(64) NOT NULL,"
                                   "`date_time` DATETIME(2) NOT NULL,"
                                   "`date_time_year`  INT GENERATED ALWAYS AS ( YEAR(`date_time`)    ) STORED, "
                                   "`date_time_month` INT GENERATED ALWAYS AS ( MONTH(`date_time`)   ) STORED, "
                                   "`date_time_week`  INT GENERATED ALWAYS AS ( WEEK(`date_time`, 1) ) STORED, "
                                   "`date_time_day`   INT GENERATED ALWAYS AS ( DAY(`date_time`)     ) STORED, "
                                   "`date_time_hour`  INT GENERATED ALWAYS AS ( HOUR(`date_time`)    ) STORED, "
                                   "`date_time_min`   INT GENERATED ALWAYS AS ( MINUTE(`date_time`)  ) STORED, "
                                   "`valeur` FLOAT NOT NULL,"
                                   " UNIQUE `idx_tech_id_acronyme_date_time` (`tech_id`, `acronyme`, `date_time`),"
                                   " INDEX `idx_group_by` (`tech_id`, `acronyme`, `date_time_year`, `date_time_month`, `date_time_day`, `date_time_hour`, `date_time_min`), "
                                   " INDEX `idx_group_by_week` (`tech_id`, `acronyme`, `date_time_year`, `date_time_week`) "
                                   ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci "
                                   "PARTITION BY RANGE (TO_DAYS(`date_time`)) (PARTITION p_new VALUES LESS THAN MAXVALUE)" ));
  }

/******************************************************************************************************************************/
/* DOMAIN_Comparer_tree_clef_for_bit: Compare deux clefs dans un tableau GTree                                                */
/* Entrée: néant                                                                                                              */
/******************************************************************************************************************************/
 gint DOMAIN_Comparer_tree_clef_for_bit ( JsonNode *node1, JsonNode *node2, gpointer user_data )
  { struct DOMAIN *domain = user_data;
    if (!node1) return(-1);
    if (!node2) return(1);
    gchar *tech_id_1 = Json_get_string ( node1, "tech_id" );
    gchar *tech_id_2 = Json_get_string ( node2, "tech_id" );
    if (!tech_id_1) { Info ( __func__, "domain", domain->uuid, LOG_ERR, "tech_id1 is NULL", __func__ ); return(-1); }
    if (!tech_id_2) { Info ( __func__, "domain", domain->uuid, LOG_ERR, "tech_id2 is NULL", __func__ ); return(1); }
    gint result = strcasecmp ( tech_id_1, tech_id_2 );
    if (result) return(result);
    gchar *acronyme_1 = Json_get_string ( node1, "acronyme" );
    gchar *acronyme_2 = Json_get_string ( node2, "acronyme" );
    if (!acronyme_1) { Info ( __func__, "domain", domain->uuid, LOG_ERR, "acronyme1 is NULL", __func__ ); return(-1); }
    if (!acronyme_2) { Info ( __func__, "domain", domain->uuid, LOG_ERR, "acronyme2 is NULL", __func__ ); return(1); }
    return( strcasecmp ( acronyme_1, acronyme_2 ) );
  }
/******************************************************************************************************************************/
/* DOMAIN_key_exists: Teste l'existence d'un index ou d'une clef étrangère sur une table du domaine                           */
/* Entrée: le domaine, la table, le nom, TRUE pour une clef étrangère                                                         */
/* Sortie: TRUE si existe                                                                                                     */
/******************************************************************************************************************************/
 static gboolean DOMAIN_key_exists ( struct DOMAIN *domain, gchar *table, gchar *name, gboolean is_fk )
  { JsonNode *RootNode = Json_create();
    if (is_fk)
         DB_Read ( domain, RootNode, NULL, "SELECT COUNT(*) AS nbr FROM information_schema.REFERENTIAL_CONSTRAINTS "
                                           "WHERE CONSTRAINT_SCHEMA=DATABASE() AND TABLE_NAME='%s' AND CONSTRAINT_NAME='%s'", table, name );
    else DB_Read ( domain, RootNode, NULL, "SELECT COUNT(*) AS nbr FROM information_schema.STATISTICS "
                                           "WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='%s' AND INDEX_NAME='%s'", table, name );
    gboolean retour = (Json_get_int ( RootNode, "nbr" ) > 0);
    Json_unref ( RootNode );
    return(retour);
  }
/******************************************************************************************************************************/
/* DOMAIN_normalize_keys: Renomme les clefs uniques en uk_<table>_<colonnes> et étrangères en fk_<table>_<colonnes>           */
/* Entrée: le domaine                                                                                                         */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DOMAIN_normalize_keys ( struct DOMAIN *domain )
  { JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, "uniques",
              "SELECT TABLE_NAME AS table_name, INDEX_NAME AS old_name, "
              "LOWER(CONCAT('uk_', TABLE_NAME, '_', GROUP_CONCAT(COLUMN_NAME ORDER BY SEQ_IN_INDEX SEPARATOR '_'))) AS new_name "
              "FROM information_schema.STATISTICS "
              "WHERE TABLE_SCHEMA=DATABASE() AND NON_UNIQUE=0 AND INDEX_NAME<>'PRIMARY' "
              "GROUP BY TABLE_NAME, INDEX_NAME HAVING BINARY old_name<>new_name ORDER BY table_name, old_name" );
    GList *Uniques = json_array_get_elements ( Json_get_array ( RootNode, "uniques" ) );
    for (GList *uniques = Uniques; uniques; uniques = g_list_next(uniques))
     { JsonNode *element = uniques->data;
       gchar *table    = Json_get_string ( element, "table_name" );
       gchar *old_name = Json_get_string ( element, "old_name" );
       gchar *new_name = Json_get_string ( element, "new_name" );
       if (strlen(new_name) > 64)
        { Info ( __func__, "domain", domain->uuid, LOG_WARNING, "%s.%s: '%s' too long, not renamed", table, old_name, new_name ); continue; }
       if (!g_ascii_strcasecmp ( old_name, new_name ))                                  /* Différence de casse uniquement */
        { DB_Write ( domain, "ALTER TABLE `%s` RENAME INDEX `%s` TO `%s_tmp`", table, old_name, new_name );
          DB_Write ( domain, "ALTER TABLE `%s` RENAME INDEX `%s_tmp` TO `%s`", table, new_name, new_name );
        }
       else if (DOMAIN_key_exists ( domain, table, new_name, FALSE ))                         /* Doublon sur mêmes colonnes */
            DB_Write ( domain, "ALTER TABLE `%s` DROP INDEX `%s`", table, old_name );
       else DB_Write ( domain, "ALTER TABLE `%s` RENAME INDEX `%s` TO `%s`", table, old_name, new_name );
     }
    g_list_free(Uniques);

    DB_Read ( domain, RootNode, "foreign_keys",
              "SELECT k.TABLE_NAME AS table_name, k.CONSTRAINT_NAME AS old_name, "
              "LOWER(CONCAT('fk_', k.TABLE_NAME, '_', GROUP_CONCAT(k.COLUMN_NAME ORDER BY k.ORDINAL_POSITION SEPARATOR '_'))) AS new_name, "
              "GROUP_CONCAT(CONCAT('`', k.COLUMN_NAME, '`') ORDER BY k.ORDINAL_POSITION) AS cols, "
              "k.REFERENCED_TABLE_NAME AS ref_table, "
              "GROUP_CONCAT(CONCAT('`', k.REFERENCED_COLUMN_NAME, '`') ORDER BY k.ORDINAL_POSITION) AS ref_cols, "
              "r.DELETE_RULE AS delete_rule, r.UPDATE_RULE AS update_rule "
              "FROM information_schema.KEY_COLUMN_USAGE AS k "
              "INNER JOIN information_schema.REFERENTIAL_CONSTRAINTS AS r "
              "ON r.CONSTRAINT_SCHEMA=k.CONSTRAINT_SCHEMA AND r.TABLE_NAME=k.TABLE_NAME AND r.CONSTRAINT_NAME=k.CONSTRAINT_NAME "
              "WHERE k.TABLE_SCHEMA=DATABASE() AND k.REFERENCED_TABLE_NAME IS NOT NULL "
              "GROUP BY k.TABLE_NAME, k.CONSTRAINT_NAME, k.REFERENCED_TABLE_NAME, r.DELETE_RULE, r.UPDATE_RULE "
              "HAVING BINARY old_name<>new_name ORDER BY table_name, old_name" );
    GList *Fks = json_array_get_elements ( Json_get_array ( RootNode, "foreign_keys" ) );
    for (GList *fks = Fks; fks; fks = g_list_next(fks))
     { JsonNode *element = fks->data;
       gchar *table    = Json_get_string ( element, "table_name" );
       gchar *old_name = Json_get_string ( element, "old_name" );
       gchar *new_name = Json_get_string ( element, "new_name" );
       if (strlen(new_name) > 64)
        { Info ( __func__, "domain", domain->uuid, LOG_WARNING, "%s.%s: '%s' too long, not renamed", table, old_name, new_name ); continue; }
       if (g_ascii_strcasecmp ( old_name, new_name ) && DOMAIN_key_exists ( domain, table, new_name, TRUE ))
        { DB_Write ( domain, "ALTER TABLE `%s` DROP FOREIGN KEY `%s`", table, old_name );   /* Doublon sur mêmes colonnes */
          continue;
        }
       DB_Write ( domain, "ALTER TABLE `%s` DROP FOREIGN KEY `%s`, ADD CONSTRAINT `%s` FOREIGN KEY (%s) REFERENCES `%s` (%s) "
                          "ON DELETE %s ON UPDATE %s",
                  table, old_name, new_name, Json_get_string ( element, "cols" ),
                  Json_get_string ( element, "ref_table" ), Json_get_string ( element, "ref_cols" ),
                  Json_get_string ( element, "delete_rule" ), Json_get_string ( element, "update_rule" ) );
                                                       /* L'index implicite garde l'ancien nom de la FK, on l'aligne */
       if (g_ascii_strcasecmp ( old_name, new_name ) && DOMAIN_key_exists ( domain, table, old_name, FALSE ) &&
           !DOMAIN_key_exists ( domain, table, new_name, FALSE ))
        { DB_Write ( domain, "ALTER TABLE `%s` RENAME INDEX `%s` TO `%s`", table, old_name, new_name ); }
     }
    g_list_free(Fks);
    Json_unref ( RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_seed_log_facilities: Complete le catalogue des facilities sans modifier les entrees existantes                      */
/* Entree: le domaine                                                                                                         */
/* Sortie: TRUE si l'insertion reussit, FALSE en cas d'erreur                                                                 */
/******************************************************************************************************************************/
 static gboolean DOMAIN_seed_log_facilities ( struct DOMAIN *domain )
  { return DB_Write ( domain,
                      "INSERT IGNORE INTO `log_facilities` (`log_facility`) VALUES "
                      "('agent'),('alexa'),('api_config'),('archive'),('assistant'),('audio'),('audit'),('auth'),"
                      "('camera'),('config'),('database'),('distrib'),('dls'),('dls_monitor'),"
                      "('domain'),('gpio'),('gpiod'),('histo'),('http'),('icons'),('imsg'),"
                      "('json'),('local_config'),('log'),('logguer'),('mail'),('mapping'),"
                      "('meteo'),('mnemo'),('modbus'),('monitor'),('mqtt'),('mqtt_api'),"
                      "('mqtt_local'),('phidget'),('plugin'),('run'),('server'),('shelly'),"
                      "('signal'),('sms'),('synoptique'),('tableau'),('teleinfoedf'),"
                      "('ups'),('user'),('visuel')" );
  }
/******************************************************************************************************************************/
/* DOMAIN_create_domainDB: Création du schéma de base de données pour le domein_uuid en parametre                             */
/* Entrée: UUID                                                                                                               */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DOMAIN_create_domainDB ( struct DOMAIN *domain )
  { if (!domain) return;
    gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );
    Info ( __func__, "domain", domain->uuid, LOG_INFO, "Creating Schema for '%s'", domain_uuid );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_server` ("
               "`server_uuid` VARCHAR(37) PRIMARY KEY NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(64) NOT NULL,"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`is_master` BOOLEAN NOT NULL DEFAULT 0,"
               "UNIQUE `uk_agent_server_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `log_facilities` ("
               "`log_facility_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`log_facility` VARCHAR(64) COLLATE utf8_unicode_ci UNIQUE NOT NULL"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci AUTO_INCREMENT=10000;" );
    DOMAIN_seed_log_facilities ( domain );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_log_facilities` ("
               "`agent_log_facility_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`agent_tech_id` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`log_facility_id` INT(11) NOT NULL,"
               "UNIQUE (`agent_tech_id`, `log_facility_id`),"
               "CONSTRAINT `fk_agent_log_facilities_log_facility_id` FOREIGN KEY (`log_facility_id`) REFERENCES `log_facilities` (`log_facility_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci AUTO_INCREMENT=10000;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_teleinfoedf` ("
               "`teleinfoedf_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My Teleinfo EDF',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`port` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`standard` BOOLEAN NOT NULL DEFAULT '0',"
               "CONSTRAINT `fk_agent_teleinfoedf_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_ups` ("
               "`ups_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My UPS',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`host` VARCHAR(32) CHARACTER SET utf8 COLLATE utf8_unicode_ci NOT NULL,"
               "`name` VARCHAR(32) CHARACTER SET utf8 COLLATE utf8_unicode_ci NOT NULL,"
               "`admin_username` VARCHAR(32) CHARACTER SET utf8 COLLATE utf8_unicode_ci NOT NULL,"
               "`admin_password` VARCHAR(32) CHARACTER SET utf8 COLLATE utf8_unicode_ci NOT NULL,"
               "CONSTRAINT `fk_agent_ups_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=1 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_meteo` ("
               "`meteo_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My Meteo',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`token` VARCHAR(65) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`code_insee` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "CONSTRAINT `fk_agent_meteo_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_modbus` ("
               "`modbus_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My WAGO',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`hostname` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`watchdog` INT(11) NOT NULL DEFAULT 50,"
               "CONSTRAINT `fk_agent_modbus_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_modbus_DI` ("
               "`modbus_di_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`num` INT(11) NOT NULL DEFAULT 0,"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`ed` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`flip` BOOLEAN NOT NULL DEFAULT 0,"
               "`archivage` INT(11) NOT NULL DEFAULT 36000,"
               "UNIQUE `uk_agent_modbus_di_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`),"
               "CONSTRAINT `fk_agent_modbus_di_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_modbus_DO` ("
               "`modbus_do_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`num` INT(11) NOT NULL DEFAULT 0,"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`sd` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT 36000,"
               "UNIQUE `uk_agent_modbus_do_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`),"
               "CONSTRAINT `fk_agent_modbus_do_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_modbus_AI` ("
               "`modbus_ai_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`num` INT(11) NOT NULL DEFAULT 0,"
               "`type_borne` INT(11) NOT NULL DEFAULT 0,"
               "`min` FLOAT NOT NULL DEFAULT 0,"
               "`max` FLOAT NOT NULL DEFAULT 100,"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`ea` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`unite` VARCHAR(32) NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "UNIQUE `uk_agent_modbus_ai_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`),"
               "CONSTRAINT `fk_agent_modbus_ai_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_modbus_AO` ("
               "`modbus_ao_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`num` INT(11) NOT NULL DEFAULT 0,"
               "`type_borne` INT(11) NOT NULL DEFAULT 0,"
               "`min` FLOAT NOT NULL DEFAULT 0,"
               "`max` FLOAT NOT NULL DEFAULT 100,"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`sa` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`unite` VARCHAR(32) NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "UNIQUE `uk_agent_modbus_ao_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`),"
               "CONSTRAINT `fk_agent_modbus_ao_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_shelly` ("
               "`shelly_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`string_id` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`hostname` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "CONSTRAINT `fk_agent_shelly_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_sms` ("
               "`sms_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`ovh_service_name` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`ovh_application_key` VARCHAR(33) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`ovh_application_secret` VARCHAR(33) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`ovh_consumer_key` VARCHAR(33) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "CONSTRAINT `fk_agent_sms_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    if (!DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_assistant` ("
               "`assistant_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`enable` BOOLEAN NOT NULL DEFAULT 1,"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "CONSTRAINT `fk_agent_assistant_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" )) return;
/*--------------------------------------------------------- Audio ------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_audio` ("
               "`audio_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`language` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'fr',"
               "`device` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`volume` INT(11) NOT NULL DEFAULT '100',"
               "CONSTRAINT `fk_agent_audio_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_audio_zones` ("
               "`audio_zone_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`audio_zone_name` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT'"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "INSERT IGNORE INTO `agent_audio_zones` (`audio_zone_id`, `audio_zone_name`, `description` ) VALUES "
               "(1, 'ZD_NONE', 'Par défaut, zone sans aucune diffusion');");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_audio_zone_map` ("
               "`audio_zone_map_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`audio_zone_id` int(11) NOT NULL,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "UNIQUE `uk_agent_audio_zone_map_audio_zone_id_agent_tech_id` (`audio_zone_id`, `agent_tech_id`),"
               "CONSTRAINT `fk_agent_audio_zone_map_audio_zone_id`  FOREIGN KEY (`audio_zone_id`)  REFERENCES `agent_audio_zones` (`audio_zone_id`)  ON DELETE CASCADE ON UPDATE CASCADE,"
               "CONSTRAINT `fk_agent_audio_zone_map_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_audio`       (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*----------------------------------------------------------- Radio ----------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_radio` ("
               "`radio_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`mqtt_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`debug` BOOLEAN NOT NULL DEFAULT 0,"
               "CONSTRAINT `fk_agent_radio_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------- DMX ----------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_dmx` ("
               "`dmx_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`mqtt_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`debug` BOOLEAN NOT NULL DEFAULT 0,"
               "`device` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT', "
               "CONSTRAINT `fk_agent_dmx_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------- IMSG ---------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_imsg` ("
               "`imsg_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`jabber_id` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`jabber_password` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "CONSTRAINT `fk_agent_imsg_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------- GPIOD --------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_gpiod` ("
               "`gpiod_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT',"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "UNIQUE `uk_agent_gpiod_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`),"
               "CONSTRAINT `fk_agent_gpiod_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_gpiod_IO` ("
               "`gpiod_io_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`num` INT(11) NOT NULL DEFAULT '0',"
               "`mode_inout` INT(11) NOT NULL DEFAULT '0',"
               "`mode_activelow` BOOLEAN NOT NULL DEFAULT '0',"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "UNIQUE `uk_agent_gpiod_io_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`),"
               "CONSTRAINT `fk_agent_gpiod_io_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_gpiod` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------- Phidget ------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_phidget` ("
               "`phidget_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`enable` BOOLEAN NOT NULL DEFAULT '1',"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "`hostname` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`password` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`serial` INT(11) UNIQUE NOT NULL DEFAULT '0',"
               "CONSTRAINT `fk_agent_phidget_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_phidget_IO` ("
               "`phidget_io_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` datetime NOT NULL DEFAULT NOW(),"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`classe` VARCHAR(8) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`port` int(11) NOT NULL,"
               "`capteur` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) NOT NULL DEFAULT '',"
               "`unite` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`intervalle` INT(11) NOT NULL DEFAULT 5000,"
               "`archivage` INT(11) NOT NULL DEFAULT 36000,"
               "UNIQUE (agent_tech_id, port),"
               "CONSTRAINT `fk_agent_phidget_io_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `agent_phidget` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------ SYNS ----------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `syns` ("
               "`syn_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`parent_id` INT(11) NOT NULL,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL,"
               "`image` MEDIUMTEXT COLLATE utf8_unicode_ci NULL,"
               "`page` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
               "`place` INT(11) NOT NULL DEFAULT '0',"
               "`access_level` INT(11) NOT NULL DEFAULT '0',"
               "`mode_affichage` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSA_DEFAUT` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSA_DEFAUT_FIXE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSA_ALARME` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSA_ALARME_FIXE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSB_ALERTE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSB_ALERTE_FIXE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSB_VEILLE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSP_DANGER` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSP_DANGER_FIXE` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSP_DERANGEMENT` BOOLEAN NOT NULL DEFAULT '0',"
               "`MEMSSP_DERANGEMENT_FIXE` BOOLEAN NOT NULL DEFAULT '0',"
               "CONSTRAINT `fk_syns_parent_id` FOREIGN KEY (`parent_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "INSERT IGNORE INTO `syns` (`syn_id`, `parent_id`, `libelle`, `page`, `image`, `access_level` ) VALUES "
               "(1, 1, 'Accueil', 'HOME', 'syn_maison.png', 0),"
               "(2, 1, 'Système', 'SYSTEM', 'syn_parametres.png', 5)");

/*------------------------------------------------ D.L.S ---------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `dls` ("
               "`dls_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
               "`package` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'custom',"
               "`syn_id` INT(11) NOT NULL DEFAULT '0',"
               "`name` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL,"
               "`shortname` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`enable` BOOLEAN NOT NULL DEFAULT '0',"
               "`running_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'never started',"
               "`compil_date` DATETIME NOT NULL DEFAULT NOW(),"
               "`compil_time` INT(11) NOT NULL DEFAULT '0',"
               "`compil_user` VARCHAR(64) NOT NULL DEFAULT '',"
               "`error_count` INT(11) NOT NULL DEFAULT '0',"
               "`warning_count` INT(11) NOT NULL DEFAULT '0',"
               "`nbr_compil` INT(11) NOT NULL DEFAULT '0',"
               "`sourcecode` MEDIUMTEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT '/* Default ! */',"
               "`codec` MEDIUMTEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT '/* Default ! */',"
               "`error_log` TEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT 'No Error',"
               "`nbr_ligne` INT(11) NOT NULL DEFAULT '0',"
               "`debug` BOOLEAN NOT NULL DEFAULT '0',"
               "CONSTRAINT `fk_dls_syn_id` FOREIGN KEY (`syn_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "INSERT IGNORE INTO `dls` (`dls_id`, `syn_id`, `name`, `shortname`, `tech_id`, `enable`, `compil_date` ) VALUES "
               "(1, 1, 'Système', 'Système', 'SYS', FALSE, 0);");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `dls_packages` ("
               "`dls_package_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`name` VARCHAR(128) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
               "`description` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`sourcecode` MEDIUMTEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT '/* Default ! */'"
               ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `dls_params` ("
               "`dls_param_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default libelle',"
               "`valeur`  VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default value',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_dls_params_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

/*--------------------------------------------- Mapping ----------------------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mappings` ("
               "`mapping_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`agent_tech_id` VARCHAR(32) NOT NULL,"
               "`agent_acronyme` VARCHAR(64) NOT NULL,"
               "`tech_id` VARCHAR(32) NULL DEFAULT NULL,"
               "`acronyme` VARCHAR(64) NULL DEFAULT NULL,"
               "UNIQUE `uk_mappings_agent_tech_id_agent_acronyme` (`agent_tech_id`,`agent_acronyme`),"
               "UNIQUE (`tech_id`,`acronyme`),"
               "UNIQUE `uk_mappings_agent_tech_id_agent_acronyme_tech_id_acronyme` (`agent_tech_id`,`agent_acronyme`,`tech_id`,`acronyme`)"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci AUTO_INCREMENT=1;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_DI` ("
               "`mnemo_di_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 0,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`etat` BOOLEAN NOT NULL DEFAULT '0',"
               "`archivage` INT(11) NOT NULL DEFAULT '864000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_di_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_TRIGGER` ("
               "`mnemo_trigger_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT 1,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 0,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`map_sms` VARCHAR(64) COLLATE utf8_unicode_ci NULL DEFAULT NULL,"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_trigger_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );

              DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_DO` ("
               "`mnemo_do_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`etat` BOOLEAN NOT NULL DEFAULT '0',"
               "`mono` BOOLEAN NOT NULL DEFAULT '0',"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '864000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_do_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_AI` ("
               "`mnemo_ai_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`valeur` FLOAT NOT NULL DEFAULT '0',"
               "`unite` VARCHAR(32) NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "`in_range` BOOLEAN NOT NULL DEFAULT '0',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_ai_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_AO` ("
               "`mnemo_ao_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`valeur` FLOAT NOT NULL DEFAULT '0',"
               "`unite` VARCHAR(32) NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_ao_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_BI` ("
               "`mnemo_bi_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`etat` BOOLEAN NOT NULL DEFAULT 0,"
               "`groupe` INT(11) NOT NULL DEFAULT 0,"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_bi_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_MONO` ("
               "`mnemo_mono_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`etat` BOOLEAN NOT NULL DEFAULT 0,"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_mono_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_WATCHDOG` ("
               "`mnemo_watchdog_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` varchar(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`restant` INT(11) NOT NULL DEFAULT 0,"
               "`etat` BOOLEAN NOT NULL DEFAULT 0,"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_watchdog_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_CI` ("
               "`mnemo_ci_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` varchar(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`etat` BOOLEAN NOT NULL DEFAULT '0',"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`valeur` INT(11) NOT NULL DEFAULT '0',"
               "`unite` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'fois',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_ci_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_CH` ("
               "`mnemo_ch_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` varchar(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`etat` BOOLEAN NOT NULL DEFAULT '0',"
               "`valeur` INT(11) NOT NULL DEFAULT '0',"
               "`archivage` INT(11) NOT NULL DEFAULT '864000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_ch_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_TEMPO` ("
               "`mnemo_tempo_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` varchar(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_tempo_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_HORLOGE` ("
               "`mnemo_horloge_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`access_level` INT(11) NOT NULL DEFAULT '0',"
               "`tech_id` varchar(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_horloge_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_HORLOGE_ticks` ("
               "`mnemo_horloge_tick_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`horloge_id` INT(11) NOT NULL,"
               "`heure` INT(11) NOT NULL DEFAULT '0',"
               "`minute` INT(11) NOT NULL DEFAULT '0',"
               "`lundi` BOOLEAN NOT NULL DEFAULT '0',"
               "`mardi` BOOLEAN NOT NULL DEFAULT '0',"
               "`mercredi` BOOLEAN NOT NULL DEFAULT '0',"
               "`jeudi` BOOLEAN NOT NULL DEFAULT '0',"
               "`vendredi` BOOLEAN NOT NULL DEFAULT '0',"
               "`samedi` BOOLEAN NOT NULL DEFAULT '0',"
               "`dimanche` BOOLEAN NOT NULL DEFAULT '0',"
               "`date_modif` DATETIME NOT NULL DEFAULT NOW(),"
               "CONSTRAINT `fk_mnemos_horloge_ticks_horloge_id` FOREIGN KEY (`horloge_id`) REFERENCES `mnemos_HORLOGE` (`mnemo_horloge_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_REGISTRE` ("
               "`mnemo_registre_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL,"
               "`valeur` FLOAT NOT NULL DEFAULT '0',"
               "`unite` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`archivage` INT(11) NOT NULL DEFAULT '36000',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_registre_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_VISUEL` ("
               "`mnemo_visuel_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`forme` VARCHAR(80) NOT NULL DEFAULT 'unknown',"
               "`mode`  VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "`color` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'gray',"
               "`badge` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'none',"
               "`valeur` FLOAT NOT NULL DEFAULT 0,"
               "`cligno` BOOLEAN NOT NULL DEFAULT 0,"
               "`noshow` BOOLEAN NOT NULL DEFAULT 0,"
               "`disable` BOOLEAN NOT NULL DEFAULT 0,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL,"
               "`minimum`   FLOAT NOT NULL DEFAULT '0',"
               "`maximum`   FLOAT NOT NULL DEFAULT '100',"
               "`seuil_ntb` FLOAT NOT NULL DEFAULT '5',"
               "`seuil_nb`  FLOAT NOT NULL DEFAULT '10',"
               "`seuil_nh`  FLOAT NOT NULL DEFAULT '90',"
               "`seuil_nth` FLOAT NOT NULL DEFAULT '95',"
               "`nb_decimal` INT(11) NOT NULL DEFAULT '2',"
               "`input_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`input_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`rw` BOOLEAN NOT NULL DEFAULT 0,"
               "UNIQUE (`tech_id`, `acronyme`),"
               "CONSTRAINT `fk_mnemos_visuel_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*--------------------------------------------- Elements visuels -------------------------------------------------------------*/
/*    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `syns_liens` ("
               "`syn_lien_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`dls_id` INT(11) NOT NULL DEFAULT 0,"
               "`src_posx` INT(11) NOT NULL DEFAULT 0,"
               "`src_posy` INT(11) NOT NULL DEFAULT 0,"
               "`dst_posx` INT(11) NOT NULL DEFAULT 0,"
               "`dst_posy` INT(11) NOT NULL DEFAULT 0,"
               "`stroke` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'black',"
               "`stroke_dasharray` VARCHAR(32) COLLATE utf8_unicode_ci DEFAULT NULL,"
               "`stroke_width` INT(11) NOT NULL DEFAULT 1,"
               "`stroke_linecap` VARCHAR(32) COLLATE utf8_unicode_ci DEFAULT 'butt',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "FOREIGN KEY (`dls_id`) REFERENCES `dls` (`id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `syns_rectangles` ("
               "`syn_rect_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`dls_id` INT(11) NOT NULL DEFAULT 0,"
               "`posx` INT(11) NOT NULL DEFAULT 0,"
               "`posy` INT(11) NOT NULL DEFAULT 0,"
               "`width` INT(11) NOT NULL DEFAULT 10,"
               "`height` INT(11) NOT NULL DEFAULT 10,"
               "`rx` INT(11) NOT NULL DEFAULT 0,"
               "`ry` INT(11) NOT NULL DEFAULT 0,"
               "`stroke` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'black',"
               "`color` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'gray',"
               "`stroke_width` INT(11) NOT NULL DEFAULT 1,"
               "`stroke_dasharray` VARCHAR(32) COLLATE utf8_unicode_ci NULL,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "FOREIGN KEY (`dls_id`) REFERENCES `dls` (`id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `syns_camerasup` ("
               "`id` INT(11) NOT NULL AUTO_INCREMENT,"
               "`syn_id` INT(11) NOT NULL,"
               "`camera_src_id` INT(11) NOT NULL,"
               "`posx` INT(11) NOT NULL,"
               "`posy` INT(11) NOT NULL,"
               "PRIMARY KEY (`id`),"
               "FOREIGN KEY (`camera_src_id`) REFERENCES `cameras` (`id`) ON DELETE CASCADE ON UPDATE CASCADE,"
               "FOREIGN KEY (`syn_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;"*/

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `syns_motifs` ("
               "`syn_motif_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`mnemo_visuel_id` INT(11) NOT NULL,"
               "`dls_id` INT(11) NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`posx` INT(11) NOT NULL DEFAULT '0',"
               "`posy` INT(11) NOT NULL DEFAULT '0',"
               "`angle` INT(11) NOT NULL DEFAULT '0',"
               "`scale` FLOAT NOT NULL DEFAULT '1.0',"
               "`layer` INT(11) NOT NULL DEFAULT '0',"
               "`place` INT(11) NOT NULL DEFAULT '0',"
               "UNIQUE (`dls_id`, `mnemo_visuel_id`),"
               "CONSTRAINT `fk_syns_motifs_visuel_id` FOREIGN KEY (`mnemo_visuel_id`) REFERENCES `mnemos_VISUEL` (`mnemo_visuel_id`) ON DELETE CASCADE ON UPDATE CASCADE,"
               "CONSTRAINT `fk_syns_motifs_tech_id` FOREIGN KEY (`dls_id`) REFERENCES `dls` (`dls_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

/*------------------------------------------------------- Tableaux -----------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `tableau` ("
               "`tableau_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`titre` VARCHAR(128) UNIQUE NOT NULL,"
               "`syn_id` INT(11) NOT NULL,"
               "`mode` INT(11) NOT NULL DEFAULT 0,"
               "`periode` VARCHAR(64) NOT NULL DEFAULT 'BY_10_MINUTE_ON_3_DAYS',"
               "`period_lock` BOOLEAN NOT NULL DEFAULT '0',"
               "CONSTRAINT `fk_tableau_syn_id` FOREIGN KEY (`syn_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE = InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `tableau_map` ("
               "`tableau_map_id` INT(11) PRIMARY KEY AUTO_INCREMENT ,"
               "`tableau_id` INT(11) NOT NULL,"
               "`tech_id` VARCHAR(32) NOT NULL,"
               "`acronyme` VARCHAR(64) NOT NULL,"
               "`color` VARCHAR(16) NOT NULL DEFAULT 'blue',"
               "`multi` FLOAT NOT NULL DEFAULT 1,"
               "`offset` FLOAT NOT NULL DEFAULT 0,"
               "`methode` VARCHAR(24) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'AVG',"
               "CONSTRAINT `fk_tableau_map_tableau_id` FOREIGN KEY (`tableau_id`) REFERENCES `tableau` (`tableau_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ")ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

/*---------------------------------------------------------- Messages --------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `msgs` ("
               "`msg_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT '1',"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 1,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'No libelle',"
               "`typologie` INT(11) NOT NULL DEFAULT '0',"
               "`groupe` INT(11) NOT NULL DEFAULT '0',"
               "`rate_limit` INT(11) NOT NULL DEFAULT '1',"
               "`freeze` INT(11) NOT NULL DEFAULT '0',"
               "`notif_sms` INT(11) NOT NULL DEFAULT '-1',"
               "`notif_sms_by_dls` INT(11) NOT NULL DEFAULT '0',"
               "`notif_chat` INT(11) NOT NULL DEFAULT '-1',"
               "`notif_chat_by_dls` INT(11) NOT NULL DEFAULT '0',"
               "`audio_zone_name` VARCHAR(32) NOT NULL DEFAULT 'ZD_NONE',"
               "`audio_zone_by_dls` VARCHAR(32) NOT NULL DEFAULT '',"
               "`audio_libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`etat` BOOLEAN NOT NULL DEFAULT '0',"
               "`libelle_converted` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "UNIQUE(`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_msgs_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE,"
               "CONSTRAINT `fk_msgs_audio_zone_name` FOREIGN KEY (`audio_zone_name`) REFERENCES `agent_audio_zones` (`audio_zone_name`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000;");

    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `histo_msgs` ("
               "`histo_msg_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`syn_page` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`dls_shortname` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`typologie` INT(11) NOT NULL DEFAULT '0',"
               "`nom_ack` VARCHAR(97) COLLATE utf8_unicode_ci DEFAULT NULL,"
               "`date_create` DATETIME(2) NULL,"
               "`date_fixe` DATETIME(2) NULL,"
               "`date_fin` DATETIME(2) NULL,"
               "`libelle` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL,"
               "KEY (`date_create`), "
               "KEY (`date_fin`), "
               "FULLTEXT KEY `search_ftx` (`tech_id`,`acronyme`,`libelle`,`syn_page`,`dls_shortname`,`nom_ack`), "
               "UNIQUE (`date_create`,`tech_id`,`acronyme`) "
               ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000;");

/*-------------------------------------------------------- Audit log ---------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `audit_log` ("
               "`audit_log_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`username` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`access_level` INT(11) NOT NULL DEFAULT '0',"
               "`classe` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`message` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL,"
               "`date` DATETIME NOT NULL DEFAULT NOW(),"
               "KEY (`date`),"
               "KEY (`username`)"
               ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000;");

    DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `cleanup`("
                       "`cleanup_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`archive` BOOLEAN NOT NULL DEFAULT '1',"
                       "`requete` VARCHAR(256) NOT NULL"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );

    DB_Write ( domain,
                       "CREATE TABLE IF NOT EXISTS `cameras` ("
                       "`camera_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`name` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'NewCamera',"
                       "`access_level` INT(11) NOT NULL DEFAULT '0',"
                       "`enable` BOOLEAN NOT NULL DEFAULT '1',"
                       "UNIQUE KEY `uk_cameras_name` (`name`)"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `syn_cameras` ("
                       "`syn_camera_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`syn_id` INT(11) NOT NULL,"
                       "`camera_id` INT(11) NOT NULL,"
                       "UNIQUE KEY `uk_syn_cameras` (`syn_id`,`camera_id`),"
                       "CONSTRAINT `fk_syn_cameras_syn_id` FOREIGN KEY (`syn_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE,"
                       "CONSTRAINT `fk_syn_cameras_camera_id` FOREIGN KEY (`camera_id`) REFERENCES `cameras` (`camera_id`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci" );

    DOMAIN_create_histo_bit ( domain );

    DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `agent_dls` ("
                       "`agent_dls_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                       "`description` VARCHAR(128) NOT NULL DEFAULT 'D.L.S',"
                       "`enable` BOOLEAN NOT NULL DEFAULT 1,"
                       "`log_level` INT(11) NOT NULL DEFAULT 6,"
                       "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
                       "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
                       "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
                       "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
                       "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
                       "`agent_status` VARCHAR(128) NOT NULL DEFAULT 'waiting for agent start',"
                       "CONSTRAINT `fk_agent_dls_server_uuid` FOREIGN KEY (`server_uuid`) "
                       "REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );

    DOMAIN_normalize_keys ( domain );

    gint db_version = DOMAIN_DATABASE_VERSION;
    Json_add_int ( domain->config, "db_version", db_version );
    DB_Write ( DOMAIN_tree_get ("master"), "UPDATE domains SET db_version = %d WHERE domain_uuid='%s'", db_version, domain_uuid);
    Info ( __func__, "domain", domain->uuid, LOG_INFO, "Domain '%s' created with db_version=%d", domain_uuid, db_version );
  }
/******************************************************************************************************************************/
/* DOMAIN_update_domainDB: Met a jour la version de database du domaine                                                       */
/* Entrée: le domain                                                                                                          */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DOMAIN_update_domainDB ( struct DOMAIN *domain )
  { gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );
    gint db_version    = Json_get_int    ( domain->config, "db_version" );
    Info ( __func__, "domain", domain->uuid, LOG_INFO, "Domain '%s' updating from db_version %d to %d", domain_uuid, db_version, DOMAIN_DATABASE_VERSION );
    if (db_version<1)
     { DB_Write ( domain, "ALTER TABLE `agents` DROP `run_as`" );
       DB_Write ( domain, "ALTER TABLE `agents` ADD  `headless` BOOLEAN NOT NULL DEFAULT '1' AFTER `hostname`");
       DB_Write ( domain, "ALTER TABLE `agents` DROP `use_subdir`" );
     }

    if (db_version<4)
     { DB_Write ( domain, "ALTER TABLE `agents` CHANGE `hostname` `agent_hostname` VARCHAR(64) UNIQUE NOT NULL" ); }

    if (db_version<5)
     { DB_Write ( domain, "ALTER TABLE `smsg` DROP `nbr_sms`" ); }

    if (db_version<6)
     { DB_Write ( domain, "ALTER TABLE `dls` CHANGE `actif` `enable` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (db_version<7)
     { DB_Write ( domain, "ALTER TABLE `dls` ADD `codec` MEDIUMTEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT '/* Default ! */' AFTER `sourcecode`" ); }

    if (db_version<8)
     { DB_Write ( domain, "DROP TABLE `syns_visuels`" ); }

    if (db_version<9)
     { DB_Write ( domain, "ALTER TABLE `dls` ADD `compil_time` INT(11) NOT NULL DEFAULT '0' AFTER `compil_date`"); }

    if (db_version<11)
     { DB_Write ( domain, "ALTER TABLE `dls` ADD `error_count` INT(11) NOT NULL DEFAULT '0' AFTER `compil_status`");
       DB_Write ( domain, "ALTER TABLE `dls` ADD `warning_count` INT(11) NOT NULL DEFAULT '0' AFTER `error_count`");
     }

    if (db_version<12)
     { DB_Write ( domain, "ALTER TABLE `mnemos_DI` ADD `etat` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (db_version<13)
     { DB_Write ( domain, "ALTER TABLE `histo_msgs` ADD `dls_shortname` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL AFTER `acronyme`"); }

    if (db_version<14)
     { DB_Write ( domain, "ALTER TABLE `histo_msgs` ADD `syn_page` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL AFTER `acronyme`");
       DB_Write ( domain, "ALTER TABLE `histo_msgs` ADD `typologie` INT(11) NOT NULL DEFAULT '0' AFTER `dls_shortname`" );
     }

    if (db_version<15)
     { DB_Write ( domain, "ALTER TABLE `agents` ADD `branche` VARCHAR(32) NOT NULL DEFAULT 'none'" ); }

    if (db_version<16)
     { DB_Write ( domain, "ALTER TABLE `audit_log` ADD `classe` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL AFTER `username`" ); }

    if (db_version<17)
     { DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `ups`         ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `meteo`       ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `modbus`      ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `smsg`        ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `audio`       ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `radio`       ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `dmx`         ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `imsgs`       ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `gpiod`       ADD `last_comm` DATETIME NULL AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `phidget`     ADD `last_comm` DATETIME NULL AFTER `date_create`" );
     }

    if (db_version<18)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `syns_cadrans` ("
                          "`syn_cadran_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`dls_id` INT(11) NOT NULL DEFAULT 0,"
                          "`forme` VARCHAR(80) NOT NULL DEFAULT 'unknown',"
                          "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                          "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                          "`groupe` INT(11) NOT NULL DEFAULT '0',"
                          "`posx` INT(11) NOT NULL DEFAULT '0',"
                          "`posy` INT(11) NOT NULL DEFAULT '0',"
                          "`scale` FLOAT NOT NULL DEFAULT '1.0',"
                          "`minimum` FLOAT NOT NULL DEFAULT '0',"
                          "`maximum` FLOAT NOT NULL DEFAULT '100',"
                          "`seuil_ntb` FLOAT NOT NULL DEFAULT '5',"
                          "`seuil_nb` FLOAT NOT NULL DEFAULT '10',"
                          "`seuil_nh` FLOAT NOT NULL DEFAULT '90',"
                          "`seuil_nth` FLOAT NOT NULL DEFAULT '95',"
                          "`angle` INT(11) NOT NULL DEFAULT '0',"
                          "`nb_decimal` INT(11) NOT NULL DEFAULT '2',"
                          "UNIQUE (`dls_id`, `tech_id`, `acronyme`),"
                          "FOREIGN KEY (`dls_id`) REFERENCES `dls` (`dls_id`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
     }

    if (db_version<19)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `cligno` BOOLEAN NOT NULL DEFAULT 0 AFTER `color`" ); }

    if (db_version<20)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` DROP `access_level`" ); }

    if (db_version<21)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `disable` BOOLEAN NOT NULL DEFAULT 0 AFTER `cligno`" ); }

    if (db_version<22)
     { DB_Write ( domain, "ALTER TABLE `mappings` DROP `libelle`" ); }

    if (db_version<23)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `phidget_IO` ("
                       "`phidget_io_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`date_create` datetime NOT NULL DEFAULT NOW(),"
                       "`thread_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`thread_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`classe` VARCHAR(8) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`port` INT(11) NOT NULL,"
                       "`capteur` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`libelle` VARCHAR(128) NOT NULL DEFAULT '',"
                       "`intervalle` int(11) NOT NULL DEFAULT 5000,"
                       "UNIQUE (thread_tech_id, port),"
                       "FOREIGN KEY (`thread_tech_id`) REFERENCES `phidget` (`thread_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
       DB_Write ( domain, "DROP TABLE `phidget_DI`" );
       DB_Write ( domain, "DROP TABLE `phidget_DO`" );
       DB_Write ( domain, "DROP TABLE `phidget_AI`" );
       DB_Write ( domain, "DROP TABLE `phidget_AO`" );
     }

    if (db_version<24)
     { DB_Write ( domain, "ALTER TABLE `mappings` DROP `classe`" ); }

    if (db_version<25)
     { DB_Write ( domain, "ALTER TABLE `histo_msgs` ADD KEY (`tech_id`,`acronyme`)" ); }

    if (db_version<26)
     { DB_Write ( domain, "ALTER TABLE `mnemos_REGISTRE` CHANGE `archivage` `archivage` INT(11) NOT NULL DEFAULT 0" ); }

    if (db_version<27)
     { DB_Write ( domain, "ALTER TABLE `msgs` CHANGE `rate_limit` `rate_limit` INT(11) NOT NULL DEFAULT '1'");
       DB_Write ( domain, "CREATE TABLE duplicate_histo AS SELECT histo_msg_id FROM histo_msgs GROUP by date_create, tech_id, acronyme HAVING count(*) > 1; ");
       DB_Write ( domain, "DELETE histo_msgs FROM histo_msgs WHERE histo_msgs.histo_msg_id IN (SELECT * FROM duplicate_histo); ");
       DB_Write ( domain, "ALTER TABLE histo_msgs ADD UNIQUE (date_create, tech_id, acronyme); ");
       DB_Write ( domain, "DROP TABLE duplicate_histo; ");
    }

    if (db_version<28)
     { DB_Write ( domain, "ALTER TABLE syns_motifs ADD `layer` INT(11) NOT NULL DEFAULT '0'" );
       DB_Write ( domain, "ALTER TABLE syns_motifs REMOVE `groupe`" );
       DB_Write ( domain, "ALTER TABLE syns_motifs REMOVE `dialog`" );
       DB_Write ( domain, "ALTER TABLE syns_motifs REMOVE `gestion`" );
     }

    if (db_version<29)
     { DB_Write ( domain, "ALTER TABLE `mnemos_DO` ADD `mono` BOOLEAN NOT NULL DEFAULT '0' AFTER `etat`" ); }

    if (db_version<30)
     { DB_Write ( domain, "ALTER TABLE `agents` ADD `log_dls` BOOLEAN NOT NULL DEFAULT 0 AFTER `log_bus`" ); }

    if (db_version<31)
     { DB_Write ( domain, "ALTER TABLE `msgs` CHANGE `sms_notification` `txt_notification` INT(11) NOT NULL DEFAULT '0'" ); }

    if (db_version<32)
     { DB_Write ( domain, "UPDATE `dls` SET sourcecode=REPLACE(`sourcecode`, '=info', '=etat')" );
       DB_Write ( domain, "UPDATE `dls` SET sourcecode=REPLACE(`sourcecode`, '=attente', '=notification')" );
     }

    if (db_version<33)
     { DB_Write ( domain, "ALTER TABLE `dls` ADD `compil_user` VARCHAR(32) NOT NULL DEFAULT '' AFTER `compil_status`" ); }

    if (db_version<34)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `valeur` FLOAT NOT NULL DEFAULT 0 AFTER `color`" ); }

    if (db_version<35)
     { DB_Write ( domain, "ALTER TABLE `syns_motifs` ADD `place` INT(11) NOT NULL DEFAULT 0 AFTER `layer`" ); }

    if (db_version<36)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `dls_params` ("
                          "`dls_param_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                          "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
                          "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default_libelle',"
                          "UNIQUE (`tech_id`,`acronyme`),"
                          "FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
     }

    if (db_version<37)
     { DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD `flip` BOOLEAN NOT NULL DEFAULT 0 AFTER `libelle`" ); }

    if (db_version<38)
     { DB_Write ( domain, "ALTER TABLE `phidget_IO` ADD `archivage` INT(11) NOT NULL DEFAULT 0 AFTER `intervalle`" ); }

    if (db_version<39)
     { DB_Write ( domain, "ALTER TABLE `audio` ADD `volume` INT(11) NOT NULL DEFAULT '100' AFTER `device`" ); }

    if (db_version<40)
     { DB_Write ( domain,
                  "CREATE TABLE IF NOT EXISTS `shelly` ("
                  "`shelly_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                  "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                  "`last_comm` DATETIME NULL,"
                  "`agent_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
                  "`thread_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
                  "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My WAGO',"
                  "`enable` BOOLEAN NOT NULL DEFAULT '1',"
                  "`debug` BOOLEAN NOT NULL DEFAULT 0,"
                  "`string_id` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'My new shelly',"
                  "`hostname` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
                  "FOREIGN KEY (`agent_uuid`) REFERENCES `agents` (`agent_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                  ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
     }

    if (db_version<41)
     { DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` ADD `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `mnemos_CH` ADD `archivage` INT(11) NOT NULL DEFAULT '864000'" );
       DB_Write ( domain, "UPDATE modbus_AI  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE modbus_AI  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE modbus_AI  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE modbus_AI  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE modbus_AO  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE modbus_AO  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE modbus_AO  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE modbus_AO  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE modbus_DI  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE modbus_DI  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE modbus_DI  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE modbus_DI  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE modbus_DO  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE modbus_DO  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE modbus_DO  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE modbus_DO  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE phidget_IO SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE phidget_IO SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE phidget_IO SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE phidget_IO SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE mnemos_CH  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE mnemos_CH  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE mnemos_CH  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE mnemos_CH  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE mnemos_CI  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE mnemos_CI  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE mnemos_CI  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE mnemos_CI  SET archivage=864000 WHERE archivage=4" );
       DB_Write ( domain, "UPDATE mnemos_REGISTRE SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE mnemos_REGISTRE SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE mnemos_REGISTRE SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE mnemos_REGISTRE SET archivage=864000 WHERE archivage=4" );
     }

    if (db_version<42)
     { DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD `standard` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (db_version<43)
     { DB_Write ( domain, "UPDATE mnemos_AI  SET archivage=50     WHERE archivage=1" );
       DB_Write ( domain, "UPDATE mnemos_AI  SET archivage=600    WHERE archivage=2" );
       DB_Write ( domain, "UPDATE mnemos_AI  SET archivage=36000  WHERE archivage=3" );
       DB_Write ( domain, "UPDATE mnemos_AI  SET archivage=864000 WHERE archivage=4" );
     }

    if (db_version<44)
     { DB_Write ( domain, "CREATE TABLE `cleanup`("
                          "`cleanup_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`archive` BOOLEAN NOT NULL DEFAULT '1',"
                          "`requete` VARCHAR(256) NOT NULL"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000"
                );
     }

    if (db_version<45)
     { gint top = Global.Top;
       DB_Arch_Write ( domain, "CREATE TABLE `histo_bit`("
                               "`tech_id` VARCHAR(32) NOT NULL,"
                               "`acronyme` VARCHAR(64) NOT NULL,"
                               "`date_time` DATETIME(2) NOT NULL,"
                               "`valeur` FLOAT NOT NULL,"
                               " UNIQUE (tech_id, acronyme, date_time),"
                               " INDEX (tech_id, acronyme),"
                               " INDEX (tech_id),"
                               " INDEX (date_time)"
                               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci"
                               "  PARTITION BY HASH (YEARWEEK(`date_time`)) PARTITIONS 52;" );

       DB_Arch_Write ( domain, "CREATE TABLE `status`("
                               "`tech_id` VARCHAR(32) NOT NULL,"
                               "`acronyme` VARCHAR(64) NOT NULL,"
                               "`rows` INT(11) NOT NULL,"
                               "`last_update` DATETIME(2) NOT NULL"
                               ") ENGINE=ARIA DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci" );

       JsonNode *RootNode = Json_create();
       DB_Read ( domain, RootNode, "bits", "SELECT tech_id, acronyme FROM dictionnaire group by tech_id, acronyme " );
       GList *Requests = json_array_get_elements ( Json_get_array ( RootNode, "bits" ) );
       GList *requests = Requests;
       while(requests)
        { JsonNode *requete = requests->data;
          gchar *tech_id  = Json_get_string ( requete, "tech_id" );
          gchar *acronyme = Json_get_string ( requete, "acronyme" );
          DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='ALTER TABLE histo_bit_%s_%s ADD `tech_id` VARCHAR(32) NOT NULL FIRST'", tech_id, acronyme );
          DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='ALTER TABLE histo_bit_%s_%s ADD `acronyme` VARCHAR(64) NOT NULL AFTER `tech_id`'", tech_id, acronyme );
          DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='UPDATE histo_bit_%s_%s SET tech_id=\"%s\", acronyme=\"%s\"'", tech_id, acronyme, tech_id, acronyme );
          DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='INSERT INTO histo_bit (tech_id, acronyme, date_time, valeur) SELECT tech_id, acronyme, date_time, valeur FROM histo_bit_%s_%s'", tech_id, acronyme );
          requests = g_list_next(requests);
        }
       g_list_free(Requests);
       Json_unref ( RootNode );

       Info ( __func__, "domain", domain->uuid, LOG_NOTICE, "DATABASE Move Archive table in %f s", ( Global.Top - top ) / 10.0 );
     }

    if (db_version<46)
     { DB_Write ( domain, "ALTER TABLE `agents` ADD `heartbeat_time` DATETIME DEFAULT NOW() AFTER `install_time`" ); }

    if (db_version<47)
     { DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `meteo`       CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `shelly`      CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `modbus`      CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `smsg`        CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `audio`       CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `radio`       CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `imsgs`       CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `gpiod`       CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `ups`         CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `dmx`         CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
       DB_Write ( domain, "ALTER TABLE `phidget`     CHANGE `last_comm` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW()" );
     }

    if (db_version<48)
     { DB_Write ( domain, "DROP TABLE `syns_cadrans`" ); }

    if (db_version<49)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `minimum`   FLOAT NOT NULL DEFAULT '0'" );
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `maximum`   FLOAT NOT NULL DEFAULT '100'");
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `seuil_ntb` FLOAT NOT NULL DEFAULT '5'");
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `seuil_nb`  FLOAT NOT NULL DEFAULT '10'");
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `seuil_nh`  FLOAT NOT NULL DEFAULT '90'");
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `seuil_nth` FLOAT NOT NULL DEFAULT '95'");
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `nb_decimal` INT(11) NOT NULL DEFAULT '2'");
     }

    if (db_version<50)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` CHANGE `nb_decimal` `decimal` INT(11) NOT NULL DEFAULT '2'"); }

    if (db_version<51)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `input_tech_id`  VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `input_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `rafraich`" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `larg`" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `haut`" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `dialog`" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `gestion`" );
       DB_Write ( domain, "ALTER TABLE `syns_motifs` DROP `groupe`" );
       DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` CHANGE `decimal` `nb_decimal` INT(11) NOT NULL DEFAULT '2'");
     }

    if (db_version<52)
     { DB_Arch_Write ( domain, "ALTER TABLE `status` ADD `date_create` DATETIME(2) NOT NULL DEFAULT NOW() AFTER `rows`" ); }

    if (db_version<53)
     { DB_Write ( domain, "ALTER TABLE `syns_motifs` ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `dls_id`" ); }

    if (db_version<54)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " ); }

    if (db_version<55)
     { DB_Write ( domain, "ALTER TABLE `mnemos_BI`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_MONO`     ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_CI`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_CH`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_DI`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_DO`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_AI`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_AO`       ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_HORLOGE`  ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_REGISTRE` ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_WATCHDOG` ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `mnemos_TEMPO`    ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
       DB_Write ( domain, "ALTER TABLE `msgs`            ADD `used` BOOLEAN NOT NULL DEFAULT 1 AFTER `acronyme` " );
     }

    if (db_version<56)
     { DB_Write ( domain, "ALTER TABLE `dls` DROP `debug`" ); }

    if (db_version<57)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `noshow` BOOLEAN NOT NULL DEFAULT 0 AFTER `cligno`" ); }

    if (db_version<58)
     { DB_Write ( domain, "CREATE TABLE `dls_packages` ("
                          "`dls_package_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`name` VARCHAR(128) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                          "`description` VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                          "`sourcecode` MEDIUMTEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT '/* Default ! */'"
                          ") ENGINE=INNODB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");
     }

    if (db_version<59)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `audio_zones` ("
                          "`audio_zone_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` datetime NOT NULL DEFAULT NOW(),"
                          "`audio_zone` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                          "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT'"
                          ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
       DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `audio_map` ("
                          "`audio_map_id` int(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` datetime NOT NULL DEFAULT NOW(),"
                          "`audio_zone_id` int(11) NOT NULL,"
                          "`agent_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
                          "FOREIGN KEY (`audio_zone_id`) REFERENCES `audio_zones` (`audio_zone_id`) ON DELETE CASCADE ON UPDATE CASCADE,"
                          "FOREIGN KEY (`agent_uuid`) REFERENCES `agents` (`agent_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );
     }

    if (db_version<60)
     { DB_Write ( domain, "ALTER TABLE `dls_params` CHANGE `libelle` `valeur` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default value'" );
       DB_Write ( domain, "ALTER TABLE `dls_params` ADD `libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default libelle'" );
     }

    if (db_version<61)
     { DB_Write ( domain, "ALTER TABLE `msgs` CHANGE `txt_notification` `notif_sms` INT(11) NOT NULL DEFAULT '-1'" );
       DB_Write ( domain, "ALTER TABLE `msgs` ADD `notif_sms_by_dls` INT(11) NOT NULL DEFAULT '0' AFTER `notif_sms`" );
       DB_Write ( domain, "UPDATE `msgs` SET notif_sms = -1 WHERE notif_sms = 0" );
       DB_Write ( domain, "UPDATE `msgs` SET notif_sms = 2 WHERE notif_sms = 3" );
       DB_Write ( domain, "ALTER TABLE `msgs` ADD `notif_chat` INT(11) NOT NULL DEFAULT '-1' AFTER `notif_sms_by_dls`" );
       DB_Write ( domain, "ALTER TABLE `msgs` ADD `notif_chat_by_dls` INT(11) NOT NULL DEFAULT '1' AFTER `notif_chat`" );
       DB_Write ( domain, "ALTER TABLE `msgs` DROP `groupe`" );
       DB_Write ( domain, "ALTER TABLE `mnemos_AI` CHANGE `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `mnemos_AO` CHANGE `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `mnemos_REGISTRE` CHANGE `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` CHANGE `archivage` INT(11) NOT NULL DEFAULT '36000'" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` CHANGE `archivage` INT(11) NOT NULL DEFAULT '36000'" );
     }

    if (db_version<62)
     { DB_Write ( domain, "ALTER TABLE `mnemos_CI` DROP `multi`" ); }

    if (db_version<63)
     { DB_Write ( domain, "ALTER TABLE `tableau` ADD `mode` INT(11) NOT NULL DEFAULT 0" ); }

    if (db_version<64)
     { DB_Write ( domain, "ALTER TABLE `tableau_map` ADD `multi` FLOAT NOT NULL DEFAULT 1" );
       DB_Write ( domain, "ALTER TABLE `tableau_map` ADD `offset` FLOAT NOT NULL DEFAULT 0" );
     }

    if (db_version<65)
     { DB_Write ( domain, "UPDATE `mnemos_CH` SET valeur = valeur * 10.0" ); }

    if (db_version<66)
     { DB_Write ( domain, "INSERT INTO cleanup SET archive = 0, "
                  "requete='ALTER TABLE `histo_msgs` ADD FULLTEXT INDEX `search_ftx` (tech_id, acronyme, libelle, syn_page, dls_shortname, nom_ack)'" );
     }

    if (db_version<67)
     { DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSA_DEFAUT` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSA_DEFAUT_FIXE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSA_ALARME` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSA_ALARME_FIXE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSB_ALERTE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSB_ALERTE_FIXE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSB_VEILLE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSP_DANGER` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSP_DANGER_FIXE` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSP_DERANGEMENT` BOOLEAN NOT NULL DEFAULT '0'");
       DB_Write ( domain, "ALTER TABLE `syns` ADD `MEMSSP_DERANGEMENT_FIXE` BOOLEAN NOT NULL DEFAULT '0'");
     }

    if (db_version<68)
     { DB_Write ( domain, "ALTER TABLE `tableau_map` ADD `methode` VARCHAR(24) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'AVG' AFTER `offset`" ); }

    if (db_version<69)
     { DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `meteo`       ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `shelly`      ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `modbus`      ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `smsg`        ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `audio`       ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `radio`       ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `imsgs`       ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `gpiod`       ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `ups`         ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `dmx`         ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget`     ADD `mqtt_connected` BOOLEAN NOT NULL DEFAULT '0' AFTER `heartbeat_time`" );
     }

    if (db_version<70)
     { DB_Write ( domain, "ALTER TABLE `msgs` CHANGE `audio_profil` `audio_zone_name` VARCHAR(32) NOT NULL DEFAULT 'DEFAULT'" );
       DB_Write ( domain, "ALTER TABLE `audio_zones` CHANGE `name` `audio_zone_name` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL");
       DB_Write ( domain, "ALTER TABLE `audio_zones` ADD UNIQUE `audio_zone_name` (`audio_zone_name`)" );
       DB_Write ( domain, "UPDATE `msgs` SET `audio_zone_name`='ZD_NONE'" );
       DB_Write ( domain, "ALTER TABLE `msgs` ADD CONSTRAINT fk_audio_zone_name FOREIGN KEY (`audio_zone_name`) REFERENCES `audio_zones` (`name`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE audio_map RENAME TO audio_zone_map" );
       DB_Write ( domain, "ALTER TABLE audio_zone_map CHANGE `audio_map_id` `audio_zone_map_id` INT(11)" );
       DB_Write ( domain, "ALTER TABLE audio_zone_map DROP `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE audio_zone_map ADD `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE audio_zone_map ADD CONSTRAINT fk_audio_zone_map_agent_tech_id FOREIGN KEY (`agent_tech_id`) REFERENCES `audio` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE audio_zone_map ADD UNIQUE `uk_audio_zone_id_agent_tech_id` (`audio_zone_id`, `agent_tech_id` )" );
     }

    if (db_version<71)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `badge` VARCHAR(16) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'none' AFTER `color`" ); }

    if (db_version<72)
     { DB_Write ( domain, "ALTER TABLE `mnemos_VISUEL` ADD `rw` BOOLEAN NOT NULL DEFAULT 0" ); }

    if (db_version<73)
     { DB_Arch_Write ( domain, "CREATE TABLE `histo_bit_new` ("
                               "`tech_id` VARCHAR(32) NOT NULL,"
                               "`acronyme` VARCHAR(64) NOT NULL,"
                               "`date_time` DATETIME(2) NOT NULL,"
                               "`valeur` FLOAT NOT NULL,"
                               "UNIQUE idx_unique (tech_id, acronyme, date_time),"
                               "INDEX idx_tech_id_acronyme (tech_id, acronyme),"
                               "INDEX idx_tech_id (tech_id),"
                               "INDEX idx_date_time (date_time)"
                               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci "
                               "PARTITION BY RANGE (TO_DAYS(`date_time`)) ("
                               "PARTITION p_old    VALUES LESS THAN (TO_DAYS('2024-01-01')),"
                               "PARTITION p_202401 VALUES LESS THAN (TO_DAYS('2024-02-01')),"
                               "PARTITION p_202402 VALUES LESS THAN (TO_DAYS('2024-03-01')),"
                               "PARTITION p_202403 VALUES LESS THAN (TO_DAYS('2024-04-01')),"
                               "PARTITION p_202404 VALUES LESS THAN (TO_DAYS('2024-05-01')),"
                               "PARTITION p_202405 VALUES LESS THAN (TO_DAYS('2024-06-01')),"
                               "PARTITION p_202406 VALUES LESS THAN (TO_DAYS('2024-07-01')),"
                               "PARTITION p_202407 VALUES LESS THAN (TO_DAYS('2024-08-01')),"
                               "PARTITION p_202408 VALUES LESS THAN (TO_DAYS('2024-09-01')),"
                               "PARTITION p_202409 VALUES LESS THAN (TO_DAYS('2024-10-01')),"
                               "PARTITION p_202410 VALUES LESS THAN (TO_DAYS('2024-11-01')),"
                               "PARTITION p_202411 VALUES LESS THAN (TO_DAYS('2024-12-01')),"
                               "PARTITION p_202412 VALUES LESS THAN (TO_DAYS('2025-01-01')),"
                               "PARTITION p_202501 VALUES LESS THAN (TO_DAYS('2025-02-01')),"
                               "PARTITION p_202502 VALUES LESS THAN (TO_DAYS('2025-03-01')),"
                               "PARTITION p_202503 VALUES LESS THAN (TO_DAYS('2025-04-01')),"
                               "PARTITION p_202504 VALUES LESS THAN (TO_DAYS('2025-05-01')),"
                               "PARTITION p_202505 VALUES LESS THAN (TO_DAYS('2025-06-01')),"
                               "PARTITION p_202506 VALUES LESS THAN (TO_DAYS('2025-07-01')),"
                               "PARTITION p_202507 VALUES LESS THAN (TO_DAYS('2025-08-01')),"
                               "PARTITION p_202508 VALUES LESS THAN (TO_DAYS('2025-09-01')),"
                               "PARTITION p_202509 VALUES LESS THAN (TO_DAYS('2025-10-01')),"
                               "PARTITION p_202510 VALUES LESS THAN (TO_DAYS('2025-11-01')),"
                               "PARTITION p_new    VALUES LESS THAN MAXVALUE)" );
       DB_Arch_Write ( domain, "RENAME TABLE `histo_bit` TO `histo_bit_old`, `histo_bit_new` TO `histo_bit`" );
       gint cpt_annee, cpt_partition;
       for (cpt_annee = 2014; cpt_annee<=2023; cpt_annee++)
        { DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, "
                             "requete='CREATE TABLE IF NOT EXISTS histo_bit_%d LIKE histo_bit_old'", cpt_annee );
          for (cpt_partition=0; cpt_partition<52; cpt_partition++)
           { DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, "
                                "requete='INSERT INTO histo_bit_%d "
                                "SELECT * FROM histo_bit_old PARTITION(p%d) WHERE YEAR(`date_time`)=%d '",
                                cpt_annee, cpt_partition, cpt_annee  );
             DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, "
                                "requete='DELETE FROM histo_bit_old PARTITION(p%d) WHERE YEAR(`date_time`)=%d '",
                                cpt_partition, cpt_annee );
           }
        }
       for (cpt_annee = 2024; cpt_annee<=2025; cpt_annee++)
        { for (cpt_partition=0; cpt_partition<=52; cpt_partition++)
           { DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, "
                                "requete='INSERT INTO histo_bit SELECT * FROM `histo_bit_old` PARTITION(p%d) "
                                "WHERE YEAR(`date_time`)=%d '",
                                cpt_partition, cpt_annee );
           }
        }
       DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='DROP TABLE histo_bit_old'" );
     }

    if (db_version<74)
     { DB_Arch_Write ( domain, "DROP TABLE `status`" ); }

    if (db_version<75)
     { DB_Write ( domain, "ALTER TABLE `tableau` ADD `periode` VARCHAR(64) NOT NULL DEFAULT 'HOUR' AFTER `mode`" ); }

    if (db_version<76)
     { DB_Write ( domain, "ALTER TABLE `msgs` ADD `freeze` INT(11) NOT NULL DEFAULT '0' AFTER `rate_limit`" ); }

    if (db_version<77)
     { DB_Write ( domain, "ALTER TABLE `msgs` ADD `groupe` INT(11) NOT NULL DEFAULT '0' AFTER `typologie`" ); }

    if (db_version<78)
     { DB_Write ( domain, "ALTER TABLE `tableau` CHANGE `periode` `periode` VARCHAR(64) NOT NULL DEFAULT 'BY_10_MINUTE_ON_3_DAYS'" );
       DB_Write ( domain, "UPDATE `tableau` SET periode='BY_MINUTE' WHERE periode='MIN'" );
       DB_Write ( domain, "UPDATE `tableau` SET periode='BY_HOUR'   WHERE periode='HOUR'" );
       DB_Write ( domain, "UPDATE `tableau` SET periode='BY_DAY'    WHERE periode='DAY'" );
       DB_Write ( domain, "UPDATE `tableau` SET periode='BY_WEEK'   WHERE periode='WEEK'" );
       DB_Write ( domain, "UPDATE `tableau` SET periode='BY_MONTH'  WHERE periode='MONTH'" );
     }

    if (db_version<79)
     { DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` "
                               "ADD `date_time_year`  INT GENERATED ALWAYS AS ( YEAR(`date_time`)   ) STORED AFTER `date_time`, "
                               "ADD `date_time_month` INT GENERATED ALWAYS AS ( MONTH(`date_time`)  ) STORED AFTER `date_time_year`, "
                               "ADD `date_time_week`  INT GENERATED ALWAYS AS ( WEEK(`date_time`, 1)) STORED AFTER `date_time_month`, "
                               "ADD `date_time_day`   INT GENERATED ALWAYS AS ( DAY(`date_time`)    ) STORED AFTER `date_time_week`,"
                               "ADD `date_time_hour`  INT GENERATED ALWAYS AS ( HOUR(`date_time`)   ) STORED AFTER `date_time_day`,"
                               "ADD `date_time_min`   INT GENERATED ALWAYS AS ( MINUTE(`date_time`) ) STORED AFTER `date_time_hour`" );
     }

    if (db_version<80)
     { DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_year` ");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_month`");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_week` ");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_day`  ");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_hour` ");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` DROP INDEX `idx_date_time_min`  ");
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` ADD INDEX `idx_group_by` (`tech_id`, `acronyme`, `date_time_year`, `date_time_month`, `date_time_day`, `date_time_hour`, `date_time_min`) " );
       DB_Arch_Write ( domain, "ALTER TABLE `histo_bit` ADD INDEX `idx_group_by_week` (`tech_id`, `acronyme`, `date_time_year`, `date_time_week`) " );
     }

    if (db_version<81)
     { DB_Write ( domain, "ALTER TABLE `tableau` ADD `period_lock` BOOLEAN NOT NULL DEFAULT '0' AFTER `periode`" ); }

    if (db_version<82)
     { DB_Write ( domain, "ALTER TABLE `dls` CHANGE `compil_user` `compil_user` VARCHAR(64) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD `borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD `ed` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `borne`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` ADD `borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` ADD `ed` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `borne`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` ADD `borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` ADD `ed` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `borne`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` ADD `borne` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` ADD `ed` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `borne`" );
     }

    if (db_version<83)
     { DB_Write ( domain, "ALTER TABLE `syns` ADD `place` INT(11) NOT NULL DEFAULT 0 AFTER `page`" ); }

    if (db_version<84)
     { DB_Write ( domain, "ALTER TABLE `msgs` ADD `audio_zone_by_dls` VARCHAR(32) NOT NULL DEFAULT '' AFTER `audio_zone_name`" ); }

    if (db_version<85)
     { DB_Write ( domain, "UPDATE `syns` SET `place` = `syn_id`" ); }

    if (db_version<86)
     { DB_Write ( domain, "UPDATE `syns` SET `page`='HOME' WHERE syn_id=1" ); }

    if (db_version<87)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `cameras` ("
                          "`camera_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`name` VARCHAR(128) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
                          "`url` VARCHAR(128) NOT NULL DEFAULT '',"
                          "`access_level` INT(11) NOT NULL DEFAULT '0'"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );
     }

    if (db_version<88)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `syn_cameras` ("
                          "`syn_camera_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`syn_id` INT(11) NOT NULL,"
                          "`camera_id` INT(11) NOT NULL,"
                          "UNIQUE KEY `uk_syn_cameras` (`syn_id`,`camera_id`),"
                          "CONSTRAINT `fk_syn_cameras_syn_id` FOREIGN KEY (`syn_id`) REFERENCES `syns` (`syn_id`) ON DELETE CASCADE ON UPDATE CASCADE,"
                          "CONSTRAINT `fk_syn_cameras_camera_id` FOREIGN KEY (`camera_id`) REFERENCES `cameras` (`camera_id`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci" );
     }

    if (db_version<89)
     { DB_Write ( domain, "ALTER TABLE `audit_log` ADD `access_level` INT(11) NOT NULL DEFAULT 0 AFTER `classe`" ); }

    if (db_version<90)
     { DB_Write ( domain, "ALTER TABLE `mnemos_CI` ADD `deletable` BOOLEAN NOT NULL DEFAULT '1' AFTER `mnemo_ci_id`" ); }

    if (db_version<91)
     { DB_Write ( domain, "ALTER TABLE `cameras` ADD `enable` BOOLEAN NOT NULL DEFAULT '1' AFTER `access_level`" ); }

    if (db_version<92)
     { DB_Write ( domain, "INSERT IGNORE INTO `syns` (`syn_id`, `parent_id`, `libelle`, `page`, `image`, `access_level`) VALUES (2, 1, 'Système', 'SYSTEM', 'syn_parametres.png', 5)" ); }

    if (db_version<93)
     { DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `debug` `log_level` INT(11) NOT NULL DEFAULT 6" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` DROP FOREIGN KEY `fk_phidget_io_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` DROP FOREIGN KEY `phidget_IO_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` ADD CONSTRAINT `fk_phidget_io_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `phidget` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
     }

    if (db_version<94)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `server` ("
                          "`server_uuid` VARCHAR(37) PRIMARY KEY NOT NULL,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`agent_tech_id` VARCHAR(64) NOT NULL,"
                          "`description` VARCHAR(128) NOT NULL DEFAULT '',"
                          "`start_time` DATETIME DEFAULT NOW(),"
                          "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
                          "`heartbeat_time` DATETIME DEFAULT NOW(),"
                          "`is_master` BOOLEAN NOT NULL DEFAULT 0,"
                          "`headless` BOOLEAN NOT NULL DEFAULT '1'"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci;" );

        DB_Write ( domain, "INSERT IGNORE INTO `server` "
                          "(`server_uuid`, `date_create`, `agent_tech_id`, `headless`, `is_master`, "
                          " `description`, `heartbeat_time`, `start_time`, `version`) "
                          "SELECT `agent_uuid` AS `server_uuid`, `install_time` AS `date_create`, `agent_hostname` AS `agent_tech_id`, "
                          "       `headless`, `is_master`, `description`, `heartbeat_time`, `start_time`, `version` "
                          "FROM `agents`" );

       DB_Write ( domain, "ALTER TABLE `phidget` DROP FOREIGN KEY `fk_phidget_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `phidget` DROP FOREIGN KEY `phidget_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `phidget` ADD `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `phidget_id`" );
       DB_Write ( domain, "UPDATE `phidget` SET `server_uuid` = `agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `phidget` DROP `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `phidget` ADD `start_time` DATETIME DEFAULT NOW() AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget` ADD `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `start_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `date_create` `date_create` DATETIME NOT NULL DEFAULT NOW() AFTER `server_uuid`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `agent_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '' AFTER `date_create`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `description` `description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `agent_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `log_level` `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `description`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `enable` `enable` BOOLEAN NOT NULL DEFAULT '1' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `start_time` `start_time` DATETIME DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `start_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `version`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `mqtt_connected` `mqtt_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `hostname` `hostname` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '' AFTER `mqtt_connected`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `password` `password` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `hostname`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `serial` `serial` INT(11) UNIQUE NOT NULL DEFAULT '0' AFTER `password`" );
       DB_Write ( domain, "ALTER TABLE `phidget` ADD CONSTRAINT `fk_phidget_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );
     }

    if (db_version<95)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `log_facilities` ("
                          "`log_facility_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`log_facility` VARCHAR(64) COLLATE utf8_unicode_ci UNIQUE NOT NULL"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci AUTO_INCREMENT=10000;" );

       DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `agent_log_facilities` ("
                          "`agent_log_facility_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`agent_tech_id` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
                          "`log_facility` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
                          "UNIQUE (`agent_tech_id`, `log_facility`),"
                          "CONSTRAINT `fk_agent_log_facilities_log_facility` FOREIGN KEY (`log_facility`) REFERENCES `log_facilities` (`log_facility`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE utf8_unicode_ci AUTO_INCREMENT=10000;" );

       DB_Write ( domain, "INSERT IGNORE INTO `log_facilities` (`log_facility`) VALUES "
                          "('api_config'),('http'),('json'),('local_config'),('log'),"
                          "('mnemo'),('mqtt'),('mqtt_api'),('mqtt_local')" );
     }

    if (db_version<96)
     { DB_Write ( domain, "ALTER TABLE `server` CHANGE `agent_tech_id` `server_hostname` VARCHAR(64) NOT NULL" ); }

    if (db_version<97)
     { DB_Write ( domain, "ALTER TABLE `server` DROP COLUMN `log_level`" );
       DB_Write ( domain, "ALTER TABLE `server` DROP COLUMN `enable`" );
       DB_Write ( domain, "ALTER TABLE `server` DROP COLUMN `mqtt_connected`" );
     }

    if (db_version<98)
     { DB_Write ( domain, "RENAME TABLE `server` TO `servers`" );
     }

    if (db_version<99)
     { DB_Write ( domain, "ALTER TABLE `phidget_IO` ADD `unite` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`" );
     }

    if (db_version<100)
     { DB_Write ( domain, "ALTER TABLE `phidget` ADD COLUMN IF NOT EXISTS `agent_status` "
                "VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `mqtt_connected`" );
     }

    if (db_version<101)
     { DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `server_uuid` "
                "VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `shelly_id`" );
       DB_Write ( domain, "UPDATE `shelly` SET `server_uuid` = `agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `shelly` CHANGE `server_uuid` `server_uuid` "
                          "VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );

       DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `agent_tech_id` "
                "VARCHAR(32) COLLATE utf8_unicode_ci NULL AFTER `date_create`" );
       DB_Write ( domain, "UPDATE `shelly` SET `agent_tech_id` = `thread_tech_id` WHERE `agent_tech_id` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `shelly` CHANGE `agent_tech_id` `agent_tech_id` "
                          "VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );

       DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "UPDATE `shelly` SET `log_level` = 6" );
       DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `agent_status` "
                          "VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `mqtt_connected`" );

       DB_Write ( domain, "ALTER TABLE `shelly` DROP FOREIGN KEY `fk_shelly_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `shelly` DROP FOREIGN KEY `shelly_ibfk_1`" );

       DB_Write ( domain, "ALTER TABLE `shelly` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `shelly` DROP COLUMN `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `shelly` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `shelly` ADD CONSTRAINT `fk_shelly_server_uuid` "
                          "FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );
     }

    if (db_version<102)
     { DB_Write ( domain, "DROP VIEW IF EXISTS `threads`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `teleinfoedf_id`" );
       DB_Write ( domain, "UPDATE `teleinfoedf` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` DROP FOREIGN KEY `teleinfoedf_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` DROP FOREIGN KEY `fk_teleinfoedf_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD CONSTRAINT `fk_teleinfoedf_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `ups` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `ups_id`" );
       DB_Write ( domain, "UPDATE `ups` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `ups` DROP FOREIGN KEY `ups_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `ups` DROP FOREIGN KEY `fk_ups_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `ups` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `ups` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `ups` ADD CONSTRAINT `fk_ups_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `meteo` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `meteo_id`" );
       DB_Write ( domain, "UPDATE `meteo` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `meteo` DROP FOREIGN KEY `meteo_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `meteo` DROP FOREIGN KEY `fk_meteo_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `meteo` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `meteo` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `meteo` ADD CONSTRAINT `fk_meteo_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `modbus` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `modbus_id`" );
       DB_Write ( domain, "UPDATE `modbus` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `modbus` DROP FOREIGN KEY `modbus_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `modbus` DROP FOREIGN KEY `fk_modbus_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `modbus` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `modbus` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `modbus` ADD CONSTRAINT `fk_modbus_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `smsg` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `smsg_id`" );
       DB_Write ( domain, "UPDATE `smsg` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `smsg` DROP FOREIGN KEY `smsg_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `smsg` DROP FOREIGN KEY `fk_smsg_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `smsg` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `smsg` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `smsg` ADD CONSTRAINT `fk_smsg_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `audio` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `audio_id`" );
       DB_Write ( domain, "UPDATE `audio` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `audio` DROP FOREIGN KEY `audio_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `audio` DROP FOREIGN KEY `fk_audio_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `audio` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `audio` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `audio` ADD CONSTRAINT `fk_audio_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `radio` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `radio_id`" );
       DB_Write ( domain, "UPDATE `radio` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `radio` DROP FOREIGN KEY `radio_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `radio` DROP FOREIGN KEY `fk_radio_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `radio` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `radio` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `radio` ADD CONSTRAINT `fk_radio_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `dmx` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `dmx_id`" );
       DB_Write ( domain, "UPDATE `dmx` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `dmx` DROP FOREIGN KEY `dmx_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `dmx` DROP FOREIGN KEY `fk_dmx_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `dmx` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `dmx` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `dmx` ADD CONSTRAINT `fk_dmx_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `imsgs` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `imsgs_id`" );
       DB_Write ( domain, "UPDATE `imsgs` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `imsgs` DROP FOREIGN KEY `imsgs_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` DROP FOREIGN KEY `fk_imsgs_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `imsgs` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` ADD CONSTRAINT `fk_imsgs_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "ALTER TABLE `gpiod` ADD COLUMN IF NOT EXISTS `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NULL AFTER `gpiod_id`" );
       DB_Write ( domain, "UPDATE `gpiod` SET `server_uuid`=`agent_uuid` WHERE `server_uuid` IS NULL" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP FOREIGN KEY `gpiod_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP FOREIGN KEY `fk_gpiod_agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP INDEX `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` CHANGE `server_uuid` `server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP COLUMN `agent_uuid`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` ADD UNIQUE `uk_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
       DB_Write ( domain, "ALTER TABLE `gpiod` ADD CONSTRAINT `fk_gpiod_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `servers` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );

       DB_Write ( domain, "DROP TABLE IF EXISTS `agents`" );
     }

    if (db_version<103)
     { DB_Write ( domain, "ALTER TABLE `modbus_DI` DROP FOREIGN KEY `modbus_DI_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` DROP FOREIGN KEY `fk_modbus_di_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` DROP CONSTRAINT `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` DROP CONSTRAINT `thread_tech_id_2`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` DROP FOREIGN KEY `modbus_DO_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` DROP FOREIGN KEY `fk_modbus_do_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` DROP CONSTRAINT `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` DROP CONSTRAINT `thread_tech_id_2`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` DROP FOREIGN KEY `modbus_AI_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` DROP FOREIGN KEY `fk_modbus_ai_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` DROP CONSTRAINT `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` DROP CONSTRAINT `thread_tech_id_2`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` DROP FOREIGN KEY `modbus_AO_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` DROP FOREIGN KEY `fk_modbus_ao_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` DROP CONSTRAINT `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` DROP CONSTRAINT `thread_tech_id_2`" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` DROP FOREIGN KEY `audio_zone_map_ibfk_2`" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` DROP FOREIGN KEY `fk_audio_zone_map_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO` DROP FOREIGN KEY `gpiod_IO_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO` DROP FOREIGN KEY `fk_gpiod_io_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` DROP INDEX `uk_audio_zone_id_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP INDEX `uk_server_uuid_thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `mappings` DROP INDEX `thread_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `mappings` DROP INDEX `thread_tech_id_2`" );
       DB_Write ( domain, "ALTER TABLE `mappings` CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `mappings` CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `mappings` ADD UNIQUE `uk_mappings_agent_tech_id_agent_acronyme` (`agent_tech_id`,`agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `mappings` ADD UNIQUE `uk_mappings_agent_tech_id_agent_acronyme_tech_id_acronyme` (`agent_tech_id`,`agent_acronyme`,`tech_id`,`acronyme`)" );

       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `ups`        CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `meteo`      CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus`     CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `smsg`       CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `audio`      CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL" );
       DB_Write ( domain, "ALTER TABLE `radio`      CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `dmx`        CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `imsgs`      CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `gpiod`      CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO`   CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO`   CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI`  CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI`  CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO`  CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO`  CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI`  CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI`  CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO`  CHANGE `thread_tech_id` `agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO`  CHANGE `thread_acronyme` `agent_acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD CONSTRAINT `fk_modbus_di_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `modbus_DI` ADD CONSTRAINT `uk_modbus_di_agent_tech_id_acronyme` UNIQUE (`agent_tech_id`, `agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` ADD CONSTRAINT `fk_modbus_do_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO` ADD CONSTRAINT `uk_modbus_do_agent_tech_id_acronyme` UNIQUE (`agent_tech_id`, `agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` ADD CONSTRAINT `fk_modbus_ai_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI` ADD CONSTRAINT `uk_modbus_ai_agent_tech_id_acronyme` UNIQUE (`agent_tech_id`, `agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` ADD CONSTRAINT `fk_modbus_ao_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `modbus` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO` ADD CONSTRAINT `uk_modbus_ao_agent_tech_id_acronyme` UNIQUE (`agent_tech_id`, `agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` ADD CONSTRAINT `fk_audio_zone_map_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `audio` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO` ADD CONSTRAINT `fk_gpiod_io_agent_tech_id` FOREIGN KEY (`agent_tech_id`) REFERENCES `gpiod` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `audio_zone_map` ADD UNIQUE `uk_audio_zone_id_agent_tech_id` (`audio_zone_id`, `agent_tech_id`)" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO` ADD UNIQUE `uk_gpiod_io_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`)" );
       DB_Write ( domain, "ALTER TABLE `gpiod` ADD UNIQUE `uk_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
     }

    if (db_version<104)
     { DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `ups` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `ups` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `ups` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `meteo` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `meteo` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `meteo` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `modbus` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `modbus` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `modbus` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `smsg` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `smsg` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `smsg` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `audio` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `audio` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `audio` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `imsgs` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` DROP COLUMN `debug`" );

       DB_Write ( domain, "ALTER TABLE `gpiod` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP COLUMN `debug`" );
     }

    if (db_version<105)
     { DB_Write ( domain, "ALTER TABLE `servers` ADD COLUMN IF NOT EXISTS `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `description`" );
       DB_Write ( domain, "ALTER TABLE `servers` ADD COLUMN IF NOT EXISTS `mqtt_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `servers` ADD COLUMN IF NOT EXISTS `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `mqtt_connected`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `log_level` `log_level` INT(11) NOT NULL DEFAULT 6 AFTER `description`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `mqtt_connected` `mqtt_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `agent_status` `agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start' AFTER `mqtt_connected`" );
     }

    if (db_version<106)
     { DB_Write ( domain, "ALTER TABLE `servers` CHANGE `server_hostname` `agent_tech_id` VARCHAR(64) NOT NULL" );
     }

    if (db_version<107)
     { DB_Write ( domain, "ALTER TABLE `servers` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `shelly` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `log_level`" );
       DB_Write ( domain, "ALTER TABLE `shelly` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `modbus` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `modbus` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `modbus` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `audio` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `audio` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `audio` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `imsgs` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `smsg` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `smsg` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `smsg` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `ups` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `ups` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `ups` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `meteo` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `meteo` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `meteo` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `gpiod` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );

       DB_Write ( domain, "ALTER TABLE `phidget` ADD COLUMN IF NOT EXISTS `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `start_time` `start_time` DATETIME NOT NULL DEFAULT NOW() AFTER `enable`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `heartbeat_time` `heartbeat_time` DATETIME NOT NULL DEFAULT NOW() AFTER `start_time`" );
     }

    if (db_version<108)
     { DB_Write ( domain, "ALTER TABLE `servers` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `servers` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `shelly` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `shelly` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `modbus` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `modbus` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `audio` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `audio` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `imsgs` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `smsg` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `smsg` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `ups` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `ups` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `teleinfoedf` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `meteo` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `meteo` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `gpiod` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );

       DB_Write ( domain, "ALTER TABLE `phidget` ADD COLUMN IF NOT EXISTS `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget` CHANGE `version` `version` VARCHAR(32) NOT NULL DEFAULT 'none' AFTER `heartbeat_time`" );
     }

    if (db_version<110)
     { DB_Write ( domain, "RENAME TABLE `servers` TO `server`" );
     }

    if (db_version<111)
     { DB_Write ( domain, "ALTER TABLE `server`      CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `teleinfoedf` CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `shelly`      CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `modbus`      CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `audio`       CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `imsgs`       CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `smsg`        CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `ups`         CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `meteo`       CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `gpiod`       CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
       DB_Write ( domain, "ALTER TABLE `phidget`     CHANGE `mqtt_connected` `mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0 AFTER `heartbeat_time`" );
     }

    if (db_version<114)
     { DB_Write ( domain, "ALTER TABLE `server` ADD UNIQUE KEY IF NOT EXISTS `uk_server_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
                                            /* Ajout avant suppression: fk_gpiod_server_uuid exige un index sur server_uuid */
       DB_Write ( domain, "ALTER TABLE `gpiod` ADD UNIQUE KEY IF NOT EXISTS `uk_gpiod_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP INDEX IF EXISTS `uk_server_uuid_agent_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `gpiod` DROP INDEX IF EXISTS `server_uuid`" );
     }

    if (db_version<115)
     { DB_Write ( domain, "ALTER TABLE `server` DROP COLUMN IF EXISTS `headless`" ); }

    if (db_version<116)
     { DB_Write ( domain, "ALTER TABLE `modbus` DROP COLUMN IF EXISTS `max_request_par_sec`" ); }

    if (db_version<117)
     { DB_Write ( domain, "ALTER TABLE `modbus_DI`  CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_DO`  CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AI`  CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `modbus_AO`  CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `phidget_IO` CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       DB_Write ( domain, "ALTER TABLE `gpiod_IO`   CHANGE `libelle` `description` VARCHAR(128) NOT NULL DEFAULT ''" );
       const gchar *tables[] = { "mnemos_DI", "mnemos_DO", "mnemos_AI", "mnemos_AO", "mnemos_CI", "mnemos_WATCHDOG", "mnemos_HORLOGE" };
       for (guint i=0; i<G_N_ELEMENTS(tables); i++)
        { DB_Write ( domain, "ALTER TABLE `%s` ADD `agent_description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `libelle`", tables[i] );
          DB_Write ( domain, "UPDATE `%s` SET agent_description=libelle WHERE deletable=0", tables[i] );
        }
     }

    if (db_version<118)
     { DB_Write ( domain, "ALTER TABLE `smsg`  DROP FOREIGN KEY `fk_smsg_server_uuid`" );
       DB_Write ( domain, "ALTER TABLE `imsgs` DROP FOREIGN KEY `fk_imsgs_server_uuid`" );
       DB_Write ( domain, "RENAME TABLE `smsg` TO `sms`, `imsgs` TO `imsg`" );
       DB_Write ( domain, "ALTER TABLE `sms`  CHANGE `smsg_id`  `sms_id`  INT(11) NOT NULL AUTO_INCREMENT" );
       DB_Write ( domain, "ALTER TABLE `imsg` CHANGE `imsgs_id` `imsg_id` INT(11) NOT NULL AUTO_INCREMENT" );
       DB_Write ( domain, "ALTER TABLE `sms`  ADD CONSTRAINT `fk_sms_server_uuid`  FOREIGN KEY (`server_uuid`) REFERENCES `server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `imsg` ADD CONSTRAINT `fk_imsg_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "UPDATE `dls` SET package='Agent_sms' WHERE package='Agent_smsg'" );
       DB_Write ( domain, "UPDATE `dls` SET package='Agent_imsg' WHERE package='Agent_imsgs'" );
     }

    if (db_version<119)
     { DB_Write ( domain, "ALTER TABLE `cameras` ADD UNIQUE KEY IF NOT EXISTS `uk_cameras_name` (`name`)" ); }

    if (db_version<120)
     { DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `agent_dls` ("
                          "`agent_dls_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                          "`description` VARCHAR(128) NOT NULL DEFAULT 'D.L.S',"
                          "`enable` BOOLEAN NOT NULL DEFAULT 1,"
                          "`log_level` INT(11) NOT NULL DEFAULT 6,"
                          "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
                          "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
                          "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
                          "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
                          "`agent_status` VARCHAR(128) NOT NULL DEFAULT 'waiting for agent start',"
                          "CONSTRAINT `fk_agent_dls_server_uuid` FOREIGN KEY (`server_uuid`) "
                          "REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );
     }

    if (db_version<121)
     { const gchar *tables[] = { "server", "teleinfoedf", "ups", "meteo", "modbus", "modbus_DI", "modbus_DO", "modbus_AI", "modbus_AO",
                                 "shelly", "sms", "audio", "audio_zones", "audio_zone_map", "radio", "dmx", "imsg",
                                 "gpiod", "gpiod_IO", "phidget", "phidget_IO" };
       for (guint i=0; i<G_N_ELEMENTS(tables); i++)
        { DB_Write ( domain, "RENAME TABLE IF EXISTS `%s` TO `agent_%s`", tables[i], tables[i] ); }

                                       /* MariaDB ne sait pas renommer une FK: drop des FK, puis des index, puis recréation */
       const gchar *server_fk[] = { "teleinfoedf", "ups", "meteo", "modbus", "shelly", "sms", "audio", "radio", "dmx", "imsg", "gpiod", "phidget" };
       for (guint i=0; i<G_N_ELEMENTS(server_fk); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` DROP FOREIGN KEY IF EXISTS `fk_%s_server_uuid`", server_fk[i], server_fk[i] ); }

       const gchar *io_tables[] = { "modbus_DI", "modbus_DO", "modbus_AI", "modbus_AO", "gpiod_IO", "phidget_IO" };
       const gchar *io_names[]  = { "modbus_di", "modbus_do", "modbus_ai", "modbus_ao", "gpiod_io", "phidget_io" };
       for (guint i=0; i<G_N_ELEMENTS(io_tables); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` DROP FOREIGN KEY IF EXISTS `fk_%s_agent_tech_id`", io_tables[i], io_names[i] ); }

       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP FOREIGN KEY IF EXISTS `fk_audio_zone_map_audio_zone_id`" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP FOREIGN KEY IF EXISTS `agent_audio_zone_map_ibfk_1`" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP FOREIGN KEY IF EXISTS `fk_audio_zone_map_agent_tech_id`" );

                                                                         /* Index créés implicitement par les anciennes FK */
       for (guint i=0; i<G_N_ELEMENTS(server_fk); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` DROP INDEX IF EXISTS `fk_%s_server_uuid`", server_fk[i], server_fk[i] ); }
       DB_Write ( domain, "ALTER TABLE `agent_sms`  DROP INDEX IF EXISTS `fk_smsg_server_uuid`" );
       DB_Write ( domain, "ALTER TABLE `agent_imsg` DROP INDEX IF EXISTS `fk_imsgs_server_uuid`" );
       for (guint i=0; i<G_N_ELEMENTS(io_tables); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` DROP INDEX IF EXISTS `fk_%s_agent_tech_id`", io_tables[i], io_names[i] ); }
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP INDEX IF EXISTS `fk_audio_zone_map_audio_zone_id`" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP INDEX IF EXISTS `fk_audio_zone_map_agent_tech_id`" );

       DB_Write ( domain, "ALTER TABLE `agent_server` DROP INDEX IF EXISTS `uk_server_server_uuid_agent_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `agent_server` ADD UNIQUE KEY IF NOT EXISTS `uk_agent_server_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
       DB_Write ( domain, "ALTER TABLE `agent_gpiod` DROP INDEX IF EXISTS `uk_gpiod_server_uuid_agent_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `agent_gpiod` ADD UNIQUE KEY IF NOT EXISTS `uk_agent_gpiod_server_uuid_agent_tech_id` (`server_uuid`, `agent_tech_id`)" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` DROP INDEX IF EXISTS `uk_audio_zone_id_agent_tech_id`" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` ADD UNIQUE KEY IF NOT EXISTS `uk_agent_audio_zone_map_audio_zone_id_agent_tech_id` (`audio_zone_id`, `agent_tech_id`)" );
       for (guint i=0; i<G_N_ELEMENTS(io_tables)-1; i++)                                                   /* Sauf phidget_IO */
        { DB_Write ( domain, "ALTER TABLE `agent_%s` DROP INDEX IF EXISTS `uk_%s_agent_tech_id_agent_acronyme`", io_tables[i], io_names[i] );
          DB_Write ( domain, "ALTER TABLE `agent_%s` DROP INDEX IF EXISTS `uk_%s_agent_tech_id_acronyme`", io_tables[i], io_names[i] );
          DB_Write ( domain, "ALTER TABLE `agent_%s` ADD UNIQUE KEY IF NOT EXISTS `uk_agent_%s_agent_tech_id_agent_acronyme` (`agent_tech_id`, `agent_acronyme`)",
                     io_tables[i], io_names[i] );
        }

       for (guint i=0; i<G_N_ELEMENTS(server_fk); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` ADD CONSTRAINT `fk_agent_%s_server_uuid` FOREIGN KEY IF NOT EXISTS (`server_uuid`) "
                             "REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE", server_fk[i], server_fk[i] );
        }
       const gchar *io_parents[] = { "modbus", "modbus", "modbus", "modbus", "gpiod", "phidget" };
       for (guint i=0; i<G_N_ELEMENTS(io_tables); i++)
        { DB_Write ( domain, "ALTER TABLE `agent_%s` ADD CONSTRAINT `fk_agent_%s_agent_tech_id` FOREIGN KEY IF NOT EXISTS (`agent_tech_id`) "
                             "REFERENCES `agent_%s` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE", io_tables[i], io_names[i], io_parents[i] );
        }
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` ADD CONSTRAINT `fk_agent_audio_zone_map_audio_zone_id` FOREIGN KEY IF NOT EXISTS (`audio_zone_id`) "
                          "REFERENCES `agent_audio_zones` (`audio_zone_id`) ON DELETE CASCADE ON UPDATE CASCADE" );
       DB_Write ( domain, "ALTER TABLE `agent_audio_zone_map` ADD CONSTRAINT `fk_agent_audio_zone_map_agent_tech_id` FOREIGN KEY IF NOT EXISTS (`agent_tech_id`) "
                          "REFERENCES `agent_audio` (`agent_tech_id`) ON DELETE CASCADE ON UPDATE CASCADE" );

                                                          /* En v120, la FK vers agent_server échouait sur base non renommée */
       DB_Write ( domain, "CREATE TABLE IF NOT EXISTS `agent_dls` ("
                          "`agent_dls_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                          "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
                          "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                          "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                          "`description` VARCHAR(128) NOT NULL DEFAULT 'D.L.S',"
                          "`enable` BOOLEAN NOT NULL DEFAULT 1,"
                          "`log_level` INT(11) NOT NULL DEFAULT 6,"
                          "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
                          "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
                          "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
                          "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
                          "`agent_status` VARCHAR(128) NOT NULL DEFAULT 'waiting for agent start',"
                          "CONSTRAINT `fk_agent_dls_server_uuid` FOREIGN KEY (`server_uuid`) "
                          "REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" );
     }

    if (db_version<122)
     { DOMAIN_normalize_keys ( domain ); }

    if (db_version<123)
     { if (!DB_Write ( domain, "ALTER TABLE `agent_imsg` "
                   "CHANGE COLUMN IF EXISTS `jabberid` `jabber_id` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT', "
                   "CHANGE COLUMN IF EXISTS `password` `jabber_password` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'DEFAULT'" ))
      { return; }
     }
    if (db_version<124)
     { if (!DB_Write ( domain, "DELETE FROM `agent_log_facilities`" )) return;
       if (!DB_Write ( domain, "ALTER TABLE `agent_log_facilities` DROP FOREIGN KEY `fk_agent_log_facilities_log_facility`" )) return;
       if (!DB_Write ( domain, "ALTER TABLE `agent_log_facilities` CHANGE COLUMN `log_facility` `log_facility_id` INT(11) NOT NULL, "
                               "ADD CONSTRAINT `fk_agent_log_facilities_log_facility_id` FOREIGN KEY (`log_facility_id`) "
                               "REFERENCES `log_facilities` (`log_facility_id`) ON DELETE CASCADE ON UPDATE CASCADE" )) return;
       if (!DOMAIN_seed_log_facilities ( domain )) return;
     }
    if (db_version<125)
     { if (!DB_Write ( domain, "ALTER TABLE `agent_modbus_DO` CHANGE COLUMN IF EXISTS `ed` `sd` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" )) return;
       if (!DB_Write ( domain, "ALTER TABLE `agent_modbus_AI` CHANGE COLUMN IF EXISTS `ed` `ea` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" )) return;
       if (!DB_Write ( domain, "ALTER TABLE `agent_modbus_AO` CHANGE COLUMN IF EXISTS `ed` `sa` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" )) return;
     }
    if (db_version<126)                                     /* Les domaines créés après la v66 n'avaient pas l'index */
     { if (!DB_Write ( domain, "ALTER TABLE `histo_msgs` ADD FULLTEXT INDEX IF NOT EXISTS `search_ftx` "
                               "(`tech_id`,`acronyme`,`libelle`,`syn_page`,`dls_shortname`,`nom_ack`)" )) return;
     }
    if (db_version<127)                                          /* Etat de vie publié par les agents sur le topic STATUS */
     { const gchar *tables[] = { "server", "teleinfoedf", "ups", "meteo", "modbus", "shelly", "sms", "audio",
                                 "radio", "dmx", "imsg", "gpiod", "phidget", "dls" };
       for (guint i=0; i<G_N_ELEMENTS(tables); i++)
        { if (!DB_Write ( domain, "ALTER TABLE `agent_%s` ADD COLUMN IF NOT EXISTS `agent_alive` BOOLEAN NOT NULL DEFAULT 0 "
                                  "AFTER `heartbeat_time`", tables[i] )) return;
        }
     }
    if (db_version<128)                          /* Décompte restant des watchdogs, pour restauration au reload des plugins */
     { if (!DB_Write ( domain, "ALTER TABLE `mnemos_WATCHDOG` ADD COLUMN IF NOT EXISTS `restant` INT(11) NOT NULL DEFAULT 0" )) return;
       if (!DB_Write ( domain, "ALTER TABLE `msgs` ADD COLUMN IF NOT EXISTS `libelle_converted` "
                               "VARCHAR(256) COLLATE utf8_unicode_ci NOT NULL DEFAULT '' AFTER `etat`" )) return;
     }
    if (db_version<129 && !DOMAIN_create_histo_bit ( domain ))
     { Info ( __func__, "domain", domain->uuid, LOG_ERR, "Unable to create histo_bit; database version remains %d", db_version );
       return;
     }
    if (db_version<130)
     { if (!DB_Write ( domain, "ALTER TABLE `mnemos_REGISTRE` "
                               "DROP COLUMN IF EXISTS `map_question_vocale`, "
                               "DROP COLUMN IF EXISTS `map_reponse_vocale`" )) return;
     }
    if (db_version<131)                                  /* Mémoire du front montant des watchdogs, pour restauration */
     { if (!DB_Write ( domain, "ALTER TABLE `mnemos_WATCHDOG` ADD COLUMN IF NOT EXISTS `etat` BOOLEAN NOT NULL DEFAULT 0 "
                               "AFTER `restant`" )) return;
     }
    if (db_version<132)
     { if (!DB_Write ( domain, "ALTER TABLE `dls` DROP COLUMN IF EXISTS `compil_status`" )) return;
     }
    if (db_version<133)
     { if (!DB_Write ( domain, "ALTER TABLE `dls` CHANGE COLUMN IF EXISTS `errorlog` `error_log` "
                               "TEXT COLLATE utf8_unicode_ci NOT NULL DEFAULT 'No Error'" )) return;
     }
    if (db_version<134)
     { if (!DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `mnemos_TRIGGER` ("
               "`mnemo_trigger_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`deletable` BOOLEAN NOT NULL DEFAULT 1,"
               "`tech_id` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
               "`acronyme` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
               "`used` BOOLEAN NOT NULL DEFAULT 0,"
               "`libelle` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'default',"
               "UNIQUE (`tech_id`,`acronyme`),"
               "CONSTRAINT `fk_mnemos_trigger_tech_id` FOREIGN KEY (`tech_id`) REFERENCES `dls` (`tech_id`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" )) return;
     }
    if (db_version<135)
     { if (!DB_Write ( domain, "ALTER TABLE `dls` ADD COLUMN IF NOT EXISTS `running_status` "
                               "VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'never started' AFTER `enable`" )) return;
     }
    if (db_version<136)
     { if (!DB_Write ( domain,
               "CREATE TABLE IF NOT EXISTS `agent_assistant` ("
               "`assistant_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
               "`server_uuid` VARCHAR(37) COLLATE utf8_unicode_ci NOT NULL,"
               "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
               "`mqtt_local_connected` BOOLEAN NOT NULL DEFAULT 0,"
               "`agent_tech_id` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL DEFAULT '',"
               "`description` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
               "`enable` BOOLEAN NOT NULL DEFAULT 1,"
               "`start_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`heartbeat_time` DATETIME NOT NULL DEFAULT NOW(),"
               "`agent_alive` BOOLEAN NOT NULL DEFAULT 0,"
               "`version` VARCHAR(32) NOT NULL DEFAULT 'none',"
               "`log_level` INT(11) NOT NULL DEFAULT 6,"
               "`agent_status` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL DEFAULT 'waiting for agent start',"
               "CONSTRAINT `fk_agent_assistant_server_uuid` FOREIGN KEY (`server_uuid`) REFERENCES `agent_server` (`server_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
               ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000" )) return;
       if (!DOMAIN_seed_log_facilities ( domain )) return;
     }
    if (db_version<137)                              /* Les SYS:TOP_* deviennent des TRIGGER déclarés par le package Agent_dls */
     { if (!DB_Write ( domain, "DELETE FROM mnemos_MONO WHERE tech_id='SYS' AND acronyme IN "
                               "('TOP_5HZ','TOP_2HZ','TOP_1SEC','TOP_5SEC','TOP_10SEC','TOP_1MIN')" )) return;
       DB_Cache_invalidate ( domain );
     }
    if (db_version<138)                        /* Les SYS:TOP_ALERTE_* deviennent des TRIGGER déclarés par le package Agent_dls */
     { if (!DB_Write ( domain, "DELETE FROM mnemos_DI WHERE tech_id='SYS' AND acronyme IN ('TOP_ALERTE_1','TOP_ALERTE_2')" )) return;
       DB_Cache_invalidate ( domain );
     }
    if (db_version<139)
     { if (!DB_Write ( domain, "ALTER TABLE mnemos_TRIGGER ADD COLUMN IF NOT EXISTS map_sms "
                               "VARCHAR(64) COLLATE utf8_unicode_ci NULL DEFAULT NULL" )) return;
       if (!DB_Write ( domain, "UPDATE mnemos_TRIGGER t INNER JOIN mappings m "
                               "ON m.tech_id=t.tech_id AND m.acronyme=t.acronyme "
                               "SET t.map_sms=UPPER(TRIM(m.agent_acronyme)) "
                               "WHERE m.agent_tech_id='_COMMAND_TEXT' AND (t.map_sms IS NULL OR t.map_sms='')" )) return;
       DB_Cache_invalidate ( domain );
     }
/*---------------------------------------------------------- Views -----------------------------------------------------------*/
    DB_Write ( domain,
               "CREATE OR REPLACE VIEW agents AS "
               "SELECT server_uuid, 'server'      AS agent_classe, agent_tech_id, TRUE AS enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_server UNION "
               "SELECT server_uuid, 'shelly'      AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_shelly  UNION "
               "SELECT server_uuid, 'modbus'      AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_modbus  UNION "
               "SELECT server_uuid, 'assistant'   AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_assistant UNION "
               "SELECT server_uuid, 'audio'       AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_audio  UNION "
               "SELECT server_uuid, 'imsg'        AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_imsg  UNION "
               "SELECT server_uuid, 'sms'         AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_sms  UNION "
               "SELECT server_uuid, 'ups'         AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_ups  UNION "
               "SELECT server_uuid, 'teleinfoedf' AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_teleinfoedf  UNION "
               "SELECT server_uuid, 'meteo'       AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_meteo  UNION "
               "SELECT server_uuid, 'gpiod'       AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_gpiod  UNION "
               "SELECT server_uuid, 'phidget'     AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_phidget UNION "
               "SELECT server_uuid, 'dls'         AS agent_classe, agent_tech_id, enable, log_level, description, mqtt_local_connected, start_time, version, heartbeat_time, agent_alive, agent_status FROM agent_dls "
             );

    DB_Write ( domain,
               "CREATE OR REPLACE VIEW dictionnaire (id, classe, tech_id, acronyme, libelle, unite, deletable) AS "
               "SELECT dls_id,            'DLS',        tech_id, shortname, name,    'none',          1         FROM dls             UNION "
               "SELECT syn_id,            'SYNOPTIQUE', page,    NULL,      libelle, 'none',          1         FROM syns            UNION "
               "SELECT mnemo_ai_id,       'AI',         tech_id, acronyme,  libelle, unite,           deletable FROM mnemos_AI       UNION "
               "SELECT mnemo_di_id,       'DI',         tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_DI       UNION "
               "SELECT mnemo_trigger_id,  'TRIGGER',    tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_TRIGGER  UNION "
               "SELECT mnemo_do_id,       'DO',         tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_DO       UNION "
               "SELECT mnemo_ao_id,       'AO',         tech_id, acronyme,  libelle, unite,           deletable FROM mnemos_AO       UNION "
               "SELECT mnemo_bi_id,       'BI',         tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_BI       UNION "
               "SELECT mnemo_mono_id,     'MONO',       tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_MONO     UNION "
               "SELECT mnemo_ch_id,       'CH',         tech_id, acronyme,  libelle, '1/10 secondes', 1         FROM mnemos_CH       UNION "
               "SELECT mnemo_ci_id,       'CI',         tech_id, acronyme,  libelle, unite,           deletable FROM mnemos_CI       UNION "
               "SELECT mnemo_horloge_id,  'HORLOGE',    tech_id, acronyme,  libelle, 'boolean',       deletable FROM mnemos_HORLOGE  UNION "
               "SELECT mnemo_tempo_id,    'TEMPO',      tech_id, acronyme,  libelle, 'boolean',       1         FROM mnemos_TEMPO    UNION "
               "SELECT mnemo_registre_id, 'REGISTRE',   tech_id, acronyme,  libelle, unite,           1         FROM mnemos_REGISTRE UNION "
               "SELECT mnemo_visuel_id,   'VISUEL',     tech_id, acronyme,  libelle, 'none',          1         FROM mnemos_VISUEL   UNION "
               "SELECT mnemo_watchdog_id, 'WATCHDOG',   tech_id, acronyme,  libelle, '1/10 secondes', deletable FROM mnemos_WATCHDOG UNION "
               "SELECT msg_id,            'MESSAGE',    tech_id, acronyme,  libelle, 'none',          deletable FROM msgs "
             );

    DB_Write ( domain,
               "CREATE OR REPLACE VIEW domain_status AS SELECT "
               "(SELECT COUNT(*) FROM syns) AS nbr_syns, "
               "(SELECT COUNT(*) FROM syns_motifs) AS nbr_syns_motifs, "
               "(SELECT COUNT(*) FROM dls) AS nbr_dls, "
               "(SELECT COUNT(*) FROM dls WHERE error_count>0) AS nbr_dls_error, "
               "(SELECT COUNT(*) FROM mnemos_DI) AS nbr_dls_di, "
               "(SELECT COUNT(*) FROM mnemos_DO) AS nbr_dls_do, "
               "(SELECT COUNT(*) FROM mnemos_AI) AS nbr_dls_ai, "
               "(SELECT COUNT(*) FROM mnemos_AO) AS nbr_dls_ao, "
               "(SELECT COUNT(*) FROM mnemos_BI) AS nbr_dls_bi, "
               "(SELECT COUNT(*) FROM mnemos_MONO) AS nbr_dls_mono, "
               "(SELECT SUM(dls.nbr_ligne) FROM dls) AS nbr_dls_lignes, "
               "(SELECT SUM(dls.compil_time) FROM dls) AS dls_compil_time, "
               "(SELECT COUNT(*) FROM cleanup) AS nbr_cleanup, "
               "(SELECT COUNT(*) FROM agent_server) AS nbr_servers, "
               "(SELECT COUNT(*) FROM agents) AS nbr_agents, "
               "(SELECT COUNT(*) FROM msgs) AS nbr_dls_msgs, "
               "(SELECT COUNT(*) FROM histo_msgs) AS nbr_histo_msgs, "
               "(SELECT COUNT(*) FROM cameras) AS nbr_cameras, "
               "(SELECT COUNT(*) FROM audit_log) AS nbr_audit_log" );

/*-------------------------------------------------------- Opérational -------------------------------------------------------*/
                                                 /* Bit de domaine, non archivés par le master mais par l'API, tous les jours */
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_LIGNE_DLS",    "Nombre de lignes D.L.S", "lignes", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_MOTIFS",       "Nombre de motifs total", "motifs", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_HOT_ARCHIVES", "Nombre d'archives chaudes", "archives", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_COLD_ARCHIVES","Nombre d'archives froides", "archives", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_SERVERS",      "Nombre de serveurs", "serveurs", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_AGENTS",       "Nombre d'agents", "agents", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_CLEANUP",      "Nombre d'enregistrements dans la table cleanup", "enreg", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS",          "Nombre de D.L.S", "dls", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_ERROR",    "Nombre de D.L.S en erreur", "dls", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_DI",       "Nombre de DI", "DI", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_DO",       "Nombre de DO", "DO", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_AI",       "Nombre de AI", "AI", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_AO",       "Nombre de AO", "AO", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "NBR_DLS_MSGS",     "Nombre de Messages", "msgs", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "DLS_COMPIL_TIME",  "Temps de compilation total", "1/10 s", ARCHIVE_NONE );
    Mnemo_auto_create_AI_from_agent ( domain, "SYS", "ARCH_MAX_FRAG",    "Taux de fragmentation maximum des archives", "%", ARCHIVE_NONE );

    db_version = DOMAIN_DATABASE_VERSION;
    Json_add_int ( domain->config, "db_version", db_version );
    DB_Write ( DOMAIN_tree_get("master"), "UPDATE domains SET db_version=%d WHERE domain_uuid ='%s'", db_version, domain_uuid );
  }
/******************************************************************************************************************************/
/* DOMAIN_tree_get: Recherche la structure domaine en fonction du nom de l'uuid                                               */
/* Entrée: UUID                                                                                                               */
/* Sortie: struct DOMAIN, or NULL si erreur                                                                                   */
/******************************************************************************************************************************/
 struct DOMAIN *DOMAIN_tree_get ( gchar *domain_uuid )
  { if (!domain_uuid) return(NULL);
    g_rw_lock_reader_lock ( &Global.domaines_lock );
    struct DOMAIN *domain = Global.domaines ? g_tree_lookup ( Global.domaines, domain_uuid ) : NULL;
    g_rw_lock_reader_unlock ( &Global.domaines_lock );
    return(domain);
  }
/******************************************************************************************************************************/
/* DOMAIN_get_count: Renvoie le nombre de domaines chargés en mémoire                                                         */
/* Entrée: néant                                                                                                              */
/* Sortie: le nombre de domaines, 0 si l'arbre n'est pas initialisé                                                           */
/******************************************************************************************************************************/
 gint DOMAIN_get_count ( void )
  { g_rw_lock_reader_lock ( &Global.domaines_lock );
    gint nbr_domains = Global.domaines ? g_tree_nnodes ( Global.domaines ) : 0;
    g_rw_lock_reader_unlock ( &Global.domaines_lock );
    return(nbr_domains);
  }
/******************************************************************************************************************************/
/* DOMAIN_foreach: Parcourt tous les domaines sous verrou de lecture                                                          */
/* Entrée: callback GTree et données utilisateur                                                                              */
/* Sortie: néant                                                                                                              */
/* Warning: le callback ne doit pas prendre le verrou en écriture (DOMAIN_Load_one, DOMAIN_Unload_all): interblocage          */
/******************************************************************************************************************************/
 void DOMAIN_foreach ( GTraverseFunc callback, gpointer user_data )
  { g_rw_lock_reader_lock ( &Global.domaines_lock );
    if (Global.domaines) g_tree_foreach ( Global.domaines, callback, user_data );
    g_rw_lock_reader_unlock ( &Global.domaines_lock );
  }
/******************************************************************************************************************************/
/* DOMAIN_Load_one: Charge un domaine en mémoire depuis la base de données                                                    */
/* Entrée: Le domaine, sous la forme d'un JSON dans un tableau                                                                */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_Load_one ( JsonNode *domaine_config )
  {
    if (!domaine_config)
     { Info ( __func__, "domain", "master", LOG_ERR, "No Config. Loading Failed" ); return; }

    gchar *domain_uuid = Json_get_string ( domaine_config, "domain_uuid" );
    if (!domain_uuid)
     { Info ( __func__, "domain", "master", LOG_ERR, "No domain_uuid. Loading Failed" ); return; }

    Info ( __func__, "domain", domain_uuid, LOG_INFO, "Loading '%s' domain", domain_uuid );

    struct DOMAIN *domain = g_try_malloc0 ( sizeof(struct DOMAIN) );
    if (!domain)
     { Info ( __func__, "domain", domain_uuid, LOG_ALERT, "Memory Error. Loading Failed" ); return; }

    g_rw_lock_init ( &domain->Visuels_sync );
    g_mutex_init ( &domain->database_cleanup_mutex );
    g_cond_init ( &domain->database_cleanup_cond );

    domain->config = json_node_ref ( domaine_config );
    domain->uuid = g_strdup ( domain_uuid );
    Dls_monitor_init ( domain );

    gboolean db_pool_ready = DB_Pool_init ( domain );                      /* Activation de la connexion a la base de données */
    if (!db_pool_ready)
     { Info ( __func__, "domain", domain->uuid, LOG_ERR,
              "DB Connect failed. Domain loaded but DB Query will failed until restart" );
     }
    if (!DB_Arch_Pool_init ( domain ))
     { Info ( __func__, "domain", domain->uuid, LOG_ERR,
              "DB Arch Connect failed. Archive queries will fail until restart" );
     }
    if (db_pool_ready && strcasecmp ( domain_uuid, "master" ) )             /* si pas dans master -> domain normal */
     {
       if (Json_get_int ( domain->config, "db_version" )==0)
        { DOMAIN_create_domainDB ( domain );                                                           /* Création du domaine */ }
       DOMAIN_update_domainDB ( domain );
       VISUEL_Load_all ( domain );
       DB_Write ( DOMAIN_tree_get("master"), "GRANT SELECT ON TABLE master.icons TO '%s'@'%%'", domain_uuid );
       DB_Write ( DOMAIN_tree_get("master"), "GRANT SELECT ON TABLE master.icons_modes TO '%s'@'%%'", domain_uuid );
     }

    g_rw_lock_writer_lock ( &Global.domaines_lock );
    g_tree_insert ( Global.domaines, domain_uuid, domain );
    g_rw_lock_writer_unlock ( &Global.domaines_lock );
    Info ( __func__, "domain", domain->uuid, LOG_NOTICE, "Domain '%s' Loaded", domain_uuid );
  }
/******************************************************************************************************************************/
/* DOMAIN_Load_one_by_array: Charge un domaine en mémoire depuis la base de données                                           */
/* Entrée: Le domaine, sous la forme d'un JSON dans un tableau                                                                */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DOMAIN_Load_one_by_array ( JsonArray *array, guint index_, JsonNode *domaine_config, gpointer user_data )
  { DOMAIN_Load_one ( domaine_config ); }

/******************************************************************************************************************************/
/* DOMAIN_Load_all: Charge tous les domaines en mémoire depuis la base de données                                             */
/* Entrée: Le domaine, sous la forme d'un JSON dans un tableau                                                                */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_Load_all ( void )
  { JsonNode *RootNode = Json_create();
    if (!RootNode)
     { Info ( __func__, "domain", "master", LOG_ALERT, "Unable to load all Domains: Memory Error" );
       return;
     }

    Info ( __func__, "domain", "master", LOG_INFO, "Loading All Domains" );
    DB_Read ( DOMAIN_tree_get("master"), RootNode, "domains", "SELECT * FROM domains" );
    Json_foreach_array_element ( RootNode, "domains", DOMAIN_Load_one_by_array, NULL );
    Info ( __func__, "domain", "master", LOG_INFO, "%d Domains loaded", Json_get_int ( RootNode, "nbr_domains" ) );
    Json_unref ( RootNode );
  }
/******************************************************************************************************************************/
/* Libere_DB_SQL : Se deconnecte d'une base de données en parametre                                                           */
/* Entrée: La DB                                                                                                              */
/******************************************************************************************************************************/
 static gboolean DOMAIN_Unload_one ( gpointer domain_uuid, gpointer value, gpointer user_data )
  { struct DOMAIN *domain = value;
    DB_Cleanup_stop ( domain );
    VISUEL_Unload_all ( domain );
    Dls_monitor_end ( domain );
    DB_Pool_end ( domain );
    g_rw_lock_clear ( &domain->Visuels_sync );
    g_cond_clear ( &domain->database_cleanup_cond );
    g_mutex_clear ( &domain->database_cleanup_mutex );
    Info ( __func__, "domain", domain->uuid, LOG_INFO, "Disconnected", domain_uuid );
    g_free(domain->uuid);
    Json_unref ( domain->config );
    g_free(domain);
    return(FALSE);
  }
/******************************************************************************************************************************/
/* DOMAIN_Unload_all : Se deconnecte d'une base de données en parametre                                                       */
/* Entrée: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_Unload_all( void )
   { if (!Global.domaines) return;
     g_tree_foreach ( Global.domaines, DOMAIN_Unload_one, NULL );
     g_rw_lock_writer_lock ( &Global.domaines_lock );
     g_tree_destroy ( Global.domaines );
     Global.domaines = NULL;
     g_rw_lock_writer_unlock ( &Global.domaines_lock );
     Info ( __func__, "domain", "master", LOG_INFO, "All Domains are Disconnected" );
   }
/******************************************************************************************************************************/
/* DOMAIN_Archive_status_thread: Appelé une fois toutes les 10 minutes pour sauver le statut du domain                        */
/* Entrée: le domaine                                                                                                         */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static gpointer DOMAIN_Archiver_status_thread ( gpointer data )
  { struct DOMAIN *domain = data;
    JsonNode *element = Json_create();
    if (!element) return(NULL);
    DB_Read ( domain, element, NULL, "SELECT * FROM domain_status" );
    gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );

    DB_Arch_Read ( domain, 0, element, NULL,
                   "SELECT SUM(table_rows) AS nbr_hot_archives "
                   "FROM information_schema.tables WHERE table_schema='%s' AND table_name = 'histo_bit'", domain_uuid );

    DB_Arch_Read ( domain, 0, element, NULL,
                   "SELECT SUM(table_rows) AS nbr_cold_archives "
                   "FROM information_schema.tables WHERE table_schema='%s' AND table_name LIKE 'histo_bit_%%'", domain_uuid );

    DB_Arch_Read ( domain, 0, element, NULL,
                   "SELECT COALESCE (MAX(DATA_FREE/(DATA_LENGTH+INDEX_LENGTH))*100, 0) AS arch_max_frag "
                   "FROM INFORMATION_SCHEMA.PARTITIONS "
                   "WHERE TABLE_SCHEMA = '%s' "
                   "AND   TABLE_NAME = 'histo_bit' "
                   "AND   DATA_LENGTH + INDEX_LENGTH >= 100000000 ",/* Uniquement pour les tables de + 100Mb */
                   domain_uuid
                 );

    JsonNode *arch = Json_create ();
    if (!arch) { Json_unref(element); return(NULL); }

    struct timeval tv;
    gettimeofday( &tv, NULL );                                                                   /* On prend l'heure actuelle */
    Json_add_int    ( arch, "date_sec",  tv.tv_sec );
    Json_add_int    ( arch, "date_usec", tv.tv_usec );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_syns_motifs" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_MOTIFS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_servers" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_SERVERS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_agents" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_AGENTS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_cleanup" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_CLEANUP", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_hot_archives" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_HOT_ARCHIVES", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_cold_archives" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_COLD_ARCHIVES", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_di" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_DI", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_do" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_DO", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_ai" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_AI", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_ao" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_AO", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_error" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_ERROR", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_msgs" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_DLS_MSGS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "nbr_dls_lignes" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "NBR_LIGNE_DLS", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_int ( element, "dls_compil_time" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "DLS_COMPIL_TIME", arch );

    Json_add_double ( arch, "valeur",    1.0*Json_get_double ( element, "arch_max_frag" ) );
    ARCHIVE_Handle_one ( domain, "SYS", "ARCH_MAX_FRAG", arch );

    Json_unref(arch);
    Json_unref(element);
    return(NULL);
  }
/******************************************************************************************************************************/
/* DOMAIN_Archive_status: Lance l'archivage du statut du domain en parametre                                                  */
/* Entrée: le gtree                                                                                                           */
/* Sortie: false si probleme                                                                                                  */
/******************************************************************************************************************************/
 gboolean DOMAIN_Archiver_status ( gpointer key, gpointer value, gpointer data )
  { struct DOMAIN *domain = value;

    if(!strcasecmp ( key, "master" )) return(FALSE);                                    /* Pas d'archive sur le domain master */

    if (!Run_thread_detached ( "W-ArchDomainSQL", DOMAIN_Archiver_status_thread, domain ))
     { Info ( __func__, "domain", domain->uuid, LOG_ERR, "Unable to start domain status archive thread" ); }
    return(FALSE); /* False = on continue */
  }
/******************************************************************************************************************************/
/* DOMAIN_LIST_request_get: Envoi la liste des domaines d'un utilisateur                                                      */
/* Entrées: le domain source, le token user, le msg libsoup et la request json                                                */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void DOMAIN_LIST_request_get ( JsonNode *token,  SoupServerMessage *msg )
  { /*if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;*/
    Http_print_request ( NULL, token, "/domain/list" );
    struct DOMAIN *master = DOMAIN_tree_get ("master");

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gboolean retour = DB_Read ( master, RootNode, "domains",
                                "SELECT domain_uuid, domain_name, image, access_level FROM domains "
                                "INNER JOIN users_grants USING(domain_uuid) "
                                "WHERE user_uuid='%s'",
                                Json_get_string ( token, "sub" )
                              );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_GET_request_post: Appelé depuis libsoup pour éditer un domaine                                                      */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_GET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (Http_fail_if_invalid_uuid ( domain, path, msg, url_param, "domain_uuid")) return;

    gchar         *domain_uuid   = Json_get_string ( url_param, "domain_uuid" );
    struct DOMAIN *search_domain = DOMAIN_tree_get ( domain_uuid );
    struct DOMAIN *master        = DOMAIN_tree_get ("master");

    if (!search_domain)
     { Info ( __func__, "domain", "master", LOG_WARNING, "%s: domain_uuid not found. Bad Request", path );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Domaine non trouvé", NULL );
       return;
     }

    if (!Http_is_authorized ( search_domain, token, path, msg, 6 )) return;
    Http_print_request ( search_domain, token, path );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( master, RootNode, NULL,
                                "SELECT d.domain_uuid, d.domain_name, d.date_create, d.image, d.domain_secret, "
                                "d.audio_tech_id, d.git_repo_url, d.notif_info, d.notif_warning, "
                                "d.ia_provider, d.ia_model, g.access_level "
                                "FROM domains AS d INNER JOIN users_grants AS g USING(domain_uuid) "
                                "WHERE g.user_uuid = '%s' AND d.domain_uuid='%s'",
                                Json_get_string ( token, "sub" ), Json_get_string ( search_domain->config, "domain_uuid" ) );
    retour &= DB_Read ( search_domain, RootNode, NULL, "SELECT libelle AS syn_main_libelle FROM syns WHERE syn_id=1" );

    Json_add_bool ( RootNode, "has_mistral_api_key", Json_get_string ( search_domain->config, "mistral_api_key" ) &&
                                                    *Json_get_string ( search_domain->config, "mistral_api_key" ) );
    Json_add_string ( RootNode, "api_url", Json_get_string ( Global.config, "api_url" ) );

    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_SET_request_post: Appelé depuis libsoup pour éditer un domaine                                                      */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "domain_uuid")) return;

    gchar *domain_uuid           = Json_get_string ( request, "domain_uuid" );
    struct DOMAIN *target_domain = DOMAIN_tree_get ( domain_uuid );

    if (!target_domain)
     { Info ( __func__, "domain", "master", LOG_WARNING, "%s: domain_uuid does not exists or not connected. Bad Request", path );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Domaine non trouvé", NULL );
       return;
     }

    if (!Http_is_authorized ( target_domain, token, path, msg, 8 )) return;
    Http_print_request ( target_domain, token, path );

    gboolean retour = TRUE;

    if (Json_has_member ( request, "domain_name" ))
     { gchar *domain_name = Normaliser_chaine ( Json_get_string ( request, "domain_name" ) );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET domain_name='%s' WHERE domain_uuid='%s'",
                            domain_name, domain_uuid );
       g_free(domain_name);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "domain_name", Json_get_string ( request, "domain_name" ) );
       Audit_log ( target_domain, token, "DOMAIN", "domain_name set to '%s'",
                   Json_get_string ( request, "domain_name" ) );
     }

    if (Json_has_member ( request, "notif_info" ))
     { gchar *notif_info = Normaliser_chaine ( Json_get_string ( request, "notif_info" ) );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET notif_info='%s' WHERE domain_uuid='%s'",
                            notif_info, domain_uuid );
       g_free(notif_info);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "notif_info", Json_get_string ( request, "notif_info" ) );
       Audit_log ( target_domain, token, "DOMAIN", "notif_info set to '%s'",
                   Json_get_string ( request, "notif_info" ) );
     }

    if (Json_has_member ( request, "notif_warning" ))
     { gchar *notif_warning = Normaliser_chaine ( Json_get_string ( request, "notif_warning" ) );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET notif_warning='%s' WHERE domain_uuid='%s'",
                            notif_warning, domain_uuid );
       g_free(notif_warning);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "notif_warning", Json_get_string ( request, "notif_warning" ) );
       Audit_log ( target_domain, token, "DOMAIN", "notif_warning set to '%s'",
                   Json_get_string ( request, "notif_warning" ) );
     }

    if (Json_has_member ( request, "audio_tech_id" ))
     { gchar *audio_tech_id = Normaliser_chaine ( Json_get_string ( request, "audio_tech_id" ) );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET audio_tech_id=UPPER('%s') WHERE domain_uuid='%s'",
                            audio_tech_id, domain_uuid );
       g_free(audio_tech_id);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "audio_tech_id", Json_get_string ( request, "audio_tech_id" ) );
       Audit_log ( target_domain, token, "DOMAIN", "audio_tech_id set to '%s'",
                   Json_get_string ( request, "audio_tech_id" ) );
     }

    if (Json_has_member ( request, "git_repo_url" ))
     { gchar *git_repo_url = Normaliser_chaine ( Json_get_string ( request, "git_repo_url" ) );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET git_repo_url='%s' WHERE domain_uuid='%s'",
                            git_repo_url, domain_uuid );
       g_free(git_repo_url);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "git_repo_url", Json_get_string ( request, "git_repo_url" ) );
       Audit_log ( target_domain, token, "DOMAIN", "git_repo_url set to '%s'",
                   Json_get_string ( request, "git_repo_url" ) );
     }

    if (Json_has_member ( request, "syn_main_libelle" ))
     { gchar *syn_main_libelle = Normaliser_chaine ( Json_get_string ( request, "syn_main_libelle" ) );
       retour &= DB_Write ( target_domain, "UPDATE syns SET libelle='%s' WHERE syn_id=1", syn_main_libelle );
       g_free(syn_main_libelle);
       if (!retour) { Http_Send_json_response ( msg, retour, target_domain->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "syn_main_libelle", Json_get_string ( request, "syn_main_libelle" ) );
       Audit_log ( target_domain, token, "DOMAIN", "syn_main_libelle set to '%s'",
                   Json_get_string ( request, "syn_main_libelle" ) );
     }

    if (Json_has_member ( request, "git_repo_token" ))
     { gchar *git_repo_token = Json_get_string ( request, "git_repo_token" );
       if (strlen(git_repo_token))
        { gchar *git_repo_token_safe = Normaliser_chaine ( git_repo_token );
          retour &= DB_Write ( DOMAIN_tree_get ("master"),
                               "UPDATE domains SET git_repo_token='%s' WHERE domain_uuid='%s'",
                               git_repo_token_safe, domain_uuid );
          g_free(git_repo_token_safe);
          if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
          Json_add_string ( target_domain->config, "git_repo_token", git_repo_token );
          Audit_log ( target_domain, token, "DOMAIN", "git_repo_token updated" );
        }
     }

    if (Json_has_member ( request, "mistral_api_key" ))
     { gchar *mistral_api_key = Json_get_string ( request, "mistral_api_key" );
       if (strlen(mistral_api_key))
        { gchar *mistral_api_key_safe = Normaliser_chaine ( mistral_api_key );
          retour &= DB_Write ( DOMAIN_tree_get ("master"),
                               "UPDATE domains SET mistral_api_key='%s' WHERE domain_uuid='%s'",
                               mistral_api_key_safe, domain_uuid );
          g_free(mistral_api_key_safe);
          if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
          Json_add_string ( target_domain->config, "mistral_api_key", mistral_api_key );
          Audit_log ( target_domain, token, "DOMAIN", "mistral_api_key updated" );
        }
     }

    if (Json_has_member ( request, "ia_provider" ))
     { gchar *ia_provider = Json_get_string ( request, "ia_provider" );
       if (!ia_provider || (strcmp(ia_provider, "mistral") && strcmp(ia_provider, "ollama")))
        { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Unsupported IA provider", NULL ); return; }
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET ia_provider='%s' WHERE domain_uuid='%s'",
                            ia_provider, domain_uuid );
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "ia_provider", ia_provider );
       Audit_log ( target_domain, token, "DOMAIN", "IA provider set to '%s'", ia_provider );
     }

    if (Json_has_member ( request, "ia_model" ))
     { gchar *ia_model = Json_get_string ( request, "ia_model" );
      if (!IA_Valider_ia_model ( ia_model ))
        { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid IA model", NULL ); return; }
       gchar *ia_model_safe = Normaliser_chaine ( ia_model );
       retour &= DB_Write ( DOMAIN_tree_get ("master"),
                            "UPDATE domains SET ia_model='%s' WHERE domain_uuid='%s'",
                            ia_model_safe, domain_uuid );
       g_free(ia_model_safe);
       if (!retour) { Http_Send_json_response ( msg, retour, DOMAIN_tree_get("master")->mysql_last_error, NULL ); return; }
       Json_add_string ( target_domain->config, "ia_model", ia_model );
       Audit_log ( target_domain, token, "DOMAIN", "IA model updated" );
     }

    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Domain changed", NULL );
  }
/******************************************************************************************************************************/
/* DOMAIN_ADD_request_post: Créé un domaine à l'utilisateur                                                                   */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_ADD_request_post ( JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  {
    struct DOMAIN *master = DOMAIN_tree_get ("master");

      /* ToDo : vérif le num max de domaine autorisé */
    Http_print_request ( NULL, token, path );

    gchar new_domain_uuid[37];
    UUID_New ( new_domain_uuid );

    gchar new_password_bin[48];
    RAND_bytes( new_password_bin, sizeof(new_password_bin) );
    gchar new_password[sizeof(new_password_bin)*4/3+1];
    EVP_EncodeBlock ( new_password, new_password_bin, sizeof(new_password_bin) );

    gboolean retour = DB_Write ( master,
                                 "INSERT INTO domains SET domain_uuid = '%s', "
                                 "domain_secret=SHA2(RAND(), 512), "
                                 "mqtt_password=SHA2(RAND(), 512), "
                                 "browser_password=SHA2(RAND(), 512), "
                                 "db_password='%s' ",
                                 new_domain_uuid, new_password );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }

    retour = DB_Write ( master,
                        "INSERT INTO users_grants SET domain_uuid = '%s', user_uuid='%s', access_level='9' ",
                        new_domain_uuid, Json_get_string ( token, "sub" ) );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
    DB_Cache_invalidate ( master );

/************************************************** Create new domain database ************************************************/
    retour = DB_Write ( master, "CREATE DATABASE `%s` CHARACTER SET 'utf8' COLLATE 'utf8_unicode_ci'", new_domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }

/************************************************** Create new user of domain database ****************************************/
    retour = DB_Write ( master, "GRANT ALL PRIVILEGES ON `%s`.* TO '%s'@'%' IDENTIFIED BY '%s'",
                        new_domain_uuid, new_domain_uuid, new_password );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }

/************************************************** Create new arch database si les serveurs SGBD sont différents *************/
    if ( Json_has_member ( Global.config, "db_arch_hostname" ) &&
          ( strcasecmp ( Json_get_string ( Global.config, "db_hostname" ), Json_get_string ( Global.config, "db_arch_hostname" ) )
            || Json_get_int ( Global.config, "db_port" ) != Json_get_int ( Global.config, "db_arch_port" )
          )
       )
     { retour = DB_Arch_Write ( master, "CREATE DATABASE `%s` CHARACTER SET 'utf8' COLLATE 'utf8_unicode_ci'", new_domain_uuid );
       if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
/************************************************** Create new user of arch database ******************************************/
       retour = DB_Arch_Write ( master, "GRANT ALL PRIVILEGES ON `%s`.* TO '%s'@'%' IDENTIFIED BY '%s'",
                                new_domain_uuid, new_domain_uuid, new_password );
       if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
     }

/************************************************** Load new domain ***********************************************************/
    JsonNode *RootNode = Json_create ();
    if (!RootNode) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory allocation failed", NULL ); return; }

    retour = DB_Read ( master, RootNode, NULL, "SELECT * FROM domains WHERE domain_uuid='%s'", new_domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); Json_unref(RootNode); return; }
    if (!Json_has_member ( RootNode, "domain_uuid" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Created domain not found", NULL ); Json_unref(RootNode); return; }

    DOMAIN_Load_one ( RootNode );
    struct DOMAIN *new_domain = DOMAIN_tree_get ( new_domain_uuid );
    if (new_domain)
     { MQTT_Allow_one_domain ( new_domain );

       JsonNode *Response = Http_json_node_create ( msg );
       if (Response)
        { Json_add_string ( Response, "domain_uuid", Json_get_string ( RootNode, "domain_uuid" ) );
          Json_add_string ( Response, "domain_name", Json_get_string ( RootNode, "domain_name" ) );
          Info ( __func__, "domain", "master", LOG_NOTICE, "Domain '%s' created", new_domain_uuid );
          Audit_log ( new_domain, token, "DOMAIN", "Domain '%s' created", new_domain_uuid );
          Http_Send_json_response ( msg, SOUP_STATUS_OK, "Domain created", Response );
        }
       else Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory allocation failed", NULL );
      }
    else Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Created domain not found", NULL );

    Json_unref(RootNode);
  }
/******************************************************************************************************************************/
/* DOMAIN_TRANSFER_request_post: Transfert un domain                                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_TRANSFER_request_post ( JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_uuid ( NULL, path, msg, request, "domain_uuid")) return;
    if (Http_fail_if_invalid_string ( NULL, path, msg, request, "new_owner_email"))    return;

    gchar *domain_uuid    = Json_get_string ( request, "domain_uuid" );
    struct DOMAIN *target_domain = DOMAIN_tree_get ( domain_uuid );
    struct DOMAIN *master = DOMAIN_tree_get ("master");

    if (!target_domain)
     { Info ( __func__, "domain", "master", LOG_WARNING, "%s: target_domain not found.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Domaine non trouvé", NULL );
       return;
     }

    if (!Http_is_authorized ( target_domain, token, path, msg, 9 )) return;
    Http_print_request ( target_domain, token, path );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;

    gchar *new_owner_email = Normaliser_chaine ( Json_get_string ( request, "new_owner_email" ) );
    gboolean retour = DB_Read ( master, RootNode, NULL,
                                "SELECT user_uuid AS new_user_uuid FROM users WHERE email='%s'", new_owner_email );
    g_free(new_owner_email);
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }

    if (!Json_has_member( RootNode, "new_user_uuid" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "New user not found", RootNode ); return; }
    if (!strcmp ( Json_get_string ( token, "sub" ), Json_get_string ( RootNode, "new_user_uuid" ) ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Vous etes déja le propriétaire de ce domaine", NULL );
       return;
     }
    retour  = DB_Write ( master,
                        "INSERT INTO users_grants SET user_uuid='%s', domain_uuid='%s', access_level=9 "
                        "ON DUPLICATE KEY UPDATE access_level=VALUES(access_level)",
                        Json_get_string ( RootNode, "new_user_uuid" ), domain_uuid );

    retour &= DB_Write ( master,
                        "DELETE FROM users_grants WHERE user_uuid='%s' AND domain_uuid='%s'",
                        Json_get_string ( token, "sub" ), domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }
    DB_Cache_invalidate ( master );
    Audit_log ( target_domain, token, "DOMAIN", "Domain '%s' ownership transferred to '%s'",
                domain_uuid, Json_get_string ( request, "new_owner_email" ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_DELETE_request: Supprime un domain                                                                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_DELETE_request ( JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_uuid ( NULL, path, msg, request, "domain_uuid")) return;

    gchar *domain_uuid    = Json_get_string ( request, "domain_uuid" );
    struct DOMAIN *target_domain = DOMAIN_tree_get ( domain_uuid );

    if (!target_domain)
     { Info ( __func__, "domain", "master", LOG_WARNING, "%s: domain_uuid does not exists or not connected. Bad Request", path );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "target_domain does not exists", NULL );
       return;
     }

    if (!Http_is_authorized ( target_domain, token, path, msg, 9 )) return;
    Http_print_request ( target_domain, token, path );

    struct DOMAIN *master = DOMAIN_tree_get ("master");
    gboolean retour = DB_Write ( master, "DELETE FROM domains WHERE domain_uuid='%s'", domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
    DB_Cache_invalidate ( master );

    Audit_log ( target_domain, token, "DOMAIN", "Domain '%s' deleted", domain_uuid );

/************************************************** Delete domain database ****************************************************/
    retour = DB_Write ( master, "DROP DATABASE IF EXISTS `%s`", domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }

/************************************************** Delete domain database ****************************************************/
    retour = DB_Write ( master, "DROP USER IF EXISTS `%s`", domain_uuid );
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }

/************************************************** Delete new arch database si les serveurs SGBD sont différents *************/
    if ( strcmp ( Json_get_string ( Global.config, "db_hostname" ), Json_get_string ( Global.config, "db_arch_hostname" ) ) ||
         Json_get_int ( Global.config, "db_port" ) != Json_get_int ( Global.config, "db_arch_port" )
       )
     { retour = DB_Arch_Write ( master, "DROP DATABASE `%s`", domain_uuid );
       if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
/************************************************** Delete  user of arch database *********************************************/
       retour = DB_Arch_Write ( master, "DROP USER IF EXISTS `%s`", domain_uuid );
       if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
     }

    Info ( __func__, "domain", "master", LOG_NOTICE, "Domain '%s' deleted", domain_uuid );

    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Domain deleted", NULL );
  }
/******************************************************************************************************************************/
/* DOMAIN_SET_IMAGE_request_post: Change l'image du domain                                                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_SET_IMAGE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (Http_fail_if_invalid_uuid ( domain, path, msg, request, "domain_uuid")) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "image"))       return;

    gchar *domain_uuid    = Json_get_string ( request, "domain_uuid" );
    struct DOMAIN *target_domain = DOMAIN_tree_get ( domain_uuid );
    struct DOMAIN *master = DOMAIN_tree_get ("master");

    if (!target_domain)
     { Info ( __func__, "domain", "master", LOG_WARNING, "%s: domain_uuid does not exists or not connected. Bad Request", path );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "target domain does not exists", NULL );
       return;
     }

    if (!Http_is_authorized ( target_domain, token, path, msg, 8 )) return;
    Http_print_request ( target_domain, token, path );

    gchar *image = Normaliser_chaine ( Json_get_string ( request, "image" ) );

    gboolean retour = DB_Write ( master,
                                 "UPDATE domains SET image='%s' "
                                 "WHERE domain_uuid='%s'", image, domain_uuid );
    g_free(image);
    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, NULL ); return; }
    Audit_log ( target_domain, token, "DOMAIN", "Domain '%s' image changed", domain_uuid );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, NULL );
  }
/******************************************************************************************************************************/
/* DOMAIN_CACHE_FLUSH_request_post: Invalide l'ensemble du cache DB du domaine et remet à zéro ses compteurs                   */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_CACHE_FLUSH_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 8 )) return;
    Http_print_request ( domain, token, path );

    DB_Cache_invalidate ( domain );
    g_atomic_int_set ( &domain->cache_hits,   0 );
    g_atomic_int_set ( &domain->cache_misses, 0 );
    g_atomic_int_set ( &domain->cache_errors, 0 );

    Audit_log ( domain, token, "DOMAIN", "Cache flushed" );
    Info ( __func__, "domain", domain->uuid, LOG_NOTICE, "Domain cache flushed, generation is now '%llu'",
           (unsigned long long)__atomic_load_n ( &domain->cache_generation, __ATOMIC_RELAXED ) );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Domain cache flushed", NULL );
  }
/******************************************************************************************************************************/
/* DOMAIN_STATUS_request_post: Appelé depuis libsoup pour l'URI domain_status                                                 */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_STATUS_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );
    struct DOMAIN *master = DOMAIN_tree_get ("master");

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory allocation failed, RootNode is NULL", NULL ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL, "SELECT * FROM domain_status" );
    if (!retour) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "DB_Read failed", RootNode ); return; }

    gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );
    if (!domain_uuid) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Domain_uuid not found", RootNode ); return; }

    retour &= DB_Read ( master, RootNode, NULL,
                        "SELECT COUNT(*) AS nbr_users FROM users_grants WHERE domain_uuid='%s'", domain_uuid );

    Json_add_int ( RootNode, "nbr_visuels", VISUEL_get_count ( domain ) );

    gint cache_hits   = g_atomic_int_get ( &domain->cache_hits );
    gint cache_misses = g_atomic_int_get ( &domain->cache_misses );
    Json_add_int ( RootNode, "cache_hits",       cache_hits );
    Json_add_int ( RootNode, "cache_misses",     cache_misses );
    Json_add_int ( RootNode, "cache_errors",     g_atomic_int_get ( &domain->cache_errors ) );
    Json_add_int ( RootNode, "cache_generation", domain->cache_generation );
    Json_add_double ( RootNode, "cache_hit_ratio",
                      (cache_hits + cache_misses) ? (100.0 * cache_hits) / (cache_hits + cache_misses) : 0.0 );

    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_IMAGE_request_get: Retourne l'image d'un domaine, au format base64 en json                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DOMAIN_IMAGE_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 0 )) return;
    Http_print_request ( domain, token, path );

    SoupMessageHeaders *headers = soup_server_message_get_response_headers ( msg );
    soup_message_headers_append ( headers, "Cache-Control", "max-age=120, public" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    struct DOMAIN *master = DOMAIN_tree_get ("master");
    gboolean retour = DB_Read ( master, RootNode, NULL,
                                "SELECT domain_uuid, image FROM domains WHERE domain_uuid = '%s'",
                                Json_get_string ( domain->config, "domain_uuid" ) );

    if (!retour) { Http_Send_json_response ( msg, retour, master->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* DOMAIN_Daily_update: Lance le menage (pthread) dans les archives du domaine en parametre issu du g_tree                   */
/* Entrée: le gtree                                                                                                           */
/* Sortie: false si probleme                                                                                                  */
/******************************************************************************************************************************/
 gboolean DOMAIN_Daily_update ( gpointer key, gpointer value, gpointer data )
  { struct DOMAIN *domain = value;

    if(!strcasecmp ( key, "master" )) return(FALSE);                                    /* Pas d'archive sur le domain master */

    Info ( __func__, "domain", domain->uuid, LOG_NOTICE, "Starting DOMAIN_Daily_update" );

    DB_Write ( domain, "INSERT INTO cleanup SET archive = 0, "
                       "requete=\"UPDATE histo_msgs "
                       "LEFT JOIN msgs ON histo_msgs.tech_id = msgs.tech_id AND histo_msgs.acronyme = msgs.acronyme "
                       "SET date_fin=NOW() WHERE histo_msgs.date_fin IS NULL AND msgs.tech_id IS NULL\"" );

    Info ( __func__, "domain", domain->uuid, LOG_INFO, "DOMAIN_Daily_update done" );
    return(FALSE); /* False = on continue */
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
