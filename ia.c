/******************************************************************************************************************************/
/* ia.c                         Endpoints HTTP et orchestration de l'assistant IA                                             */
/* Projet Abls-Habitat                   Gestion d'habitat                                                         01.11.2026 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * ia.c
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

 extern struct GLOBAL Global;

 #define DLS_IA_MAX_MESSAGE_SIZE 8192
 #define DLS_IA_MAX_HISTORY 20

 struct IA_REPLY_CONTEXT
  { struct DOMAIN *domain;
    const struct IA_RESULT *result;
    const gchar *provider;
    const gchar *model;
  };                                                                       /* References empruntees pendant IA_CHAT_stream */

/******************************************************************************************************************************/
/* IA_extract_sourcecode: Extrait le source complet propose de la reponse markdown                                            */
/* Entree: reponse complete, longueur du source courant                                                                       */
/* Sortie: source a liberer ou NULL (aucun bloc complet), reponse sans le bloc dans *reply (a liberer)                        */
/* Les modeles respectent mal le format: les barrieres ``` peuvent etre indentees, en majuscules ou d'un autre langage.      */
/* Le dernier bloc ```dls-source est retenu; a defaut, le plus grand bloc, quel que soit son langage, s'il fait au moins la  */
/* moitie du source courant: un extrait cite pour illustrer une explication n'est donc jamais propose comme source.          */
/******************************************************************************************************************************/
 static gchar *IA_extract_sourcecode ( const gchar *content, gsize source_length, gchar **reply )
  { const gchar *open = NULL, *code = NULL;                                                      /* Bloc en cours de lecture */
    gboolean open_is_source = FALSE, open_is_action = FALSE;
    const gchar *tagged_open = NULL, *tagged_code = NULL, *tagged_close = NULL;               /* Dernier bloc ```dls-source */
    const gchar *large_open = NULL, *large_code = NULL, *large_close = NULL;                  /* Plus grand bloc */
    const gchar *line = content;
    while (*line)
     { const gchar *eol = strchr ( line, '\n' );
       const gchar *end = eol ? eol : line + strlen ( line );
       const gchar *p = line;
       while (p < end && (*p == ' ' || *p == '\t')) p++;
       if (end - p >= 3 && !strncmp ( p, "```", 3 ))
        { const gchar *info = p + 3;
          while (info < end && (*info == ' ' || *info == '\t')) info++;
          const gchar *info_end = end;
          while (info_end > info && g_ascii_isspace ( info_end[-1] )) info_end--;
          if (!open)
           { open = line;
             code = eol ? eol + 1 : end;
             open_is_source = (info_end - info == 10 && !g_ascii_strncasecmp ( info, "dls-source", 10 ));
             open_is_action = (info_end - info == 11 && !g_ascii_strncasecmp ( info, "abls-action", 11 ));
           }
          else if (info == info_end)                                         /* Une barriere seule ferme le bloc en cours */
           { if (open_is_source) { tagged_open = open; tagged_code = code; tagged_close = line; }
             if (!open_is_action && (!large_open || line - code > large_close - large_code))
              { large_open = open; large_code = code; large_close = line; }
             open = NULL;
           }
        }
       line = eol ? eol + 1 : end;
     }

    const gchar *block_open = tagged_open, *block_code = tagged_code, *block_close = tagged_close;
    if (!block_open && large_open && (gsize)(large_close - large_code) * 2 >= source_length)
     { block_open = large_open; block_code = large_code; block_close = large_close; }
    if (!block_open)
     { *reply = g_strstrip ( g_strdup ( content ) );
       return(NULL);
     }

    gsize length = block_close - block_code;
    if (length && block_code[length-1] == '\n') length--;
    gchar *sourcecode = g_strndup ( block_code, length );
    const gchar *after = strchr ( block_close, '\n' );
    gchar *before = g_strndup ( content, block_open - content );
    *reply = g_strstrip ( g_strconcat ( before, after ? after : "", NULL ) );
    g_free ( before );
    if (!**reply)
     { g_free ( *reply );
       *reply = g_strdup ( "Source complet proposé." );
     }
    return(sourcecode);
  }
