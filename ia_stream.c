/******************************************************************************************************************************/
/* ia_stream.c                  Cycle de vie et diffusion des reponses SSE de l'assistant IA                                 */
/* Projet Abls-Habitat                   Gestion d'habitat                                                         01.11.2026 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * ia_stream.c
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

 #define IA_STREAM_PING_DELAY 10                                     /* Secondes de silence avant un commentaire SSE */

/******************************************************************************************************************************/
/* Diffusion SSE vers le client.                                                                                              */
/* Le thread du pool HTTP produit les evenements dans 'pending'; seul le thread principal (libsoup) touche au corps de la      */
/* reponse. Tant qu'aucun evenement n'est parti (PENDING), une erreur peut encore etre envoyee en JSON avec son code HTTP.     */
/******************************************************************************************************************************/
 enum IA_STREAM_STATE { IA_STREAM_PENDING, IA_STREAM_SSE, IA_STREAM_JSON };

 struct IA_STREAM
  { gint ref_count;
    GMutex lock;
    SoupServerMessage *msg;
    GCancellable *cancellable;                                       /* Annule l'appel fournisseur (client parti ou arret API) */
    GString *pending;                                                                  /* Evenements SSE en attente d'envoi */
    enum IA_STREAM_STATE state;
    gboolean flush_scheduled;
    gboolean ended;                                                                  /* Plus aucun evenement ne sera ajoute */
    gboolean started;                                                                       /* Entetes SSE deja positionnes */
    gboolean closed;                                                                   /* Echange HTTP termine cote libsoup */
    gint64 last_activity;
    gulong finished_id;
    gulong disconnected_id;
    gulong shutdown_id;
  };

/******************************************************************************************************************************/
/* IA_stream_ref: Ajoute une reference au flux SSE                                                                            */
/* Entree: flux SSE                                                                                                           */
/* Sortie: meme flux avec une reference supplementaire, a liberer avec IA_stream_unref                                         */
/******************************************************************************************************************************/
 static struct IA_STREAM *IA_stream_ref ( struct IA_STREAM *stream )
  { g_atomic_int_inc ( &stream->ref_count );
    return(stream);
  }

/******************************************************************************************************************************/
/* IA_stream_unref: Retire une reference et libere le flux SSE lorsque la derniere reference disparait                        */
/* Entree: flux SSE transmis comme donnees utilisateur                                                                         */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void IA_stream_unref ( gpointer user_data )
  { struct IA_STREAM *stream = user_data;
    if (!g_atomic_int_dec_and_test ( &stream->ref_count )) return;
    g_object_unref ( stream->msg );
    g_object_unref ( stream->cancellable );
    g_string_free ( stream->pending, TRUE );
    g_mutex_clear ( &stream->lock );
    g_free ( stream );
  }

/******************************************************************************************************************************/
/* IA_stream_closure_notify: Libere la reference au flux detenue par une connexion de signal                                  */
/* Entree: flux SSE et closure du signal                                                                                       */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void IA_stream_closure_notify ( gpointer user_data, GClosure *closure )
  { (void)closure;
    IA_stream_unref ( user_data );
  }
/******************************************************************************************************************************/
/* IA_stream_closed_CB: Le message client est termine ou deconnecte: on annule l'appel fournisseur                           */
/* Entree: message client et flux SSE                                                                                          */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void IA_stream_closed_CB ( SoupServerMessage *msg, gpointer user_data )
  { struct IA_STREAM *stream = user_data;
    (void)msg;
    g_mutex_lock ( &stream->lock );
    stream->closed = TRUE;
    g_mutex_unlock ( &stream->lock );
    g_cancellable_cancel ( stream->cancellable );
  }

/******************************************************************************************************************************/
/* IA_stream_shutdown_CB: Annule l'appel fournisseur lors de l'arret global de l'API                                           */
/* Entree: annulation globale et GCancellable de l'appel fournisseur                                                           */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void IA_stream_shutdown_CB ( GCancellable *global_cancellable, gpointer user_data )
  { (void)global_cancellable;
    g_cancellable_cancel ( G_CANCELLABLE(user_data) );
  }
