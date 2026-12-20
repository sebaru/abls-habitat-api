/******************************************************************************************************************************/
/* database.c          Gestion des connexions à la base de données                                                            */
/* Projet Abls-Habitat                   Gestion d'habitat                                                16.02.2022 09:42:50 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * db.c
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

 #include <glib.h>
 #include <string.h>
 #include <locale.h>
 #include <sys/types.h>
 #include <sys/stat.h>
 #include <fcntl.h>

/**************************************************** Chargement des prototypes ***********************************************/
 #include "Http.h"

 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

/******************************************************************************************************************************/
/* Normaliser_chaine: Normalise les chaines ( remplace ' par \', " par "" )                                                   */
/* Entrées: un commentaire (gchar *)                                                                                          */
/* Sortie: NULL si probleme                                                                                                   */
/******************************************************************************************************************************/
 gchar *Normaliser_chaine( gchar *pre_comment )
  { gchar *comment, *source, *cible;
    gunichar car;

    if (!pre_comment) return(NULL);

    const gchar *end;
    if (!g_utf8_validate( pre_comment, -1, &end ))                                                      /* Validate la chaine */
     { Info ( __func__, "database", "master", LOG_WARNING, "Could not validate UTF8 string" );
       Info ( __func__, "database", "master", LOG_WARNING, "%s", pre_comment );
       return(NULL);
     }

    comment = g_try_malloc0( (2*g_utf8_strlen(pre_comment, -1))*6 + 1 );                  /* Au pire, ts les car sont doublés */
                                                                                                      /* *6 pour gerer l'utf8 */
    if (!comment)
     { Info ( __func__, "database", "master", LOG_ALERT, "Normaliser_chaine: memory error %s", pre_comment );
       return(NULL);
     }
    source = pre_comment;
    cible  = comment;

    while( (car = g_utf8_get_char( source )) )
     { if ( car == '\'' )                                                                     /* Dédoublage de la simple cote */
        { g_utf8_strncpy( cible, "\'", 1 ); cible = g_utf8_next_char( cible );
          g_utf8_strncpy( cible, "\'", 1 ); cible = g_utf8_next_char( cible );
        }
       else if (car =='\\')                                                                        /* Dédoublage du backspace */
        { g_utf8_strncpy( cible, "\\", 1 ); cible = g_utf8_next_char( cible );
          g_utf8_strncpy( cible, "\\", 1 ); cible = g_utf8_next_char( cible );
        }
       else if (car =='\n')                                                                        /* Dédoublage du backspace */
        { g_utf8_strncpy( cible, "\\", 1 ); cible = g_utf8_next_char( cible );
          g_utf8_strncpy( cible, "n", 1 ); cible = g_utf8_next_char( cible );
        }
       else
        { g_utf8_strncpy( cible, source, 1 ); cible = g_utf8_next_char( cible );
        }
       source = g_utf8_next_char(source);
     }
    return(comment);
  }
/******************************************************************************************************************************/
/* DB_Pool_take: Prend un token dans le pool de connexion base de données                                                     */
/* Entrée: le json representant le domaine                                                                                    */
/* Sortie: le numéro du slot, ou -1 si erreur                                                                                 */
/******************************************************************************************************************************/
 static gint DB_Pool_take ( struct DOMAIN *domain )
  { if (!domain) return(-1);
    for (gint i=0; i<DATABASE_POOL_SIZE; i++)
     { if (g_mutex_trylock ( &domain->db_slot[i].db_mutex ))
        { if (domain->db_slot[i].db_mysql) return(i);
          g_mutex_unlock ( &domain->db_slot[i].db_mutex );
        }
     }

    Info ( __func__, "database", domain->uuid, LOG_ERR, "No database connection available." );
    return(-1);
  }
/******************************************************************************************************************************/
/* DB_Pool_unlock: Rend un token dans le pool de connexion base de données                                                    */
/* Entrée: le domain, et le slot a libérer                                                                                    */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DB_Pool_unlock ( struct DOMAIN *domain, gint i )
  { if (!domain) return;
    if (i<0 || i>=DATABASE_POOL_SIZE) return;

    g_mutex_unlock ( &domain->db_slot[i].db_mutex );
  }
/******************************************************************************************************************************/
/* DB_Transaction_begin: Réserve un slot et démarre une transaction SQL en mode SERIALIZABLE                                   */
/* Entrée: le domaine concerné                                                                                                 */
/* Sortie: le numéro du slot réservé, ou -1 si la transaction n'a pas pu démarrer                                               */
/******************************************************************************************************************************/
 gint DB_Transaction_begin ( struct DOMAIN *domain )
  { gint slot = DB_Pool_take ( domain );
    if (slot < 0) return(-1);
    MYSQL *mysql = domain->db_slot[slot].db_mysql;
    my_bool reconnect = FALSE;
    if (mysql_options ( mysql, MYSQL_OPT_RECONNECT, &reconnect ) ||
        mysql_query ( mysql, "SET TRANSACTION ISOLATION LEVEL SERIALIZABLE" ) ||
        mysql_query ( mysql, "START TRANSACTION" ))
     { g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", mysql_error(mysql) );
       Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot start transaction: %s", domain->mysql_last_error );
       reconnect = TRUE;
       if (mysql_options ( mysql, MYSQL_OPT_RECONNECT, &reconnect ))
        { mysql_close ( mysql ); domain->db_slot[slot].db_mysql = NULL; }
       DB_Pool_unlock ( domain, slot );
       return(-1);
     }
    return(slot);
  }
/******************************************************************************************************************************/
/* DB_Transaction_Write: Exécute une écriture SQL dans une transaction ouverte                                                */
/* Entrées: le domaine, le slot réservé, le format SQL et ses paramètres                                                      */
/* Sortie: TRUE si la requête a réussi, FALSE sinon                                                                           */
/******************************************************************************************************************************/
 gboolean DB_Transaction_Write ( struct DOMAIN *domain, gint slot, const gchar *format, ... )
  { va_list ap;
    va_start ( ap, format );
    gchar *query = g_strdup_vprintf ( format, ap );
    va_end ( ap );
    MYSQL *mysql = domain->db_slot[slot].db_mysql;
    gboolean ok = !mysql_query ( mysql, query );
    if (!ok)
     { g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", mysql_error(mysql) );
       Info ( __func__, "database", domain->uuid, LOG_ERR, "Transaction failed: %s for '%s'", domain->mysql_last_error, query );
     }
    g_free ( query );
    return(ok);
  }
/******************************************************************************************************************************/
/* DB_Transaction_end: Termine une transaction et libère son slot SQL                                                         */
/* Entrées: le domaine, le slot réservé, TRUE pour valider ou FALSE pour annuler                                                */
/* Sortie: TRUE si la transaction a été terminée, FALSE en cas d'erreur                                                        */
/******************************************************************************************************************************/
 gboolean DB_Transaction_end ( struct DOMAIN *domain, gint slot, gboolean commit )
  { MYSQL *mysql = domain->db_slot[slot].db_mysql;
    gboolean ok = DB_Transaction_Write ( domain, slot, commit ? "COMMIT" : "ROLLBACK" );
    gboolean usable = ok;
    if (!ok && commit) usable = DB_Transaction_Write ( domain, slot, "ROLLBACK" );
    my_bool reconnect = TRUE;
    if (usable && mysql_options ( mysql, MYSQL_OPT_RECONNECT, &reconnect ))
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot restore database reconnect option" );
       usable = FALSE;
     }
    if (!usable)
     { mysql_close ( mysql ); domain->db_slot[slot].db_mysql = NULL; ok = FALSE; }
    DB_Pool_unlock ( domain, slot );
    return(ok);
  }
