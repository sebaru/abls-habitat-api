/******************************************************************************************************************************/
/* ia_provider.c                Configuration et transport HTTP des fournisseurs IA                                          */
/* Projet Abls-Habitat                   Gestion d'habitat                                                         01.11.2026 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * ia_provider.c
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

 #define IA_STREAM_MAX_CONTENT 262144

/******************************************************************************************************************************/
/* IA_Valider_ia_model: Valide le nom du modele IA, une chaine vide selectionne le modele par defaut                            */
/* Entree: nom du modele configure pour le domaine                                                                             */
/* Sortie: TRUE si le nom est valide ou vide, FALSE sinon                                                                      */
/******************************************************************************************************************************/
 gboolean IA_Valider_ia_model ( const gchar *model )
  { if (!model || strlen(model) > 64) return(FALSE);
    for (const gchar *character = model; *character; character++)
     { if (!g_ascii_isalnum(*character) && *character != '_' && *character != '-' &&
         *character != '.' && *character != '/' && *character != ':') return(FALSE);
     }
    return(TRUE);
  }

/******************************************************************************************************************************/
/* IA_add_message: Ajoute un tour de conversation au tableau de messages du fournisseur                                       */
/* Entree: constructeur JSON positionne dans le tableau, role et contenu du message                                           */
/* Sortie: constructeur complete, toujours positionne dans le tableau                                                         */
/******************************************************************************************************************************/
 static void IA_add_message ( JsonBuilder *builder, const gchar *role, const gchar *content )
  { json_builder_begin_object ( builder );
    json_builder_set_member_name ( builder, "role" );
    json_builder_add_string_value ( builder, role );
    json_builder_set_member_name ( builder, "content" );
    json_builder_add_string_value ( builder, content );
    json_builder_end_object ( builder );
  }

/******************************************************************************************************************************/
/* IA_provider_error_message: Extrait le message d'erreur du corps de reponse du fournisseur                                 */
/* Entree: corps de reponse brut ({"detail":...}, {"message":...} ou {"error":{"message":...}})                              */
/* Sortie: message nettoye (ASCII imprimable, 200 caracteres max) a liberer, ou NULL                                          */
/******************************************************************************************************************************/
 static gchar *IA_provider_error_message ( const gchar *response_text )
  { if (!response_text) return(NULL);
    JsonNode *root = Json_get_from_string ( response_text );
    const gchar *message = NULL;
    if (root && JSON_NODE_HOLDS_OBJECT(root))
     { JsonObject *object = json_node_get_object ( root );
       message = IA_object_get_string ( object, "message" );
       if (!message) message = IA_object_get_string ( object, "detail" );
       if (!message) message = IA_object_get_string ( object, "error" );
       if (!message)
        { JsonNode *error_node = json_object_get_member ( object, "error" );
          if (error_node && JSON_NODE_HOLDS_OBJECT(error_node))
           { message = IA_object_get_string ( json_node_get_object ( error_node ), "message" ); }
        }
     }
    if (!message && !root) message = response_text;
    gchar *result = NULL;
    if (message && *message)
     { result = g_strndup ( message, 200 );
       for (gchar *character = result; *character; character++)
        { if (*character < 0x20 || *character > 0x7E) *character = ' '; }
       g_strstrip ( result );
       if (!*result) { g_free ( result ); result = NULL; }
     }
    if (root) Json_unref ( root );
    return(result);
  }