/******************************************************************************************************************************/
/* IA_stream_flush_CB: Transmet les evenements en attente au client, sur le thread principal                                  */
/* Entree: flux SSE                                                                                                           */
/* Sortie: G_SOURCE_REMOVE apres traitement des donnees en attente                                                             */
/******************************************************************************************************************************/
 static gboolean IA_stream_flush_CB ( gpointer user_data )
  { struct IA_STREAM *stream = user_data;
    GBytes *bytes = NULL;

    g_mutex_lock ( &stream->lock );
    stream->flush_scheduled = FALSE;
    if (stream->pending->len)
     { bytes = g_string_free_to_bytes ( stream->pending );
       stream->pending = g_string_new ( NULL );
     }
    gboolean start    = !stream->started;
    gboolean complete = stream->ended;
    gboolean closed   = stream->closed;
    stream->started = TRUE;
    g_mutex_unlock ( &stream->lock );

    if (!closed)
     { SoupMessageBody *body = soup_server_message_get_response_body ( stream->msg );
       if (start)
        { SoupMessageHeaders *headers = soup_server_message_get_response_headers ( stream->msg );
          soup_message_headers_set_encoding ( headers, SOUP_ENCODING_CHUNKED );
          soup_message_headers_replace ( headers, "Content-Type", "text/event-stream; charset=UTF-8" );
          soup_message_headers_replace ( headers, "X-Accel-Buffering", "no" );
          soup_server_message_set_status ( stream->msg, SOUP_STATUS_OK, NULL );
          soup_message_body_set_accumulate ( body, FALSE );
        }
       if (bytes) soup_message_body_append_bytes ( body, bytes );
       if (complete) soup_message_body_complete ( body );
       soup_server_message_unpause ( stream->msg );
     }
    if (bytes) g_bytes_unref ( bytes );
    return(G_SOURCE_REMOVE);
  }
/******************************************************************************************************************************/
/* IA_stream_queue: Ajoute des donnees SSE et planifie leur envoi. Passe le flux en mode SSE de facon definitive             */
/* Entree: flux, donnees SSE deja formatees (ou NULL), TRUE s'il s'agit du dernier envoi                                      */
/* Sortie: neant, envoi planifie sur le thread principal                                                                       */
/******************************************************************************************************************************/
 static void IA_stream_queue ( struct IA_STREAM *stream, const gchar *data, gboolean end )
  { g_mutex_lock ( &stream->lock );
    if (stream->state != IA_STREAM_JSON && !stream->ended)
     { stream->state = IA_STREAM_SSE;
       if (data) g_string_append ( stream->pending, data );
       stream->ended = end;
       stream->last_activity = g_get_monotonic_time ();
       if (!stream->flush_scheduled)
        { stream->flush_scheduled = TRUE;
          g_idle_add_full ( G_PRIORITY_DEFAULT, IA_stream_flush_CB, IA_stream_ref ( stream ), IA_stream_unref );
        }
     }
    g_mutex_unlock ( &stream->lock );
  }

/******************************************************************************************************************************/
/* IA_stream_event: Serialise un evenement JSON et le place dans la file d'envoi SSE                                           */
/* Entree: flux SSE, nom de l'evenement, donnees JSON et indicateur de dernier envoi                                             */
/* Sortie: neant, les donnees JSON restent la propriete de l'appelant                                                           */
/******************************************************************************************************************************/
 void IA_stream_event ( struct IA_STREAM *stream, const gchar *event, JsonNode *data, gboolean end )
  { gchar *json = Json_to_string ( data );
    gchar *chunk = g_strdup_printf ( "event: %s\ndata: %s\n\n", event, json ? json : "{}" );
    IA_stream_queue ( stream, chunk, end );
    g_free ( chunk );
    g_free ( json );
  }
/******************************************************************************************************************************/
/* IA_stream_ping_CB: Envoie un commentaire SSE si rien n'est parti depuis IA_STREAM_PING_DELAY secondes                      */
/* Garde la connexion ouverte a travers les proxys (Apache coupe apres 60s de silence) et detecte un client parti            */
/* Entree: flux SSE                                                                                                           */
/* Sortie: G_SOURCE_CONTINUE si le flux reste actif, G_SOURCE_REMOVE sinon                                                      */
/******************************************************************************************************************************/
 static gboolean IA_stream_ping_CB ( gpointer user_data )
  { struct IA_STREAM *stream = user_data;
    g_mutex_lock ( &stream->lock );
    gboolean stop = stream->state == IA_STREAM_JSON || stream->ended || stream->closed;
    gboolean ping = g_get_monotonic_time () - stream->last_activity >= IA_STREAM_PING_DELAY * G_USEC_PER_SEC;
    g_mutex_unlock ( &stream->lock );
    if (stop) return(G_SOURCE_REMOVE);
    if (ping) IA_stream_queue ( stream, ": ping\n\n", FALSE );
    return(G_SOURCE_CONTINUE);
  }