/******************************************************************************************************************************/
/* DB_Arch_Pool_take: Prend un token dans le pool de connexion base de données d'archivage                                    */
/* Entrée: le json representant le domaine                                                                                    */
/* Sortie: -1 si erreur, sinon le numéro du slot SGBD                                                                         */
/******************************************************************************************************************************/
 static gint DB_Arch_Pool_take ( struct DOMAIN *domain )
  { if (!domain) return(-1);
                                       /* Slots figés par DB_Arch_Pool_init avant publication du domaine: lecture sans verrou */
    for (gint i=0; i<DATABASE_POOL_SIZE; i++)
     { if ( domain->arch_db_slot[i].db_mysql && g_mutex_trylock ( &domain->arch_db_slot[i].db_mutex ) ) return(i); }

    Info ( __func__, "database", domain->uuid, LOG_ERR, "%s",
           (domain->arch_db_slot[0].db_mysql ? "All pool are busy." : "No pool available.") );
    return(-1);
  }
/******************************************************************************************************************************/
/* DB_Arch_Pool_unlock: Rend un token dans le pool de connexion base de données d'archivage                                   */
/* Entrée: le json representant le domaine                                                                                    */
/* Sortie: NULL si erreur                                                                                                     */
/******************************************************************************************************************************/
 static void DB_Arch_Pool_unlock ( struct DOMAIN *domain, gint i )
  { if (!domain) return;
    if (i<0 || i>=DATABASE_POOL_SIZE) return;

    g_mutex_unlock ( &domain->arch_db_slot[i].db_mutex );
  }
/******************************************************************************************************************************/
/* DB_Write: Envoie une requete en parametre au serveur de base de données                                                    */
/* Entrée: le format de la requete, ainsi que tous les parametres associés                                                    */
/******************************************************************************************************************************/
 gboolean DB_Write( struct DOMAIN *domain, gchar *format, ... )
  { gboolean retour = FALSE;
    va_list ap;

    if (!domain)
     { Info ( __func__, "database", "master", LOG_ERR, "Domain not found. Dropping." ); return(FALSE); }

    setlocale( LC_ALL, "C" );                                            /* Pour le formattage correct des , . dans les float */
    va_start( ap, format );
    gsize taille = g_printf_string_upper_bound (format, ap);
    va_end ( ap );
    gchar *requete = g_try_malloc(taille+1);
    if (!requete)
     { Info ( __func__, "database", domain->uuid, LOG_ALERT, "DB FAILED: Memory Error for '%s'", format );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "Memory Error" );
       return(FALSE);
     }

    gint top = Global.Top;
    va_start( ap, format );
    g_vsnprintf ( requete, taille, format, ap );
    va_end ( ap );
    gint i = DB_Pool_take ( domain );
    if (i == -1)
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: No pool available for '%s'", requete );
       retour = FALSE;
     }
    else if ( mysql_query ( domain->db_slot[i].db_mysql, requete ) )
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: %s for '%s'", (char *)mysql_error(domain->db_slot[i].db_mysql), requete );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", (char *)mysql_error(domain->db_slot[i].db_mysql) );
       retour = FALSE;
     }
    else
     { Info ( __func__, "database", domain->uuid, LOG_DEBUG, "DB OK in %04.1fs: '%s'", (Global.Top - top) / 10.0, requete );
       retour = TRUE;
     }
    DB_Pool_unlock ( domain, i );
    g_free(requete);
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Arch_Write: Envoie une requete en parametre au serveur d'archive                                                        */
/* Entrée: le format de la requete, ainsi que tous les parametres associés                                                    */
/******************************************************************************************************************************/
 gboolean DB_Arch_Write( struct DOMAIN *domain, gchar *format, ... )
  { gboolean retour = FALSE;
    va_list ap;

    if (!domain)
     { Info ( __func__, "database", "master", LOG_ERR, "Domain not found. Dropping." ); return(FALSE); }

    setlocale( LC_ALL, "C" );                                            /* Pour le formattage correct des , . dans les float */
    va_start( ap, format );
    gsize taille = g_printf_string_upper_bound (format, ap);
    va_end ( ap );
    gchar *requete = g_try_malloc(taille+1);
    if (!requete)
     { Info ( __func__, "database", domain->uuid, LOG_ALERT, "DB FAILED: Memory Error for '%s'", format );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "Memory Error" );
       return(FALSE);
     }

    gint top = Global.Top;
    va_start( ap, format );
    g_vsnprintf ( requete, taille, format, ap );
    va_end ( ap );
    gint i = DB_Arch_Pool_take ( domain );
    if (i==-1)
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: No pool available for '%s'", requete );
       retour = FALSE;
     }
    else if ( mysql_query ( domain->arch_db_slot[i].db_mysql, requete ) )
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: %s for '%s'", (char *)mysql_error(domain->arch_db_slot[i].db_mysql), requete );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", (char *)mysql_error(domain->arch_db_slot[i].db_mysql) );
       retour = FALSE;
     }
    else
     { Info ( __func__, "database", domain->uuid, LOG_DEBUG, "DB OK in %04.1fs: '%s'", (Global.Top - top) / 10.0, requete );
       retour = TRUE;
     }
    DB_Arch_Pool_unlock ( domain, i );
    g_free(requete);
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Pool_end: Ferme les connexions aux bases de données du domaine                                                          */
/* Entrée: le json representant le domaine                                                                                    */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 void DB_Pool_end ( struct DOMAIN *domain )
  { gint i;
    for (i=0; i<DATABASE_POOL_SIZE; i++)
     { if (domain->db_slot[i].db_mysql)
        { mysql_close ( domain->db_slot[i].db_mysql );
          domain->db_slot[i].db_mysql = NULL;
        }
       g_mutex_clear ( &domain->db_slot[i].db_mutex );
     }
    for (i=0; i<DATABASE_POOL_SIZE; i++)
     { if (domain->arch_db_slot[i].db_mysql)
        { mysql_close ( domain->arch_db_slot[i].db_mysql );
          domain->arch_db_slot[i].db_mysql = NULL;
        }
       g_mutex_clear ( &domain->arch_db_slot[i].db_mutex );
     }
  }