/******************************************************************************************************************************/
/* IA_provider_error: Traduit l'echec du fournisseur en code HTTP et en message pour le client                                */
/* Entree: statut HTTP et corps de reponse du fournisseur, erreur de transport, nom du fournisseur                            */
/* Sortie: code HTTP client, details a liberer                                                                                */
/******************************************************************************************************************************/
 static gint IA_provider_error ( gint provider_status, const gchar *response_text, GError *error, const gchar *provider, gchar **details )
  { gboolean cancelled = error && g_error_matches ( error, G_IO_ERROR, G_IO_ERROR_CANCELLED );
    gint status = provider_status == 429 ? 429 : cancelled ? SOUP_STATUS_SERVICE_UNAVAILABLE : SOUP_STATUS_BAD_GATEWAY;
    gchar *provider_error = IA_provider_error_message ( response_text );
    const gchar *reason = provider_error ? provider_error : (error ? error->message : NULL);
    const gchar *summary = (provider_status == 401 || provider_status == 403) ? "IA provider rejected the API key" :
                           (provider_status == 429) ? "IA provider rate limit reached" :
                           cancelled ? (Global.Keep_running ? "IA request cancelled" : "API is stopping") :
                           (error && g_error_matches ( error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT )) ? "IA provider timed out" :
                           "IA provider request failed";
    if (provider_status >= 100)
         *details = g_strdup_printf ( "%s (%s HTTP %d%s%s)", summary, provider, provider_status, reason ? ": " : "", reason ? reason : "" );
    else *details = g_strdup_printf ( "%s (%s%s%s)", summary, provider, reason ? ": " : "", reason ? reason : "" );
    g_strdelimit ( *details, "\r\n", ' ' );
    g_free ( provider_error );
    return(status);
  }

/******************************************************************************************************************************/
/* IA_stream_fail: Journalise l'echec du fournisseur et le transmet au client                                                 */
/* Entree: domaine, flux SSE, statut et corps fournisseur, erreur de transport, fournisseur et modele                          */
/* Sortie: neant, erreur journalisee et transmise au client                                                                     */
/******************************************************************************************************************************/
 static void IA_stream_fail ( struct DOMAIN *domain, struct IA_STREAM *stream, gint provider_status, const gchar *response_text,
                              GError *error, const gchar *provider, const gchar *model )
  { gchar *details = NULL;
    gint status = IA_provider_error ( provider_status, response_text, error, provider, &details );
    gboolean cancelled = error && g_error_matches ( error, G_IO_ERROR, G_IO_ERROR_CANCELLED );
    Info ( __func__, "ia", domain->uuid, cancelled ? LOG_NOTICE : LOG_ERR,
           "Provider '%s' model '%s' failed: status=%d, error='%s', body='%.500s'",
           provider, model, provider_status, error ? error->message : "none", response_text ? response_text : "" );
    IA_stream_send_error ( stream, status, details );
    g_free ( details );
  }
/******************************************************************************************************************************/
/* IA_read_text: Lit (au plus 64Ko) un corps de reponse d'erreur du fournisseur                                               */
/* Entree: flux d'entree et annulation de la lecture                                                                            */
/* Sortie: texte lu a liberer                                                                                                 */
/******************************************************************************************************************************/
 static gchar *IA_read_text ( GInputStream *input, GCancellable *cancellable )
  { GString *text = g_string_new ( NULL );
    gchar buffer[4096];
    gssize size;
    while (text->len < 65536 && (size = g_input_stream_read ( input, buffer, sizeof(buffer), cancellable, NULL )) > 0)
     { g_string_append_len ( text, buffer, size ); }
    return(g_string_free ( text, FALSE ));
  }
