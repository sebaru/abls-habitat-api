/******************************************************************************************************************************/
/* dls.c                      Gestion des dls dans l'API HTTP WebService                                                      */
/* Projet Abls-Habitat version 4.7       Gestion d'habitat                                                19.06.2022 09:24:49 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * dls.c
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
 #include <sys/sysinfo.h>
 #include <sys/prctl.h>
 #include <sys/wait.h>
 #include <errno.h>
 #include "Http.h"

 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

 struct DLS_COMPIL_THREAD_INFO
  { struct DOMAIN *domain;
    JsonNode *pluginNode;
    JsonNode *token;
  };

/******************************************************************************************************************************/
/* Dls_load: Charge la configuration et de l'agent DLS                                                                        */
/* Entrée: le domaine d'application, les headers HTTP et le node destination des donées                                       */
/* Sortie: FALSE si l'agent n'est pas trouvé                                                                                  */
/******************************************************************************************************************************/
 gboolean Dls_load ( struct DOMAIN *domain, struct ABLS_HEADERS *abls_headers, JsonNode *DstNode )
  { DB_Read ( domain, DstNode, NULL,
              "SELECT * FROM agent_dls WHERE server_uuid='%s' AND agent_tech_id='%s'",
              abls_headers->server_uuid, abls_headers->agent_tech_id );
    DB_Read ( DOMAIN_tree_get ("master"), DstNode, NULL,
              "SELECT audio_tech_id FROM domains WHERE domain_uuid='%s'",
              domain->uuid );
    return (Json_has_member ( DstNode, "agent_tech_id" ) );
  }
/******************************************************************************************************************************/
/* Dls_save_plugin: Sauvegarde les buffers de la traduction du plugin                                                         */
/* Entrée: le domaine d'application, l'utilisateur générateur de l'évènement et le PluginNode                                 */
/* Sortie: FALSE si la sauvegarde échoue                                                                                      */
/******************************************************************************************************************************/
 gboolean Dls_save_plugin ( struct DOMAIN *domain, JsonNode *token, JsonNode *PluginNode )
  { gchar *tech_id = Json_get_string ( PluginNode, "tech_id" );
    if (!tech_id) return(FALSE);

    if (Json_has_member ( PluginNode, "sourcecode" ))
     { gchar *sourcecode = Normaliser_chaine ( Json_get_string ( PluginNode, "sourcecode" ) );
       if (!sourcecode)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to normalize source code", tech_id ); return(FALSE); }
       gboolean saved = DB_Write ( domain, "UPDATE dls SET sourcecode='%s' WHERE tech_id='%s'", sourcecode, tech_id );
       g_free(sourcecode);
       if (!saved)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save source code: %s", tech_id, domain->mysql_last_error ); return(FALSE); }
     }

    gchar *errorlog = NULL, *codec = NULL;
    if (Json_has_member ( PluginNode, "errorlog" ))   errorlog   = Normaliser_chaine ( Json_get_string ( PluginNode, "errorlog" ) );
    if (Json_has_member ( PluginNode, "codec" ))      codec      = Normaliser_chaine ( Json_get_string ( PluginNode, "codec" ) );
    if ((Json_has_member ( PluginNode, "errorlog" ) && !errorlog) ||
        (Json_has_member ( PluginNode, "codec" ) && !codec))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to normalize compilation output", tech_id );
       g_free ( errorlog );
       g_free ( codec );
       return(FALSE);
     }

    gboolean saved = DB_Write ( domain, "UPDATE dls SET compil_status='%d', compil_date = NOW(), compil_time = '%d', compil_user='%s', "
                               "nbr_ligne = LENGTH(`sourcecode`)-LENGTH(REPLACE(`sourcecode`,'\n',''))+1, codec='%s', errorlog='%s', "
                               "error_count='%d', warning_count='%d' "
                               "WHERE tech_id='%s'",
                               Json_get_bool ( PluginNode, "compil_status" ),
                               Json_get_int  ( PluginNode, "compil_time" ),
                               (token ? Json_get_string ( token, "preferred_username" ) : "système"),
                               (codec ? codec : "No CodeC error"),
                               (errorlog ? errorlog : "No ErrorLog error"),
                               Json_get_int ( PluginNode, "error_count" ),
                               Json_get_int ( PluginNode, "warning_count" ),
                               tech_id );
    if (errorlog) g_free(errorlog);
    if (codec)    g_free(codec);
    DB_Cache_invalidate ( domain );                  /* La compilation réécrit mnemos, dictionnaire et syns_motifs */
    if (!saved)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save compilation: %s", tech_id, domain->mysql_last_error ); return(FALSE); }
    Info ( __func__, "dls", domain->uuid, LOG_INFO, "'%s': New source code saved in database", tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Dls_commit_plugin: Commit un plugin dans GIT                                                                               */
/* Entrée: le domaine d'application, l'utilisateur générateur de l'évènement et le PluginNode                                 */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void Dls_commit_plugin ( struct DOMAIN *domain, JsonNode *PluginNode )
  { gchar *tech_id = Json_get_string ( PluginNode, "tech_id" );
    if (!tech_id) return;

    gchar *git_repo_url = Json_get_string ( domain->config, "git_repo_url" );
    if ( !git_repo_url || !strlen(git_repo_url)) return;

    gchar *git_repo_token = Json_get_string ( domain->config, "git_repo_token" );
    if ( !git_repo_token || !strlen(git_repo_token)) return;

    if (!Json_has_member ( PluginNode, "sourcecode" )) return;

    gchar local_file_path[64];
    g_snprintf( local_file_path, sizeof(local_file_path), "/tmp/ABLS_%s_XXXXXX", tech_id );
    gint fd = mkstemp ( local_file_path );
    if (fd==-1)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': mkstemp failed", tech_id );
       return;
     }

    gchar *sourcecode = Json_get_string ( PluginNode, "sourcecode" );
    if (write ( fd, sourcecode, strlen(sourcecode) ) < 0)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': writing file failed", tech_id );
       close(fd);
       goto end;
     }
    close(fd);

    gchar repo_file_path[256];
    g_snprintf( repo_file_path, sizeof(repo_file_path), "dls/%s.dls", tech_id );
    pid_t pid = fork();
    if (pid == -1) // Erreur lors de la création du processus fils
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': fork() failed: errno=%d (%s)", tech_id, errno, strerror(errno) );
       goto end;
     }

    if (pid == 0) // Code exécuté par le processus fils
     { gchar filepath[256];
       g_snprintf(filepath, sizeof(filepath), "dls/%s.dls", tech_id );
       setenv("GIT_REPO_URL", git_repo_url, 1);
       setenv("GIT_TOKEN", git_repo_token, 1);
       setenv("REPO_FILE_PATH", repo_file_path, 1);
       setenv("LOCAL_FILE_PATH", local_file_path, 1);

       struct tm local;
       time_t temps;
       time(&temps);
       localtime_r( &temps, &local );

       char datetime[64];
       strftime(datetime, sizeof(datetime), "%Y-%m-%d %H:%M:%S", &local);
       gchar commit[256];
       g_snprintf(commit, sizeof(commit), "Mise à jour du %s", datetime );
       setenv("COMMIT_MESSAGE", commit, 1);

       execl("/bin/bash", "bash", "abls-commit-plugin.sh", (char *)NULL);

       Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': execl Error", tech_id );
       return;
     }

    int status;
    waitpid(pid, &status, 0); // Attendre que le processus fils se termine
    if (WIFEXITED(status)) Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': plugin committed", tech_id );
                      else Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': commit plugin error", tech_id );