/******************************************************************************************************************************/
/* DB_Pool_init: Alloue un pool de connexion vers la base de données du domain en parametre                                   */
/* Entrée: le json representant le domaine                                                                                    */
/* Sortie: FALSE si erreur                                                                                                    */
/* Appelée une seule fois par DOMAIN_Load_one, avant publication du domaine.                                                  */
/******************************************************************************************************************************/
 gboolean DB_Pool_init ( struct DOMAIN *domain )
  { if (!domain)
     { Info ( __func__, "database", "master", LOG_ERR, "No domain selected, DBConnect failed" );
       return(FALSE);
     }

    for (gint slot=0; slot<DATABASE_POOL_SIZE; slot++)         /* Tous les mutex sont valides, même en cas d'échec ci-dessous */
     { g_mutex_init ( &domain->db_slot[slot].db_mutex ); }

    gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );

    if (!Json_has_member ( domain->config, "db_password" ))
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "db_password is missing. DBConnect failed." );
       return(FALSE);
     }

    gchar *db_hostname = Json_get_string ( Global.config, "db_hostname" );
    if (!db_hostname || !*db_hostname) db_hostname = "127.0.0.1";
    gchar *db_database = domain_uuid;
    gint   db_port     = Json_get_int    ( Global.config, "db_port" );
    if (db_port <= 0) db_port = 3306;
    gchar *db_username, *db_password;
    if (!strcasecmp ( domain_uuid, "master" ) )
     { db_username = "root";
       db_password = Json_get_string ( Global.config, "db_password" );
     }
    else
     { db_username = domain_uuid;
       db_password = Json_get_string ( domain->config, "db_password" );
     }

    gint i;
    for (i=0; i<DATABASE_POOL_SIZE; i++)
     { domain->db_slot[i].db_mysql = mysql_init(NULL);
       if (!domain->db_slot[i].db_mysql)
        { Info ( __func__, "database", domain->uuid, LOG_ERR, "Unable to init domain database pool %d", i );
          break;
        }

       my_bool reconnect = 1;
       mysql_options( domain->db_slot[i].db_mysql, MYSQL_OPT_RECONNECT, &reconnect );
       gint timeout = 1;
       mysql_options( domain->db_slot[i].db_mysql, MYSQL_OPT_CONNECT_TIMEOUT, &timeout );    /* Timeout en cas de non reponse */
       mysql_options( domain->db_slot[i].db_mysql, MYSQL_SET_CHARSET_NAME, (void *)"utf8" );

       if ( ! mysql_real_connect( domain->db_slot[i].db_mysql, db_hostname, db_username, db_password, db_database, db_port, NULL, 0 ) )
        { Info ( __func__, "database", domain->uuid, LOG_ERR, "Mysql_real_connect failed to connect to %s@%s:%d/%s for pool %d -> %s",
                    db_username, db_hostname, db_port, db_database, i,
                    (char *) mysql_error(domain->db_slot[i].db_mysql) );
          mysql_close( domain->db_slot[i].db_mysql );
          domain->db_slot[i].db_mysql = NULL;
          break;
        }
     }

    if (!i)
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot load any DBPool for %s@%s:%d on %s", db_username, db_hostname, db_port, db_database );
       return(FALSE);
     }
    Info ( __func__, "database", domain->uuid, LOG_INFO, "%d/%d Pools OK with %s@%s:%d on %s",
              i, DATABASE_POOL_SIZE, db_username, db_hostname, db_port, db_database );
    DB_Cache_invalidate ( domain );                        /* Repart sur une génération neuve, le cache peut être obsolète */
    return(TRUE);
  }
/******************************************************************************************************************************/
/* DB_Arch_Pool_init: Alloue un pool de connexion vers la base de données d'archive du domain en parametre                    */
/* Entrée: toutes les infos necessaires a la connexion                                                                        */
/* Sortie: FALSE si erreur                                                                                                    */
/* Appelée une seule fois par DOMAIN_Load_one, avant publication du domaine. Les slots sont ensuite figés jusqu'à DB_Pool_end */
/******************************************************************************************************************************/
 gboolean DB_Arch_Pool_init ( struct DOMAIN *domain )
  { if (!domain)
     { Info ( __func__, "database", "master", LOG_ERR, "No domain selected, DBConnect failed" );
       return(FALSE);
     }

    for (gint slot=0; slot<DATABASE_POOL_SIZE; slot++)         /* Tous les mutex sont valides, même en cas d'échec ci-dessous */
     { g_mutex_init ( &domain->arch_db_slot[slot].db_mutex ); }

    if (!Json_has_member ( domain->config, "db_password" ))
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "db_password is missing. DBArchConnect failed." );
       return(FALSE);
     }

    gchar *domain_uuid = Json_get_string ( domain->config, "domain_uuid" );

    gchar *db_hostname = Json_get_string ( Global.config, "db_arch_hostname" );
    if (!db_hostname || !*db_hostname) db_hostname = "127.0.0.1";
    gchar *db_database = domain_uuid;
    gint   db_port     = Json_get_int    ( Global.config, "db_arch_port" );
    if (db_port <= 0) db_port = 3306;
    gchar *db_username, *db_password;
    if (!strcasecmp ( domain_uuid, "master" ) )
     { db_username = "root";
       db_password = Json_get_string ( Global.config, "db_password" );
     }
    else
     { db_username = domain_uuid;
       db_password = Json_get_string ( domain->config, "db_password" );
     }

    gint i;
    for (i=0; i<DATABASE_POOL_SIZE; i++)
     { domain->arch_db_slot[i].db_mysql = mysql_init(NULL);
       if (!domain->arch_db_slot[i].db_mysql)
        { Info ( __func__, "database", domain->uuid, LOG_ERR, "Unable to init domain database pool %d", i );
          break;
        }

       my_bool reconnect = 1;
       mysql_options( domain->arch_db_slot[i].db_mysql, MYSQL_OPT_RECONNECT, &reconnect );
       gint timeout = 1;
       mysql_options( domain->arch_db_slot[i].db_mysql, MYSQL_OPT_CONNECT_TIMEOUT, &timeout );          /* Timeout en cas de non reponse */
       mysql_options( domain->arch_db_slot[i].db_mysql, MYSQL_SET_CHARSET_NAME, (void *)"utf8" );

       if ( ! mysql_real_connect( domain->arch_db_slot[i].db_mysql, db_hostname, db_username, db_password, db_database, db_port, NULL, 0 ) )
        { Info ( __func__, "database", domain->uuid, LOG_ERR, "Mysql_real_connect failed to connect to %s@%s:%d/%s for pool %d -> %s",
                   db_username, db_hostname, db_port, db_database, i,
                   (char *) mysql_error(domain->arch_db_slot[i].db_mysql) );
          mysql_close( domain->arch_db_slot[i].db_mysql );
          domain->arch_db_slot[i].db_mysql = NULL;
          return (FALSE);
        }
     }

    if (!i)
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot load any DBArchPool for %s@%s:%d on %s", db_username, db_hostname, db_port, db_database );
       return(FALSE);
     }

    Info ( __func__, "database", domain->uuid, LOG_INFO, "%d Pools OK with %s@%s:%d on %s", i, db_username, db_hostname, db_port, db_database );
    return(TRUE);
  }

/******************************************************************************************************************************/
/* DB_Load_modes_for_icon: Met a jour la base des modes pour l'icone en parametre                                             */
/* Entrée: un mode en tant qu'element, et l'icone au format json an tant que user_data                                        */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DB_Load_modes_for_icon ( JsonArray *array, guint index, JsonNode *element, gpointer user_data)
  { struct DOMAIN *master = DOMAIN_tree_get ( "master" );
    JsonNode *icone = user_data;

    gchar *forme = Normaliser_chaine ( Json_get_string ( icone, "forme" ) );
    gchar *mode  = Normaliser_chaine ( json_node_get_string ( element ) );
    DB_Write ( master, "INSERT INTO `icons_modes` SET forme='%s', mode='%s'", forme, mode );
    g_free(mode);
    g_free(forme);
  }
/******************************************************************************************************************************/
/* DB_Load_one_icon: Met a jour la base des icones                                                                            */
/* Entrée: un element recu de la part de l'inventaire, au format json                                                         */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DB_Load_one_icon ( JsonArray *array, guint index, JsonNode *element, gpointer user_data)
  { struct DOMAIN *master = DOMAIN_tree_get ( "master" );
    gchar *categorie     = Normaliser_chaine ( Json_get_string ( element, "categorie" ) );
    gchar *forme         = Normaliser_chaine ( Json_get_string ( element, "forme" ) );
    gchar *extension     = Normaliser_chaine ( Json_get_string ( element, "extension" ) );
    gchar *controle      = Normaliser_chaine ( Json_get_string ( element, "controle" ) );
    gchar *default_mode  = Normaliser_chaine ( Json_get_string ( element, "default_mode" ) );
    gchar *default_color = Normaliser_chaine ( Json_get_string ( element, "default_color" ) );

    if ( categorie && forme && extension && controle )
     { DB_Write ( master,
                  "INSERT INTO icons SET "
                  "categorie='%s', forme='%s', extension='%s', controle='%s', default_mode='%s', default_color='%s' "
                  "ON DUPLICATE KEY UPDATE categorie=VALUE(categorie), extension=VALUE(extension), controle=VALUE(controle), "
                  "default_mode=VALUE(default_mode), default_color=VALUE(default_color)",
                  categorie, forme, extension, controle, default_mode, default_color );
       if (Json_has_member ( element, "modes" ))
        { DB_Write ( master, "DELETE FROM icons_modes WHERE forme='%s'", forme );
          Json_foreach_array_element ( element, "modes", DB_Load_modes_for_icon, element );
        }
       Info ( __func__, "database", "master", LOG_INFO, "Icon '%s:%s' control '%s' imported", categorie, forme, controle );
     }
    else Info ( __func__, "database", "master", LOG_ERR, "Error when importing icon '%s'", Json_get_string ( element, "forme" ) );

    g_free(categorie);
    g_free(forme);
    g_free(extension);
    g_free(controle);
    g_free(default_mode);
    g_free(default_color);
  }