/******************************************************************************************************************************/
/* IA_stream_parse_chunk: Traite une ligne 'data:' du flux fournisseur (format OpenAI) et relaie le texte au client           */
/* Entree: flux client, JSON de la ligne, texte cumule, raison de fin et erreur fournisseur (sorties)                         */
/* Sortie: neant, texte cumule complete et chaines de fin ou d'erreur a liberer si renseignees                                   */
/******************************************************************************************************************************/
 static void IA_stream_parse_chunk ( struct IA_STREAM *stream, const gchar *data, GString *content,
                                     gchar **finish_reason, gchar **provider_error )
  { JsonNode *root = Json_get_from_string ( data );
    if (!root || !JSON_NODE_HOLDS_OBJECT(root)) { if (root) Json_unref ( root ); return; }
    JsonObject *object = json_node_get_object ( root );
    if (json_object_has_member ( object, "error" ))
     { *provider_error = IA_provider_error_message ( data );
       if (!*provider_error) *provider_error = g_strdup ( "unknown error" );
       Json_unref ( root );
       return;
     }
    JsonNode *choices_node = json_object_get_member ( object, "choices" );
    JsonArray *choices = choices_node && JSON_NODE_HOLDS_ARRAY(choices_node) ? json_node_get_array ( choices_node ) : NULL;
    JsonNode *choice = choices && json_array_get_length(choices) ? json_array_get_element ( choices, 0 ) : NULL;
    JsonObject *choice_object = choice && JSON_NODE_HOLDS_OBJECT(choice) ? json_node_get_object ( choice ) : NULL;
    JsonNode *delta = choice_object ? json_object_get_member ( choice_object, "delta" ) : NULL;
    const gchar *piece = delta && JSON_NODE_HOLDS_OBJECT(delta) ? IA_object_get_string ( json_node_get_object ( delta ), "content" ) : NULL;
    const gchar *reason = IA_object_get_string ( choice_object, "finish_reason" );
    if (reason)
     { g_free ( *finish_reason );
       *finish_reason = g_strdup ( reason );
     }
    if (piece && *piece)
     { g_string_append ( content, piece );
       JsonNode *event = Json_create ();
       if (event)
        { Json_add_string ( event, "content", (gchar *)piece );
          IA_stream_event ( stream, "delta", event, FALSE );
          Json_unref ( event );
        }
     }
    Json_unref ( root );
  }

/******************************************************************************************************************************/
/* IA_stream_read_provider: Lit le flux SSE du fournisseur, relaie le texte et transmet le resultat au rappel                   */
/* Entree: domaine, flux client, flux fournisseur, fournisseur, modele, rappel, donnees empruntees et instant de depart         */
/* Sortie: neant, rappel synchrone en cas de reussite ou erreur transmise au client                                             */
/******************************************************************************************************************************/
 static void IA_stream_read_provider ( struct DOMAIN *domain, struct IA_STREAM *stream, GInputStream *input,
                                       const gchar *provider, const gchar *model, IA_PROVIDER_DONE on_done,
                                       gpointer user_data, gint64 started )
  { GDataInputStream *lines = g_data_input_stream_new ( input );
    GCancellable *cancellable = IA_stream_get_cancellable ( stream );
    g_filter_input_stream_set_close_base_stream ( G_FILTER_INPUT_STREAM(lines), FALSE );
    g_data_input_stream_set_newline_type ( lines, G_DATA_STREAM_NEWLINE_TYPE_ANY );
    GString *content = g_string_new ( NULL );
    gchar *finish_reason = NULL, *provider_error = NULL;
    GError *error = NULL;
    gboolean done = FALSE;

    while (!done && !provider_error && content->len <= IA_STREAM_MAX_CONTENT)
     { gchar *line = g_data_input_stream_read_line ( lines, NULL, cancellable, &error );
       if (!line) break;                                                                               /* Fin de flux ou erreur */
       if (g_str_has_prefix ( line, "data:" ))
        { const gchar *data = line + 5;
          while (*data == ' ') data++;
          if (!strcmp ( data, "[DONE]" )) done = TRUE;
          else IA_stream_parse_chunk ( stream, data, content, &finish_reason, &provider_error );
        }
       g_free ( line );
     }

    if (error) IA_stream_fail ( domain, stream, 0, NULL, error, provider, model );
    else if (provider_error)
     { gchar *details = g_strdup_printf ( "IA provider request failed (%s: %s)", provider, provider_error );
       Info ( __func__, "ia", domain->uuid, LOG_ERR, "Provider '%s' model '%s' stream error: '%s'", provider, model, provider_error );
       IA_stream_send_error ( stream, SOUP_STATUS_BAD_GATEWAY, details );
       g_free ( details );
     }
    else if (content->len > IA_STREAM_MAX_CONTENT)
     { Info ( __func__, "ia", domain->uuid, LOG_ERR, "Provider '%s' model '%s' response too large", provider, model );
       IA_stream_send_error ( stream, SOUP_STATUS_BAD_GATEWAY, "IA provider response is too large" );
     }
    else if (!content->len)
     { Info ( __func__, "ia", domain->uuid, LOG_ERR, "Provider '%s' model '%s' returned an empty stream", provider, model );
       IA_stream_send_error ( stream, SOUP_STATUS_BAD_GATEWAY, "IA provider returned an invalid response" );
     }
    else
     { gboolean truncated = finish_reason && !strcmp ( finish_reason, "length" );
       on_done ( stream, content->str, truncated, user_data );
       Info ( __func__, "ia", domain->uuid, LOG_INFO, "Provider '%s' model '%s' answered %u chars in %.1fs (%s%s)",
              provider, model, (guint)content->len, (g_get_monotonic_time () - started) / 1000000.0,
              done ? "complete" : "eof", truncated ? ", truncated" : "" );
     }
    g_clear_error ( &error );
    g_free ( finish_reason );
    g_free ( provider_error );
    g_string_free ( content, TRUE );
    g_object_unref ( lines );
  }