/******************************************************************************************************************************/
/* IA_stream_send_error: Envoie une erreur en JSON si rien n'est encore parti, sinon en evenement SSE 'error'                 */
/* Entree: flux SSE, statut HTTP et details de l'erreur                                                                         */
/* Sortie: neant, reponse d'erreur envoyee ou placee dans la file SSE                                                            */
/******************************************************************************************************************************/
 void IA_stream_send_error ( struct IA_STREAM *stream, gint status, const gchar *details )
  { g_mutex_lock ( &stream->lock );
    gboolean as_json = (stream->state == IA_STREAM_PENDING);
    if (as_json) { stream->state = IA_STREAM_JSON; stream->ended = TRUE; }
    g_mutex_unlock ( &stream->lock );

    if (as_json)
     { if (status == 429)
          soup_message_headers_replace ( soup_server_message_get_response_headers ( stream->msg ), "Retry-After", "30" );
       Http_Send_json_response ( stream->msg, status, (gchar *)details, NULL );
       return;
     }
    JsonNode *event = Json_create ();
    if (!event) { IA_stream_queue ( stream, NULL, TRUE ); return; }
    Json_add_int ( event, "api_status", status );
    Json_add_string ( event, "api_error", (gchar *)details );
    IA_stream_event ( stream, "error", event, TRUE );
    Json_unref ( event );
  }
/******************************************************************************************************************************/
/* IA_stream_new: Cree le flux client et installe les signaux d'annulation ainsi que le ping periodique                       */
/* Entree: message client conserve par reference jusqu'a la liberation du flux                                                 */
/* Sortie: flux a terminer avec IA_stream_close, les rappels conservent leurs propres references                               */
/******************************************************************************************************************************/
 struct IA_STREAM *IA_stream_new ( SoupServerMessage *msg )
  { struct IA_STREAM *stream = g_new0 ( struct IA_STREAM, 1 );
    stream->ref_count     = 1;
    g_mutex_init ( &stream->lock );
    stream->msg           = g_object_ref ( msg );
    stream->cancellable   = g_cancellable_new ();
    stream->pending       = g_string_new ( NULL );
    stream->last_activity = g_get_monotonic_time ();
    stream->finished_id     = g_signal_connect_data ( msg, "finished", G_CALLBACK(IA_stream_closed_CB),
                                                       IA_stream_ref ( stream ), IA_stream_closure_notify, 0 );
    stream->disconnected_id = g_signal_connect_data ( msg, "disconnected", G_CALLBACK(IA_stream_closed_CB),
                                                       IA_stream_ref ( stream ), IA_stream_closure_notify, 0 );
    stream->shutdown_id     = g_cancellable_connect ( Global.http_cancellable, G_CALLBACK(IA_stream_shutdown_CB),
                                                       g_object_ref ( stream->cancellable ), g_object_unref );
    g_timeout_add_seconds_full ( G_PRIORITY_DEFAULT, 1, IA_stream_ping_CB, IA_stream_ref ( stream ), IA_stream_unref );
    return(stream);
  }
/******************************************************************************************************************************/
/* IA_stream_close: Detache les signaux et libere la reference du producteur, sans supprimer les envois deja planifies          */
/* Entree: flux dont le producteur a termine tous ses envois                                                                   */
/* Sortie: neant, le producteur ne doit plus utiliser le flux                                                                  */
/******************************************************************************************************************************/
 void IA_stream_close ( struct IA_STREAM *stream )
  { g_cancellable_disconnect ( Global.http_cancellable, stream->shutdown_id );
    g_signal_handler_disconnect ( stream->msg, stream->finished_id );
    g_signal_handler_disconnect ( stream->msg, stream->disconnected_id );
    IA_stream_unref ( stream );
  }
/******************************************************************************************************************************/
/* IA_stream_get_cancellable: Expose l'annulation associee au flux sans transferer sa propriete                                */
/* Entree: flux client                                                                                                        */
/* Sortie: reference empruntee, valide jusqu'a IA_stream_close                                                                 */
/******************************************************************************************************************************/
 GCancellable *IA_stream_get_cancellable ( struct IA_STREAM *stream )
  { return(stream->cancellable); }
