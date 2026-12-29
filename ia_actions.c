/******************************************************************************************************************************/
/* ia_actions.c                 Catalogue et validation des actions de l'assistant IA                                        */
/* Projet Abls-Habitat                   Gestion d'habitat                                                         01.11.2026 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * ia_actions.c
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
 #include "Ia_internal.h"

/******************************************************************************************************************************/
/* IA_find_fence: Recherche une ligne commencant par 'fence' a partir de 'start'                                              */
/* Entree: texte complet, position de depart et marqueur de bloc                                                               */
/* Sortie: position dans le texte, ou NULL si le marqueur est absent                                                            */
/******************************************************************************************************************************/
 static const gchar *IA_find_fence ( const gchar *text, const gchar *start, const gchar *fence )
  { for (const gchar *found = strstr ( start, fence ); found; found = strstr ( found + 1, fence ))
     { if (found == text || found[-1] == '\n') return(found); }
    return(NULL);
  }
/******************************************************************************************************************************/
/* IA_extract_block: Extrait le dernier bloc complet ouvert par 'fence' (ou 'fallback_fence' a defaut) de la reponse markdown */
/* Entree: reponse complete, ouvertures de bloc, texte de reponse si seul le bloc est present                                 */
/* Sortie: contenu du bloc a liberer ou NULL (aucun bloc complet), reponse sans le bloc dans *reply (a liberer)              */
/******************************************************************************************************************************/
 static gchar *IA_extract_block ( const gchar *content, const gchar *fence, const gchar *fallback_fence,
                                  const gchar *default_reply, gchar **reply )
  { const gchar *opening = NULL, *found;
    for (found = IA_find_fence ( content, content, fence ); found; found = IA_find_fence ( content, found + 1, fence ))
     { opening = found; }
    if (!opening && fallback_fence)
     { for (found = IA_find_fence ( content, content, fallback_fence ); found; found = IA_find_fence ( content, found + 1, fallback_fence ))
        { opening = found; }
     }
    const gchar *code = opening ? strchr ( opening, '\n' ) : NULL;
    const gchar *closing = code ? IA_find_fence ( content, code + 1, "```" ) : NULL;
    if (!closing)                                                         /* Pas de bloc, ou bloc non ferme (reponse tronquee) */
     { *reply = g_strstrip ( g_strdup ( content ) );
       return(NULL);
     }
    code++;
    gchar *block = g_strndup ( code, closing > code ? closing - 1 - code : 0 );
    const gchar *after = strchr ( closing, '\n' );
    gchar *before = g_strndup ( content, opening - content );
    *reply = g_strstrip ( g_strconcat ( before, after ? after : "", NULL ) );
    g_free ( before );
    if (!**reply)
     { g_free ( *reply );
       *reply = g_strdup ( default_reply );
     }
    return(block);
  }

/******************************************************************************************************************************/
/* Actions proposables par l'assistant.                                                                                       */
/* L'IA propose une action dans un bloc ```abls-action; l'API la verifie ici (existence, droits, coherence) et renvoie a la  */
/* console un objet complet a faire confirmer. La console appelle ensuite la route REST habituelle, qui reverifie les droits. */
/* Les cibles texte sont validees comme tech_id; les cibles numeriques sont verifiees par leur fonction d'action.             */
/******************************************************************************************************************************/