end:
    unlink(local_file_path);
  }
/******************************************************************************************************************************/
/* Dls_Send_Reload_to_master: Demande au Master de recompilé et updater un plugin                                             */
/* Entrée: le domain et le tech_id                                                                                            */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Dls_Send_Reload_to_master ( struct DOMAIN *domain, gchar *tech_id )
  { if (!tech_id) return;

    JsonNode *ToAgentNode = Json_create();
    if (ToAgentNode)
     { Json_add_string ( ToAgentNode, "tech_id", tech_id );
       MQTT_Send_to_domain  ( domain, ToAgentNode, "DLS/RELOAD/%s", tech_id );
       Json_unref( ToAgentNode );

       gchar *tech_id_safe = Normaliser_chaine ( tech_id );
       if (tech_id_safe)                         /* RAZ FdL des seuls messages supprimés, les autres sont restaurés par DLS */
        { DB_Write ( domain, "UPDATE histo_msgs AS h SET date_fin=NOW() "
                             "WHERE h.tech_id='%s' AND h.date_fin IS NULL "
                             "AND NOT EXISTS (SELECT 1 FROM msgs AS m WHERE m.tech_id=h.tech_id AND m.acronyme=h.acronyme)",
                             tech_id_safe );
          g_free(tech_id_safe);
        }
       else Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Error normalize tech_id.", tech_id );
     } else Info ( __func__, "dls", domain->uuid, LOG_ALERT, "Memory error for '%s'", tech_id );
  }