/******************************************************************************************************************************/
/* IA_history_is_valid: Controle l'historique de conversation fourni par le client                                           */
/* Entree: tableau JSON de l'historique, ou NULL si absent                                                                      */
/* Sortie: TRUE si l'historique est absent ou respecte les roles, types et limites autorises, FALSE sinon                       */
/******************************************************************************************************************************/
 static gboolean IA_history_is_valid ( JsonArray *history )
  { if (!history) return(TRUE);
    if (json_array_get_length(history) > DLS_IA_MAX_HISTORY) return(FALSE);
    for (guint index = 0; index < json_array_get_length(history); index++)
     { JsonNode *history_item = json_array_get_element ( history, index );
       if (!JSON_NODE_HOLDS_OBJECT(history_item)) return(FALSE);
       const gchar *role    = IA_object_get_string ( json_node_get_object ( history_item ), "role" );
       const gchar *content = IA_object_get_string ( json_node_get_object ( history_item ), "content" );
       if (!role || (strcmp(role, "user") && strcmp(role, "assistant")) || !content || strlen(content) > DLS_IA_MAX_MESSAGE_SIZE)
         return(FALSE);
     }
    return(TRUE);
  }
/******************************************************************************************************************************/
/* IA_finish_response: Extrait les propositions autorisees et envoie l'evenement final au client                               */
/* Entree: flux SSE, texte fournisseur emprunte, indicateur de troncature et contexte de reponse emprunte                       */
/* Sortie: neant, evenement done ou erreur transmis au client, aucune reference empruntee conservee                             */
/******************************************************************************************************************************/
 static void IA_finish_response ( struct IA_STREAM *stream, const gchar *content, gboolean truncated, gpointer user_data )
  { const struct IA_REPLY_CONTEXT *ctx = user_data;
    const struct IA_RESULT *result = ctx->result;
    gchar *reply = g_strstrip ( g_strdup ( content ) ), *sourcecode = NULL, *action_error = NULL;
    JsonNode *action = NULL;
    if (result->source)
     { gchar *rest = NULL;
       sourcecode = IA_extract_sourcecode ( reply, result->source_length, &rest );
       g_free ( reply );
       reply = rest;
     }
    if (result->action)
     { gchar *rest = NULL;
       action = IA_extract_action ( ctx->domain, reply, result, &rest, &action_error );
       g_free ( reply );
       reply = rest;
     }
    if (truncated)
     { gchar *note = g_strconcat ( reply, "\n\n⚠ Réponse tronquée : limite de longueur atteinte.", NULL );
       g_free ( reply );
       reply = note;
     }
    JsonNode *event = Json_create ();
    if (!event) IA_stream_send_error ( stream, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to prepare IA response" );
    else
     { Json_add_int ( event, "api_status", SOUP_STATUS_OK );
       Json_add_string ( event, "api_result", "IA response received" );
       Json_add_string ( event, "reply", reply );
       if (sourcecode) Json_add_string ( event, "sourcecode", sourcecode );
                  else Json_add_null ( event, "sourcecode" );
       if (action) json_object_set_member ( json_node_get_object ( event ), "action", json_node_ref ( action ) );
              else Json_add_null ( event, "action" );
       if (action_error) Json_add_string ( event, "action_error", action_error );
       Json_add_string ( event, "provider", (gchar *)ctx->provider );
       Json_add_string ( event, "model", (gchar *)ctx->model );
       IA_stream_event ( stream, "done", event, TRUE );
       Json_unref ( event );
     }
    g_free ( reply );
    g_free ( sourcecode );
    g_free ( action_error );
    if (action) Json_unref ( action );
  }
/******************************************************************************************************************************/
/* IA_launch: Reserve Ollama si besoin, journalise la demande et relaie la reponse du fournisseur                            */
/* Entree: domaine, token, message client, fournisseur resolu, corps JSON (pris en charge), contenu attendu, audit           */
/* Sortie: reponse client JSON (erreur) ou SSE                                                                                */
/******************************************************************************************************************************/
 static void IA_launch ( struct DOMAIN *domain, JsonNode *token, SoupServerMessage *msg, const gchar *provider, gboolean is_ollama,
                         const gchar *api_key, const gchar *model, gchar *body, const struct IA_RESULT *result,
                         const gchar *audit_message )
  { if (!body)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to prepare IA request", NULL );
       return;
     }
                                                  /* Ollama (CPU, un seul slot): une seule génération à la fois pour toute l'API */
    if (is_ollama && !g_atomic_int_compare_and_exchange ( &Global.ia_ollama_busy, 0, 1 ))
     { g_free ( body );
       soup_message_headers_replace ( soup_server_message_get_response_headers ( msg ), "Retry-After", "30" );
       Http_Send_json_response ( msg, 429, "IA assistant is busy with another request, retry later", NULL );
       return;
     }

    const gchar *endpoint = is_ollama ? Json_get_string ( Global.config, "ollama_url" ) :
                                        "https://api.mistral.ai/v1/chat/completions";
    Audit_log ( domain, token, "ASSISTANT", "%s via '%s'", audit_message, provider );
    struct IA_REPLY_CONTEXT reply = { domain, result, provider, model };
    IA_CHAT_stream ( domain, msg, endpoint, provider, model, api_key, body, is_ollama, IA_finish_response, &reply );
    if (is_ollama) g_atomic_int_set ( &Global.ia_ollama_busy, 0 );
  }
