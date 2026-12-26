/******************************************************************************************************************************/
/* dls.c                      Gestion des dls dans l'API HTTP WebService                                                      */
/* Projet Abls-Habitat                   Gestion d'habitat                                                19.06.2022 09:24:49 */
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
 #include <sys/wait.h>
 #include <errno.h>
 #include "Http.h"

 extern struct GLOBAL Global;                                                                       /* Configuration de l'API */

 struct DLS_COMPIL_POOL_TASK
  { struct DOMAIN *domain;
    JsonNode *pluginNode;
    JsonNode *token;
  };

/******************************************************************************************************************************/
/* DLS_STATUS_Handle_one: enregistre l'etat d'execution et applique les bits internes du plugin                               */
/* Entrees: le domaine, le tech_id et le message MQTT                                                                        */
/* Sortie : neant                                                                                                            */
/******************************************************************************************************************************/
 void DLS_STATUS_Handle_one ( struct DOMAIN *domain, gchar *tech_id, JsonNode *request )
  { if (!(domain && tech_id && request)) return;
    if (!String_is_valid_tech_id ( tech_id ) || !JSON_NODE_HOLDS_OBJECT ( request ))
     { Info ( __func__, "dls", domain->uuid, LOG_WARNING, "DLS_STATUS dropped: invalid tech_id or payload" ); return; }

    if (Json_has_member ( request, "running_status" ))
     { gchar *status = Json_check_and_get_string ( request, "running_status", NULL );
       if (!status || !*status || g_utf8_strlen ( status, -1 ) > 128)
        { Info ( __func__, "dls", domain->uuid, LOG_WARNING, "DLS_STATUS '%s': invalid running_status", tech_id ); }
       else
        { gchar *safe = Normaliser_chaine ( status );
          JsonNode *node = Json_create();
          if (!safe || !node)
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "DLS_STATUS '%s': memory error", tech_id ); }
          else if (DB_Write ( domain, "UPDATE dls SET running_status='%s' WHERE tech_id='%s'", safe, tech_id ))
           { DB_Cache_invalidate ( domain );
             Json_add_string ( node, "tech_id", tech_id );
             Json_add_string ( node, "running_status", status );
             MQTT_Send_to_browsers ( domain, "DLS", "STATUS", node );
           }
          if (node) Json_unref ( node );
          g_free ( safe );
        }
     }
    SYNOPTIQUE_Apply_dls_status ( domain, tech_id, request );
  }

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
 static gboolean Dls_save_plugin ( struct DOMAIN *domain, JsonNode *token, JsonNode *PluginNode )
  { gchar *tech_id = Json_get_string ( PluginNode, "tech_id" );
    if (!tech_id) return(FALSE);
    gboolean retour = TRUE;
    if (Json_has_member ( PluginNode, "sourcecode" ))
     { gchar *sourcecode = Normaliser_chaine ( Json_get_string ( PluginNode, "sourcecode" ) );
       if (!sourcecode)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to normalize source code", tech_id ); }
       else
        { gboolean saved = DB_Write ( domain, "UPDATE dls SET sourcecode='%s' WHERE tech_id='%s'", sourcecode, tech_id );
          g_free(sourcecode);
          if (!saved)
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save source code: %s", tech_id, domain->mysql_last_error );
             retour = FALSE;
           }
        }
     }

    if (Json_has_member ( PluginNode, "error_log" ))
     { gchar *error_log = Normaliser_chaine ( Json_get_string ( PluginNode, "error_log" ) );
       if (!error_log)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to normalize error_log output", tech_id ); }
       else
        { gboolean saved = DB_Write ( domain, "UPDATE dls SET error_log='%s' WHERE tech_id='%s'", error_log, tech_id );
          g_free(error_log);
          if (!saved)
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save error_log: %s", tech_id, domain->mysql_last_error );
             retour = FALSE;
           }
        }
     }

    if (Json_has_member ( PluginNode, "codec" ))
     { gchar *codec = Normaliser_chaine ( Json_get_string ( PluginNode, "codec" ) );
       if (!codec)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to normalize codec output", tech_id ); }
       else
        { gboolean saved = DB_Write ( domain, "UPDATE dls SET codec='%s' WHERE tech_id='%s'", codec, tech_id );
          g_free(codec);
          if (!saved)
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save codec: %s", tech_id, domain->mysql_last_error );
             retour = FALSE;
           }
        }
     }
    return(retour);
  }