/******************************************************************************************************************************/
/* Dls_Compil_one: Traduction d'un module                                                                                     */
/* Entrée: les elements de la traduction                                                                                      */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Dls_Compil_one ( struct DOMAIN *domain, JsonNode *token, JsonNode *plugin )
  { if (!domain || !plugin || !Json_has_member ( plugin, "tech_id" ))
     { Info ( __func__, "dls", domain ? domain->uuid : NULL, LOG_ERR, "Invalid plugin compilation context" ); return; }

    gchar *tech_id = Json_get_string ( plugin, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Missing or invalid plugin tech_id" ); return; }

    if (Dls_Apply_package ( domain, plugin ) == FALSE)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Error when applying package / sourcode. Dropping.", tech_id ); return; }

    Dls_Apply_params ( domain, plugin );
    Dls_traduire_plugin ( domain, plugin );                /* Le résultat de la traduction est dans le pluginNode directement */
    if (!Dls_save_plugin ( domain, token, plugin ))
     { Json_add_bool ( plugin, "compil_status", FALSE ); return; }

    if (Json_has_member ( plugin, "compil_status" ) && Json_get_bool ( plugin, "compil_status" ) &&
        Json_has_member ( plugin, "error_count" ) && Json_get_int ( plugin, "error_count" ) == 0 )
     { Dls_commit_plugin ( domain, plugin );
       Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': Parsing OK, sending Compil Order to Master Agent", tech_id );
       Dls_Send_Reload_to_master ( domain, tech_id );
       if (Json_has_member ( plugin, "need_remap" ) && Json_get_bool ( plugin, "need_remap" ))
        { MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" ); }
     } else Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Parsing Failed.", tech_id );
  }
/******************************************************************************************************************************/
/* Dls_compil_agent_plugin_thread: Compilation d'un plugin d'agent depuis un thread détaché                                   */
/* Entrée: les parametres du thread                                                                                           */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static gpointer Dls_compil_agent_plugin_thread ( gpointer data )
  { struct DLS_COMPIL_THREAD_INFO *info = data;
    Dls_Compil_one ( info->domain, NULL, info->pluginNode );
    Json_unref ( info->pluginNode );
    g_free(info);
    return(NULL);
  }
/******************************************************************************************************************************/
/* Dls_create_agent_plugin: Crée (ou met à jour) le plugin D.L.S associé à un agent, puis le compile                          */
/* Entrée: le domaine, le tech_id, la description et la classe de l'agent                                                     */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Dls_create_agent_plugin ( struct DOMAIN *domain, gchar *tech_id, gchar *description, gchar *agent_classe )
  { if (!domain || !tech_id || !agent_classe) return(FALSE);
    if (!description || !strlen(description)) description = tech_id;

    gchar *tech_id_safe     = Normaliser_chaine ( tech_id );
    gchar *description_safe = Normaliser_chaine ( description );
    gchar *classe_safe      = Normaliser_chaine ( agent_classe );
    gboolean retour = FALSE;
    if (!(tech_id_safe && description_safe && classe_safe))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin normalization failed", tech_id ); goto end; }

    retour = DB_Write ( domain,
                        "INSERT INTO dls SET "
                        "tech_id=UPPER('%s'), shortname='%s', name='%s', package='Agent_%s', enable=1, syn_id=2 "
                        "ON DUPLICATE KEY UPDATE shortname=VALUES(shortname), name=VALUES(name), package=VALUES(package)",
                        tech_id_safe, description_safe, description_safe, classe_safe );
    if (!retour)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin creation failed: %s", tech_id, domain->mysql_last_error );
       goto end;
     }
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': D.L.S plugin created for agent class '%s'", tech_id, agent_classe );

    struct DLS_COMPIL_THREAD_INFO *info = g_try_malloc0 ( sizeof ( struct DLS_COMPIL_THREAD_INFO ) );
    JsonNode *PluginNode = Json_create();
    if (!info || !PluginNode)
     { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "'%s': Memory error, plugin not compiled", tech_id );
       if (info) g_free(info);
       if (PluginNode) Json_unref ( PluginNode );
       goto end;
     }
    gchar *upper_tech_id = g_ascii_strup ( tech_id_safe, -1 );
    Json_add_string ( PluginNode, "tech_id", upper_tech_id );
    info->domain     = domain;
    info->pluginNode = PluginNode;

    gchar thread_name[16];                                                       /* Les noms de threads Linux sont limités à 15 */
    g_snprintf ( thread_name, sizeof(thread_name), "W-CC-%s", upper_tech_id );
    g_free(upper_tech_id);
    if (!Run_thread_detached ( thread_name, Dls_compil_agent_plugin_thread, info ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Unable to start compilation thread", tech_id );
       Json_unref ( PluginNode );
       g_free(info);
     }
end:
    if (tech_id_safe)     g_free(tech_id_safe);
    if (description_safe) g_free(description_safe);
    if (classe_safe)      g_free(classe_safe);
    return(retour);
  }
/******************************************************************************************************************************/
/* Dls_remove_plugin: Supprime un plugin D.L.S et demande son déchargement au master                                          */
/* Entrée: le domaine et le tech_id du plugin                                                                                 */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Dls_remove_plugin ( struct DOMAIN *domain, gchar *tech_id )
  { if (!domain || !tech_id) return(FALSE);

    gchar *tech_id_safe = Normaliser_chaine ( tech_id );
    if (!tech_id_safe)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Normalize error, plugin not removed", tech_id ); return(FALSE); }

    gboolean retour = DB_Write ( domain, "DELETE FROM dls WHERE tech_id='%s'", tech_id_safe );
    g_free(tech_id_safe);
    if (!retour)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin removal failed: %s", tech_id, domain->mysql_last_error );
       return(FALSE);
     }
    Dls_Send_Reload_to_master ( domain, tech_id );
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': D.L.S plugin removed", tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* DLS_Compil_one_by_thread: Traduction d'un module depuis un _thread spécifique                                              */
/* Entrée: les parametres du thread                                                                                           */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void *DLS_Compil_one_by_thread ( struct DLS_COMPIL_THREAD_INFO *info )
  { struct DOMAIN *domain = info->domain;
    JsonNode *plugin      = info->pluginNode;
    JsonNode *token       = info->token;
    g_free(info);
    gchar *tech_id   = Json_get_string ( plugin, "tech_id" );
    gchar chaine[128];
    g_snprintf( chaine, sizeof(chaine), "W-CC-%s", tech_id );                                      /* Positionne le nom noyau */
    gchar *upper_name = g_ascii_strup ( chaine, -1 );
    prctl(PR_SET_NAME, upper_name, 0, 0, 0 );
    g_free(upper_name);

    Dls_Compil_one ( domain, token, plugin );
    g_mutex_lock ( &Global.Nbr_compil_mutex );                 /* Increment le nombre de thread de compilation en parallelle */
    Global.Nbr_compil--;
    g_mutex_unlock ( &Global.Nbr_compil_mutex );
    return(NULL);
  }
/******************************************************************************************************************************/
/* DLS_Compil_with_array: Traduction de tous les DLS de l'array en parametre                                                  */
/* Entrée: le domain, l'array, le token                                                                                       */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DLS_Compil_with_array ( struct DOMAIN *domain, JsonNode *token, JsonArray *array )
  { pthread_t TID;
    pthread_attr_t attr;                                                      /* Attribut de thread pour parametrer le module */
    if ( pthread_attr_init(&attr) )                                                 /* Initialisation des attributs du thread */
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "pthread_attr_init failed." ); return; }

    if ( pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) )                       /* On le laisse joinable au boot */
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "pthread_setdetachstate failed." );
       pthread_attr_destroy ( &attr );
       return;
     }

    GList *PluginsArray = json_array_get_elements ( array );
    GList *plugins = PluginsArray;
    while(plugins)
     { JsonNode *pluginNode = plugins->data;
       gchar *tech_id = Json_get_string ( pluginNode, "tech_id" );
       while (Global.Nbr_compil >= get_nprocs()) sched_yield();                    /* Attente libération d'un slot processeur */
       struct DLS_COMPIL_THREAD_INFO *info = g_try_malloc0 ( sizeof ( struct DLS_COMPIL_THREAD_INFO ) );
       if (info)
        { info->domain     = domain;
          info->pluginNode = pluginNode;
          info->token      = token;
          g_mutex_lock ( &Global.Nbr_compil_mutex );           /* Increment le nombre de thread de compilation en parallelle */
          Global.Nbr_compil++;                             /* fait +1 avant de lancer le pthread pour etre sur que le thread demarre */
          if ( pthread_create( &TID, &attr, (void *)DLS_Compil_one_by_thread, info ) )
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': pthread_create failed.", tech_id );
             Global.Nbr_compil--; /* Démarrage failed */
             g_free(info);
           }
          g_mutex_unlock ( &Global.Nbr_compil_mutex );
        }
       else { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "'%s': memory error.", tech_id ); }
       plugins = g_list_next(plugins);
     }
    g_list_free(PluginsArray);
    pthread_attr_destroy ( &attr );
  }