/******************************************************************************************************************************/
/* IA_ASSISTANT_STATUS_request_get: Renvoie le fournisseur et le modele IA effectifs pour le domaine                         */
/* Entree: Les parametres libsoup                                                                                             */
/* Sortie: {ia_provider, ia_model, ia_configured}, defauts appliques                                                          */
/******************************************************************************************************************************/
 void IA_ASSISTANT_STATUS_request_get ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *url_param )
  { (void)url_param;
    if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    Http_print_request ( domain, token, path );

    gchar *provider, *model;
    gboolean is_ollama, configured;
    IA_provider_config ( domain->config, &provider, &is_ollama, &model, &configured );

    JsonNode *RootNode = Http_json_node_create ( msg );
    if (!RootNode) return;
    Json_add_string ( RootNode, "ia_provider",   provider );
    Json_add_string ( RootNode, "ia_model",      model );
    Json_add_bool   ( RootNode, "ia_configured", configured );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* IA_ASSISTANT_CHAT_request_post: Assistant unique, dont le contexte depend de la page d'ou il est lance                    */
/* Entree: domaine, token, chemin HTTP, message client et requete JSON {context:{type,...}, message, history}                 */
/* Sortie: reponse SSE dont l'evenement 'done' porte reply, sourcecode et action (validee, a confirmer par le client)         */
/******************************************************************************************************************************/
 void IA_ASSISTANT_CHAT_request_post ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, JsonNode *request )
  { if (!Http_is_authorized ( domain, token, path, msg, 6 )) return;
    if (Http_fail_if_invalid_string ( domain, (gchar *)path, msg, request, "message" )) return;
    if (Http_fail_if_has_not ( domain, (gchar *)path, msg, request, "context" )) return;

    gchar *user_message = Json_get_string ( request, "message" );
    JsonArray *history = Json_get_array ( request, "history" );
    JsonNode *context_node = json_object_get_member ( json_node_get_object ( request ), "context" );
    if (!user_message || !*user_message || strlen(user_message) > DLS_IA_MAX_MESSAGE_SIZE || !IA_history_is_valid ( history ) ||
        !JSON_NODE_HOLDS_OBJECT(context_node))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid IA assistant request", NULL ); return; }

    struct IA_CONTEXT ctx = { .context = g_string_new ( NULL ) };
    ctx.result.user_access_level = Json_get_int ( token, "access_level" );
    gchar *provider = NULL, *api_key = NULL, *model = NULL;
    gboolean is_ollama = FALSE;
    if (IA_context_prepare ( domain, token, msg, context_node, &ctx ) &&
        IA_resolve_provider ( domain->config, msg, &provider, &is_ollama, &api_key, &model ))
     { gchar *body = IA_build_body ( model, ctx.max_tokens, ctx.system_prompt, history, ctx.context->str, user_message );
       IA_launch ( domain, token, msg, provider, is_ollama, api_key, model, body, &ctx.result, ctx.audit_message );
     }
    g_free ( provider );
    g_free ( api_key );
    g_free ( model );
    IA_context_clear ( &ctx );
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