/******************************************************************************************************************************/
/* IA_CHAT_stream: Appelle le fournisseur en streaming et relaie sa reponse au client en Server-Sent Events                  */
/* Entree: domaine pour les logs, message client, configuration fournisseur, corps JSON pris en charge, rappel et donnees      */
/* Sortie: neant, rappel synchrone si reussite ; reponse JSON ou SSE si erreur, sans conserver user_data apres le retour         */
/******************************************************************************************************************************/
 void IA_CHAT_stream ( struct DOMAIN *domain, SoupServerMessage *msg, const gchar *endpoint, const gchar *provider,
                              const gchar *model, const gchar *api_key, gchar *body, gboolean is_ollama,
                              IA_PROVIDER_DONE on_done, gpointer user_data )
  { SoupSession *session = soup_session_new ();
    SoupMessage *provider_message = endpoint ? soup_message_new ( "POST", endpoint ) : NULL;
    if (!session || !provider_message)
     { g_clear_object ( &session );
       g_clear_object ( &provider_message );
       g_free ( body );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to start IA request", NULL );
       return;
     }

    soup_session_set_timeout ( session, is_ollama ? 600 : 120 );                     /* Ollama local sur CPU: génération lente */
    SoupMessageHeaders *headers = soup_message_get_request_headers ( provider_message );
    if (api_key)
     { gchar *authorization = g_strdup_printf ( "Bearer %s", api_key );
       soup_message_headers_append ( headers, "Authorization", authorization );
       g_free ( authorization );
     }
    soup_message_headers_append ( headers, "Accept", "text/event-stream" );
    GBytes *body_bytes = g_bytes_new_take ( body, strlen(body) );
    soup_message_set_request_body_from_bytes ( provider_message, "application/json", body_bytes );
    g_bytes_unref ( body_bytes );

    struct IA_STREAM *stream = IA_stream_new ( msg );
    GCancellable *cancellable = IA_stream_get_cancellable ( stream );

    gint64 started = g_get_monotonic_time ();
    GError *error = NULL;
    GInputStream *input = soup_session_send ( session, provider_message, cancellable, &error );
    gint provider_status = soup_message_get_status ( provider_message );
    if (input && provider_status >= 200 && provider_status < 300)
     { IA_stream_read_provider ( domain, stream, input, provider, model, on_done, user_data, started ); }
    else
     { gchar *response_text = input ? IA_read_text ( input, cancellable ) : NULL;
       IA_stream_fail ( domain, stream, provider_status, response_text, error, provider, model );
       g_free ( response_text );
     }
    g_clear_error ( &error );
    if (input)
     { g_input_stream_close ( input, NULL, NULL );
       g_object_unref ( input );
     }
    soup_session_abort ( session );                         /* Ferme la connexion: Ollama stoppe une génération abandonnée */

    IA_stream_close ( stream );
    g_object_unref ( provider_message );
    g_object_unref ( session );
  }