/******************************************************************************************************************************/
/* DLS_Compil_with_pattern: Traduction de tous les DLS du domain ayant un pattern inside                                      */
/* Entrée: le domain, le pattern                                                                                              */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void DLS_Compil_with_pattern ( struct DOMAIN *domain, JsonNode *token, gchar *pattern )
  { JsonNode *pluginsNode = Json_create();
    if (!pluginsNode)
     { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "Memory Error for pluginsNode. Compil aborted." ); return; }

    gboolean retour = DB_Read ( domain, pluginsNode, "plugins",
                                "SELECT dls_id, tech_id FROM dls AS d WHERE d.sourcecode LIKE '%%%s:%%' ",
                                pattern );
    if (retour)
     { gint nbr_plugin = Json_get_int ( pluginsNode, "nbr_plugins" );
       Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "Start compiling %03d plugins (with pattern'%s').", nbr_plugin, pattern );
       gint compil_top = Global.Top;
       DLS_Compil_with_array ( domain, token, Json_get_array ( pluginsNode, "plugins" ) );
       while(Global.Nbr_compil) sched_yield();                                             /* Attente de toutes les compilations */
       Info ( __func__, "dls", domain->uuid, LOG_INFO, "Compil %03d plugins in %06.1fs", nbr_plugin, (Global.Top - compil_top)/10.0 );
     } else Info ( __func__, "dls", domain->uuid, LOG_ERR, "Database Error searching for plugins. Compil aborted." );
    Json_unref ( pluginsNode );
  }
/******************************************************************************************************************************/
/* DLS_LIST_request_get: Liste les modules DLS                                                                                */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_LIST_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "dls",
                                "SELECT d.dls_id, d.tech_id, d.package, d.syn_id, d.name, d.shortname, d.enable, "
                                "d.compil_status, d.compil_date, d.compil_time, d.compil_user, d.warning_count, d.error_count, "
                                "d.nbr_compil, d.nbr_ligne, ps.page as ppage, s.page as page "
                                "FROM dls AS d "
                                "INNER JOIN syns as s  ON d.syn_id = s.syn_id "
                                "INNER JOIN syns as ps ON s.parent_id = ps.syn_id "
                                "WHERE s.access_level<='%d' ORDER BY d.tech_id", user_access_level );

    retour &= DB_Read ( domain, RootNode, NULL,
                        "SELECT agent_tech_id AS master_hostname FROM agent_server WHERE is_master=1" );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "List of D.L.S", RootNode );
  }
/******************************************************************************************************************************/
/* DLS_SOURCE_request_get: Renvoie la code source DLS d'un module                                                             */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_SOURCE_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  {
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, url_param, "tech_id" ))   return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id = Normaliser_chaine ( Json_get_string ( url_param, "tech_id" ) );         /* Formatage correct des chaines */
    if (!tech_id) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT d.dls_id, d.tech_id, d.package, d.syn_id, d.name, d.shortname, d.enable, d.compil_status, "
                                "d.error_count, d.warning_count, d.compil_time, "
                                "d.nbr_compil, d.nbr_ligne, d.compil_date, ps.page as ppage, s.page as page, "
                                "d.sourcecode, d.errorlog "
                                "FROM dls AS d "
                                "INNER JOIN syns as s  ON d.syn_id = s.syn_id "
                                "INNER JOIN syns as ps ON s.parent_id = ps.syn_id "
                                "WHERE s.access_level<='%d' AND tech_id='%s'", user_access_level, tech_id );
    g_free(tech_id);

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "SourceCode sent", RootNode );
  }