/******************************************************************************************************************************/
/* Dls_save_metadata: Sauvegarde les metadata du plugin                                                                       */
/* Entrée: le domaine d'application, l'utilisateur générateur de l'évènement et le PluginNode                                 */
/* Sortie: FALSE si la sauvegarde échoue                                                                                      */
/******************************************************************************************************************************/
 static gboolean Dls_save_metadata ( struct DOMAIN *domain, JsonNode *token, JsonNode *PluginNode )
  { gchar *tech_id = Json_get_string ( PluginNode, "tech_id" );
    if (!tech_id) return(FALSE);
    return ( DB_Write ( domain,
                        "UPDATE dls SET compil_date = NOW(), compil_time = '%d', compil_user='%s', "
                        "nbr_ligne = LENGTH(`sourcecode`)-LENGTH(REPLACE(`sourcecode`,'\n',''))+1, "
                        "error_count='%d', warning_count='%d', nbr_compil = nbr_compil + 1 "
                        "WHERE tech_id='%s'",
                        Json_get_int  ( PluginNode, "compil_time" ),
                        (token ? Json_get_string ( token, "preferred_username" ) : "système"),
                        Json_get_int ( PluginNode, "error_count" ),
                        Json_get_int ( PluginNode, "warning_count" ),
                        tech_id )
           );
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
  { if (!String_is_valid_tech_id ( tech_id ))
     { Info ( __func__, "dls", domain->uuid, LOG_WARNING, "Invalid tech_id '%s', dropping", (tech_id ? tech_id : "null") );
       return;
     }

    JsonNode *ToAgentNode = Json_create();
    if (ToAgentNode)
     { Json_add_string ( ToAgentNode, "tech_id", tech_id );
       MQTT_Send_to_domain  ( domain, ToAgentNode, "DLS/RELOAD/%s", tech_id );
       Json_unref( ToAgentNode );
                                                 /* RAZ FdL des seuls messages supprimés, les autres sont restaurés par DLS */
       DB_Write ( domain, "UPDATE histo_msgs AS h SET date_fin=NOW() "
                          "WHERE h.tech_id='%s' AND h.date_fin IS NULL "
                          "AND NOT EXISTS (SELECT 1 FROM msgs AS m WHERE m.tech_id=h.tech_id AND m.acronyme=h.acronyme)",
                          tech_id );
     } else Info ( __func__, "dls", domain->uuid, LOG_ALERT, "Memory error for '%s'", tech_id );
  }
/******************************************************************************************************************************/
/* Dls_Compil_one: Traduction d'un module                                                                                     */
/* Entrée: les elements de la traduction                                                                                      */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Dls_Compil_one ( struct DOMAIN *domain, JsonNode *token, JsonNode *plugin, gboolean dry_run )
  { if (!domain || !plugin || !Json_has_member ( plugin, "tech_id" ))
     { Info ( __func__, "dls", domain ? domain->uuid : NULL, LOG_ERR, "Invalid plugin compilation context" ); return; }

    gchar *tech_id = Json_get_string ( plugin, "tech_id" );
    if (!String_is_valid_tech_id ( tech_id ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Missing or invalid plugin tech_id" ); return; }

    Json_add_bool ( plugin, "dry_run", dry_run );

    if (Dls_Apply_package ( domain, plugin ) == FALSE)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Error when applying package / sourcecode.", tech_id );
      Json_add_string ( plugin, "error_log", "Error when applying package." );
      Json_add_int    ( plugin, "error_count", 1 );
      if (!dry_run)
        { if (Dls_save_metadata ( domain, token, plugin ) == FALSE)
           { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save metadata", tech_id ); }
        }
       return;
     }

    Dls_Apply_params ( domain, plugin );                                                   /* Apply plugin parameters, if any */

    gboolean parsing = Dls_traduire_plugin ( domain, plugin );  /* Met a jour le node avec le resultat de la traduction */
    if (!parsing)
       { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Parsing failed", tech_id );
         Json_add_string ( plugin, "error_log", "Internal Parsing failed" );
         Json_add_int    ( plugin, "error_count", 1 );
         return;
       }
    else Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': Parsing OK (in %06.1fs)",
                tech_id, Json_get_int ( plugin, "compil_time" )/10.0 );

    if (!dry_run)
     { if (!Dls_save_plugin ( domain, token, plugin ))                                    /* Save SourceCode, ErrorLog, CodeC */
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save plugin", tech_id ); }
       else { Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': Plugin saved successfully", tech_id ); }
     }
    else { Info ( __func__, "dls", domain->uuid, LOG_INFO, "'%s': Dry run, saving skipped", tech_id ); }

    if (!dry_run)                                                                                          /* Saving MetaData */
     { DB_Cache_invalidate ( domain );                          /* La compilation réécrit mnemos, dictionnaire et syns_motifs */
       if (Dls_save_metadata ( domain, token, plugin ) == FALSE)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Failed to save metadata", tech_id ); }
       if (Json_get_int ( plugin, "error_count" ) == 0 )
        { Dls_commit_plugin ( domain, plugin );
          Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': Parsing OK, sending Compil Order to Master Agent", tech_id );
          Dls_Send_Reload_to_master ( domain, tech_id );
          if (Json_has_member ( plugin, "need_remap" ) && Json_get_bool ( plugin, "need_remap" ))
           { MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" ); }
        }
     }
  }
/******************************************************************************************************************************/
/* Dls_compil_pool_push: Ajoute une compilation au pool DLS partagé                                                           */
/* Entrée: domaine, token optionnel et plugin                                                                                 */
/* Sortie: TRUE si la compilation est en file                                                                                 */
/******************************************************************************************************************************/
 gboolean Dls_compil_pool_push ( struct DOMAIN *domain, JsonNode *token, JsonNode *plugin )
  { if (!domain || !plugin || !Json_has_member ( plugin, "tech_id" ))
     { Info ( __func__, "dls", domain ? domain->uuid : NULL, LOG_ERR, "Invalid compilation task" ); return(FALSE); }
    if (!Global.dls_compil_pool)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "DLS compilation pool is unavailable" ); return(FALSE); }

    struct DLS_COMPIL_POOL_TASK *info = g_try_malloc0 ( sizeof ( struct DLS_COMPIL_POOL_TASK ) );
    if (!info)
     { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "'%s': Unable to allocate compilation task",
              Json_get_string ( plugin, "tech_id" ) );
       return(FALSE);
     }

    info->domain = domain;
    info->token = token ? json_node_ref ( token ) : NULL;
    info->pluginNode = json_node_ref ( plugin );
    if (!Run_thread_pool_push ( Global.dls_compil_pool, info ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Unable to queue compilation task",
              Json_get_string ( plugin, "tech_id" ) );
       Json_unref ( info->pluginNode );
       Json_unref ( info->token );
       g_free ( info );
       return(FALSE);
     }
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Dls_create_agent_plugin: Crée (ou met à jour) le plugin D.L.S associé à un agent, puis le compile                          */
/* Entrée: le domaine, le tech_id, la description et la classe de l'agent                                                     */
/* Sortie: FALSE si erreur                                                                                                    */
/******************************************************************************************************************************/
 gboolean Dls_create_agent_plugin ( struct DOMAIN *domain, gchar *tech_id, gchar *description, gchar *agent_classe )
  { if (!domain || !tech_id || !agent_classe) return(FALSE);
    if (!description || !strlen(description)) description = tech_id;

    if (!String_is_valid_tech_id ( tech_id ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Invalid tech_id '%s', plugin not created", tech_id ); return(FALSE); }

    gchar *description_safe = Normaliser_chaine ( description );
    gchar *classe_safe      = Normaliser_chaine ( agent_classe );
    gboolean retour = FALSE;
    if (!(description_safe && classe_safe))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin normalization failed", tech_id ); goto end; }

    retour = DB_Write ( domain,
                        "INSERT INTO dls SET "
                        "tech_id=UPPER('%s'), shortname='%s', name='%s', package='Agent_%s', enable=1, syn_id=2 "
                        "ON DUPLICATE KEY UPDATE shortname=VALUES(shortname), name=VALUES(name), package=VALUES(package)",
                        tech_id, description_safe, description_safe, classe_safe );
    if (!retour)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin creation failed: %s", tech_id, domain->mysql_last_error );
       goto end;
     }
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': D.L.S plugin created for agent class '%s'", tech_id, agent_classe );

    JsonNode *PluginNode = Json_create();
    if (!PluginNode)
     { Info ( __func__, "dls", domain->uuid, LOG_ALERT, "'%s': Memory error, plugin not compiled", tech_id );
       retour = FALSE;
       goto end;
     }
    gchar *upper_tech_id = g_ascii_strup ( tech_id, -1 );
    Json_add_string ( PluginNode, "tech_id", upper_tech_id );
    g_free(upper_tech_id);
    if (!Dls_compil_pool_push ( domain, NULL, PluginNode ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': Unable to queue plugin compilation", tech_id );
       Json_unref ( PluginNode );
       retour = FALSE;
     }
    else Json_unref ( PluginNode );
end:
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

    if (!String_is_valid_tech_id ( tech_id ))
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Invalid tech_id '%s', plugin not removed", tech_id ); return(FALSE); }

    gboolean retour = DB_Write ( domain, "DELETE FROM dls WHERE tech_id='%s'", tech_id );
    if (!retour)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "'%s': D.L.S plugin removal failed: %s", tech_id, domain->mysql_last_error );
       return(FALSE);
     }
    Dls_Send_Reload_to_master ( domain, tech_id );
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "'%s': D.L.S plugin removed", tech_id );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* DLS_Compil_with_array: Met en file tous les DLS de l'array                                                                 */
/* Entrée: le domain, l'array, le token                                                                                       */
/* Sortie: nombre de compilations mises en file                                                                              */
/******************************************************************************************************************************/
 static guint DLS_Compil_with_array ( struct DOMAIN *domain, JsonNode *token, JsonArray *array )
  { if (!array)
     { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to prepare plugin array for compilation" ); return(0); }

    guint queued = 0;
    guint count = json_array_get_length ( array );
    for (guint index = 0; index < count; index++)
     { JsonNode *plugin = json_array_get_element ( array, index );
       if (Dls_compil_pool_push ( domain, token, plugin )) queued++;
     }
    return(queued);
  }
/******************************************************************************************************************************/
/* DLS_Compil_with_pattern: Met en file les DLS du domaine dont le source contient le pattern                                */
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
     { JsonArray *array = Json_get_array ( pluginsNode, "plugins" );
       if (!array)
        { Info ( __func__, "dls", domain->uuid, LOG_ERR, "Unable to prepare plugin list for pattern '%s'", pattern ); }
       else
        { guint nbr_plugin = json_array_get_length ( array );
          guint queued = DLS_Compil_with_array ( domain, token, array );
          Info ( __func__, "dls", domain->uuid, LOG_INFO, "Queued %u/%u plugins for pattern '%s'.",
                 queued, nbr_plugin, pattern );
        }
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
                                "SELECT d.dls_id, d.tech_id, d.package, d.syn_id, d.name, d.shortname, d.enable, d.running_status, "
                                "d.compil_date, d.compil_time, d.compil_user, d.warning_count, d.error_count, "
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

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "tech_id" ))   return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id = Normaliser_chaine ( Json_get_string ( url_param, "tech_id" ) );         /* Formatage correct des chaines */
    if (!tech_id) { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); return; }

    gboolean retour = DB_Read ( domain, RootNode, NULL,
                                "SELECT d.dls_id, d.tech_id, d.package, d.syn_id, d.name, d.shortname, d.enable, "
                                "d.error_count, d.warning_count, d.compil_time, "
                                "d.nbr_compil, d.nbr_ligne, d.compil_date, ps.page as ppage, s.page as page, "
                                "d.sourcecode, d.error_log "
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

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "old_tech_id" )) return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "new_tech_id" )) return;
    gchar *old_tech_id = Json_get_string ( request, "old_tech_id" );
    gchar *new_tech_id = Json_get_string ( request, "new_tech_id" );

    if (!strcasecmp ( old_tech_id, "SYS" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "SYS can not be renamed", NULL ); return; }

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gint user_access_level = Json_get_int ( token, "access_level" );
    if (!DB_Read ( domain, RootNode, NULL,
                   "SELECT d.tech_id AS old_tech_id, s.access_level AS old_access_level "
                   "FROM dls AS d INNER JOIN syns AS s USING(syn_id) WHERE d.tech_id='%s'", old_tech_id ))
     { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, NULL ); goto end; }
    if (!Json_has_member ( RootNode, "old_tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", NULL ); goto end; }
    if (user_access_level < Json_get_int ( RootNode, "old_access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", NULL ); goto end; }

    DB_Read ( domain, RootNode, NULL, "SELECT tech_id FROM dls WHERE tech_id='%s'", new_tech_id );
    if ( Json_has_member ( RootNode, "tech_id" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Target tech_id already exists", NULL ); goto end; }

    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s:', '%s:')", old_tech_id, new_tech_id );
    DB_Write ( domain, "UPDATE dls SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id, old_tech_id );
    DB_Write ( domain, "UPDATE mappings SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id, old_tech_id );
    DB_Write ( domain, "UPDATE tableau_map SET `tech_id` = '%s' WHERE `tech_id` = '%s'", new_tech_id, old_tech_id );
    DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='UPDATE histo_bit SET `tech_id` = \"%s\" WHERE `tech_id` = \"%s\"'",
               new_tech_id, old_tech_id );
    DLS_Compil_with_pattern ( domain, token, new_tech_id );
    MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" );
    Audit_log ( domain, token, "DLS", "Plugin '%s' renamed to '%s'", old_tech_id, new_tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Rename done.", NULL );
end:
    Json_unref ( RootNode );
  }
/******************************************************************************************************************************/
/* DLS_RENAME_BIT_request_post: Renomme un bit interne et ses références dans tous les DLS                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RENAME_BIT_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;


    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    gchar *tech_id = Json_get_string ( request, "tech_id" );

    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "old_acronyme" )) return;
    if (Http_fail_if_invalid_acronyme ( domain, path, msg, request, "new_acronyme" )) return;
    gchar *old_acronyme = Json_get_string ( request, "old_acronyme" );
    gchar *new_acronyme = Json_get_string ( request, "new_acronyme" );

    if (!strcasecmp ( old_acronyme, new_acronyme ))
     { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Acronyms are identical", NULL ); return; }

    JsonNode *check = Json_create ();                                                              /* Controle du DLS source */
    if (!check)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    if (!DB_Read ( domain, check, NULL,
                   "SELECT d.tech_id,d.package,s.access_level FROM dls d "
                   "INNER JOIN syns s USING(syn_id) WHERE d.tech_id='%s'", tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Cannot check DLS", NULL ); goto end; }

    if (!Json_has_member ( check, "tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", NULL ); goto end; }

    tech_id     = Json_get_string ( check, "tech_id" );
    gint access = Json_get_int ( token, "access_level" );
    if (Json_get_int ( check, "access_level" ) > access)
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", NULL ); goto end; }

    const gchar *package = Json_get_string ( check, "package" );                    /* Récupération du package du DLS source */
    if (package && strcasecmp ( package, "custom" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Package bits cannot be renamed", NULL ); goto end; }

    if (!DB_Read ( domain, check, NULL,
                   "SELECT classe, acronyme FROM dictionnaire "
                   "WHERE tech_id='%s' AND acronyme='%s' LIMIT 1",
                   tech_id, old_acronyme ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Cannot check bit", NULL ); goto end; }
    if (!Json_has_member ( check, "classe" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Bit not found", NULL ); goto end; }

    old_acronyme = Json_get_string ( check, "acronyme" );
    const gchar *classe = Json_get_string ( check, "classe" );
    if (!strcasecmp ( classe, "VISUEL" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Visual bits cannot be renamed", NULL ); goto end; }

    if (!DB_Read ( domain, check, NULL,
                   "SELECT COUNT(*) AS dictionary_match FROM dictionnaire WHERE tech_id='%s' AND acronyme='%s'",
                   tech_id, new_acronyme ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Cannot check target acronym", NULL ); goto end; }
    if (Json_get_int ( check, "dictionary_match" ) > 0)
     { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Target acronym already exists", NULL ); goto end; }

    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s:%s', '%s:%s')",
               tech_id, old_acronyme, tech_id, new_acronyme );
    DB_Write ( domain, "UPDATE dls SET `sourcecode` = REPLACE(`sourcecode`, '%s', '%s') WHERE tech_id='%s'",
               old_acronyme, new_acronyme, tech_id );
    DB_Write ( domain, "UPDATE mappings SET `acronyme` ='%s' WHERE `tech_id` = '%s' AND `acronyme` = '%s'",
               new_acronyme, tech_id, old_acronyme );
    DB_Write ( domain, "UPDATE tableau_map SET `acronyme` ='%s' WHERE `tech_id` = '%s' AND `acronyme` = '%s'",
               new_acronyme, tech_id, old_acronyme );
    DB_Write ( domain, "INSERT INTO cleanup SET archive = 1, requete='UPDATE histo_bit SET `acronyme` = \"%s\" "
                       "WHERE `tech_id` = \"%s\" AND `acronyme` = \"%s\"'",
               new_acronyme, tech_id, old_acronyme );
    DB_Cache_invalidate ( domain );
    DLS_Compil_with_pattern ( domain, token, tech_id );
    MQTT_Send_to_domain ( domain, NULL, "DLS/REMAP" );
    Audit_log ( domain, token, "DLS", "Bit '%s:%s' renamed to '%s:%s'", tech_id, old_acronyme, tech_id, new_acronyme );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "Rename done.", NULL );
end:
    Json_unref ( check );
  }
/******************************************************************************************************************************/
/* DLS_ADD_request_post: Crée un plugin DLS sans le compiler                                                                  */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_ADD_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { gboolean retour = FALSE;
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "syn_id" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "name" ))      return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "shortname" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "package" ))   return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id   = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );
    gchar *name      = Normaliser_chaine ( Json_get_string( request, "name" ) );
    gchar *shortname = Normaliser_chaine ( Json_get_string( request, "shortname" ) );
    gchar *package   = Normaliser_chaine ( Json_get_string( request, "package" ) );
    if (!(tech_id && name && shortname && package))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); goto end; }

    gint   syn_id    = Json_get_int ( request, "syn_id" );

    DB_Read ( domain, RootNode, NULL, "SELECT access_level FROM syns WHERE syn_id='%d'", syn_id );
    if ( !Json_has_member ( RootNode, "access_level" ) )
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "SYN unknown", RootNode ); goto end; }
    gint syn_access_level = Json_get_int ( RootNode, "access_level" );
    if ( user_access_level < syn_access_level )
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", RootNode ); goto end; }

    retour = DB_Write ( domain, "INSERT INTO dls SET syn_id='%d', tech_id='%s', shortname='%s', name='%s', package='%s'",
                                syn_id, tech_id, shortname, name, package );
    if (retour) Audit_log ( domain, token, "DLS", "Plugin '%s' created", tech_id );

    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); }
    else Http_Send_json_response ( msg, SOUP_STATUS_OK, "DLS added", RootNode );

end:
    if (tech_id)   g_free(tech_id);
    if (name)      g_free(name);
    if (shortname) g_free(shortname);
    if (package)   g_free(package);
  }
/******************************************************************************************************************************/
/* DLS_SET_request_post: Modifie et recompile un plugin DLS existant                                                          */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_SET_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );

    if (Http_fail_if_has_not ( domain, path, msg, request, "syn_id" ))    return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "name" ))      return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "shortname" )) return;
    if (Http_fail_if_invalid_string ( domain, path, msg, request, "package" ))   return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "dls_id" ))    return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    gchar *tech_id   = Normaliser_chaine ( Json_get_string( request, "tech_id" ) );
    gchar *name      = Normaliser_chaine ( Json_get_string( request, "name" ) );
    gchar *shortname = Normaliser_chaine ( Json_get_string( request, "shortname" ) );
    gchar *package   = Normaliser_chaine ( Json_get_string( request, "package" ) );
    if (!(tech_id && name && shortname && package))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", RootNode ); goto end; }

    gint syn_id = Json_get_int ( request, "syn_id" );
    gint dls_id = Json_get_int ( request, "dls_id" );
    if (!DB_Read ( domain, RootNode, NULL,
                   "SELECT d.dls_id, s.access_level FROM dls AS d "
                   "INNER JOIN syns AS s USING(syn_id) WHERE d.dls_id='%d'", dls_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, RootNode ); goto end; }
    if (!Json_has_member ( RootNode, "dls_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "DLS unknown", RootNode ); goto end; }
    if (user_access_level < Json_get_int ( RootNode, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", RootNode ); goto end; }
                                                         /* On ne peut pas mettre un DLS dans un SYN auquel on n'a pas accès */
    if (!DB_Read ( domain, RootNode, NULL, "SELECT syn_id, access_level FROM syns WHERE syn_id='%d'", syn_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, RootNode ); goto end; }
    if (!Json_has_member ( RootNode, "syn_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "SYN unknown", RootNode ); goto end; }
    if (user_access_level < Json_get_int ( RootNode, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", RootNode ); goto end; }

    gboolean retour = DB_Write ( domain, "UPDATE dls INNER JOIN syns USING(`syn_id`) "
                                         "SET dls.syn_id='%d', dls.shortname='%s', dls.name='%s', dls.package='%s' "
                                         "WHERE dls.dls_id='%d' AND syns.access_level <= %d",
                                         syn_id, shortname, name, package, dls_id, user_access_level );
    if (!retour) { Http_Send_json_response ( msg, retour, domain->mysql_last_error, RootNode ); goto end; }
    DB_Cache_invalidate ( domain );
    Audit_log ( domain, token, "DLS", "Plugin '%s' updated", Json_get_string ( request, "tech_id" ) );
    Json_unref ( RootNode );
    DLS_COMPIL_request_post ( domain, token, path, msg, request );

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

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;

    gchar *tech_id = Json_get_string( request, "tech_id" );
    if (!strcasecmp ( tech_id, "SYS" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "System DLS cannot be deleted", NULL );
       return;
     }

    JsonNode *PluginNode = Json_create();
    if (!PluginNode)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL );
       return;
     }
    gboolean retour = DB_Read ( domain, PluginNode, NULL,
                                "SELECT dls.tech_id, syns.access_level FROM dls INNER JOIN syns USING(`syn_id`) "
                                "WHERE dls.tech_id='%s'", tech_id );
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

    if (Http_fail_if_invalid_string ( domain, path, msg, url_param, "classe" ))  return;
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "tech_id" )) return;
    gchar *tech_id = Json_get_string ( url_param, "tech_id" );
    gchar *classe = Json_get_string ( url_param, "classe" );                            /* Récupération de la classe demandée */

    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

         if ( ! strcasecmp ( classe, "DI" ) )       table = "mnemos_DI";
    else if ( ! strcasecmp ( classe, "TRIGGER" ) )  table = "mnemos_TRIGGER";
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

    gboolean retour = DB_Read ( domain, RootNode, classe,
                                "SELECT m.*, map.agent_tech_id, map.agent_acronyme FROM %s AS m "
                                "INNER JOIN dls AS d USING(tech_id) "
                                "INNER JOIN syns AS s USING(syn_id) "
                                "LEFT JOIN mappings AS map ON (map.tech_id=m.tech_id AND map.acronyme=m.acronyme) "
                                "WHERE s.access_level<='%d' AND (m.tech_id='%s' OR map.agent_tech_id='%s') "
                                "ORDER BY acronyme",
                                 table, user_access_level, tech_id, tech_id );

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

    if (Http_fail_if_invalid_bool ( domain, path, msg, request, "enable" )) return;

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    gchar *tech_id = Json_get_string ( request, "tech_id" );

    JsonNode *plugin = Json_create();
    if (!plugin)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    if (!DB_Read ( domain, plugin, NULL,
                   "SELECT d.tech_id, s.access_level FROM dls AS d "
                   "INNER JOIN syns AS s USING(syn_id) WHERE d.tech_id='%s'", tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, plugin ); goto enable_end; }
    if (!Json_has_member ( plugin, "tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", plugin ); goto enable_end; }
    if (user_access_level < Json_get_int ( plugin, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", plugin ); goto enable_end; }

    gboolean enable = Json_get_bool ( request, "enable" );
    if (!enable && !strcasecmp ( tech_id, "SYS" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "System DLS cannot be disabled", plugin ); goto enable_end; }

    gboolean retour = DB_Write ( domain, "UPDATE dls INNER JOIN syns USING(`syn_id`) "
                                         "SET enable=%d WHERE dls.tech_id='%s' AND syns.access_level <= %d",
                                         enable, tech_id, user_access_level );

    if (!retour) { Http_Send_json_response ( msg, FALSE, domain->mysql_last_error, plugin ); goto enable_end; }
    DB_Cache_invalidate ( domain );
    MQTT_Send_to_domain ( domain, request, "DLS/SET" );
    Audit_log ( domain, token, "DLS", "Plugin '%s' %s", Json_get_string ( request, "tech_id" ), enable ? "enabled" : "disabled" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S enable OK", plugin );
enable_end:
    Json_unref ( plugin );
  }
/******************************************************************************************************************************/
/* DLS_RESTART_request_post: Appelé depuis libsoup pour restarter un module D.L.S                                             */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void DLS_RESTART_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );
    gint user_access_level = Json_get_int ( token, "access_level" );


    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    gchar *tech_id = Json_get_string ( request, "tech_id" );

    JsonNode *plugin = Json_create();
    if (!plugin)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }
    if (!DB_Read ( domain, plugin, NULL,
                   "SELECT d.tech_id, s.access_level FROM dls AS d "
                   "INNER JOIN syns AS s USING(syn_id) WHERE d.tech_id='%s'", tech_id ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, plugin ); goto restart_end; }
    if (!Json_has_member ( plugin, "tech_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Plugin not found", plugin ); goto restart_end; }
    if (user_access_level < Json_get_int ( plugin, "access_level" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Access denied", plugin ); goto restart_end; }

    JsonNode *ToAgentNode = Json_create();
    if (ToAgentNode)
     { Json_add_string ( ToAgentNode, "tech_id", tech_id );
       MQTT_Send_to_domain ( domain, ToAgentNode, "DLS/RESTART" );                          /* Envoi du restart au master */
       Json_unref( ToAgentNode );
     }
    Audit_log ( domain, token, "DLS", "Plugin '%s' restarted", tech_id );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, "D.L.S restarted", plugin );
restart_end:
    Json_unref ( plugin );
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
  { struct DLS_COMPIL_POOL_TASK *info = data;
    (void)user_data;

    g_atomic_int_inc ( &Global.dls_compil_pool_busy );
    Dls_Compil_one ( info->domain, info->token, info->pluginNode, FALSE );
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
    Info ( __func__, "dls", domain->uuid, LOG_NOTICE, "Start compiling %u plugins (with dls_package_id=%d).",
           selected, dls_package_id );
    guint queued = DLS_Compil_with_array ( domain, token, array );

    Json_unref ( plugins );
    if (queued != selected)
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

    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    if (Json_has_member ( request, "dry_run" ) &&
        Http_fail_if_invalid_bool ( domain, path, msg, request, "dry_run" )) return;
    gboolean dry_run = Json_get_bool ( request, "dry_run" );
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
    Dls_Compil_one ( domain, token, PluginNode, dry_run );                              /* Compilation du plugin en parametre */

/************************************************** S'agit-il d'un package ? **************************************************/
    JsonNode *RootNode = Http_json_node_create( msg );                                               /* RootNode for response */
    if (!RootNode) goto end;

    Json_add_string ( RootNode, "tech_id",       tech_id );
    Json_add_int    ( RootNode, "compil_time",   Json_get_int    ( PluginNode, "compil_time" ) );
    Json_add_string ( RootNode, "error_log",     Json_get_string ( PluginNode, "error_log" ) );
    Json_add_int    ( RootNode, "error_count",   Json_get_int    ( PluginNode, "error_count" ) );
    Json_add_int    ( RootNode, "warning_count", Json_get_int    ( PluginNode, "warning_count" ) );
    if (dry_run) Json_add_bool ( RootNode, "dry_run", TRUE );

    Audit_log ( domain, token, "DLS", "Plugin '%s' parsing ok (dry_run=%d, error_count=%d, warning_count=%d)",
                tech_id, dry_run, Json_get_int ( PluginNode, "error_count" ), Json_get_int ( PluginNode, "warning_count" ) );

    if (Json_get_int ( PluginNode, "error_count" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Error found", RootNode ); }
    else if (Json_get_int ( PluginNode, "warning_count" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, "Warning found", RootNode ); }
    else
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, ( dry_run ? "Parsing OK (dry_run)" : "Parsing OK"), RootNode ); }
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
  { if (Http_fail_if_invalid_tech_id ( domain, path, msg, url_param, "tech_id")) return;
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
            retour &= DB_Read ( domain, RootNode, "mnemos_TRIGGER",  "SELECT * FROM mnemos_TRIGGER WHERE tech_id='%s'", tech_id );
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
    if (Http_fail_if_invalid_tech_id ( domain, path, msg, request, "tech_id" )) return;
    if (Http_fail_if_has_not ( domain, path, msg, request, "dls_abi_version" )) return;
    if (Json_get_int ( request, "dls_abi_version" ) != DLS_ABI_VERSION)
     { Http_Send_json_response ( msg, SOUP_STATUS_CONFLICT, "Incompatible DLS ABI", NULL ); return; }

    gchar *tech_id = Json_get_string ( request, "tech_id" );
    if (!Global.dls_compil_pool)
     { Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "DLS compilation pool is unavailable", NULL ); return; }

    JsonNode *plugin = Json_create ();
    if (!plugin)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error", NULL ); return; }

    gboolean found = DB_Read ( domain, plugin, NULL, "SELECT dls_id, tech_id FROM dls WHERE tech_id='%s'", tech_id );
    if (!found)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, domain->mysql_last_error, NULL ); }
    else if (!Json_has_member ( plugin, "dls_id" ))
     { Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "DLS plugin not found", NULL ); }
    else if (!Dls_compil_pool_push ( domain, NULL, plugin ))
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to queue DLS compilation", NULL ); }
    else
     { Http_Send_json_response ( msg, SOUP_STATUS_OK, "DLS compilation queued", NULL ); }
    Json_unref ( plugin );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