/******************************************************************************************************************************/
/* IA_get_boolean: Lit un membre JSON uniquement si son type est booleen                                                       */
/* Entree: objet JSON, nom du membre et adresse du booleen de sortie                                                           */
/* Sortie: TRUE avec value renseigne, FALSE si le membre est absent ou d'un autre type                                         */
/******************************************************************************************************************************/
 static gboolean IA_get_boolean ( JsonObject *object, const gchar *name, gboolean *value )
  { JsonNode *node = object ? json_object_get_member ( object, name ) : NULL;
    if (!node || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_BOOLEAN) return(FALSE);
    *value = json_node_get_boolean ( node );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* IA_get_dls: Lit un module D.L.S accessible a l'utilisateur                                                                  */
/* Entree: domaine, identifiant du module, niveau d'acces et adresse de l'erreur                                                */
/* Sortie: module JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_get_dls ( struct DOMAIN *domain, const gchar *tech_id, gint user_access_level, gchar **error )
  { JsonNode *module = Json_create ();
    if (!module || !DB_Read ( domain, module, NULL,
                              "SELECT d.dls_id, d.tech_id, d.shortname, d.name, d.package, d.enable, d.syn_id, s.page "
                              "FROM dls AS d INNER JOIN syns AS s USING(syn_id) "
                              "WHERE d.tech_id='%s' AND s.access_level <= %d", tech_id, user_access_level ))
     { *error = g_strdup ( "Impossible de vérifier l'action proposée" ); }
    else if (!Json_has_member ( module, "tech_id" ))
     { *error = g_strdup_printf ( "Le module D.L.S '%s' est introuvable ou inaccessible", tech_id ); }
    else return(module);
    if (module) Json_unref ( module );
    return(NULL);
  }

/******************************************************************************************************************************/
/* IA_check_dls_rename: Valide une proposition de renommage d'un module D.L.S                                                   */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_check_dls_rename ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { const gchar *old_tech_id = IA_object_get_string ( proposal, "old_tech_id" );
    const gchar *new_tech_id = IA_object_get_string ( proposal, "new_tech_id" );
    if (!String_is_valid_tech_id ( (gchar *)new_tech_id ))
     { *error = g_strdup ( "Les tech_id doivent contenir de 1 à 32 lettres, chiffres ou '_'" ); return(NULL); }
    if (!strcasecmp ( old_tech_id, "SYS" )) { *error = g_strdup ( "Le module SYS ne peut pas être renommé" ); return(NULL); }
    JsonNode *module = IA_get_dls ( domain, old_tech_id, user_access_level, error );
    if (!module) return(NULL);
    JsonNode *target = Json_create ();
    gboolean exists = TRUE;
    if (target && DB_Read ( domain, target, NULL, "SELECT tech_id FROM dls WHERE tech_id='%s'", new_tech_id ))
       exists = Json_has_member ( target, "tech_id" );
    if (target) Json_unref ( target );
    if (exists)
     { *error = g_strdup_printf ( "Le tech_id '%s' existe déjà", new_tech_id );
       Json_unref ( module );
       return(NULL);
     }
    JsonNode *action = Json_create ();
    Json_add_string ( action, "old_tech_id", Json_get_string ( module, "tech_id" ) );
    Json_add_string ( action, "new_tech_id", (gchar *)new_tech_id );
    Json_add_string ( action, "shortname", Json_get_string ( module, "shortname" ) );
    Json_add_string ( action, "name", Json_get_string ( module, "name" ) );
    Json_unref ( module );
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_dls_enable: Valide une proposition d'activation ou de desactivation d'un module D.L.S                              */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_check_dls_enable ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { const gchar *tech_id = IA_object_get_string ( proposal, "tech_id" );
    gboolean enable;
    if (!IA_get_boolean ( proposal, "enable", &enable ))
     { *error = g_strdup ( "Le champ enable doit valoir true ou false" ); return(NULL); }
    if (!enable && !strcasecmp ( tech_id, "SYS" )) { *error = g_strdup ( "Le module SYS ne peut pas être désactivé" ); return(NULL); }
    JsonNode *module = IA_get_dls ( domain, tech_id, user_access_level, error );
    if (!module) return(NULL);
    JsonNode *action = NULL;
    if ((Json_get_int ( module, "enable" ) != 0) == enable)
       *error = g_strdup_printf ( "Le module '%s' est déjà %s", tech_id, enable ? "activé" : "désactivé" );
    else
     { action = Json_create ();
       Json_add_string ( action, "tech_id", Json_get_string ( module, "tech_id" ) );
       Json_add_string ( action, "shortname", Json_get_string ( module, "shortname" ) );
       Json_add_string ( action, "name", Json_get_string ( module, "name" ) );
       Json_add_bool   ( action, "enable", enable );
     }
    Json_unref ( module );
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_dls_restart: Valide une proposition de redemarrage d'un module D.L.S                                                */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_check_dls_restart ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { JsonNode *module = IA_get_dls ( domain, IA_object_get_string ( proposal, "tech_id" ), user_access_level, error );
    if (!module) return(NULL);
    JsonNode *action = Json_create ();
    Json_add_string ( action, "tech_id", Json_get_string ( module, "tech_id" ) );
    Json_add_string ( action, "shortname", Json_get_string ( module, "shortname" ) );
    Json_add_string ( action, "name", Json_get_string ( module, "name" ) );
    Json_unref ( module );
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_dls_set: Valide les changements de nom court, description ou synoptique d'un module D.L.S                          */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON avec valeurs actuelles et proposees a liberer, ou NULL avec une raison a liberer dans error              */
/******************************************************************************************************************************/
 static JsonNode *IA_check_dls_set ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { const gchar *shortname = IA_object_get_string ( proposal, "shortname" );
    const gchar *name      = IA_object_get_string ( proposal, "name" );
    const gchar *page      = IA_object_get_string ( proposal, "page" );
    if (!shortname && !name && !page)
     { *error = g_strdup ( "Indiquer au moins shortname, name ou page" ); return(NULL); }
    if ((shortname && (!*shortname || g_utf8_strlen ( shortname, -1 ) > 64)) ||
        (name && (!*name || g_utf8_strlen ( name, -1 ) > 128)) || (page && (!*page || strlen ( page ) > 32)))
     { *error = g_strdup ( "shortname (64 car.), name (128 car.) et page (32 car.) ne peuvent pas être vides ou trop longs" );
       return(NULL);
     }
    JsonNode *module = IA_get_dls ( domain, IA_object_get_string ( proposal, "tech_id" ), user_access_level, error );
    if (!module) return(NULL);
    JsonNode *action = NULL, *syn = NULL;
    gint syn_id = Json_get_int ( module, "syn_id" );
    if (page && strcmp ( page, Json_get_string ( module, "page" ) ))
     { gchar *page_safe = Normaliser_chaine ( (gchar *)page );
       syn = Json_create ();
       if (!page_safe || !syn || !DB_Read ( domain, syn, NULL, "SELECT syn_id, page FROM syns WHERE page='%s' AND access_level <= %d",
                                            page_safe, user_access_level ))
          *error = g_strdup ( "Impossible de vérifier l'action proposée" );
       else if (!Json_has_member ( syn, "syn_id" ))
          *error = g_strdup_printf ( "Le synoptique '%s' est introuvable ou inaccessible", page );
       else syn_id = Json_get_int ( syn, "syn_id" );
       g_free ( page_safe );
       if (*error) goto end;
     }
    const gchar *new_shortname = shortname ? shortname : Json_get_string ( module, "shortname" );
    const gchar *new_name      = name      ? name      : Json_get_string ( module, "name" );
    if (syn_id == Json_get_int ( module, "syn_id" ) && !strcmp ( new_shortname, Json_get_string ( module, "shortname" ) ) &&
        !strcmp ( new_name, Json_get_string ( module, "name" ) ))
     { *error = g_strdup ( "Le module a déjà ces valeurs" ); goto end; }
    action = Json_create ();
    Json_add_int    ( action, "dls_id", Json_get_int ( module, "dls_id" ) );
    Json_add_string ( action, "tech_id", Json_get_string ( module, "tech_id" ) );
    Json_add_string ( action, "package", Json_get_string ( module, "package" ) );
    Json_add_int    ( action, "syn_id", syn_id );
    Json_add_string ( action, "page", syn ? Json_get_string ( syn, "page" ) : Json_get_string ( module, "page" ) );
    Json_add_string ( action, "shortname", (gchar *)new_shortname );
    Json_add_string ( action, "name", (gchar *)new_name );
    Json_add_string ( action, "old_page", Json_get_string ( module, "page" ) );
    Json_add_string ( action, "old_shortname", Json_get_string ( module, "shortname" ) );
    Json_add_string ( action, "old_name", Json_get_string ( module, "name" ) );
end:
    if (syn) Json_unref ( syn );
    Json_unref ( module );
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_agent: Valide une commande d'administration d'agent et complete son identite et ses dependances utiles             */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_check_agent ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { (void)user_access_level;
    const gchar *tech_id = IA_object_get_string ( proposal, "agent_tech_id" );
    const gchar *type = IA_object_get_string ( proposal, "action" );
    JsonNode *agent = Json_create ();
    if (!agent || !DB_Read ( domain, agent, NULL,
                             "SELECT a.agent_tech_id, a.agent_classe, a.description, a.enable, a.log_level, "
                             "s.agent_tech_id AS server_tech_id FROM agents a INNER JOIN agent_server s USING(server_uuid) "
                             "WHERE a.agent_tech_id='%s' LIMIT 1", tech_id ))
     { if (agent) Json_unref ( agent ); *error = g_strdup ( "Impossible de vérifier l'agent" ); return(NULL); }
    if (!Json_has_member ( agent, "agent_tech_id" ))
     { Json_unref ( agent ); *error = g_strdup ( "Agent introuvable" ); return(NULL); }
    const gchar *classe = Json_get_string ( agent, "agent_classe" );
    if (!strcmp ( type, "agent_delete" ) && (!strcasecmp ( classe, "dls" ) || !strcasecmp ( classe, "server" )))
     { Json_unref ( agent ); *error = g_strdup ( "Cet agent ne peut pas être supprimé par l'assistant" ); return(NULL); }
    if (!strcmp ( type, "agent_delete" ))
     { JsonNode *impact = Json_create ();
       if (!impact || !DB_Read ( domain, impact, NULL,
           "SELECT (SELECT COUNT(*) FROM dls WHERE tech_id='%s') AS dls_count, "
           "(SELECT COUNT(*) FROM mappings WHERE agent_tech_id='%s' OR tech_id='%s') AS mappings_count, "
           "(SELECT COUNT(*) FROM dls WHERE tech_id<>'%s' AND LOCATE(CONCAT('%s', ':'), sourcecode)>0) AS references_count",
           tech_id, tech_id, tech_id, tech_id, tech_id ))
        { if (impact) Json_unref ( impact ); Json_unref ( agent );
          *error = g_strdup ( "Impossible de vérifier les dépendances de l'agent" ); return(NULL); }
       Json_add_int ( agent, "dls_count", Json_get_int ( impact, "dls_count" ) );
       Json_add_int ( agent, "mappings_count", Json_get_int ( impact, "mappings_count" ) );
       Json_add_int ( agent, "references_count", Json_get_int ( impact, "references_count" ) );
       Json_unref ( impact );
     }
    if (!strcmp ( type, "agent_enable" ))
     { gboolean enable;
       if (!IA_get_boolean ( proposal, "enable", &enable ))
        { Json_unref ( agent ); *error = g_strdup ( "Le champ enable doit être un booléen" ); return(NULL); }
       if (!strcasecmp ( classe, "server" ))
        { Json_unref ( agent ); *error = g_strdup ( "Un serveur ne peut pas être activé ou désactivé ici" ); return(NULL); }
       if ((Json_get_int ( agent, "enable" ) != 0) == enable)
        { Json_unref ( agent ); *error = g_strdup ( "L'agent est déjà dans cet état" ); return(NULL); }
       Json_add_bool ( agent, "enable", enable );
     }
    if (!strcmp ( type, "agent_log_level" ))
     { JsonNode *level = json_object_get_member ( proposal, "log_level" );
       if (!level || !JSON_NODE_HOLDS_VALUE(level) || json_node_get_value_type(level) != G_TYPE_INT64 ||
           json_node_get_int(level) < 0 || json_node_get_int(level) > 7)
        { Json_unref ( agent ); *error = g_strdup ( "Le niveau de log doit être un entier de 0 à 7" ); return(NULL); }
       Json_add_int ( agent, "old_log_level", Json_get_int ( agent, "log_level" ) );
       Json_add_int ( agent, "log_level", json_node_get_int ( level ) );
     }
    return(agent);
  }

/******************************************************************************************************************************/
/* IA_check_agent_create: Valide les donnees de pre-remplissage du formulaire de creation d'un agent                           */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, sans creation d'agent, ou NULL avec une raison a liberer dans error                           */
/******************************************************************************************************************************/
 static JsonNode *IA_check_agent_create ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { (void)user_access_level;
    const gchar *classe = IA_object_get_string ( proposal, "classe" );
    const gchar *tech_id = IA_object_get_string ( proposal, "agent_tech_id" );
    const gchar *classes[] = { "modbus", "phidget", "gpiod", "ups", "sms", "meteo", "audio", "imsg", "teleinfoedf", "shelly", "assistant" };
    gboolean valid = FALSE;
    for (guint i = 0; classe && i < G_N_ELEMENTS(classes); i++)
     { if (!strcmp ( classe, classes[i] )) valid = TRUE; }
    if (!valid) { *error = g_strdup ( "Classe d'agent non prise en charge" ); return(NULL); }
    JsonNode *existing = Json_create ();
    if (!existing || !DB_Read ( domain, existing, NULL, "SELECT agent_tech_id FROM agents WHERE agent_tech_id='%s' LIMIT 1", tech_id ))
     { if (existing) Json_unref ( existing ); *error = g_strdup ( "Impossible de vérifier l'identifiant" ); return(NULL); }
    if (Json_has_member ( existing, "agent_tech_id" ))
     { Json_unref ( existing ); *error = g_strdup ( "Cet identifiant existe déjà" ); return(NULL); }
    Json_unref ( existing );
    JsonNode *action = Json_create ();
    Json_add_string ( action, "agent_tech_id", (gchar *)tech_id );
    Json_add_string ( action, "classe", (gchar *)classe );
    const gchar *server = IA_object_get_string ( proposal, "server_tech_id" );
    if (server)
     { if (!String_is_valid_tech_id ( (gchar *)server ))
        { Json_unref ( action ); *error = g_strdup ( "Identifiant de serveur invalide" ); return(NULL); }
       JsonNode *server_node = Json_create ();
       if (!server_node || !DB_Read ( domain, server_node, NULL,
                                     "SELECT server_uuid, agent_tech_id FROM agent_server WHERE agent_tech_id='%s' LIMIT 1", server ))
        { if (server_node) Json_unref ( server_node ); Json_unref ( action );
          *error = g_strdup ( "Impossible de vérifier le serveur" ); return(NULL); }
       if (!Json_has_member ( server_node, "server_uuid" ))
        { Json_unref ( server_node ); Json_unref ( action ); *error = g_strdup ( "Serveur introuvable" ); return(NULL); }
       Json_add_string ( action, "server_uuid", Json_get_string ( server_node, "server_uuid" ) );
       Json_add_string ( action, "server_tech_id", Json_get_string ( server_node, "agent_tech_id" ) );
       Json_unref ( server_node );
     }
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_syn_create: Valide le parent, le libelle et la page du synoptique a creer, sans exigence de module D.L.S             */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, sans creation de synoptique, ou NULL avec une raison a liberer dans error                      */
/******************************************************************************************************************************/
 static JsonNode *IA_check_syn_create ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { const gchar *libelle = IA_object_get_string ( proposal, "libelle" );
    const gchar *page = IA_object_get_string ( proposal, "page" );
    JsonNode *parent = json_object_get_member ( proposal, "parent_id" );
    if (!libelle || !*libelle || g_utf8_strlen ( libelle, -1 ) > 128 ||
        !String_is_valid_tech_id ( (gchar *)page ))
     { *error = g_strdup ( "Libellé ou page de synoptique invalide" ); return(NULL); }
    if (!parent || !JSON_NODE_HOLDS_VALUE ( parent ) || json_node_get_value_type ( parent ) != G_TYPE_INT64 ||
        json_node_get_int ( parent ) < 1 || json_node_get_int ( parent ) > G_MAXINT)
     { *error = g_strdup ( "Identifiant de parent invalide" ); return(NULL); }
    JsonNode *action = Json_create ();
    if (!action || !DB_Read ( domain, action, NULL,
         "SELECT syn_id AS parent_id,page AS parent_page FROM syns WHERE syn_id=%d AND access_level<=%d",
         (gint)json_node_get_int ( parent ), user_access_level ))
     { if (action) Json_unref ( action ); *error = g_strdup ( "Impossible de vérifier le parent" ); return(NULL); }
    if (!Json_has_member ( action, "parent_id" ))
     { Json_unref ( action ); *error = g_strdup ( "Parent introuvable ou inaccessible" ); return(NULL); }
    JsonNode *duplicate = Json_create ();
    gboolean checked = duplicate && DB_Read ( domain, duplicate, NULL, "SELECT syn_id FROM syns WHERE page='%s'", page );
    if (!checked || Json_has_member ( duplicate, "syn_id" ))
     { if (duplicate) Json_unref ( duplicate ); Json_unref ( action );
       *error = g_strdup ( checked ? "Cette page existe déjà" : "Impossible de vérifier la page" ); return(NULL); }
    Json_unref ( duplicate );
    Json_add_string ( action, "page", (gchar *)page );
    Json_add_string ( action, "libelle", (gchar *)libelle );
    return(action);
  }

/******************************************************************************************************************************/
/* IA_check_syn: Valide une modification ou une suppression de synoptique, ses droits et la coherence de son arborescence       */
/* Entree: domaine, proposition JSON, niveau d'acces et adresse de l'erreur                                                     */
/* Sortie: action JSON a liberer, ou NULL avec une raison a liberer dans error                                                  */
/******************************************************************************************************************************/
 static JsonNode *IA_check_syn ( struct DOMAIN *domain, JsonObject *proposal, gint user_access_level, gchar **error )
  { JsonNode *id = json_object_get_member ( proposal, "syn_id" );
    if (!id || !JSON_NODE_HOLDS_VALUE ( id ) || json_node_get_value_type ( id ) != G_TYPE_INT64 ||
        json_node_get_int ( id ) < 1 || json_node_get_int ( id ) > G_MAXINT)
     { *error = g_strdup ( "Identifiant de synoptique invalide" ); return(NULL); }
    gint syn_id = json_node_get_int ( id );
    const gchar *type = IA_object_get_string ( proposal, "action" );
    if ((!strcmp ( type, "syn_delete" ) && syn_id < 10000) || syn_id == 1)
     { *error = g_strdup ( "Ce synoptique est protégé" ); return(NULL); }
    JsonNode *syn = Json_create ();
    if (!syn || !DB_Read ( domain, syn, NULL,
         "SELECT s.syn_id,s.page,s.libelle,s.parent_id,p.page AS parent_page "
         "FROM syns s LEFT JOIN syns p ON p.syn_id=s.parent_id AND p.access_level<=%d "
         "WHERE s.syn_id=%d AND s.access_level<=%d", user_access_level, syn_id, user_access_level ))
     { if (syn) Json_unref ( syn ); *error = g_strdup ( "Impossible de vérifier le synoptique" ); return(NULL); }
    if (!Json_has_member ( syn, "syn_id" ))
     { Json_unref ( syn ); *error = g_strdup ( "Synoptique introuvable ou inaccessible" ); return(NULL); }
    if (!strcmp ( type, "syn_delete" )) return(syn);
    const gchar *libelle = IA_object_get_string ( proposal, "libelle" );
    const gchar *page = IA_object_get_string ( proposal, "new_page" );
    JsonNode *parent = json_object_get_member ( proposal, "parent_id" );
    if ((!libelle && !page && !parent) ||
        (json_object_has_member ( proposal, "libelle" ) && (!libelle || !*libelle || g_utf8_strlen ( libelle, -1 ) > 128)) ||
        (json_object_has_member ( proposal, "new_page" ) && (!page || !*page || g_utf8_strlen ( page, -1 ) > 32)) ||
        (parent && (!JSON_NODE_HOLDS_VALUE ( parent ) || json_node_get_value_type ( parent ) != G_TYPE_INT64 ||
                    json_node_get_int ( parent ) < 1 || json_node_get_int ( parent ) > G_MAXINT)))
     { Json_unref ( syn ); *error = g_strdup ( "Modification de synoptique invalide" ); return(NULL); }
    if (page)
     { gchar *escaped = Normaliser_chaine ( (gchar *)page );
       JsonNode *duplicate = Json_create ();
       gboolean checked = escaped && duplicate && DB_Read ( domain, duplicate, NULL,
         "SELECT syn_id FROM syns WHERE page='%s' AND syn_id<>%d", escaped, syn_id );
       g_free ( escaped );
       if (!checked || Json_has_member ( duplicate, "syn_id" ))
        { if (duplicate) Json_unref ( duplicate ); Json_unref ( syn );
          *error = g_strdup ( checked ? "Cette page existe déjà" : "Impossible de vérifier la page" ); return(NULL); }
       Json_unref ( duplicate );
     }
    if (parent)
     { JsonNode *destination = Json_create ();
       if (!destination || !DB_Read ( domain, destination, NULL, "SELECT syn_id,page FROM syns WHERE syn_id=%d AND access_level<=%d",
                                      (gint)json_node_get_int ( parent ), user_access_level ))
        { if (destination) Json_unref ( destination ); Json_unref ( syn );
          *error = g_strdup ( "Impossible de vérifier le parent" ); return(NULL); }
       if (!Json_has_member ( destination, "syn_id" ) || json_node_get_int ( parent ) == syn_id)
        { Json_unref ( destination ); Json_unref ( syn ); *error = g_strdup ( "Parent invalide ou inaccessible" ); return(NULL); }
       JsonNode *ancestors = Json_create ();
       gboolean checked = ancestors && DB_Read ( domain, ancestors, NULL,
         "WITH RECURSIVE ancestors AS (SELECT syn_id,parent_id FROM syns WHERE syn_id=%d UNION DISTINCT "
         "SELECT s.syn_id,s.parent_id FROM syns s INNER JOIN ancestors a ON s.syn_id=a.parent_id WHERE a.syn_id<>a.parent_id) "
         "SELECT COUNT(*) AS found FROM ancestors WHERE syn_id=%d", (gint)json_node_get_int ( parent ), syn_id );
       if (!checked || Json_get_int ( ancestors, "found" ))
        { if (ancestors) Json_unref ( ancestors ); Json_unref ( destination ); Json_unref ( syn );
          *error = g_strdup ( checked ? "Le parent est un descendant du synoptique" : "Impossible de vérifier le parent" ); return(NULL); }
       Json_unref ( ancestors );
       if (json_node_get_int ( parent ) != Json_get_int ( syn, "parent_id" ))
        { JsonNode *descendants = Json_create ();
          checked = descendants && DB_Read ( domain, descendants, NULL,
            "WITH RECURSIVE descendants AS (SELECT syn_id,parent_id,access_level FROM syns WHERE syn_id=%d UNION DISTINCT "
            "SELECT s.syn_id,s.parent_id,s.access_level FROM syns s INNER JOIN descendants d ON s.parent_id=d.syn_id "
            "WHERE s.syn_id<>d.syn_id) SELECT COUNT(*) AS hidden FROM descendants WHERE access_level>%d",
            syn_id, user_access_level );
          if (!checked || Json_get_int ( descendants, "hidden" ))
           { if (descendants) Json_unref ( descendants ); Json_unref ( destination ); Json_unref ( syn );
             *error = g_strdup ( checked ? "Droits insuffisants sur le sous-arbre" : "Impossible de vérifier le sous-arbre" ); return(NULL); }
          Json_unref ( descendants );
        }
       Json_add_int ( syn, "new_parent_id", Json_get_int ( destination, "syn_id" ) );
       Json_add_string ( syn, "new_parent_page", Json_get_string ( destination, "page" ) );
       Json_unref ( destination );
     }
    if (libelle) Json_add_string ( syn, "new_libelle", (gchar *)libelle );
    if (page) Json_add_string ( syn, "new_page", (gchar *)page );
    return(syn);
  }

 struct IA_ACTION_DEF
  { const gchar *name;
    guint contexts;                                                                   /* Pages ou l'action est proposable */
    const gchar *target_field;                                                        /* Champ identifiant la cible de l'action */
    const gchar *prompt;                                                     /* Description donnee a l'IA, avec le format JSON */
    JsonNode *(*check)( struct DOMAIN *, JsonObject *, gint, gchar ** );
  };
 static const struct IA_ACTION_DEF IA_ACTIONS[] =
  { { "dls_rename", IA_CTX_DLS_EDITOR | IA_CTX_DLS_LIST, "old_tech_id",
      "renommer le tech_id d'un module (les références dans les autres modules sont réécrites): "
      "{\"action\":\"dls_rename\",\"old_tech_id\":\"...\",\"new_tech_id\":\"...\"}", IA_check_dls_rename },
    { "dls_enable", IA_CTX_DLS_EDITOR | IA_CTX_DLS_LIST, "tech_id",
      "activer (true) ou désactiver (false) un module: {\"action\":\"dls_enable\",\"tech_id\":\"...\",\"enable\":true}",
      IA_check_dls_enable },
    { "dls_restart", IA_CTX_DLS_EDITOR | IA_CTX_DLS_LIST, "tech_id",
      "redémarrer un module (remise à zéro de ses bits internes): {\"action\":\"dls_restart\",\"tech_id\":\"...\"}",
      IA_check_dls_restart },
    { "dls_set", IA_CTX_DLS_EDITOR | IA_CTX_DLS_LIST, "tech_id",
      "changer le nom court, la description ou le synoptique d'un module (ne mettre que les champs à changer, le module est "
      "recompilé): {\"action\":\"dls_set\",\"tech_id\":\"...\",\"shortname\":\"...\",\"name\":\"...\",\"page\":\"...\"}",
      IA_check_dls_set },
    { "agent_restart", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "demander le redémarrage: {\"action\":\"agent_restart\",\"agent_tech_id\":\"...\"}", IA_check_agent },
    { "agent_start", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "demander le démarrage sans changer l'activation: {\"action\":\"agent_start\",\"agent_tech_id\":\"...\"}", IA_check_agent },
    { "agent_stop", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "demander l'arrêt sans désactiver: {\"action\":\"agent_stop\",\"agent_tech_id\":\"...\"}", IA_check_agent },
    { "agent_enable", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "activer ou désactiver durablement: {\"action\":\"agent_enable\",\"agent_tech_id\":\"...\",\"enable\":true}", IA_check_agent },
    { "agent_log_level", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "changer le niveau de log de 0 à 7 (debug=7): {\"action\":\"agent_log_level\",\"agent_tech_id\":\"...\",\"log_level\":7}", IA_check_agent },
    { "agent_test", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "demander un test: {\"action\":\"agent_test\",\"agent_tech_id\":\"...\"}", IA_check_agent },
    { "agent_delete", IA_CTX_AGENT_LIST | IA_CTX_AGENT_DETAIL, "agent_tech_id",
      "supprimer un agent: {\"action\":\"agent_delete\",\"agent_tech_id\":\"...\"}", IA_check_agent },
    { "agent_create", IA_CTX_AGENT_LIST, "agent_tech_id",
      "ouvrir le formulaire de création, demander la classe et le tech_id si absents, jamais de secret; "
      "server_tech_id est facultatif et ne doit être indiqué que si le serveur est connu: "
      "{\"action\":\"agent_create\",\"agent_tech_id\":\"...\",\"classe\":\"gpiod\",\"server_tech_id\":\"...\"}", IA_check_agent_create },
    { "syn_create", IA_CTX_SYN_LIST, "parent_id",
      "créer un synoptique vide, sans module D.L.S, en ouvrant le formulaire prérempli; demander le parent et le libellé "
      "si absents ou ambigus, utiliser le syn_id du parent accessible et proposer une page unique de 1 à 32 lettres, "
      "chiffres ou '_' à partir du libellé: "
      "{\"action\":\"syn_create\",\"parent_id\":1,\"libelle\":\"Nouveau synoptique\",\"page\":\"NOUVEAU_SYN\"}", IA_check_syn_create },
    { "syn_delete", IA_CTX_SYN_LIST, "syn_id",
      "supprimer un synoptique; ses enfants, DLS, tableaux et caméras sont rattachés au parent: "
      "{\"action\":\"syn_delete\",\"syn_id\":10000}", IA_check_syn },
    { "syn_set", IA_CTX_SYN_LIST, "syn_id",
      "modifier le libellé, la page ou le parent (ne fournir que les champs à changer): "
      "{\"action\":\"syn_set\",\"syn_id\":10000,\"libelle\":\"...\",\"new_page\":\"...\",\"parent_id\":1}", IA_check_syn },
  };
/******************************************************************************************************************************/
/* IA_prompt_actions: Decrit a l'IA les actions proposables dans un contexte                                                  */
/* Entree: masque des actions autorisees et restriction textuelle facultative                                                  */
/* Sortie: consignes d'action a liberer                                                                                        */
/******************************************************************************************************************************/
 gchar *IA_prompt_actions ( guint context, const gchar *restriction )
  { GString *prompt = g_string_new (
      "Pour proposer une action, explique en une phrase ce qui va être fait puis termine par un unique bloc commençant par "
      "la ligne ```abls-action, contenant uniquement l'objet JSON de l'action, et fermé par la ligne ```. Une seule action par "
      "réponse. Un tech_id contient de 1 à 32 caractères parmi les lettres, chiffres et '_'. Si la demande est ambiguë ou "
      "impossible, pose une question ou explique-le, sans bloc d'action. Actions possibles:\n" );
    for (guint index = 0; index < G_N_ELEMENTS(IA_ACTIONS); index++)
     { if (IA_ACTIONS[index].contexts & context) g_string_append_printf ( prompt, "- %s\n", IA_ACTIONS[index].prompt ); }
    if (restriction) g_string_append ( prompt, restriction );
    return(g_string_free ( prompt, FALSE ));
  }
/******************************************************************************************************************************/
/* IA_extract_action: Extrait et valide l'action proposee (dernier bloc ```abls-action contenant un objet JSON)              */
/* Entree: domaine, reponse complete, contraintes du contexte                                                                 */
/* Sortie: action validee a liberer ou NULL, reponse sans le bloc dans *reply, raison d'un refus dans *action_error          */
/******************************************************************************************************************************/
 JsonNode *IA_extract_action ( struct DOMAIN *domain, const gchar *content, const struct IA_RESULT *result,
                                      gchar **reply, gchar **action_error )
  { gchar *block = IA_extract_block ( content, "```abls-action", NULL, "Action proposée.", reply );
    if (!block) return(NULL);
    JsonNode *proposal = Json_get_from_string ( block );
    g_free ( block );
    JsonObject *object = proposal && JSON_NODE_HOLDS_OBJECT(proposal) ? json_node_get_object ( proposal ) : NULL;
    const gchar *type = IA_object_get_string ( object, "action" );
    const struct IA_ACTION_DEF *def = NULL;
    for (guint index = 0; type && index < G_N_ELEMENTS(IA_ACTIONS); index++)
     { if (!strcmp ( type, IA_ACTIONS[index].name ) && (IA_ACTIONS[index].contexts & result->action_context)) def = &IA_ACTIONS[index]; }
    gboolean numeric_target = def && (!strcmp ( def->target_field, "syn_id" ) || !strcmp ( def->target_field, "parent_id" ));
    const gchar *target = def && !numeric_target ? IA_object_get_string ( object, def->target_field ) : NULL;
    JsonNode *action = NULL;
         if (!object) *action_error = g_strdup ( "L'action proposée est illisible" );
    else if (!def) *action_error = g_strdup ( "L'action proposée n'est pas prise en charge sur cette page" );
    else if (!numeric_target && !String_is_valid_tech_id ( (gchar *)target ))
       *action_error = g_strdup ( "Les tech_id doivent contenir de 1 à 32 lettres, chiffres ou '_'" );
    else if (!numeric_target && result->action_tech_id && strcasecmp ( target, result->action_tech_id ))
       *action_error = g_strdup_printf ( "Seul l'élément ouvert (%s) est modifiable depuis cette page", result->action_tech_id );
    else if ((action = def->check ( domain, object, result->user_access_level, action_error )))
       Json_add_string ( action, "action", (gchar *)def->name );
    if (proposal) Json_unref ( proposal );
    return(action);
  }