/******************************************************************************************************************************/
/* DLS_RENAME_request_post: Appelé depuis libsoup pour renommer un tech_id                                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RENAME_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;

    if (Http_fail_if_has_not ( domain, path, msg, request, "old_tech_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "new_tech_id" )) return;

    if (!strcasecmp ( Json_get_string ( request, "old_tech_id" ), "SYS" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "SYS can not be renamed", NULL ); return; }

    if (!String_is_valid_tech_id ( Json_get_string ( request, "new_tech_id" ) ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "new_tech_id is not a valid tech ID", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *old_tech_id_safe = Normaliser_chaine ( Json_get_string ( request, "old_tech_id" ) );
    gchar *new_tech_id      = Json_get_string ( request, "new_tech_id" );
    gchar *new_tech_id_safe = Normaliser_chaine ( new_tech_id );
    if (!(old_tech_id_safe && new_tech_id_safe))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Normalize error", NULL );
       goto end;
     }

    DB_Read ( domain, RootNode, NULL, "SELECT tech_id FROM dls WHERE tech_id='%s'", new_tech_id_safe );
    if ( Json_has_member ( RootNode, "tech_id" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Target tech_id already exists", NULL ); goto end; }

    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s:', '%s:')", old_tech_id_safe, new_tech_id_safe );
    DB_Write ( domain, "UPDATE dls SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id_safe, old_tech_id_safe );
    DB_Write ( domain, "UPDATE mappings SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id_safe, old_tech_id_safe );
    DB_Write ( domain, "UPDATE tableau_map SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id_safe, old_tech_id_safe );
    DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='UPDATE histo_bit SET `tech_id` = \"%s\" WHERE `tech_id` = \"%s\"'",
               new_tech_id_safe, old_tech_id_safe );
    DLS_Compil_with_pattern ( domain, token, new_tech_id );
    MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" );
    Audit_log ( domain, token, "DLS", "Plugin '%s' renamed to '%s'", old_tech_id_safe, new_tech_id_safe );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Rename done.", NULL );
end:
    Json_unref ( RootNode );
    if (old_tech_id_safe) g_free(old_tech_id_safe);
    if (new_tech_id_safe) g_free(new_tech_id_safe);
  }
/******************************************************************************************************************************/
/* DLS_RENAME_BIT_request_post: Appelé depuis libsoup pour renommer un bit interne                                            */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RENAME_BIT_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id"  )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "old_acronyme" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "new_acronyme" )) return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id           = Json_get_string ( request, "tech_id" );
    gchar *tech_id_safe      = Normaliser_chaine ( tech_id );
    gchar *old_acronyme_safe = Normaliser_chaine ( Json_get_string ( request, "old_acronyme" ) );

    g_strcanon ( Json_get_string( request, "new_acronyme" ), "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghijklmnopqrstuvwxyz_", '_' );
    gchar *new_acronyme_safe = Normaliser_chaine ( Json_get_string ( request, "new_acronyme" ) );
    if (!(tech_id_safe && old_acronyme_safe && new_acronyme_safe))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Normalize error", NULL );
       goto end;
     }

    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s:%s', '%s:%s')",
               tech_id_safe, old_acronyme_safe, tech_id_safe, new_acronyme_safe );
    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s', '%s') WHERE tech_id='%s'",
               old_acronyme_safe, new_acronyme_safe, tech_id_safe );
    DB_Write ( domain, "UPDATE mappings SET `acronyme` ='%s' WHERE `tech_id` = '%s' AND `acronyme` = '%s'",
               new_acronyme_safe, tech_id_safe, old_acronyme_safe );
    DB_Write ( domain, "UPDATE tableau_map SET `acronyme` ='%s' WHERE `tech_id` = '%s' AND `acronyme` = '%s'",
               new_acronyme_safe, tech_id_safe, old_acronyme_safe );
    DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='UPDATE histo_bit SET `acronyme` = \"%s\" "
                       "WHERE `tech_id` = \"%s\" AND `acronyme` = \"%s\"'",
               new_acronyme_safe, tech_id_safe, old_acronyme_safe );
    DLS_Compil_with_pattern ( domain, token, tech_id );
    MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" );
    Audit_log ( domain, token, "DLS", "Bit '%s:%s' renamed to '%s:%s'", tech_id_safe, old_acronyme_safe, tech_id_safe, new_acronyme_safe );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Rename done.", NULL );
end:
    Json_unref ( RootNode );
    if (tech_id_safe)      g_free(tech_id_safe);
    if (old_acronyme_safe) g_free(old_acronyme_safe);
    if (new_acronyme_safe) g_free(new_acronyme_safe);
  }
/******************************************************************************************************************************/
/* DLS_SET_request_post: Appelé depuis libsoup pour éditer ou creer un dls                                                    */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour = FALSE;
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))   return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "syn_id" ))    return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "name" ))      return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "shortname" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "package" ))   return;

    if (!String_is_valid_tech_id ( Json_get_string ( request, "tech_id" ) ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "tech_id is not a valid tech ID", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id   = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );
    gchar *name      = Normaliser_chaine ( Json_get_string( request, "name" ) );
    gchar *shortname = Normaliser_chaine ( Json_get_string( request, "shortname" ) );
    gchar *package   = Normaliser_chaine ( Json_get_string( request, "package" ) );
    if (!(tech_id && name && shortname && package))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); goto end; }

    gint   syn_id    = Json_get_int ( request, "syn_id" );

    if (Json_has_member ( request, "dls_id" ) )                                                    /* Edition d'un module DLS */
     { gint dls_id = Json_get_int ( request, "dls_id" );
       DB_Read ( domain, RootNode, NULL, "SELECT tech_id FROM dls WHERE dls_id='%d'", dls_id );

       if ( !Json_has_member ( RootNode, "tech_id" ) )
        { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "DLS unknown", RootNode ); goto end; }

       retour = DB_Write ( domain, "UPDATE dls INNER JOIN syns USING(`syn_id`) "
                                   "SET syn_id='%d', shortname='%s', name='%s', package='%s' WHERE dls_id='%d' "
                                   "AND syns.access_level <= %d",
                                    syn_id, shortname, name, package, dls_id, user_access_level );

       if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); goto end; }
       Audit_log ( domain, token, "DLS", "Plugin '%s' updated", Json_get_string ( request, "tech_id" ) );
       DLS_COMPIL_request_post ( domain, token, path, msg, request );
       Http_Send_json_response ( msg, SOUP_STATUS_OK, "DLS changed", RootNode );
     }
    else                                                                                             /* Ajout d'un module DLS */
     { DB_Read ( domain, RootNode, NULL, "SELECT access_level FROM syns WHERE syn_id='%d'", syn_id ); /* Droit sur ce level ? */

       if ( !Json_has_member ( RootNode, "access_level" ) )
        { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "SYN unknown", RootNode ); goto end; }
       gint syn_access_level = Json_get_int ( RootNode, "access_level" );
       if ( user_access_level < syn_access_level )
        { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", RootNode ); goto end; }

       retour = DB_Write ( domain, "INSERT INTO dls SET syn_id='%d', tech_id='%s', shortname='%s', name='%s', package='%s'",
                                   syn_id, tech_id, shortname, name, package );                 /* Création, sans compilation */
       if (retour) Audit_log ( domain, token, "DLS", "Plugin '%s' created", tech_id );
     }

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); }
    else Http_Send_json_response ( msg, SOUP_STATUS_OK, "DLS added", RootNode );

end:
    if (tech_id)   g_free(tech_id);
    if (name)      g_free(name);
    if (shortname) g_free(shortname);
    if (package)   g_free(package);
  }