/******************************************************************************************************************************/
/* IA_provider_config: Lit le fournisseur et le modele IA configures pour le domaine, defauts appliques                      */
/* Entree: configuration JSON du domaine                                                                                      */
/* Sortie: provider et model (chaines a ne pas liberer), is_ollama, configured (cle Mistral presente si besoin)              */
/******************************************************************************************************************************/
 void IA_provider_config ( JsonNode *config, gchar **provider, gboolean *is_ollama, gchar **model,
                                  gboolean *configured )
  { gchar *provider_config = Json_get_string ( config, "ia_provider" );
    if (!provider_config || (strcmp(provider_config, "mistral") && strcmp(provider_config, "ollama")))
      provider_config = "mistral";
    *is_ollama = !strcmp(provider_config, "ollama");

    gchar *model_config = Json_get_string ( config, "ia_model" );
    if (!model_config || !*model_config) model_config = *is_ollama ? "qwen2.5:7b" : "devstral-medium-latest";

    gchar *mistral_api_key = Json_get_string ( config, "mistral_api_key" );
    *configured = *is_ollama || (mistral_api_key && *mistral_api_key);
    *provider   = provider_config;
    *model      = model_config;
  }
/******************************************************************************************************************************/
/* IA_resolve_provider: Determine le fournisseur, la cle et le modele IA configures pour le domaine                          */
/* Entree: configuration JSON du domaine et message client                                                                    */
/* Sortie: FALSE si la reponse d'erreur a ete envoyee, TRUE sinon avec provider, api_key et model a liberer                  */
/******************************************************************************************************************************/
 gboolean IA_resolve_provider ( JsonNode *config, SoupServerMessage *msg, gchar **provider, gboolean *is_ollama,
                                       gchar **api_key, gchar **model )
  { gchar *provider_config, *model_config;
    gboolean configured;
    IA_provider_config ( config, &provider_config, is_ollama, &model_config, &configured );
    if (!configured)
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "IA provider is not configured for this domain", NULL );
       return(FALSE);
     }

    if (!IA_Valider_ia_model(model_config))
     { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Invalid configured IA model", NULL );
       return(FALSE);
     }
    *api_key  = *is_ollama ? NULL : g_strdup ( Json_get_string ( config, "mistral_api_key" ) );
    *provider = g_strdup ( provider_config );
    *model    = g_strdup ( model_config );
    return(TRUE);
  }

/******************************************************************************************************************************/
/* IA_build_body: Prepare le corps JSON (format OpenAI, en streaming) de la requete fournisseur                              */
/* Entree: modele, prompt systeme, historique valide, contexte et demande de l'utilisateur                                    */
/* Sortie: corps JSON a liberer, ou NULL                                                                                      */
/******************************************************************************************************************************/
 gchar *IA_build_body ( const gchar *model, gint max_tokens, const gchar *system_prompt, JsonArray *history,
                               const gchar *context, const gchar *prompt )
  { JsonBuilder *builder = json_builder_new();
    json_builder_begin_object ( builder );
    json_builder_set_member_name ( builder, "model" );
    json_builder_add_string_value ( builder, model );
    json_builder_set_member_name ( builder, "temperature" );
    json_builder_add_double_value ( builder, 0.2 );
    json_builder_set_member_name ( builder, "max_tokens" );
    json_builder_add_int_value ( builder, max_tokens );
    json_builder_set_member_name ( builder, "stream" );
    json_builder_add_boolean_value ( builder, TRUE );
    json_builder_set_member_name ( builder, "messages" );
    json_builder_begin_array ( builder );
    IA_add_message ( builder, "system", system_prompt );
    for (guint index = 0; history && index < json_array_get_length(history); index++)
     { JsonObject *history_item = json_node_get_object ( json_array_get_element ( history, index ) );
       IA_add_message ( builder, IA_object_get_string ( history_item, "role" ), IA_object_get_string ( history_item, "content" ) );
     }
    IA_add_message ( builder, "user", context );
    IA_add_message ( builder, "user", prompt );
    json_builder_end_array ( builder );
    json_builder_end_object ( builder );
    JsonNode *body_node = json_builder_get_root ( builder );
    gchar *body = Json_to_string ( body_node );
    Json_unref ( body_node );
    g_object_unref ( builder );
    return(body);
  }