/******************************************************************************************************************************/
/* DB_Icons_Update: Met a jour la base des icones                                                                             */
/* Entrée: aucune. Tout se fait sur le domain 'master'                                                                        */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 gboolean DB_Icons_Update ( void )
  { gboolean retour = FALSE;
    gchar icon_query[256];                                   /* Récupération de l'inventaire json sur static.abls-habitat.fr  */
    g_snprintf( icon_query, sizeof(icon_query), "%s/inventory.json", Json_get_string ( Global.config, "static_data_url" ) );
    SoupSession *session  = soup_session_new();
    SoupMessage *soup_msg = soup_message_new ( "GET", icon_query );
    GError *error    = NULL;
    GBytes *response = soup_session_send_and_read ( session, soup_msg, NULL, &error ); /* SYNC */

    gchar *reason_phrase = soup_message_get_reason_phrase(soup_msg);
    gint   status_code   = soup_message_get_status(soup_msg);

    if (error)
     { gchar *uri = g_uri_to_string(soup_message_get_uri(soup_msg));
       Info ( __func__, "database", "master", LOG_ERR, "Unable to retrieve ICON INVENTORY on %s: error %s", icon_query, error->message );
       g_free(uri);
       g_error_free ( error );
     }
    else if (status_code==200)
     { gsize taille;
       gchar *buffer_unsafe = g_bytes_get_data ( response, &taille );
       gchar *buffer_safe   = g_try_malloc0 ( taille + 1 );
       if (taille && buffer_safe)
        { memcpy ( buffer_safe, buffer_unsafe, taille );                                        /* Copy with \0 end of string */
          JsonNode *ResponseNode = Json_get_from_string ( buffer_safe );

          if (!ResponseNode)
           { Info ( __func__, "database", "master", LOG_ERR, "Unable to retrieve ICON INVENTORY on %s: 'inventory.json' not json", icon_query ); }
          else if (!Json_has_member ( ResponseNode, "icons" ))
           { Info ( __func__, "database", "master", LOG_ERR, "Unable to retrieve ICON INVENTORY on %s: 'inventory.json' do not have 'icons' array", icon_query ); }
          else
           { Json_foreach_array_element ( ResponseNode, "icons", DB_Load_one_icon, NULL );
             Info ( __func__, "database", "master", LOG_NOTICE, "ICON INVENTORY loaded from %s", icon_query );
             retour = TRUE;
           }
          g_free(buffer_safe);
          Json_unref ( ResponseNode );
        }
     }
    else Info ( __func__, "database", "master", LOG_CRIT, "Unable to retrieve ICON INVENTORY on %s: error %s", icon_query, reason_phrase );
    if (response) g_bytes_unref ( response );
    g_object_unref( soup_msg );
    soup_session_abort ( session );
    g_object_unref( session );
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Update: Met a jour le schema de database                                                                                */
/* Entrée: aucune. Tout se fait sur le domain 'master'                                                                        */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean DB_Master_Update ( void )
  { struct DOMAIN *master = DOMAIN_tree_get ( "master" );
    DB_Write ( master, "CREATE TABLE IF NOT EXISTS database_version ("
                       "`date` DATETIME NOT NULL DEFAULT NOW(),"
                       "`version` INT(11) NULL"
                       ") ENGINE=InnoDB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS domains ("
                       "`domain_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`domain_uuid` VARCHAR(37) UNIQUE NOT NULL,"
                       "`domain_secret` VARCHAR(128) NOT NULL DEFAULT 'secret',"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`domain_name` VARCHAR(256) NOT NULL DEFAULT 'My new domain',"
                       "`db_password` VARCHAR(64) NULL,"
                       "`db_version` INT(11) NOT NULL DEFAULT '0',"
                       "`mqtt_password` VARCHAR(128) NOT NULL DEFAULT 'passwd',"
                       "`browser_password` VARCHAR(128) NOT NULL DEFAULT 'passwd',"
                       "`archive_hot_retention` INT(11) NOT NULL DEFAULT 18,"
                       "`archive_cold_retention` INT(11) NOT NULL DEFAULT 2,"
                       "`audio_tech_id` VARCHAR(32) NOT NULL DEFAULT 'AUDIO',"
                       "`git_repo_url` VARCHAR(256) NOT NULL DEFAULT '',"
                       "`git_repo_token` VARCHAR(128) NOT NULL DEFAULT '',"
                       "`mistral_api_key` VARCHAR(128) NOT NULL DEFAULT '',"
                       "`ia_provider` VARCHAR(16) NOT NULL DEFAULT 'mistral',"
                       "`ia_model` VARCHAR(64) NOT NULL DEFAULT '',"
                       "`image` MEDIUMTEXT NULL,"
                       "`notif_info` VARCHAR(256) NOT NULL DEFAULT '',"
                       "`notif_warning` VARCHAR(256) NOT NULL DEFAULT ''"
                       ") ENGINE=InnoDB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;");

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `icons` ("
                       "`icon_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`categorie` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                       "`forme` VARCHAR(32) COLLATE utf8_unicode_ci UNIQUE NOT NULL,"
                       "`extension` VARCHAR(4) NOT NULL DEFAULT 'svg',"
                       "`controle` VARCHAR(32) NOT NULL DEFAULT 'static',"
                       "`default_mode` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                       "`default_color` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW()"
                       ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000;");

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `icons_modes` ("
                       "`icon_mode_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`forme` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                       "`mode` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "CONSTRAINT `fk_icons_modes_forme` FOREIGN KEY (`forme`) REFERENCES `icons` (`forme`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=INNODB  DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000;");

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `users` ("
                       "`user_uuid` VARCHAR(37) PRIMARY KEY,"
                       "`default_domain_uuid` VARCHAR(37) NULL,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`email` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL,"
                       "`username` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL,"
                       "`phone` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`xmpp` VARCHAR(80) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`enable` BOOLEAN NOT NULL DEFAULT '0',"
                       "`free_sms_api_user` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "`free_sms_api_key` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT '',"
                       "CONSTRAINT `fk_default_domain_uuid` FOREIGN KEY (`default_domain_uuid`) REFERENCES `domains` (`domain_uuid`) ON DELETE SET NULL ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `users_invite` ("
                       "`user_invite_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`email` VARCHAR(128) COLLATE utf8_unicode_ci NOT NULL,"
                       "`domain_uuid` VARCHAR(37) NOT NULL,"
                       "`date_create` DATETIME NOT NULL DEFAULT NOW(),"
                       "`access_level` INT(11) NOT NULL DEFAULT '1',"
                       "UNIQUE (`email`, `domain_uuid`),"
                       "CONSTRAINT `fk_users_invite_domain_uuid` FOREIGN KEY (`domain_uuid`) REFERENCES `domains` (`domain_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `users_grants` ("
                       "`grant_id` INT(11) PRIMARY KEY AUTO_INCREMENT,"
                       "`user_uuid` VARCHAR(37) NOT NULL,"
                       "`domain_uuid` VARCHAR(37) NOT NULL,"
                       "`access_level` INT(11) NOT NULL DEFAULT '6',"
                       "`can_send_txt_cde` BOOLEAN NOT NULL DEFAULT '0',"
                       "`wanna_be_notified` BOOLEAN NOT NULL DEFAULT '0',"
                       "UNIQUE (`user_uuid`,`domain_uuid`),"
                       "CONSTRAINT `fk_users_grants_user_uuid`   FOREIGN KEY (`user_uuid`)   REFERENCES `users`   (`user_uuid`)   ON DELETE CASCADE ON UPDATE CASCADE,"
                       "CONSTRAINT `fk_users_grants_domain_uuid` FOREIGN KEY (`domain_uuid`) REFERENCES `domains` (`domain_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci AUTO_INCREMENT=10000 ;" );

    DB_Write ( master, "CREATE TABLE IF NOT EXISTS `users_gps` ("
                       "`user_gps_id` INT(11) NOT NULL AUTO_INCREMENT PRIMARY KEY,"
                       "`user_uuid` VARCHAR(37) NOT NULL,"
                       "`latitude` FLOAT NOT NULL DEFAULT 0,"
                       "`longitude` FLOAT NOT NULL DEFAULT 0,"
                       "`date_time` DATETIME NOT NULL DEFAULT NOW(),"
                       "CONSTRAINT `fk_users_gps_user_uuid` FOREIGN KEY (`user_uuid`) REFERENCES `users` (`user_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                       ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci ;" );

    DB_Icons_Update();

    JsonNode *RootNode = Json_create ();
    if (!RootNode) return(FALSE);
    if (!DB_Read ( master, RootNode, NULL, "SELECT MAX(version) AS version FROM database_version" ))
     { Json_unref(RootNode); return(FALSE); }
    gint version = Json_get_int ( RootNode, "version" );
    Json_unref(RootNode);

    if (version < 1)
     { DB_Write ( master, "ALTER TABLE domains ADD `description` VARCHAR(256) NOT NULL DEFAULT 'My domain' AFTER `email`" ); }

    if (version < 2)
     { DB_Write ( master, "ALTER TABLE domains ADD `db_version` INT(11) NOT NULL DEFAULT '0' AFTER `db_port`" ); }

    if (version < 3)
     { DB_Write ( master, "ALTER TABLE domains ADD `domain_secret` VARCHAR(128) NOT NULL AFTER `domain_uuid`" ); }

    if (version < 4)
     { DB_Write ( master, "ALTER TABLE domains ADD `image` MEDIUMTEXT NULL" ); }

    if (version < 5)
     { DB_Write ( master, "ALTER TABLE domains CHANGE `username` `owner` VARCHAR(256) NOT NULL" ); }

    if (version < 6)
     { DB_Write ( master, "ALTER TABLE domains CHANGE `owner` `owner_uuid` VARCHAR(37) NOT NULL" ); }

    if (version < 7)
     { DB_Write ( master, "ALTER TABLE users ADD `default_domain_uuid` VARCHAR(37) NOT NULL AFTER `user_uuid`" ); }

    if (version < 8)
     { DB_Write ( master, "ALTER TABLE domains CHANGE `description` `domain_name` VARCHAR(256) NOT NULL DEFAULT 'My new domain'" ); }

    if (version < 9)
     { DB_Write ( master, "ALTER TABLE domains DROP `owner_uuid`" ); }

    if (version < 10)
     { DB_Write ( master, "ALTER TABLE domains DROP `db_database`" );
       DB_Write ( master, "ALTER TABLE domains DROP `db_username`" );
       DB_Write ( master, "ALTER TABLE domains DROP `db_arch_username`" );
       DB_Write ( master, "ALTER TABLE domains DROP `db_arch_database`" );
     }

    if (version < 11)
     { DB_Write ( master, "ALTER TABLE domains ADD `archive_retention` INT(11) NOT NULL DEFAULT 700 AFTER `db_arch_port`" ); }

    if (version < 12)
     { DB_Write ( master, "ALTER TABLE domains DROP `db_hostname`" );
       DB_Write ( master, "ALTER TABLE domains DROP `db_arch_username`" );
     }

    if (version < 13)
     { DB_Write ( master, "ALTER TABLE domains DROP `db_port`" );
       DB_Write ( master, "ALTER TABLE domains DROP `db_arch_port`" );
     }

    if (version < 14)
     { DB_Write ( master, "ALTER TABLE domains DROP `db_arch_password`" ); }

    if (version < 15)
     { DB_Write ( master, "ALTER TABLE users DROP create_domain" );
       DB_Write ( master, "ALTER TABLE users DROP comment" );
     }

    if (version < 16)
     { DB_Write ( master, "ALTER TABLE users CHANGE `default_domain_uuid` `default_domain_uuid` VARCHAR(37) UNIQUE NULL" );
       DB_Write ( master, "ALTER TABLE users ADD CONSTRAINT `fk_default_domain_uuid` "
                          "FOREIGN KEY (`default_domain_uuid`) REFERENCES `domains` (`domain_uuid`) ON DELETE SET NULL ON UPDATE CASCADE" );
     }

    if (version < 17)
     { DB_Write ( master, "ALTER TABLE users DROP `salt`" );
       DB_Write ( master, "ALTER TABLE users DROP `hash`" );
     }

    if (version < 18)
     { DB_Write ( master, "ALTER TABLE users DROP `enable_token`" ); }

    if (version < 19)
     { DB_Write ( master, "ALTER TABLE users_grants CHANGE `can_recv_sms` `wanna_be_notified` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (version < 20)
     { DB_Write ( master, "ALTER TABLE users_grants CHANGE `can_send_txt` `can_send_txt_cde` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (version < 21)
     { DB_Write ( master, "ALTER TABLE icons ADD `default_mode` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL AFTER `ihm_affichage`" );
       DB_Write ( master, "ALTER TABLE icons ADD `default_color` VARCHAR(32) COLLATE utf8_unicode_ci NOT NULL AFTER `default_mode`" );
     }

    if (version < 22)
     { DB_Write ( master, "ALTER TABLE domains ADD `notif` VARCHAR(256) NOT NULL DEFAULT ''" ); }

    if (version < 23)
     { DB_Write ( master, "ALTER TABLE `icons` DROP `layer`"); }

    if (version < 24)
     { DB_Write ( master, "ALTER TABLE `icons` CHANGE `ihm_affichage` `controle` VARCHAR(32) NOT NULL DEFAULT 'static'" ); }

    if (version < 25)
     { DB_Write ( master, "ALTER TABLE domains ADD `bus_is_ssl` BOOLEAN NOT NULL DEFAULT '0'" ); }

    if (version < 26)
     { DB_Write ( master, "ALTER TABLE domains DROP `bus_is_ssl`" ); }

    if (version < 27)
     { DB_Write ( master, "ALTER TABLE `users` ADD `free_sms_api_user` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
       DB_Write ( master, "ALTER TABLE `users` ADD `free_sms_api_key` VARCHAR(64) COLLATE utf8_unicode_ci NOT NULL DEFAULT ''" );
     }

    if (version < 28)
     { DB_Write ( master, "ALTER TABLE domains ADD `mqtt_password` VARCHAR(128) NOT NULL AFTER `db_version`" );
       DB_Write ( master, "UPDATE domains SET `mqtt_password`=SHA2(RAND(), 512)" );
     }

    if (version < 29)
     { DB_Write ( master, "ALTER TABLE domains ADD `browser_password` VARCHAR(128) NOT NULL AFTER `mqtt_password`" );
       DB_Write ( master, "UPDATE domains SET `browser_password`=SHA2(RAND(), 512)" );
     }

    if (version < 30)
     { DB_Write ( master, "ALTER TABLE domains ADD `debug_dls` BOOLEAN NOT NULL DEFAULT 0 AFTER `archive_retention`" ); }

    if (version < 31)
     { DB_Write ( master, "ALTER TABLE domains ADD `audio_tech_id` VARCHAR(32) NOT NULL DEFAULT 'AUDIO' AFTER `debug_dls`" ); }

    if (version < 32)
     { DB_Write ( master, "ALTER TABLE `users` ADD `latitude` FLOAT NOT NULL DEFAULT 0" );
       DB_Write ( master, "ALTER TABLE `users` ADD `longitude` FLOAT NOT NULL DEFAULT 0" );
     }

    if (version < 33)
     { DB_Write ( master, "ALTER TABLE domains ADD `git_repo_url` VARCHAR(256) NOT NULL DEFAULT '' AFTER `audio_tech_id`" );
       DB_Write ( master, "ALTER TABLE domains ADD `git_repo_token` VARCHAR(128) NOT NULL DEFAULT '' AFTER `git_repo_url` " );
       DB_Write ( master, "ALTER TABLE domains ADD `mistral_api_key` VARCHAR(128) NOT NULL DEFAULT '' AFTER `git_repo_token` " );
     }

    if (version < 34)
     { DB_Write ( master, "ALTER TABLE domains CHANGE `archive_retention` `archive_hot_retention` INT(11) NOT NULL DEFAULT 18" );
       DB_Write ( master, "ALTER TABLE domains ADD `archive_cold_retention` INT(11) NOT NULL DEFAULT 10 AFTER `archive_hot_retention`" );
     }

    if (version < 35)
     { DB_Write ( master, "ALTER TABLE users DROP `user_id`" );
       DB_Write ( master, "ALTER TABLE users DROP INDEX `user_uuid`" );
       DB_Write ( master, "ALTER TABLE users CHANGE `user_uuid` `user_uuid` VARCHAR(37) PRIMARY KEY" );
       DB_Write ( master, "ALTER TABLE users DROP INDEX `email`" );
       DB_Write ( master, "ALTER TABLE users DROP `date_inhib`" );
     }

    if (version < 36)
     { DB_Write ( master, "ALTER TABLE domains CHANGE `notif` `notif_info` VARCHAR(256) NOT NULL DEFAULT ''" ); }

    if (version < 37)
     { DB_Write ( master, "ALTER TABLE domains ADD `notif_warning` VARCHAR(256) NOT NULL DEFAULT '' AFTER `notif_info`" ); }

    if (version < 38)
     { DB_Write ( master, "CREATE TABLE IF NOT EXISTS `users_gps` ("
                          "`user_gps_id` INT(11) NOT NULL AUTO_INCREMENT PRIMARY KEY,"
                          "`user_uuid` VARCHAR(37) NOT NULL,"
                          "`latitude` FLOAT NOT NULL DEFAULT 0,"
                          "`longitude` FLOAT NOT NULL DEFAULT 0,"
                          "`date_time` DATETIME NOT NULL DEFAULT NOW(),"
                          "CONSTRAINT `fk_users_gps_user_uuid` FOREIGN KEY (`user_uuid`) REFERENCES `users` (`user_uuid`) ON DELETE CASCADE ON UPDATE CASCADE"
                          ") ENGINE=InnoDB DEFAULT CHARSET=utf8 COLLATE=utf8_unicode_ci ;" );
       DB_Write ( master, "ALTER TABLE `users` DROP `latitude`" );
       DB_Write ( master, "ALTER TABLE `users` DROP `longitude`" );
     }

    if (version < 39)
     { DB_Write ( master, "ALTER TABLE domains ADD `ia_provider` VARCHAR(16) NOT NULL DEFAULT 'mistral' AFTER `mistral_api_key`" );
       DB_Write ( master, "ALTER TABLE domains ADD `ia_model` VARCHAR(64) NOT NULL DEFAULT '' AFTER `ia_provider`" );
     }

    if (version < 40)
     { DB_Write ( master, "ALTER TABLE domains DROP COLUMN IF EXISTS `debug_dls`" ); }

    if (version < 41)
     { DB_Write ( master, "UPDATE domains SET ia_provider='mistral' WHERE ia_provider='github'" );
       DB_Write ( master, "ALTER TABLE domains DROP COLUMN IF EXISTS `github_models_token`" );
     }

    version = 41;
    DB_Write ( master, "INSERT INTO database_version SET version='%d'", version );
    Info ( __func__, "database", "master", LOG_INFO, "Master Schema Updated to version '%d'", version );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* SQL_Field_to_Json : Intéègre un MYSQL_FIELD dans une structure JSON                                                        */
/* Entrée: Le JsonNode et le MYSQL_FIELD                                                                                      */
/* Sortie: le jsonnode est mis a jour                                                                                         */
/******************************************************************************************************************************/
 static void SQL_Field_to_Json ( JsonNode *node, MYSQL_FIELD *field, gchar *chaine )
  { if ( field->type == MYSQL_TYPE_FLOAT || field->type==MYSQL_TYPE_DOUBLE )
     { if (chaine) Json_add_double( node, field->name, atof(chaine) );
              else Json_add_null  ( node, field->name );
     }
    else if ( field->type == MYSQL_TYPE_TINY )
     { if (chaine) Json_add_bool ( node, field->name, atoi(chaine) );
              else Json_add_null ( node, field->name );
     }
    else if ( IS_NUM(field->type) )
     { if (chaine) Json_add_int  ( node, field->name, atoi(chaine) );
              else Json_add_null ( node, field->name );
     }
    else
     { Json_add_string( node, field->name, chaine ); }
  }
/******************************************************************************************************************************/
/* DB_SQL_Result_to_Json: Convertit un résultat SQL en objet JSON ou en tableau nommé                                          */
/* Entrées: le résultat SQL, le JSON récepteur, le nom du tableau ou NULL, le JSON de cache ou NULL                           */
/* Sortie: les JSON récepteurs sont mis à jour avec les champs ou le tableau et son compteur nbr_<nom>                       */
/******************************************************************************************************************************/
 static void DB_SQL_Result_to_Json ( MYSQL_RES *result, JsonNode *RootNode, gchar *array_name, JsonNode *WriteCacheNode )
  { MYSQL_ROW row;
    if (array_name)
     { gchar nbr_array_name[80];
       g_snprintf ( nbr_array_name, sizeof(nbr_array_name), "nbr_%s", array_name );
       Json_add_int ( RootNode, nbr_array_name, mysql_num_rows ( result ) );
       JsonArray *array = Json_add_array ( RootNode, array_name );
       while ((row = mysql_fetch_row ( result )))
        { JsonNode *element = Json_create ();
          for (guint cpt = 0; cpt < mysql_num_fields ( result ); cpt++)
           { MYSQL_FIELD *field = mysql_fetch_field_direct ( result, cpt );
             SQL_Field_to_Json ( element, field, row[cpt] );
           }
          Json_array_add_element ( array, element );
        }
       if (WriteCacheNode)
        { Json_copy_member_into ( RootNode, array_name, WriteCacheNode );
          Json_copy_member_into ( RootNode, nbr_array_name, WriteCacheNode );
        }
     }
    else
     { while ((row = mysql_fetch_row ( result )))
        { for (guint cpt = 0; cpt < mysql_num_fields ( result ); cpt++)
           { MYSQL_FIELD *field = mysql_fetch_field_direct ( result, cpt );
             SQL_Field_to_Json ( RootNode, field, row[cpt] );
             if (WriteCacheNode) Json_copy_member_into ( RootNode, field->name, WriteCacheNode );
           }
        }
     }
  }
/******************************************************************************************************************************/
/* DB_Transaction_Read: Lit sur le slot réservé, sans cache ; résultat JSON identique à DB_Read                              */
/* Entrées: le domaine, le slot réservé, le JSON récepteur, le nom du tableau ou NULL, la requête SQL et ses paramètres       */
/* Sortie: TRUE si la lecture a réussi, FALSE sinon ; le JSON récepteur contient les résultats                               */
/******************************************************************************************************************************/
 gboolean DB_Transaction_Read ( struct DOMAIN *domain, gint slot, JsonNode *RootNode, gchar *array_name, const gchar *format, ... )
  { va_list ap;
    va_start ( ap, format );
    gchar *query = g_strdup_vprintf ( format, ap );
    va_end ( ap );
    MYSQL *mysql = domain->db_slot[slot].db_mysql;
    if (mysql_query ( mysql, query ))
     { g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", mysql_error(mysql) );
       Info ( __func__, "database", domain->uuid, LOG_ERR, "Transaction failed: %s for '%s'", domain->mysql_last_error, query );
       if (array_name)
        { gchar nbr_array_name[80];
          g_snprintf ( nbr_array_name, sizeof(nbr_array_name), "nbr_%s", array_name );
          Json_add_int ( RootNode, nbr_array_name, 0 );
          Json_add_array ( RootNode, array_name );
        }
       g_free ( query );
       return(FALSE);
     }
    MYSQL_RES *result = mysql_store_result ( mysql );
    if (!result)
     { g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", mysql_error(mysql) );
       Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot read transaction result: %s for '%s'",
              domain->mysql_last_error, query );
       g_free ( query );
       return(FALSE);
     }
    DB_SQL_Result_to_Json ( result, RootNode, array_name, NULL );
    gboolean ok = (mysql_errno ( mysql ) == 0);
    if (!ok)
     { g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", mysql_error(mysql) );
       Info ( __func__, "database", domain->uuid, LOG_ERR, "Cannot fetch transaction result: %s for '%s'",
              domain->mysql_last_error, query );
     }
    mysql_free_result ( result );
    g_free ( query );
    return(ok);
  }
/******************************************************************************************************************************/
/* DB_Read_query: Envoie une requete en parametre au serveur de base de données                                               */
/* Entrée: le domain, le serveur de base de donnée, le json result, l'array, la requete formatée                              */
/* Warning: le cache est invalidé globalement par domaine via DB_Cache_invalidate, sinon par rétention                        */
/******************************************************************************************************************************/
 static gboolean DB_Read_query ( struct DOMAIN *domain, gboolean is_arch, gint cache_retention,
                                 JsonNode *RootNode, gchar *array_name, gchar *requete )
  { gboolean retour = FALSE;
    gchar *cache_string = NULL;

    gchar nbr_array_name[80];
    if (array_name) g_snprintf(nbr_array_name, sizeof(nbr_array_name), "nbr_%s", array_name );

    struct timeval time_start, time_end;
    gettimeofday(&time_start, NULL);
/*-------------------------------- Tentative de récupérer via le cache, sans réserver de slot SQL ---------------------------*/
    gchar cache_key[MEMCACHE_KEY_SIZE];
    gboolean use_cache = (cache_retention && MEMCACHE_Build_key ( domain, requete, cache_key, sizeof(cache_key) ));
    if (use_cache)
     { gchar *read_cache_string = MEMCACHE_Get ( domain, cache_key );
       JsonNode *ReadCacheNode = (read_cache_string ? Json_get_from_string ( read_cache_string ) : NULL);
       if (read_cache_string && !ReadCacheNode)
        { g_atomic_int_inc ( &domain->cache_errors );
          Info ( __func__, "database", domain->uuid, LOG_ERR, "DB CACHE Read Error -> invalid JSON for '%s'", requete );
        }
       g_free(read_cache_string);
       if (ReadCacheNode)
        { if (array_name)
           { Json_copy_member_into ( ReadCacheNode, array_name, RootNode );
             Json_copy_member_into ( ReadCacheNode, nbr_array_name, RootNode );
           }
          else
           { JsonObject *src_obj  = json_node_get_object(ReadCacheNode);
             JsonObject *dest_obj = json_node_get_object(RootNode);
             JsonObjectIter iter;
             const char *name;
             JsonNode *value;
             json_object_iter_init(&iter, src_obj);
             while (json_object_iter_next(&iter, &name, &value))
              { json_object_set_member(dest_obj, name, json_node_copy(value)); }
           }
          Json_unref ( ReadCacheNode );
          g_atomic_int_inc ( &domain->cache_hits );
          gettimeofday(&time_end, NULL);
          Info ( __func__, "database", domain->uuid, LOG_DEBUG, "DB OK in %.3fms with CACHE: query='%s'",
                   (time_end.tv_sec - time_start.tv_sec) * 1000.0 + (time_end.tv_usec - time_start.tv_usec) / 1000.0,
                   requete );
          return(TRUE);
        }
     }
/*--------------------------------- si pas de cache ou cache failed, on tente via SGBD ---------------------------------------*/
    MYSQL *mysql;
    gint i;
    if (is_arch) i = DB_Arch_Pool_take ( domain );
            else i = DB_Pool_take ( domain );
    if (i == -1) { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: No pool available for '%s'", requete ); return(FALSE); }

    if (is_arch) mysql = domain->arch_db_slot[i].db_mysql;
            else mysql = domain->db_slot[i].db_mysql;
    if (!mysql) { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED: db_mysql==NULL for '%s'", requete ); goto end; }

    if ( mysql_query ( mysql, requete ) )                                           /* Envoi de la requete au serveur de SGBD */
     { Info ( __func__, "database", domain->uuid, LOG_ERR, "DB FAILED (%s) for '%s'", (char *)mysql_error(mysql), requete );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", (char *)mysql_error(mysql) );
       if (array_name)
        { Json_add_int  ( RootNode, nbr_array_name, 0 );
          Json_add_array( RootNode, array_name );                            /* Ajoute un array vide en cas d'erreur SQL */
        }
       retour = FALSE; goto end;
     }

    MYSQL_RES *result = mysql_store_result ( mysql );
    if ( ! result )
     { Info ( __func__, "database", domain->uuid, LOG_WARNING, "Store_result failed (%s)", (char *) mysql_error(mysql) );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "%s", (char *)mysql_error(mysql) );
       retour = FALSE; goto end;
     }

/*------------------------------------------- Préparation de la mise en cache ------------------------------------------------*/
    JsonNode *WriteCacheNode = NULL;
    if (use_cache) WriteCacheNode = Json_create();

/*---------------------------------------- Recopie dans les buffers de sortie ------------------------------------------------*/
    DB_SQL_Result_to_Json ( result, RootNode, array_name, WriteCacheNode );
    mysql_free_result( result );

    if (WriteCacheNode)
     { cache_string = Json_to_string ( WriteCacheNode );
       Json_unref ( WriteCacheNode );
     }
    gettimeofday(&time_end, NULL);
    Info ( __func__, "database", domain->uuid, LOG_DEBUG, "DB OK in %.3fms: '%s'",
              (time_end.tv_sec - time_start.tv_sec) * 1000.0 + (time_end.tv_usec - time_start.tv_usec) / 1000.0,
              requete );
    retour = TRUE;
end:
    if (is_arch) DB_Arch_Pool_unlock ( domain, i );
            else DB_Pool_unlock ( domain, i );
/*------------------------------------- Mise en cache, après libération du slot SQL ------------------------------------------*/
    if (cache_string)
     { MEMCACHE_Set ( domain, cache_key, cache_string, cache_retention );
       g_free(cache_string);
     }
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Read_with_cache: Envoie une requete en parametre au serveur de base de données, en passant par le cache                 */
/* Entrée: le domain, le cache, le jsonnode resultat, l'array si besoin, le format de la requete et la va_list                */
/******************************************************************************************************************************/
 gboolean DB_Read_with_cache ( struct DOMAIN *domain, gint cache_retention, JsonNode *RootNode, gchar *array_name, gchar *format, ... )
  { va_list ap;

    if (!domain)
     { Info ( __func__, "database", NULL, LOG_ERR, "Domain not found. Dropping." ); return(FALSE); }

    va_start( ap, format );
    gsize taille = g_printf_string_upper_bound (format, ap);
    va_end ( ap );
    gchar *requete = g_try_malloc(taille+1);
    if (!requete)
     { Info ( __func__, "database", domain->uuid, LOG_ALERT, "DB FAILED: Memory Error for '%s'", format );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "Memory Error" );
       return(FALSE);
     }

    va_start( ap, format );
    g_vsnprintf ( requete, taille, format, ap );
    va_end ( ap );

    gboolean retour = DB_Read_query ( domain, FALSE, cache_retention, RootNode, array_name, requete );
    g_free(requete);
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Read: Envoie une requete en parametre au serveur de base de données                                                     */
/* Entrée: le format de la requete, ainsi que tous les parametres associés                                                    */
/******************************************************************************************************************************/
 gboolean DB_Read ( struct DOMAIN *domain, JsonNode *RootNode, gchar *array_name, gchar *format, ... )
  { va_list ap;

    if (!domain)
     { Info ( __func__, "database", NULL, LOG_ERR, "Domain not found. Dropping." ); return(FALSE); }

    va_start( ap, format );
    gsize taille = g_printf_string_upper_bound (format, ap);
    va_end ( ap );
    gchar *requete = g_try_malloc(taille+1);
    if (!requete)
     { Info ( __func__, "database", domain->uuid, LOG_ALERT, "DB FAILED: Memory Error for '%s'", format );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "Memory Error" );
       return(FALSE);
     }

    va_start( ap, format );
    g_vsnprintf ( requete, taille, format, ap );
    va_end ( ap );

    gboolean retour = DB_Read_query ( domain, FALSE, 0, RootNode, array_name, requete );
    g_free(requete);
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Arch_Read: Envoie une requete en parametre au serveur de base de données spécifique aux archivages                      */
/* Entrée: le format de la requete, ainsi que tous les parametres associés                                                    */
/******************************************************************************************************************************/
 gboolean DB_Arch_Read ( struct DOMAIN *domain, gint cache_retention, JsonNode *RootNode, gchar *array_name, gchar *format, ... )
  { va_list ap;

    if (!domain)
     { Info ( __func__, "database", NULL, LOG_ERR, "Domain not found. Dropping." ); return(FALSE); }

    va_start( ap, format );
    gsize taille = g_printf_string_upper_bound (format, ap);
    va_end ( ap );
    gchar *requete = g_try_malloc(taille+1);
    if (!requete)
     { Info ( __func__, "database", domain->uuid, LOG_ALERT, "DB FAILED: Memory Error for '%s'", format );
       g_snprintf ( domain->mysql_last_error, sizeof(domain->mysql_last_error), "Memory Error" );
       return(FALSE);
     }

    va_start( ap, format );
    g_vsnprintf ( requete, taille, format, ap );
    va_end ( ap );

    gboolean retour = DB_Read_query ( domain, TRUE, cache_retention, RootNode, array_name, requete );
    g_free(requete);
    return(retour);
  }
/******************************************************************************************************************************/
/* DB_Cleanup_handle_one_by_array: Appelé pour réaliser une requete cleanup a partir d'un array                               */
/* Entrée: le domaine, l'array, l'element                                                                                     */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DB_Cleanup_handle_one_by_array ( JsonArray *array, guint index, JsonNode *element, gpointer user_data )
  { struct DOMAIN *domain = user_data;

    gboolean is_archive = Json_get_bool   ( element, "archive" );
    gchar *requete      = Json_get_string ( element, "requete" );
    gint retour = FALSE;
    if (is_archive) { retour = DB_Arch_Write ( domain, "%s", requete ); }
               else { retour = DB_Write      ( domain, "%s", requete ); }

    if (retour)
     { DB_Write ( domain, "DELETE FROM cleanup WHERE cleanup_id='%d'", Json_get_int ( element, "cleanup_id" ) ); }
  }
/******************************************************************************************************************************/
/* DB_Cleanup_thread: Appelé une fois par domaine pour faire le menage dans les tables d'archivage                            */
/* Entrée: le domaine                                                                                                         */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static gpointer DB_Cleanup_thread ( gpointer data )
  { struct DOMAIN *domain = data;
    Info ( __func__, "database", domain->uuid, LOG_NOTICE, "Starting DB_Cleanup_thread" );
    gint nbr_requetes_max = 100;

encore:
    JsonNode *RootNode = Json_create();
    DB_Read ( domain, RootNode, "requetes", "SELECT * FROM cleanup ORDER BY cleanup_id ASC LIMIT %d", nbr_requetes_max );
    gint nbr_requetes = Json_get_int ( RootNode, "nbr_requetes" );
    Json_foreach_array_element ( RootNode, "requetes", DB_Cleanup_handle_one_by_array, domain );
    Json_unref ( RootNode );

    if (Global.Keep_running && nbr_requetes == nbr_requetes_max) goto encore;
end:
    g_mutex_lock ( &domain->database_cleanup_mutex );
    domain->database_cleanup_running = FALSE;
    g_cond_signal ( &domain->database_cleanup_cond );
    g_mutex_unlock ( &domain->database_cleanup_mutex );
    return(NULL);
  }
/******************************************************************************************************************************/
/* DB_Cleanup: Lance le menage dans les databases du domaine en parametre issu du g_tree                                       */
/* Entrée: le gtree                                                                                                           */
/* Sortie: false si probleme                                                                                                  */
/******************************************************************************************************************************/
 gboolean DB_Cleanup ( gpointer key, gpointer value, gpointer data )
  { struct DOMAIN *domain = value;

    if(!strcasecmp ( key, "master" )) return(FALSE);                                    /* Pas d'archive sur le domain master */

    g_mutex_lock ( &domain->database_cleanup_mutex );
    if (!domain->database_cleanup_running && g_atomic_int_get ( &Global.Keep_running ))
     { domain->database_cleanup_running = TRUE;
       if (!Run_thread_detached ( "W-CleanSQL", DB_Cleanup_thread, domain ))
        { domain->database_cleanup_running = FALSE;
          Info ( __func__, "database", domain->uuid, LOG_ERR, "Unable to start DB cleanup thread" );
        }
     }
    g_mutex_unlock ( &domain->database_cleanup_mutex );

    return(FALSE); /* False = on continue */
  }
/******************************************************************************************************************************/
/* DB_Cleanup_stop: Attend la fin du nettoyage avant la destruction du domaine                                                */
/******************************************************************************************************************************/
 void DB_Cleanup_stop ( struct DOMAIN *domain )
  { g_mutex_lock ( &domain->database_cleanup_mutex );
    while (domain->database_cleanup_running)
     { g_cond_wait ( &domain->database_cleanup_cond, &domain->database_cleanup_mutex ); }
    g_mutex_unlock ( &domain->database_cleanup_mutex );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