/******************************************************************************************************************************/
/* DLS_DELETE_request: Supprime un module DLS                                                                                 */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_DELETE_request ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" ))   return;

    gchar *tech_id = Json_get_string( request, "tech_id" );
    if (!strcasecmp ( tech_id, "SYS" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "System DLS cannot be deleted", NULL );
       return;
     }
    gchar *tech_id_safe = Normaliser_chaine ( tech_id );
    if (!tech_id_safe) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }

    JsonNode *PluginNode = Json_create();
    if (!PluginNode)
     { g_free(tech_id_safe);
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL );
       return;
     }
    gboolean retour = DB_Read ( domain, PluginNode, NULL,
                                "SELECT dls.tech_id, syns.access_level FROM dls INNER JOIN syns USING(`syn_id`) "
                                "WHERE dls.tech_id='%s'", tech_id_safe );
    g_free(tech_id_safe);
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, PluginNode ); return; }
    if (!Json_has_member ( PluginNode, "tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", PluginNode ); return; }
    if (user_access_level < Json_get_int ( PluginNode, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", PluginNode ); return; }
    Json_unref ( PluginNode );

    if (!Dls_remove_plugin ( domain, tech_id ))
     { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, NULL ); return; }

    Audit_log ( domain, token, "DLS", "Plugin '%s' deleted", tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S deleted", NULL );
  }
/******************************************************************************************************************************/
/* DLS_MONITOR_request_get: Renvoie les internals du dls en parametre                                                       */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_MONITOR_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { gchar *table = NULL;
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, url_param, "tech_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, url_param, "classe" ))  return;
    gchar *tech_id = Json_get_string ( url_param, "tech_id" );
    gchar *classe = Json_get_string ( url_param, "classe" );                            /* Récupération de la classe demandée */

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

         if ( ! strcasecmp ( classe, "DI" ) )       table = "mnemos_DI";
    else if ( ! strcasecmp ( classe, "AI" ) )       table = "mnemos_AI";
    else if ( ! strcasecmp ( classe, "DO" ) )       table = "mnemos_DO";
    else if ( ! strcasecmp ( classe, "AO" ) )       table = "mnemos_AO";
    else if ( ! strcasecmp ( classe, "CI" ) )       table = "mnemos_CI";
    else if ( ! strcasecmp ( classe, "CH" ) )       table = "mnemos_CH";
    else if ( ! strcasecmp ( classe, "MONO" ) )     table = "mnemos_MONO";
    else if ( ! strcasecmp ( classe, "BI" ) )       table = "mnemos_BI";
    else if ( ! strcasecmp ( classe, "REGISTRE" ) ) table = "mnemos_REGISTRE";
    else if ( ! strcasecmp ( classe, "VISUEL" ) )   table = "mnemos_VISUEL";
    else if ( ! strcasecmp ( classe, "WATCHDOG" ) ) table = "mnemos_WATCHDOG";
    else if ( ! strcasecmp ( classe, "MSG" ) )      table = "msgs";
    else { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Wrong Class", RootNode ); return; }

    gchar *tech_id_safe = Normaliser_chaine ( tech_id );                                     /* Formatage correct des chaines */
    if (!tech_id_safe) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); return; }

    gboolean retour = DB_Read ( domain, RootNode, classe,
                                "SELECT m.*, map.agent_tech_id, map.agent_acronyme FROM %s AS m "
                                "INNER JOIN dls AS d USING(tech_id) "
                                "INNER JOIN syns AS s USING(syn_id) "
                                "LEFT JOIN mappings AS map ON (map.tech_id=m.tech_id AND map.acronyme=m.acronyme) "
                                "WHERE s.access_level<='%d' AND (m.tech_id='%s' OR map.agent_tech_id='%s') "
                                "ORDER BY acronyme",
                                 table, user_access_level, tech_id_safe, tech_id_safe );
    g_free(tech_id_safe);

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Internals given", RootNode );
  }
/******************************************************************************************************************************/
/* DLS_ENABLE_request_post: Appelé depuis libsoup pour activer ou desactiver un module D.L.S                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_ENABLE_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "enable" ))  return;

    gchar *tech_id  = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );
    gboolean enable = Json_get_bool ( request, "enable" );

    gboolean retour = DB_Write ( domain, "UPDATE dls INNER JOIN syns USING(`syn_id`) "
                                         "SET enable=%d WHERE dls.tech_id='%s'AND syns.access_level <= %d",
                                         enable, tech_id, user_access_level );
    g_free(tech_id);

    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, NULL ); return; }
    MQTT_Send_to_domain ( domain, request, "DLS/SET" );
    Audit_log ( domain, token, "DLS", "Plugin '%s' %s", Json_get_string ( request, "tech_id" ), enable ? "enabled" : "disabled" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S enable OK", NULL );
  }
/******************************************************************************************************************************/
/* DLS_RESTART_request_post: Appelé depuis libsoup pour restarter un module D.L.S                                             */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RESTART_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    /*gint user_access_level = Json_get_int ( token, "access_level" );*/

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" )) return;

    gchar *tech_id  = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );
    JsonNode *ToAgentNode = Json_create();
    if (ToAgentNode)
     { Json_add_string ( ToAgentNode, "tech_id", tech_id );
       MQTT_Send_to_domain ( domain, ToAgentNode, "DLS/RESTART" );                          /* Envoi du restart au master */
       Json_unref( ToAgentNode );
     }
    Audit_log ( domain, token, "DLS", "Plugin '%s' restarted", Json_get_string ( request, "tech_id" ) );
    g_free(tech_id);
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S restarted", NULL );
  }
/******************************************************************************************************************************/
/* DLS_REMAP_request_post: Demande au moteur D.L.S de recharger les mappings                                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_REMAP_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" );
    Audit_log ( domain, token, "DLS", "Mappings reload requested" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S mappings reload requested", NULL );
  }
/******************************************************************************************************************************/
/* DLS_RELOAD_HORLOGES_TICK_request_post: Demande au moteur D.L.S de recharger les ticks horloges                             */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RELOAD_HORLOGES_TICK_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    MQTT_Send_to_domain ( domain, NULL, "DLS/RELOAD_HORLOGE_TICK" );
    Audit_log ( domain, token, "DLS", "Horloge ticks reload requested" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S horloge ticks reload requested", NULL );
  }
