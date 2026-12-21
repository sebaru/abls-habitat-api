/******************************************************************************************************************************/
/* Include/Ia_internal.h        Contrats internes de l'assistant IA                                                            */
/* Projet Abls-Habitat                   Gestion d'habitat                                                         21.12.2026 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * Ia_internal.h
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
#ifndef _IA_INTERNAL_H_
 #define _IA_INTERNAL_H_

 #include "Http.h"

 #define IA_CTX_DLS_EDITOR 0x01
 #define IA_CTX_DLS_LIST   0x02
 #define IA_CTX_AGENT_LIST 0x04
 #define IA_CTX_AGENT_DETAIL 0x08
 #define IA_CTX_SYN_LIST 0x10

 struct IA_RESULT                                       /* Ce que la reponse finale peut contenir, selon le contexte de la page */
  { gboolean source;                                                         /* Extraire un source D.L.S complet propose */
    gsize source_length;                                        /* Longueur du source courant, pour le repli sur ```dls */
    gboolean action;                                                         /* Extraire et valider une action proposee */
    guint action_context;                                                /* IA_CTX_*: actions proposables sur cette page */
    const gchar *action_tech_id;                                  /* Si non NULL, seul ce module peut etre la cible */
    gint user_access_level;
  };

 struct IA_CONTEXT
  { gchar *system_prompt;
    GString *context;
    gchar *audit_message;
    gint max_tokens;
    struct IA_RESULT result;
    gchar *tech_id;                                                       /* Module ouvert (reference par result.action_tech_id) */
  };                                                                       /* Champs alloues a liberer avec IA_context_clear */

/******************************************************************************************************************************/
/* IA_object_get_string: Recupere un membre texte sans assertion si le membre est absent ou d'un autre type                  */
/* Entree: objet JSON et nom du membre                                                                                        */
/* Sortie: chaine interne a l'objet, ou NULL                                                                                  */
/******************************************************************************************************************************/
 static inline const gchar *IA_object_get_string ( JsonObject *object, const gchar *name )
  { JsonNode *node = object ? json_object_get_member ( object, name ) : NULL;
    if (!node || !JSON_NODE_HOLDS_VALUE(node) || json_node_get_value_type(node) != G_TYPE_STRING) return(NULL);
    return(json_node_get_string ( node ));
  }

 extern gchar *IA_prompt_actions ( guint context, const gchar *restriction );                                  /* Chaine a liberer */
 extern JsonNode *IA_extract_action ( struct DOMAIN *domain, const gchar *content, const struct IA_RESULT *result,
                                      gchar **reply, gchar **action_error );                   /* Action, reply et erreur a liberer */
 extern gboolean IA_context_prepare ( struct DOMAIN *domain, JsonNode *token, SoupServerMessage *msg, JsonNode *request,
                                       struct IA_CONTEXT *ctx );                         /* ctx.context doit etre initialise */
 extern void IA_context_clear ( struct IA_CONTEXT *ctx );

 struct IA_STREAM;
 extern struct IA_STREAM *IA_stream_new ( SoupServerMessage *msg );                         /* A terminer avec IA_stream_close */
 extern void IA_stream_close ( struct IA_STREAM *stream );                                /* Detache les signaux et libere */
 extern GCancellable *IA_stream_get_cancellable ( struct IA_STREAM *stream );               /* Reference empruntee au flux */
 extern void IA_stream_event ( struct IA_STREAM *stream, const gchar *event, JsonNode *data, gboolean end );
 extern void IA_stream_send_error ( struct IA_STREAM *stream, gint status, const gchar *details );

 typedef void (*IA_PROVIDER_DONE)( struct IA_STREAM *stream, const gchar *content, gboolean truncated, gpointer user_data );
                                                                                 /* Texte emprunte, rappel avant le retour */
 extern void IA_provider_config ( JsonNode *config, gchar **provider, gboolean *is_ollama, gchar **model,
                                   gboolean *configured );                                         /* Chaines empruntees */
 extern gboolean IA_resolve_provider ( JsonNode *config, SoupServerMessage *msg, gchar **provider, gboolean *is_ollama,
                                        gchar **api_key, gchar **model );                         /* Chaines a liberer si TRUE */
 extern gchar *IA_build_body ( const gchar *model, gint max_tokens, const gchar *system_prompt, JsonArray *history,
                                const gchar *context, const gchar *prompt );                          /* Corps a liberer */
 extern void IA_CHAT_stream ( struct DOMAIN *domain, SoupServerMessage *msg, const gchar *endpoint, const gchar *provider,
                               const gchar *model, const gchar *api_key, gchar *body, gboolean is_ollama,
                               IA_PROVIDER_DONE on_done, gpointer user_data );                       /* Prend en charge body */

#endif