/******************************************************************************************************************************/
/* Dls_compil_pool_worker: Exécute une tâche de compilation DLS du pool partagé                                               */
/* Entrée: data - paramètres de compilation, user_data - non utilisé                                                          */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Dls_compil_pool_worker ( gpointer data, gpointer user_data )
  { struct DLS_COMPIL_THREAD_INFO *info = data;
    (void)user_data;

    g_atomic_int_inc ( &Global.dls_compil_pool_busy );
    Dls_Compil_one ( info->domain, info->token, info->pluginNode );
    Json_unref ( info->pluginNode );
    Json_unref ( info->token );
    g_free ( info );
    g_atomic_int_add ( &Global.dls_compil_pool_busy, -1 );
  }
/******************************************************************************************************************************/
/* DLS_COMPIL_ALL_request_post: Traduction de tous les DLS du domain vers le langage C                                        */
/* Entrée: les elements libsoup                                                                                               */
/* Sortie: resultat de la mise en file, les compilations se poursuivent en arriere-plan                                      */
/******************************************************************************************************************************/
 void DLS_COMPIL_ALL_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (!Global.dls_compil_pool)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "DLS compilation pool is unavailable" );
       Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "DLS compilation pool is unavailable", NULL );
       return;
     }

    gint dls_package_id = Json_has_member ( request, "dls_package_id" ) ? Json_get_int ( request, "dls_package_id" ) : 0;
    gint user_access_level = Json_get_int ( token, "access_level" );
    Audit_log ( domain, token, "DLS", "Compile all D.L.S triggered (package_id=%d)", dls_package_id );

    JsonNode *plugins = Json_create();
    if (!plugins)
     { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "Memory error creating plugin list" );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Not enough memory", NULL );
       return;
     }
    gboolean retour = DB_Read ( domain, plugins, "plugins",
                                "SELECT dls_id, tech_id, access_level FROM dls AS d "
                                "INNER JOIN syns AS s USING(`syn_id`) "
                                "LEFT JOIN dls_packages AS p ON d.package = p.name "
                                "WHERE s.access_level <= %d "
                                "AND (%d = 0 OR p.dls_package_id = %d) "
                                "ORDER BY d.tech_id", user_access_level, dls_package_id, dls_package_id );
    if (!retour)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Database error searching for plugins" );
       Json_unref ( plugins );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to load plugins for compilation", NULL );
       return;
     }
    JsonArray *array = Json_get_array ( plugins, "plugins" );
    if (!array)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to prepare plugin compilation list" );
       Json_unref ( plugins );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to prepare compilation", NULL );
       return;
     }

    guint selected = json_array_get_length ( array );
    gboolean submission_failed = FALSE;
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "Start compiling %u plugins (with dls_package_id=%d).",
           selected, dls_package_id );

    for (guint index = 0; index < selected; index++)
     { JsonNode *plugin = json_array_get_element ( array, index );
       struct DLS_COMPIL_THREAD_INFO *info = g_try_malloc0 ( sizeof ( struct DLS_COMPIL_THREAD_INFO ) );
       if (!info)
        { submission_failed = TRUE;
          Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Unable to allocate compilation task",
                 Json_get_string ( plugin, "tech_id" ) );
          continue;
        }
       info->domain = domain;
       info->token = json_node_ref ( token );
       info->pluginNode = json_node_ref ( plugin );
       if (!Run_thread_pool_push ( Global.dls_compil_pool, info ))
        { /* The unlimited GLib pool still queues the task when creating a worker fails. */
          submission_failed = TRUE;
          Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to start a compilation worker; task remains queued" );
        }
     }

    Json_unref ( plugins );
    if (submission_failed)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Compilation partially queued; check API logs", NULL ); }
    else Http_Send_json_response ( msg, SOUP_STATUS_OK, "Compiling All D.L.S", NULL );
  }
/******************************************************************************************************************************/
/* DLS_COMPIL_request_post: Traduction du fichier en paramètre du langage DLS vers le langage C                               */
/* Entrée: les elements libsoup                                                                                               */
/* Sortie: TRAD_DLS_OK, _WARNING ou _ERROR                                                                                    */
/******************************************************************************************************************************/
 void DLS_COMPIL_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour;

    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" )) return;
    gint user_access_level = Json_get_int ( token, "access_level" );

    JsonNode *PluginNode = Http_json_node_create ( msg );
    if (!PluginNode) return;

    gchar *tech_id = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );

    retour = DB_Read ( domain, PluginNode, NULL,
                       "SELECT dls_id, tech_id, access_level FROM dls "
                       "INNER JOIN syns USING(`syn_id`) "
                       "WHERE tech_id='%s' AND syns.access_level <= %d", tech_id, user_access_level );
    g_free(tech_id);

    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, NULL ); goto end; }
    if (!Json_has_member ( PluginNode, "dls_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", NULL ); goto end; }
    if ( user_access_level < Json_get_int ( PluginNode, "access_level" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", NULL ); goto end; }


/********************************************* Compilation du plugin **********************************************************/
    tech_id = Json_get_string ( PluginNode, "tech_id" );
    if (Json_has_member ( request, "sourcecode" ))                                       /* Recopie du sourcecode s'il existe */
     { Json_add_string ( PluginNode, "sourcecode", Json_get_string ( request, "sourcecode" ) ); }
    Dls_Compil_one ( domain, token, PluginNode );                                       /* Compilation du plugin en parametre */

/************************************************** S'agit-il d'un package ? **************************************************/
    JsonNode *RootNode = Http_json_node_create( msg );                                               /* RootNode for response */
    if (!RootNode) goto end;
    gboolean compil_status = Json_get_bool ( PluginNode, "compil_status" );
    gint     compil_time   = Json_get_int  ( PluginNode, "compil_time" );

    Json_add_string ( RootNode, "tech_id", tech_id );
    Json_add_bool   ( RootNode, "compil_status", compil_status );
    Json_add_int    ( RootNode, "compil_time",   compil_time );
    Json_add_string ( RootNode, "errorlog",      Json_get_string ( PluginNode, "errorlog" ) );
    Json_add_int    ( RootNode, "error_count",   Json_get_int    ( PluginNode, "error_count" ) );
    Json_add_int    ( RootNode, "warning_count", Json_get_int    ( PluginNode, "warning_count" ) );

    if (!compil_status)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Compil Failed", RootNode ); goto end; }

    if (Json_get_int ( PluginNode, "error_count" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Error found", RootNode ); goto end; }

    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': Parsing OK (in %06.1fs), sending Compil Order to Master Agent", tech_id, compil_time/10.0 );
    Audit_log ( domain, token, "DLS", "Plugin '%s' compiled successfully", tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK,
                              ( Json_get_int ( PluginNode, "warning_count" ) ? "Warning found" : "Traduction OK" ),
                              RootNode );
end:
    Json_unref ( PluginNode );
  }
/******************************************************************************************************************************/
/* RUN_DLS_PLUGINS_request_post: Repond aux requests DLS_PLUGINS depuis les agents                                            */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_DLS_PLUGINS_request_get ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *url_param )
  { JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gboolean retour = DB_Read ( domain, RootNode, "plugins",
                                "SELECT tech_id, shortname, name FROM dls" );
    Json_add_bool ( RootNode, "api_cache", TRUE );                                          /* Active la cache sur les agents */
    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "dls plugins sent", RootNode );
  }
/******************************************************************************************************************************/
/* RUN_DLS_LOAD_request_get: Repond aux requests DLS_LOAD depuis les agents                                                   */
/* Entrées: les elements libsoup                                                                                              */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 void RUN_DLS_LOAD_request_get ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *url_param )
  { if (Http_fail_if_has_not ( domain, path, msg, url_param, "tech_id")) return;
    gchar *requested_tech_id = Json_get_string ( url_param, "tech_id" );
    if (!String_is_valid_tech_id ( requested_tech_id))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid tech_id", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id = Normaliser_chaine ( requested_tech_id );
    if (!tech_id)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to normalize tech_id", RootNode ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                               "SELECT tech_id, shortname, name, codec, enable FROM dls WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_BI",       "SELECT * FROM mnemos_BI WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_MONO",     "SELECT * FROM mnemos_MONO WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_DI",       "SELECT * FROM mnemos_DI WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_DO",       "SELECT * FROM mnemos_DO WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_AI",       "SELECT * FROM mnemos_AI WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_AO",       "SELECT * FROM mnemos_AO WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_CI",       "SELECT * FROM mnemos_CI WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_CH",       "SELECT * FROM mnemos_CH WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_REGISTRE", "SELECT * FROM mnemos_REGISTRE WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_WATCHDOG", "SELECT * FROM mnemos_WATCHDOG WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_HORLOGE",  "SELECT * FROM mnemos_HORLOGE WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_MESSAGE",  "SELECT msgs.*, d.shortname AS dls_shortname FROM msgs "
                                                                     "INNER JOIN dls AS d USING(`tech_id`) WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_TEMPO",    "SELECT * FROM mnemos_TEMPO WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "mnemos_VISUEL",   "SELECT * FROM mnemos_VISUEL WHERE tech_id='%s'", tech_id );
            retour &= DB_Read ( domain, RootNode, "agent_tech_ids",  "SELECT DISTINCT(agent_tech_id) FROM mappings "
                                                                     "WHERE tech_id='%s' AND agent_tech_id NOT LIKE '_%%'", tech_id );
    g_free(tech_id);

    if (retour && !Json_has_member ( RootNode, "tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", RootNode ); return; }
    Json_add_int ( RootNode, "dls_abi_version", DLS_ABI_VERSION );
    Json_add_bool ( RootNode, "api_cache", TRUE );                                     /* Active la cache sur les agents */
    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, RootNode ); return; }
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "dls internals sent", RootNode );
  }
/******************************************************************************************************************************/
/* RUN_DLS_COMPIL_request_post: Recompile un plugin pour un agent DLS autorisé si son ABI correspond à celle de l'API         */
/* Entrées: le contexte HTTP et la requête JSON contenant tech_id et dls_abi_version                                            */
/* Sortie : réponse HTTP JSON ; publication du rechargement MQTT en cas de succès                                              */
/******************************************************************************************************************************/
 void RUN_DLS_COMPIL_request_post ( struct DOMAIN *domain, gchar *path, struct ABLS_HEADERS *abls_headers, SoupServerMessage *msg, JsonNode *request )
  { JsonNode *agent = AGENT_get_config ( domain, abls_headers->agent_tech_id );
    if (!agent)
     { Info ( __func__, "dls", domain->uuid, LOG_WARNING, "Unable to verify DLS agent '%s'", abls_headers->agent_tech_id );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "DLS agent required", NULL );
       return;
     }
    gchar *classe = Json_get_string ( agent, "agent_classe" );
    gchar *server_uuid = Json_get_string ( agent, "server_uuid" );
    gboolean is_dls = classe && server_uuid && !strcasecmp ( classe, "dls" ) &&
                      !strcasecmp ( server_uuid, abls_headers->server_uuid );
    Json_unref ( agent );
    if (!is_dls)
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "DLS agent required", NULL ); return; }
    if (Http_fail_if_has_not ( domain, path, msg, request, "tech_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "dls_abi_version" )) return;
    if (Json_get_int ( request, "dls_abi_version" ) != DLS_ABI_VERSION)
     { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Incompatible DLS ABI", NULL ); return; }

    gchar *tech_id = Json_get_string ( request, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid tech_id", NULL ); return; }
    JsonNode *plugin = Json_create ();
    if (!plugin) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    Dls_Compil_one ( domain, NULL, plugin );
    if (!Json_has_member ( plugin, "compil_status" ) || !Json_get_bool ( plugin, "compil_status" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "DLS compilation failed", NULL ); }
    else
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, "DLS compiled", NULL ); }
    Json_unref ( plugin );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
