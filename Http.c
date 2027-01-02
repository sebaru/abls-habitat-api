/******************************************************************************************************************************/
/* Http.c                      Gestion des connexions HTTP WebService de watchdog                                             */
/* Projet Abls-Habitat                   Gestion d'habitat                                                16.02.2022 09:42:50 */
/* Auteur: LEFEVRE Sebastien                                                                                                  */
/******************************************************************************************************************************/
/*
 * Http.c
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
 struct GLOBAL Global;                                                                              /* Configuration de l'API */

/******************************************************************************************************************************/
/* Http_Msg_to_Json: Récupère la partie payload du msg, au format JSON                                                        */
/* Entrée: le messages                                                                                                        */
/* Sortie: le Json                                                                                                            */
/******************************************************************************************************************************/
 JsonNode *Http_Msg_to_Json ( SoupServerMessage *msg )
  { gsize taille;

    SoupMessageBody *body = soup_server_message_get_request_body ( msg );
    GBytes *buffer        = soup_message_body_flatten ( body );                                    /* Add \0 to end of buffer */
    JsonNode *request     = Json_get_from_string ( g_bytes_get_data ( buffer, &taille ) );
    g_bytes_unref(buffer);
    return(request);
  }
/******************************************************************************************************************************/
/* Http_Check_Agent_signature: Vérifie les en-têtes et la signature d'une requête agent                                      */
/* Sorties: domaine trouvé et en-têtes agent; FALSE envoie une réponse HTTP d'erreur                                         */
/******************************************************************************************************************************/
 static gboolean Http_Check_Agent_signature ( gchar *path, SoupServerMessage *msg, struct DOMAIN **domain_p, struct ABLS_HEADERS *abls_headers )
  { SoupMessageHeaders *headers = soup_server_message_get_request_headers ( msg );
    if (!headers)
     { Info ( __func__, "http", "master", LOG_ERR, "%s: No headers provided. Access Denied.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "No headers", NULL );
       return(FALSE);
     }

    /* Origin est obligatoire, mais ne fait pas partie des données signées. */
    gchar *origin      = soup_message_headers_get_one ( headers, "Origin" );
    if (!origin)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, Origin Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Origin is missing", NULL );
       return(FALSE);
     }

    gchar *domain_uuid = soup_message_headers_get_one ( headers, "X-ABLS-DOMAIN" );
    if (!domain_uuid)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-DOMAIN Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-DOMAIN is missing", NULL );
       return(FALSE);
     }

    abls_headers->server_uuid = soup_message_headers_get_one ( headers, "X-ABLS-SERVER" );
    if (!abls_headers->server_uuid)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-SERVER Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-SERVER is missing", NULL );
       return(FALSE);
     }
    if (!UUID_is_valid ( abls_headers->server_uuid ))
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-SERVER is not a valid UUID", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-SERVER is not a valid UUID", NULL );
       return(FALSE);
     }

    abls_headers->agent_tech_id = soup_message_headers_get_one ( headers, "X-ABLS-AGENT" );
    if (!abls_headers->agent_tech_id)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-AGENT Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-AGENT is missing", NULL );
       return(FALSE);
     }
    if (String_is_valid_tech_id ( abls_headers->agent_tech_id ) == FALSE)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-AGENT Header is not a valid tech ID", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-AGENT is not a valid tech ID", NULL );
       return(FALSE);
     }

    /* Le timestamp est signé; sa fraîcheur n'est pas vérifiée ici. */
    gchar *timestamp = soup_message_headers_get_one ( headers, "X-ABLS-TIMESTAMP" );
    if (!timestamp)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-TIMESTAMP Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-TIMESTAMP is missing", NULL );
       return(FALSE);
     }

    gchar *signature   = soup_message_headers_get_one ( headers, "X-ABLS-SIGNATURE" );
    if (!signature)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Bad Request, X-ABLS-SIGNATURE Header is missing", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-SIGNATURE is missing", NULL );
       return(FALSE);
     }

    if (!strcasecmp ( domain_uuid, "master" ) )
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Forbidden", path );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Master is forbidden", NULL );
       return(FALSE);
     }
    if (!UUID_is_valid ( domain_uuid ))
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> X-ABLS-DOMAIN is not a valid UUID", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-DOMAIN is not a valid UUID", NULL );
       return(FALSE);
     }

    /* Le domaine fournit le secret utilisé pour recalculer la signature. */
    struct DOMAIN *domain = (*domain_p) = DOMAIN_tree_get ( domain_uuid );
    if( domain == NULL )
     { Info ( __func__, "http", "master", LOG_WARNING, "'%s' -> Domain '%s' not found in tree", path, domain_uuid );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Domain not found", NULL );
       return(FALSE);
     }

    SoupMessageBody *body = soup_server_message_get_request_body ( msg );
    GBytes *gbytes_body   = soup_message_body_flatten ( body );
    gsize taille_body;
    gchar *request_body  = g_bytes_get_data ( gbytes_body, &taille_body );
    g_bytes_unref ( gbytes_body );
    gchar *domain_secret = Json_get_string ( domain->config, "domain_secret" );

    unsigned char hash_bin[EVP_MAX_MD_SIZE];
    gint md_len;
    /* SHA-256 porte sur la concaténation exacte des champs ci-dessous et du corps brut. */
    EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(mdctx, EVP_sha256(), NULL);
    EVP_DigestUpdate(mdctx, domain_uuid,   strlen(domain_uuid));
    EVP_DigestUpdate ( mdctx, abls_headers->server_uuid,   strlen(abls_headers->server_uuid));
    EVP_DigestUpdate ( mdctx, abls_headers->agent_tech_id, strlen(abls_headers->agent_tech_id));
    EVP_DigestUpdate(mdctx, domain_secret, strlen(domain_secret));
    EVP_DigestUpdate(mdctx, request_body,  taille_body);
    EVP_DigestUpdate(mdctx, timestamp,     strlen(timestamp));
    EVP_DigestFinal_ex(mdctx, hash_bin, &md_len);
    EVP_MD_CTX_free(mdctx);
    /* La signature transmise est le condensat SHA-256 encodé en Base64. */
    gchar local_signature[64];
    EVP_EncodeBlock( local_signature, hash_bin, 32 ); /* 256 bits -> 32 bytes */

    gint retour = strcmp ( signature, local_signature );
    if (retour)
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "%s -> Forbidden, Wrong signature", path );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Signature error", NULL );
       return(FALSE);
     }
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_json_node_create: Creer un buffer json de reponse HTTP                                                                */
/* Entrée: le msg source de la reponse                                                                                        */
/* Sortie: le buffer ou null si pb. Dans ce cas, le status est mis à jour                                                     */
/******************************************************************************************************************************/
 JsonNode *Http_json_node_create ( SoupServerMessage *msg )
  { JsonNode *RootNode = Json_create();
    if (!RootNode) soup_server_message_set_status ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Memory Error");
    return(RootNode);
  }
/******************************************************************************************************************************/
/* Http_Send_json_response: Envoie le json en paramètre en prenant le lead dessus                                             */
/* Entrée: le messages, le success, le details, le buffer json                                                                */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Http_Send_json_response ( SoupServerMessage *msg, gint code, gchar *details, JsonNode *RootNode )
  { if (!msg) return;
    if (!RootNode)
     { if ( (RootNode = Http_json_node_create (msg) ) == NULL ) return; }

    if (code == 1) { code = SOUP_STATUS_OK; details = "OK"; }
    if (code == 0) { code = SOUP_STATUS_INTERNAL_SERVER_ERROR; }

    Json_add_int ( RootNode, "api_status", code );
    if (details)
     { if (code != SOUP_STATUS_OK) Json_add_string ( RootNode, "api_error", details );
                              else Json_add_string ( RootNode, "api_result", details );
     }

    Json_to_log ( __func__,"http", "master", LOG_DEBUG, RootNode );
    gchar *buf = Json_to_string ( RootNode );
    Json_unref ( RootNode );
    if (!buf)
     { soup_server_message_set_status (msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Send Json Memory Error");
       return;
     }
/*************************************************** Envoi au client **********************************************************/
    soup_server_message_set_status ( msg, code, details );
    soup_server_message_set_response ( msg, "application/json; charset=UTF-8", SOUP_MEMORY_TAKE, buf, strlen(buf) );
  }
/******************************************************************************************************************************/
/* Traitement_signaux: Gestion des signaux de controle du systeme                                                             */
/* Entrée: numero du signal à gerer                                                                                           */
/******************************************************************************************************************************/
 static void Traitement_signaux( int num )
  { if (num == SIGALRM)
     { Global.Top++;
       return;
     }

    switch (num)
     { case SIGQUIT:
       case SIGINT:  Info ( __func__, "http", "master", LOG_INFO, "Recu SIGINT" );
                     Global.Keep_running = FALSE;                                /* On demande l'arret de la boucle programme */
                     break;
       case SIGTERM: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGTERM" );
                     Global.Keep_running = FALSE;                                /* On demande l'arret de la boucle programme */
                     break;
       case SIGABRT: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGABRT" );
                     break;
       case SIGCHLD: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGCHLD" );
                     break;
       case SIGPIPE: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGPIPE" ); break;
       case SIGBUS:  Info ( __func__, "http", "master", LOG_INFO, "Recu SIGBUS" ); break;
       case SIGIO:   Info ( __func__, "http", "master", LOG_INFO, "Recu SIGIO" ); break;
       case SIGUSR1: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGUSR1" );
                     break;
       case SIGUSR2: Info ( __func__, "http", "master", LOG_INFO, "Recu SIGUSR2" );
                     break;
       default: Info ( __func__, "http", "master", LOG_NOTICE, "Recu signal %d", num ); break;
     }
  }
/******************************************************************************************************************************/
/* Http_print_request: affiche une requete authentifiée                                                                       */
/* Entrées: le domain, le token, le path                                                                                      */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 void Http_print_request ( struct DOMAIN *domain, JsonNode *token, gchar *path )
  { if (!token)  return;
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    gchar *email       = Json_get_string ( token, "email" );
    if (Json_has_member ( token, "access_level" ))
     { Info ( __func__, "http", domain_uuid, LOG_INFO, "User '%s' (level %d): path %s", email, Json_get_int ( token, "access_level" ), path ); }
    else
     { Info ( __func__, "http", domain_uuid, LOG_INFO, "User '%s' (level --): path %s", email, path ); }
  }
/******************************************************************************************************************************/
/* Http_is_authorized: Vérifie le token et l'access level du user vis à vis du domain en parametre                            */
/* Entrées: le domain, le message, le token, l'access_level attendu                                                           */
/* Sortie: FALSE si non authorisé                                                                                             */
/******************************************************************************************************************************/
 gboolean Http_is_authorized ( struct DOMAIN *domain, JsonNode *token, const char *path, SoupServerMessage *msg, gint min_access_level )
  { if (!domain) return(FALSE);
    if (!token)  return(FALSE);

    gchar *email = Json_get_string ( token, "email" );
    gchar *iss   = Json_get_string ( token, "iss" );
    gint exp     = Json_get_int ( token, "exp" );

    if ( exp <= time(NULL) )
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "%s: User '%s': token has expired (exp =%d < current time = %d)", path, email, exp, (gint)time(NULL) );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Token has expired", NULL );
       return(FALSE);
     }

    if ( !g_str_has_prefix ( iss, Json_get_string ( Global.config, "idp_url" ) ) )
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "%s: User '%s': Wrong IDP Issuer (%s != %s)", path, email, iss, Json_get_string ( Global.config, "idp_url" ) );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Wrong IDP Issuer", NULL );
       return(FALSE);
     }

    gboolean email_verified = Json_get_bool ( token , "email_verified" );
    if (!email_verified)
     { Info ( __func__, "http", domain->uuid, LOG_ERR, "%s: User '%s': Email not verified", path, email );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Email not verified", NULL );
       return(FALSE);
     }

    Json_remove ( token, "access_level" );                                  /* Les droits proviennent de la base, pas du JWT */
    Json_remove ( token, "enable" );
    gboolean retour = DB_Read_with_cache ( DOMAIN_tree_get("master"), DB_CACHE_TTL_CONFIG, token, NULL,
                                           "SELECT enable, access_level FROM users INNER JOIN users_grants USING (user_uuid) "
                                           "WHERE domain_uuid='%s' AND user_uuid='%s'",
                                           Json_get_string ( domain->config, "domain_uuid" ), Json_get_string ( token, "sub" ) );
    if (!retour) { Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Not authorized", NULL ); return(FALSE); }

    if ( Json_has_member ( token, "access_level" ) == FALSE )
     { Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "Access denied on domain or user unknown", NULL ); return(FALSE); }

    if ( Json_get_bool ( token, "enable" ) == FALSE )
     { Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "User not enabled", NULL ); return(FALSE); }

    if ( Json_get_int ( token, "access_level" ) >= min_access_level) return(TRUE);
    Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Permission denied", NULL );
    return(FALSE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_has_not: Vérifie la présence d'un champ dans la requete. Si inexistant, positionne le code retour adequat     */
/* Entrées: le domain, le message, le path, la requete, le champ a chercher                                                   */
/* Sortie: TRUE si le champ n'est pas present                                                                                 */
/******************************************************************************************************************************/
 gboolean Http_fail_if_has_not ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { if (request && Json_has_mandatory_member ( request, name )) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is missing", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is missing", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_acronyme: Teste la validité de l'acronyme 'name' et envoie BAD_REQUEST s'il est invalide              */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas un acronyme valide                                                                  */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_acronyme ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    gchar *acronyme = Json_check_and_get_string ( request, name, &valid );
    if (valid && String_is_valid_acronyme ( acronyme )) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid acronyme", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid acronyme", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_tech_id: Teste la validité du tech_id 'name' et envoie BAD_REQUEST s'il est invalide                 */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas un tech_id valide                                                                   */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_tech_id ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    gchar *tech_id = Json_check_and_get_string ( request, name, &valid );
    if (valid && String_is_valid_tech_id ( tech_id )) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid tech ID", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid tech ID", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_string: Vérifie que le paramètre 'name' est une chaîne JSON UTF-8 valide                              */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas une chaîne valide                                                                  */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_string ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    Json_check_and_get_string ( request, name, &valid );
    if (valid) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid string", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid string", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_bool: Vérifie que le paramètre 'name' est un booléen JSON valide                                     */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas un booléen valide                                                                   */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_bool ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    Json_check_and_get_bool ( request, name, &valid );
    if (valid) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid boolean", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid boolean", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_int: Vérifie que le paramètre 'name' est un entier JSON valide                                        */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas un entier valide                                                                    */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_int ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    Json_check_and_get_int ( request, name, &valid );
    if (valid) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid integer", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid integer", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_fail_if_invalid_uuid: Teste la validité de l'UUID 'name' et envoie BAD_REQUEST s'il est invalide                      */
/* Entrées: le domain, le path, le msg libsoup, la requete, le nom du parametre                                               */
/* Sortie: TRUE si le parametre n'est pas un UUID valide                                                                      */
/******************************************************************************************************************************/
 gboolean Http_fail_if_invalid_uuid ( struct DOMAIN *domain, gchar *path, SoupServerMessage *msg, JsonNode *request, gchar *name )
  { gboolean valid;
    gchar *uuid = Json_check_and_get_string ( request, name, &valid );
    if (valid && UUID_is_valid ( uuid )) return(FALSE);
    gchar chaine[80];
    gchar *domain_uuid = (domain ? domain->uuid : "master");
    g_snprintf ( chaine, sizeof(chaine), "%s is not a valid UUID", name );
    Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, chaine, NULL );
    Info ( __func__, "http", domain_uuid, LOG_ERR, "%s: %s is not a valid UUID", path, name );
    return(TRUE);
  }
/******************************************************************************************************************************/
/* Http_get_token: Vérifie le token et le renvoi au format JSON                                                               */
/* Entrées: le path, le msg libsoup                                                                                           */
/* Sortie: NULL si le token n'est pas valide                                                                                  */
/******************************************************************************************************************************/
 static JsonNode *Http_get_token ( gchar *path, SoupServerMessage *msg )
  { SoupMessageHeaders *headers = soup_server_message_get_request_headers ( msg );
    if (!headers)
     { Info ( __func__, "http", "master", LOG_ERR, "%s: No headers provided. Access Denied.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "No Headers provided", NULL );
       return(NULL);
     }

    gchar *token_char = soup_message_headers_get_one ( headers, "OIDC_access_token" );  /* Priority: token from mod_auth_openidc */
    if (token_char)
     { Info ( __func__, "http", "master", LOG_DEBUG, "%s: Using OIDC_access_token from mod_auth_openidc.", path ); }
    else
     { gchar *auth_header = soup_message_headers_get_one ( headers, "Authorization" );             /* Fallback: Bearer token */
       if (auth_header && g_str_has_prefix ( auth_header, "Bearer "))
        { token_char = auth_header + 7; }                                                           /* Skip 'Bearer ' prefix */
       else
        { Info ( __func__, "auth", "master", LOG_ERR, "%s: No OIDC_access_token nor Bearer. Access Denied.", path );
          Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "No Authorization provided", NULL );
          return(NULL);
        }
     }

    gboolean idp_check_token = Json_get_bool ( Global.config, "idp_token_check" );
    gchar *key = Json_get_string ( Global.config, "idp_public_key" );
    jwt_t *token = NULL;
    gint jwt_ret = jwt_decode ( &token, token_char, key, (key ? strlen(key) : 0) );
    if (idp_check_token && jwt_ret)
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: Token decode error: %s.", path, g_strerror(jwt_ret) );
       Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "Wrong Token signature", NULL );
       return(NULL);
     }

     if (!token)                                                                                         /* Erreur de décodage */
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: JWT decode returned no token.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "Wrong Token", NULL );
       return(NULL);
     }

    if (!idp_check_token) Info ( __func__, "auth", "master", LOG_WARNING, "%s: idp_token_check is disabled, bypassing JWT verification.", path );

    gchar *RootNode_char = jwt_get_grants_json ( token, NULL );                                 /* Convert from token to Json */
    jwt_free (token);
    JsonNode *RootNode = Json_get_from_string ( RootNode_char );
    g_free(RootNode_char);
    if (!RootNode)
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: Unable to parse JWT grants.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Grant Parsing Error", NULL );
       return(NULL);
     }

    gchar *issuer = Json_get_string ( RootNode, "iss" );                                                      /* Check ISSUER */
    gchar *idp_url = Json_get_string ( Global.config, "idp_url" );
    if (!issuer || !idp_url || !g_str_has_prefix ( issuer, idp_url ))
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: Wrong IDP Issuer (%s != %s).", path, issuer, idp_url );
       Json_unref ( RootNode );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Wrong IDP Issuer", NULL );
       return(NULL);
     }

    gint exp = Json_get_int ( RootNode, "exp" );                                                          /* Check expiration */
    if (exp <= time(NULL))
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: JWT expired (exp=%d, now=%d).", path, exp, (gint)time(NULL) );
       Json_unref ( RootNode );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Token has expired", NULL );
       return(NULL);
     }

    if (!Json_get_bool ( RootNode, "email_verified" ))                                          /* Check if email is verified */
     { Info ( __func__, "auth", "master", LOG_ERR, "%s: Email not verified.", path );
       Json_unref ( RootNode );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Email not verified", NULL );
       return(NULL);
     }

    return(RootNode);
  }
/******************************************************************************************************************************/
/* Http_get_domain: Récupère le domain_uuid des http headers                                                                  */
/* Entrées: le msg libsoup                                                                                                    */
/* Sortie: NULL si pb                                                                                                         */
/******************************************************************************************************************************/
 static struct DOMAIN *Http_get_domain ( gchar *path, SoupServerMessage *msg )
  { SoupMessageHeaders *headers = soup_server_message_get_request_headers ( msg );
    if (!headers)
     { Info ( __func__, "http", "master", LOG_ERR, "%s: No headers provided.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "No HTTP Header found", NULL );
       return(NULL);
     }

    gchar *domain_uuid = soup_message_headers_get_one ( headers, "X-ABLS-DOMAIN" );
    if (!domain_uuid)
     { Info ( __func__, "http", "master", LOG_ERR, "%s: No X-ABLS-DOMAIN. Access Denied.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "No X-ABLS-DOMAIN found", NULL );
       return(NULL);
     }

    if ( !strcasecmp ( domain_uuid, "master" ) )
     { Info ( __func__, "http", "master", LOG_ERR, "%s: 'master' not allowed.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_UNAUTHORIZED, "'master' not allowed", NULL );
       return(NULL);
     }
    if (!UUID_is_valid ( domain_uuid ))
     { Info ( __func__, "http", "master", LOG_ERR, "%s: X-ABLS-DOMAIN is not a valid UUID.", path );
       Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "X-ABLS-DOMAIN is not a valid UUID", NULL );
       return(NULL);
     }

    struct DOMAIN *domain = DOMAIN_tree_get ( domain_uuid );
    if (!domain)
     { Info ( __func__, "http", "master", LOG_WARNING, "%s: domain '%s' not found.", path, domain_uuid );
       Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Domain not found", NULL );
     }
    return(domain);
  }
/******************************************************************************************************************************/
/* PING_request_get: repond à une requete ping                                                                                */
/* Entrée: Les paramètres libsoup                                                                                             */
/* Sortie: néant                                                                                                              */
/******************************************************************************************************************************/
 static void PING_request_get ( JsonNode *token, SoupServerMessage *msg )
  {
    JsonNode *RootNode = Http_json_node_create (msg);
    if (!RootNode) return;

    Json_add_string ( RootNode, "result", "PONG" );
    Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, RootNode );
  }
/******************************************************************************************************************************/
/* HTTP_Handle_request: Repond aux requests reçues                                                                            */
/* Entrées: la connexion Websocket                                                                                            */
/* Sortie : néant                                                                                                             */
/******************************************************************************************************************************/
 static void HTTP_Dispatch_request ( struct HTTP_REQUEST_CONTEXT *context )
  { SoupServer *server = context->server;
    SoupServerMessage *msg = context->msg;
    const gchar *path = context->path;
    JsonNode *url_param = context->url_param;
    if (!Global.Keep_running) { Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "API is stopping", NULL ); return; }
    JsonNode *token = NULL, *request = NULL;

/*-------------------------------------------------Requetes GET non authentifiées --------------------------------------------*/
    if (!strcasecmp ( path, "/ping" ))
     { if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET) PING_request_get ( token, msg );
       else Http_Send_json_response ( msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Method not allowed", NULL );
       goto end;
     }
    if (soup_server_message_get_method ( msg ) != SOUP_METHOD_GET &&
        soup_server_message_get_method ( msg ) != SOUP_METHOD_POST &&
        soup_server_message_get_method ( msg ) != SOUP_METHOD_DELETE)
     { Http_Send_json_response ( msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Method not allowed", NULL );
       goto end;
     }
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET &&
             (!strcasecmp ( path, "/icons" ) || !strcasecmp ( path, "/icons/" )))
     { ICONS_request_get ( server, msg, path ); goto end; }
/*------------------------------------------------ Requetes GET d'Alexa ------------------------------------------------------*/
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST && g_str_has_prefix ( path, "/alexa" ))
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       ALEXA_request_post ( NULL, token, path, msg, request );
       goto end;
     }
/*------------------------------------------------ Requetes /run/ des agents -------------------------------------------------*/
    else if (g_str_has_prefix ( path, "/run/" ))
     { struct DOMAIN *domain;
       struct ABLS_HEADERS abls_headers;
       if (!Http_Check_Agent_signature ( path, msg, &domain, &abls_headers )) goto end;

/*------------------------------------------------ Requetes /run/ GET des agents ---------------------------------------------*/
       if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET)
        { Info ( __func__, "http", domain->uuid, LOG_DEBUG, "GET %s requested by agent '%s'", path, abls_headers.agent_tech_id );

               if (!strcasecmp ( path, "/run/users/wanna_be_notified")) RUN_USERS_WANNA_BE_NOTIFIED_request_get ( domain, path, &abls_headers, msg, url_param );
          else if (!strcasecmp ( path, "/run/dls/load"      )) RUN_DLS_LOAD_request_get ( domain, path, &abls_headers, msg, url_param );
          else if (!strcasecmp ( path, "/run/dls/plugins"   )) RUN_DLS_PLUGINS_request_get ( domain, path, &abls_headers, msg, url_param );
          else if (!strcasecmp ( path, "/run/mapping/list"  )) RUN_MAPPING_LIST_request_get ( domain, path, &abls_headers, msg, url_param );
          else if (!strcasecmp ( path, "/run/horloges"      )) RUN_HORLOGES_LOAD_request_get ( domain, path, &abls_headers, msg, url_param );
          else
           { Info ( __func__, "http", "master", LOG_WARNING, "GET %s -> not found", path );
             Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "URI not found", NULL );
           }
          goto end;
        }
/*------------------------------------------------ Requetes /run/ POST des agents --------------------------------------------*/
       else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST)
        { request = Http_Msg_to_Json ( msg );
          if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }

          Info ( __func__, "http", domain->uuid, LOG_DEBUG, "POST %s requested by agent '%s'", path, abls_headers.agent_tech_id );

               if (!strcasecmp ( path, "/run/agent/config"           )) RUN_AGENT_CONFIG_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/dls/load"               )) RUN_DLS_LOAD_request_get ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/dls/compil"             )) RUN_DLS_COMPIL_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/di"           )) RUN_AGENT_ADD_DI_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/mono"         )) RUN_AGENT_ADD_MONO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/bi"           )) RUN_AGENT_ADD_BI_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/ci"           )) RUN_AGENT_ADD_CI_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/do"           )) RUN_AGENT_ADD_DO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/ai"           )) RUN_AGENT_ADD_AI_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/ao"           )) RUN_AGENT_ADD_AO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/watchdog"     )) RUN_AGENT_ADD_WATCHDOG_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/agent/add/horloge"      )) RUN_AGENT_ADD_HORLOGE_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/mnemos/save"            )) RUN_MNEMOS_SAVE_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/mapping/search_txt"     )) RUN_MAPPING_SEARCH_TXT_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/trigger/search_txt"     )) RUN_TRIGGER_SEARCH_TXT_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/user/can_send_txt_cde"  )) RUN_USER_CAN_SEND_TXT_CDE_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/modbus/add/io"          )) RUN_MODBUS_ADD_IO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/phidget/add/io"         )) RUN_PHIDGET_ADD_IO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/gpiod/add/io"           )) RUN_GPIOD_ADD_IO_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/horloge/add"            )) RUN_HORLOGE_ADD_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/horloge/add/tick"       )) RUN_HORLOGE_ADD_TICK_request_post ( domain, path, &abls_headers, msg, request );
          else if (!strcasecmp ( path, "/run/horloge/del/tick"       )) RUN_HORLOGE_DEL_TICK_request_post ( domain, path, &abls_headers, msg, request );
          else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "URI not found", NULL );
          goto end;
        }
      else Http_Send_json_response ( msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Method not allowed", NULL );
     }

/*------------------------------------------ Recupération du token IDP pour les requetes authentifiées -----------------------*/
    token = Http_get_token ( path, msg );                                                       /* Récupération du token user */
    if (!token)
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Token Error, dropping", path );
       goto end;
     }

/*---------------------------------- Requetes GET authentifiées des users hors domaine ---------------------------------------*/
    if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET && !strcasecmp ( path, "/user/profil" ))
     { USER_PROFIL_request_get ( token, msg );  goto end; }
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET && !strcasecmp ( path, "/domain/list" ))
     { DOMAIN_LIST_request_get ( token, msg ); goto end; }

/*---------------------------------- Requetes POST authentifiées des users hors domaine --------------------------------------*/
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST && !strcasecmp ( path, "/user/set_domain" ))
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       USER_SET_DOMAIN_request_post  ( token, path, msg, request );
       goto end;
     }
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST && !strcasecmp ( path, "/domain/transfer" ))
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       DOMAIN_TRANSFER_request_post  ( token, path, msg, request );
       goto end;
     }
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST && !strcasecmp ( path, "/domain/add" ))
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       DOMAIN_ADD_request_post       ( token, path, msg, request );
       goto end;
     }
/*---------------------------------- Requetes DELETE authentifiées des users hors domaine ------------------------------------*/
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_DELETE && !strcasecmp ( path, "/domain/delete" ))
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       DOMAIN_DELETE_request         ( token, path, msg, request );
       goto end;
     }
/*------------------------------------------------ Requetes dans un domaine --------------------------------------------------*/
    struct DOMAIN *domain = Http_get_domain ( path, msg );
    if (!domain)
     { Info ( __func__, "http", "master", LOG_WARNING, "'%s' -> Domain not found in tree", path );
       goto end;
     }

    gchar *domain_uuid   = Json_get_string (domain->config, "domain_uuid" );
    if (!strcasecmp ( domain_uuid, "master" ) )
     { Info ( __func__, "http", "master", LOG_ERR, "'%s' -> Forbidden", path );
       Http_Send_json_response ( msg, SOUP_STATUS_FORBIDDEN, "Domain master forbidden", NULL );
       goto end;
     }

    if (!strcasecmp ( path, "/status" ))
     { if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET) STATUS_request_get ( domain, token, path, msg );
       else Http_Send_json_response ( msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Method not allowed", NULL );
       goto end;
     }

/*--------------------------------------------- Requetes GET des users (dans un domaine) -------------------------------------*/
    if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET)
     {      if (!strcasecmp ( path, "/histo/alive" ))      HISTO_ALIVE_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/histo/search" ))     HISTO_SEARCH_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/domain/status" ))    DOMAIN_STATUS_request_get   ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/domain/get" ))       DOMAIN_GET_request_post     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/domain/image" ))     DOMAIN_IMAGE_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/assistant/status" )) IA_ASSISTANT_STATUS_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/syn/child" ))        SYNOPTIQUE_CHILD_request_get( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/syn/list" ))         SYNOPTIQUE_LIST_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/syn/show" ))         SYNOPTIQUE_SHOW_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/syn/camera/list" ))  SYN_CAMERA_LIST_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/list" ))         DLS_LIST_request_get        ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/trigger/list" ))     TRIGGER_LIST_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/source" ))       DLS_SOURCE_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/package/list" ))   DLS_PACKAGE_LIST_request_get   ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/package/source" )) DLS_PACKAGE_SOURCE_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/monitor" ))      DLS_MONITOR_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/dls/params" ))       DLS_PARAMS_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/audio/zones/list" )) AUDIO_ZONES_LIST_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/audio/list" ))       AUDIO_LIST_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/audio/zone/get" ))   AUDIO_ZONE_GET_request_get  ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/message/list" ))     MESSAGE_LIST_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/audit_log/list" ))   AUDIT_LOG_LIST_request_get  ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/modbus/list" ))      MODBUS_LIST_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/modbus/get" ))       MODBUS_GET_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/phidget/list" ))     PHIDGET_LIST_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/phidget/get" ))      PHIDGET_GET_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/meteo/list" ))       METEO_LIST_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/meteo/get" ))        METEO_GET_request_get       ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/ups/list" ))         UPS_LIST_request_get        ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/ups/get" ))          UPS_GET_request_get         ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/imsg/list" ))        IMSG_LIST_request_get       ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/imsg/get" ))         IMSG_GET_request_get        ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/sms/list" ))         SMS_LIST_request_get        ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/sms/get" ))          SMS_GET_request_get         ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/gpiod/list" ))       GPIOD_LIST_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/teleinfoedf/list" )) TELEINFOEDF_LIST_request_get( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/teleinfoedf/get" ))  TELEINFOEDF_GET_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/shelly/get" ))       SHELLY_GET_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/tableau/list" ))     TABLEAU_LIST_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/tableau/map/list" )) TABLEAU_MAP_LIST_request_get( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/agent/list" ))       AGENT_LIST_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/log/facility/list" )) LOG_FACILITY_LIST_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/log/facility/get" ))  LOG_FACILITY_GET_request_get  ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/servers/list" ))     SERVERS_LIST_request_get    ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/server/get" ))       SERVER_GET_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/agent/get" ))        AGENT_GET_request_get       ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/camera/list" ))      CAMERA_LIST_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/camera/get" ))       CAMERA_GET_request_get      ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/user/list" ))        USER_LIST_request_get       ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/mapping/list" ))     MAPPING_LIST_request_post   ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/mnemos/tech_ids" ))  MNEMOS_TECH_IDS_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/mnemos/validate" ))  MNEMOS_VALIDATE_request_get ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/mnemos/list" ))      MNEMOS_LIST_request_get     ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/archive/status/hot"  )) ARCHIVE_STATUS_HOT_request_get   ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/archive/status/cold" )) ARCHIVE_STATUS_COLD_request_get  ( domain, token, path, msg, url_param );
       else if (!strcasecmp ( path, "/search" ))           SEARCH_request_get          ( domain, token, path, msg, url_param );
       else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "URI not found", NULL );
     }
/*--------------------------------------------- Requetes POST des users (dans un domaine) ------------------------------------*/
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST && !strcasecmp ( path, "/assistant/voice" ))  /* Payload WAV */
     { VOICE_request_post ( domain, token, path, msg ); }
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_POST)
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       else if (!strcasecmp ( path, "/domain/set" ))       DOMAIN_SET_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/domain/set_image" )) DOMAIN_SET_IMAGE_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/domain/cache/flush" )) DOMAIN_CACHE_FLUSH_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/histo/acquit" ))     HISTO_ACQUIT_request_post     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/set" ))          SYNOPTIQUE_SET_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/save" ))         SYNOPTIQUE_SAVE_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/clic" ))         SYNOPTIQUE_CLIC_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/set_cadran" ))   SYNOPTIQUE_SET_CADRAN_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/ack" ))          SYNOPTIQUE_ACK_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/move" ))         SYNOPTIQUE_MOVE_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/recalc_status" )) SYNOPTIQUE_RECALC_STATUS_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/camera/add" ))   SYN_CAMERA_ADD_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/user/get" ))         USER_GET_request_post         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/user/set" ))         USER_SET_request_post         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/user/set_gps" ))     USER_SET_GPS_request_post     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/user/invite" ))      USER_INVITE_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/archive/set" ))      ARCHIVE_SET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/archive/rebuild" ))  ARCHIVE_REBUILD_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/archive/move_hot_to_cold" ))
                                                           ARCHIVE_HOT_TO_COLD_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/add" ))       MODBUS_ADD_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/set" ))       MODBUS_SET_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/set/ai" ))    MODBUS_SET_AI_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/set/ao" ))    MODBUS_SET_AO_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/set/di" ))    MODBUS_SET_DI_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/modbus/set/do" ))    MODBUS_SET_DO_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/phidget/add" ))      PHIDGET_ADD_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/phidget/set" ))      PHIDGET_SET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/phidget/set/io" ))   PHIDGET_SET_IO_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/imsg/add" ))         IMSG_ADD_request_post         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/imsg/set" ))         IMSG_SET_request_post         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/gpiod/add" ))        GPIOD_ADD_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/gpiod/set" ))        GPIOD_SET_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/gpiod/set/io" ))     GPIOD_SET_IO_request_post     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/shelly/add" ))       SHELLY_ADD_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/shelly/set" ))       SHELLY_SET_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/sms/add" ))          SMS_ADD_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/sms/set" ))          SMS_SET_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/add" ))        AUDIO_ADD_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/assistant/add" ))    ASSISTANT_AGENT_ADD_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/assistant/set" ))    ASSISTANT_AGENT_SET_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/set" ))        AUDIO_SET_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/zones/set" ))  AUDIO_ZONES_SET_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/zone/map" ))   AUDIO_ZONE_MAP_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/zone/test" ))  AUDIO_ZONE_TEST_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/meteo/add" ))        METEO_ADD_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/meteo/set" ))        METEO_SET_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/ups/add" ))          UPS_ADD_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/ups/set" ))          UPS_SET_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/teleinfoedf/add" ))  TELEINFOEDF_ADD_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/teleinfoedf/set" ))  TELEINFOEDF_SET_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/mnemos/set" ))       MNEMOS_SET_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/tableau/set" ))      TABLEAU_SET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/tableau/map/set" ))  TABLEAU_MAP_SET_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/tableau/map/add" ))  TABLEAU_MAP_ADD_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/server/set/master" ))   SERVER_SET_MASTER_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/log_level" ))  AGENT_LOG_LEVEL_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/log/facility/set" )) LOG_FACILITY_SET_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/enable" ))     AGENT_ENABLE_request_post     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/start" ))      AGENT_START_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/restart" ))    AGENT_RESTART_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/stop" ))       AGENT_STOP_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/test" ))       AGENT_TEST_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/upgrade" ))    AGENT_UPGRADE_request_post    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/camera/add" ))       CAMERA_ADD_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/camera/set" ))       CAMERA_SET_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/archive/get" ))      ARCHIVE_GET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/message/set" ))      MESSAGE_SET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/set" ))          DLS_SET_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/add" ))          DLS_ADD_request_post          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/monitor" ))      DLS_MONITOR_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/rename" ))       DLS_RENAME_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/rename/bit" ))   DLS_RENAME_BIT_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/params/set" ))   DLS_PARAMS_SET_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/enable" ))       DLS_ENABLE_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/restart" ))      DLS_RESTART_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/remap" ))        DLS_REMAP_request_post        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/reload_horloges_tick" )) DLS_RELOAD_HORLOGES_TICK_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/compil" ))       DLS_COMPIL_request_post       ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/assistant/chat" ))   IA_ASSISTANT_CHAT_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/compil_all" ))   DLS_COMPIL_ALL_request_post   ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/package/set" ))  DLS_PACKAGE_SET_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/package/add" ))  DLS_PACKAGE_ADD_request_post  ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/package/save" )) DLS_PACKAGE_SAVE_request_post ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/mapping/set" ))      MAPPING_SET_request_post      ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/api/reload_icons" ))
        { if (!Http_is_authorized ( domain, token, path, msg, 6 )) goto end;
          Http_print_request ( domain, token, path );
          if (DB_Icons_Update ()) Http_Send_json_response ( msg, SOUP_STATUS_OK, "Icons reloaded", NULL );
          else Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Error when importing icons", NULL );
        }
       else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "Path not found", NULL );
     }
/*--------------------------------------------- Requetes DELETE des users (dans un domaine) ----------------------------------*/
    else if (soup_server_message_get_method ( msg ) == SOUP_METHOD_DELETE)
     { request = Http_Msg_to_Json ( msg );
       if (!request) { Http_Send_json_response ( msg, SOUP_STATUS_BAD_REQUEST, "Payload is not JSON", NULL ); goto end; }
       else if (!strcasecmp ( path, "/archive/delete" ))     ARCHIVE_DELETE_request        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/delete" ))         SYNOPTIQUE_DELETE_request     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/syn/camera/delete" ))  SYN_CAMERA_DELETE_request     ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/delete" ))         DLS_DELETE_request            ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/dls/package/delete" )) DLS_PACKAGE_DELETE_request    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/agent/delete" ))       AGENT_DELETE_request          ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/server/delete" ))      SERVER_DELETE_request         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/camera/delete" ))      CAMERA_DELETE_request         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/archive/delete_old_cold" ))
                                                             ARCHIVE_DELETE_COLD_request_delete ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/visuels/delete" ))     VISUEL_DELETE_request         ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/mapping/delete" ))     MAPPING_DELETE_request        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/tableau/delete" ))     TABLEAU_DELETE_request        ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/tableau/map/delete" )) TABLEAU_MAP_DELETE_request    ( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/zones/delete" )) AUDIO_ZONES_DELETE_request_post( domain, token, path, msg, request );
       else if (!strcasecmp ( path, "/audio/zone/unmap" ))   AUDIO_ZONE_UNMAP_request_post( domain, token, path, msg, request );
       else Http_Send_json_response ( msg, SOUP_STATUS_NOT_FOUND, "URI not found", NULL );
     }

end:
    Json_unref ( token );
    Json_unref ( request );
  }
/******************************************************************************************************************************/
/* HTTP_Request_complete_CB: Reprend et libere une requete sur le thread principal                                            */
/* Entree: contexte de requete HTTP                                                                                           */
/* Sortie: G_SOURCE_REMOVE                                                                                                    */
/******************************************************************************************************************************/
 static gboolean HTTP_Request_complete_CB ( gpointer user_data )
  { struct HTTP_REQUEST_CONTEXT *context = user_data;
    soup_server_message_unpause ( context->msg );
    g_object_unref ( context->msg );
    g_object_unref ( context->server );
    Json_unref ( context->url_param );
    g_free ( context->path );
    g_free ( context );
    return(G_SOURCE_REMOVE);
  }
/******************************************************************************************************************************/
/* HTTP_Worker_CB: Traite une requete HTTP dans le pool                                                                       */
/* Entree: contexte de requete HTTP                                                                                           */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void HTTP_Worker_CB ( gpointer user_data, gpointer pool_data )
  { struct HTTP_REQUEST_CONTEXT *context = user_data;
    (void)pool_data;
    gint64 started = g_get_monotonic_time ();
    g_atomic_int_inc ( &Global.http_busy );
    HTTP_Dispatch_request ( context );
    gint64 duration = g_get_monotonic_time () - started;
    if (duration > 2000000 && !g_str_has_prefix ( context->path, "/assistant/" ))
     { Info ( __func__, "http", "master", LOG_WARNING, "Slow request '%s': %.3fs (queue %.3fs)",
              context->path, duration / 1000000.0, (started - context->queued_at) / 1000000.0 );
     }
    g_atomic_int_add ( &Global.http_busy, -1 );
                                                                            /* idle_add pour traitement par le thread libsoup */
    if (!g_idle_add_full ( G_PRIORITY_DEFAULT, HTTP_Request_complete_CB, context, NULL ))
     { Info ( __func__, "http", "master", LOG_CRIT, "Unable to schedule completion for '%s'", context->path ); }
  }
/******************************************************************************************************************************/
/* HTTP_Handle_request_CB: Controle l'admission puis soumet la requete au pool HTTP                                           */
/* Entree: parametres libsoup                                                                                                 */
/* Sortie: neant                                                                                                              */
/******************************************************************************************************************************/
 static void HTTP_Handle_request_CB ( SoupServer *server, SoupServerMessage *msg, const char *path, GHashTable *query, gpointer user_data )
  { SoupMessageHeaders *headers = soup_server_message_get_response_headers ( msg );
    soup_message_headers_append ( headers, "Access-Control-Allow-Origin", Json_get_string ( Global.config, "allow_origin" ) );
    soup_message_headers_append ( headers, "Access-Control-Allow-Methods", "*" );
    soup_message_headers_append ( headers, "Access-Control-Allow-Headers", "content-type, authorization, X-ABLS-DOMAIN" );
    soup_message_headers_append ( headers, "Cache-Control", "no-store, must-revalidate" );

    if (!Global.Keep_running)
     { Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "API is stopping", NULL ); return; }

    if (!Global.http_pool)
     { Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "HTTP pool is unavailable", NULL ); return; }

    if (soup_server_message_get_method ( msg ) == SOUP_METHOD_OPTIONS)
     { soup_message_headers_append ( headers, "Access-Control-Max-Age", "86400" );
       Http_Send_json_response ( msg, SOUP_STATUS_OK, NULL, NULL );
       return;
     }

    if (!strcasecmp ( path, "/ping" ))
     { if (soup_server_message_get_method ( msg ) == SOUP_METHOD_GET) PING_request_get ( NULL, msg );
       else Http_Send_json_response ( msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Method not allowed", NULL );
       return;
     }

    if (Global.http_pool_queue_max > 0 &&
        Run_thread_pool_unprocessed ( Global.http_pool ) >= Global.http_pool_queue_max)
     { soup_message_headers_replace ( headers, "Retry-After", "1" );
       Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "HTTP request queue is full", NULL );
       return;
     }

    struct HTTP_REQUEST_CONTEXT *context = g_try_malloc0 ( sizeof(struct HTTP_REQUEST_CONTEXT) );
    JsonNode *url_param = Json_create ();
    if (!context || !url_param)
     { g_free ( context );
       Json_unref ( url_param );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to allocate HTTP request context", NULL );
       return;
     }
    context->path = g_strdup ( path );
    if (!context->path)
     { g_free ( context );
       Json_unref ( url_param );
       Http_Send_json_response ( msg, SOUP_STATUS_INTERNAL_SERVER_ERROR, "Unable to copy HTTP request path", NULL );
       return;
     }

    if (query)                                                            /* Recopie des parametres de l'URL en tant que JSON */
     { GHashTableIter iter;
       gpointer key, value;
       g_hash_table_iter_init ( &iter, query );
       while (g_hash_table_iter_next ( &iter, &key, &value ))
        { Json_add_string ( url_param, key, value ); }
     }

    context->server    = g_object_ref ( server );
    context->msg       = g_object_ref ( msg );
    context->url_param = url_param;
    context->queued_at = g_get_monotonic_time ();
    soup_server_message_pause ( msg );
    if (!Run_thread_pool_push ( Global.http_pool, context ))                               /* Mise en pool de la requête HTTP */
     { soup_message_headers_replace ( headers, "Retry-After", "1" );        /* Indique au client de réessayer après 1 seconde */
       Http_Send_json_response ( msg, SOUP_STATUS_SERVICE_UNAVAILABLE, "HTTP request queue is full", NULL );
       HTTP_Request_complete_CB ( context );                                                 /* Arret de la requete en erreur */
     }
  }
/******************************************************************************************************************************/
/* Get_current_time: Fonction actualisant la structure Top_local avec l'heure actuelle                                        */
/* Entrée: le boolean representant le besoin de check_horaire                                                                 */
/* Sortie: TRUE si il est temps de faire un check horaire (impulsion)                                                         */
/******************************************************************************************************************************/
 void Get_current_time ( gboolean *check_horaire )
  { static gboolean front_montant = FALSE;
    struct timeval tv;
    if (*check_horaire == TRUE) { *check_horaire = FALSE; return; }
    gettimeofday( &tv, NULL );
    localtime_r( (time_t *)&tv.tv_sec, &Global.Top_localtime );
    if (front_montant == FALSE && Global.Top_localtime.tm_sec == 0)                            /* Toutes les fronts montants */
     { front_montant = TRUE;
       *check_horaire = TRUE;
     }
    else if (front_montant == TRUE && Global.Top_localtime.tm_sec != 0)                     /* Toutes les fronts descendants */
     { front_montant = FALSE; }
  }
/******************************************************************************************************************************/
/* Get_previous_time: Fonction donnant la temps il y a X mois                                                                 */
/* Entrée: la structure cible, le nombre de mois avant                                                                        */
/* Sortie: la structure est mise à jour                                                                                       */
/******************************************************************************************************************************/
 void Get_previous_time ( struct tm *local, gint month_ago )
  { struct timeval tv;
    gettimeofday( &tv, NULL );
    localtime_r( (time_t *)&tv.tv_sec, local );
    local->tm_mon -= month_ago;
    mktime ( local );
  }
/******************************************************************************************************************************/
/* main: Fonction principale de l'API                                                                                         */
/* Entrée: néant                                                                                                              */
/* Sortie: EXIT_FAILURE si erreur, EXIT_SUCCESS sinon                                                                          */
/******************************************************************************************************************************/
 gint main ( gint argc, gchar *argv[] )
  { struct itimerval timer;
    GError *error = NULL;
    gint exit_status = EXIT_FAILURE;

    prctl(PR_SET_NAME, "W-GLOBAL-API", 0, 0, 0 );
    Info_init ( "Abls-Habitat-API", "domain", LOG_INFO );
    Info ( __func__, "http", "master", LOG_INFO, "API %s is starting", ABLS_API_VERSION );
    memset ( &Global, 0, sizeof(struct GLOBAL) );
    Global.start_time = g_get_real_time() / G_USEC_PER_SEC;
    g_rw_lock_init ( &Global.domaines_lock );
    Global.http_cancellable = g_cancellable_new ();
    signal(SIGTERM, Traitement_signaux);                                               /* Activation de la réponse au signaux */
    signal(SIGALRM, Traitement_signaux);                                               /* Activation de la réponse au signaux */
    timer.it_value.tv_sec = timer.it_interval.tv_sec = 0;                                       /* Tous les 100 millisecondes */
    timer.it_value.tv_usec = timer.it_interval.tv_usec = 100000;                                    /* = 10 fois par secondes */
    setitimer( ITIMER_REAL, &timer, NULL );                                                                /* Active le timer */
    Global.Keep_running = TRUE;                                                              /* Par défaut, on veut tourner ! */
/******************************************************* Read Config file *****************************************************/
    Global.config = Json_create ();
    if (!Global.config)
     { Info ( __func__, "http", "master", LOG_ALERT, "Memory error. Global.config is NULL." ); goto phase_1_failed; }
/*---------------------------------------------------- Applying Defaults -----------------------------------------------------*/
    Json_add_int    ( Global.config, "log_level",         LOG_INFO );
    Json_add_string ( Global.config, "config_file",       API_CONFIG_FILE );
    Json_add_string ( Global.config, "domain_uuid",       "master" );
    Json_add_string ( Global.config, "allow_origin",      "*" );
    Json_add_string ( Global.config, "mqtt_hostname",     "localhost" );
    Json_add_string ( Global.config, "mqtt_password",     "changeme" );
    Json_add_string ( Global.config, "mqtt_ca_file",      "" );
    Json_add_string ( Global.config, "mqtt_ca_path",      "" );
    Json_add_int    ( Global.config, "mqtt_port",         1883 );
    Json_add_bool   ( Global.config, "mqtt_over_ssl",     FALSE );
    Json_add_bool   ( Global.config, "mqtt_ssl_verify",   TRUE );
    Json_add_int    ( Global.config, "mqtt_qos",          1 );
    Json_add_string ( Global.config, "home_url",          "https://localhost" );
    Json_add_string ( Global.config, "console_url",       "https://localhost" );
    Json_add_string ( Global.config, "static_data_url",   "https://static.abls-habitat.fr" );
    Json_add_string ( Global.config, "api_url",           "https://localhost" );
    Json_add_int    ( Global.config, "api_local_port",    5562 );
    Json_add_string ( Global.config, "whisper_url",       "http://localhost:5561/inference" );
    Json_add_string ( Global.config, "ollama_url",        "http://localhost:11434/v1/chat/completions" );
    Json_add_int    ( Global.config, "http_pool_thread_nbr", 2*g_get_num_processors() );
    Json_add_int    ( Global.config, "http_pool_queue_max", 256 );
    Json_add_int    ( Global.config, "dls_compil_pool_thread_nbr", 2*g_get_num_processors() );
    Json_add_string ( Global.config, "memcached_options", "" );
    Json_add_int    ( Global.config, "memcached_pool_min", Json_get_int ( Global.config, "http_pool_thread_nbr" ) + 4 );
    Json_add_int    ( Global.config, "memcached_pool_max", Json_get_int ( Global.config, "http_pool_thread_nbr" ) + 16 );
    Json_add_string ( Global.config, "idp_url",           "https://idp.abls-habitat.fr" );
    Json_add_string ( Global.config, "idp_realm",         "Abls-Habitat" );
    Json_add_bool   ( Global.config, "idp_token_check",   TRUE );
    Json_add_string ( Global.config, "db_hostname",       "localhost" );
    Json_add_string ( Global.config, "db_password",       "changeme" );
    Json_add_int    ( Global.config, "db_port",           3306 );

    Config_apply_ENV  ( Global.config );                                                    /* applying environment variables */
    Config_apply_FILE ( Global.config, Json_get_string ( Global.config, "config_file" ) );            /* applying config file */
    Config_apply_ARGV ( Global.config, argc, argv );                                       /* applying command line arguments */

    if (!Json_has_member ( Global.config, "db_arch_hostname" ))
     { Json_add_string ( Global.config, "db_arch_hostname", Json_get_string ( Global.config, "db_hostname" ) ); }
    if (!Json_has_member ( Global.config, "db_arch_port" ))
     { Json_add_int ( Global.config, "db_arch_port", Json_get_int ( Global.config, "db_port" ) ); }
    if (!Json_has_member ( Global.config, "memcached_pool_max" ))       /* Threads HTTP + MQTT, boucle principale et tâches de fond */
     { Json_add_int ( Global.config, "memcached_pool_max", Json_get_int ( Global.config, "http_pool_thread_nbr" ) + 4 ); }

    Info_change_log_level ( Json_get_int ( Global.config, "log_level" ) );                        /* Mise à jour du log_level */
    Json_to_log ( __func__, "local_config", "*", LOG_INFO, Global.config );
/****************************************** Récupération de la clef public de l'IDP *******************************************/
    if (Json_get_bool ( Global.config, "idp_token_check" ))
     { gchar idp_query[256];
       g_snprintf( idp_query, sizeof(idp_query), "%s/realms/%s", Json_get_string ( Global.config, "idp_url" ),
                                                                 Json_get_string ( Global.config, "idp_realm" ) );
       SoupSession *idp      = soup_session_new();
       SoupMessage *soup_msg = soup_message_new ( "GET", idp_query );

       GBytes *response = soup_session_send_and_read ( idp, soup_msg, NULL, &error ); /* SYNC */

       gchar *reason_phrase = soup_message_get_reason_phrase(soup_msg);
       gint   status_code   = soup_message_get_status(soup_msg);

       if (error)
        { gchar *uri = g_uri_to_string(soup_message_get_uri(soup_msg));
          Info ( __func__, "http", "master", LOG_ERR, "Unable to retrieve IDP PUBLIC KEY on %s: error %s", idp_query, error->message );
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
             g_free(buffer_safe);
             gchar *pem_key = g_strconcat ( "-----BEGIN PUBLIC KEY-----\n",
                                            Json_get_string ( ResponseNode, "public_key" ), "\n",
                                            "-----END PUBLIC KEY-----\n", NULL);
             Json_add_string ( Global.config, "idp_public_key", pem_key );
             g_free(pem_key);
             Info ( __func__, "http", "master", LOG_NOTICE, "IDP PUBLIC KEY loaded from %s: %s", idp_query, Json_get_string ( Global.config, "idp_public_key" ) );
             Json_unref ( ResponseNode );
           }
        }
       else Info ( __func__, "http", "master", LOG_CRIT, "Unable to retrieve IDP PUBLIC KEY on %s: %s", idp_query, reason_phrase );
       if (response) g_bytes_unref ( response );
       g_object_unref( soup_msg );
       soup_session_abort ( idp );
       g_object_unref( idp );
       if (status_code!=200) goto phase_1_failed;
     }
    else Info ( __func__, "http", "master", LOG_WARNING, "idp_token_check disabled: skipping IDP public key retrieval." );

/*--------------------------------------------- Pool memcached, avant tout DB_Cache_invalidate -------------------------------*/
    if (!MEMCACHE_Init()) goto phase_1_failed;

/*--------------------------------------------- Chargement du domaine Master -------------------------------------------------*/
    Global.domaines = g_tree_new ( (GCompareFunc) strcmp );
    DOMAIN_Load_one ( Global.config );

/******************************************************* Connect to DB ********************************************************/
    struct DOMAIN *master = DOMAIN_tree_get ( "master" );
    if ( master == NULL )
     { Info ( __func__, "http", "master", LOG_CRIT, "Master cannot be loaded" );
       goto phase_2_failed;
     }
/******************************************************* Update Schema ********************************************************/
    if ( DB_Master_Update () == FALSE )
    { Info ( __func__, "http", "master", LOG_ERR, "Unable to update database" ); goto phase_2_failed; }

/************************************************** Chargement de tous les domaines *******************************************/
    DOMAIN_Load_all ();                                                                    /* Chargement de tous les domaines */

/******************************************************* Ecoute du MQTT *******************************************************/
    if (!MQTT_Start()) goto phase_3_failed;
    g_tree_foreach ( Global.domaines, MQTT_Allow_one_domain_by_tree, NULL );

/****************************************************** Pool de compilation DLS ***********************************************/
    SoupServer *socket = NULL;
    GMainLoop *loop = NULL;
    Global.dls_compil_pool = Run_thread_pool_init ( "DLS_COMPIL", Dls_compil_pool_worker, NULL,
                                                    Json_get_int ( Global.config, "dls_compil_pool_thread_nbr" ), 0 );
    if (!Global.dls_compil_pool)
     { Info ( __func__, "dls", "master", LOG_CRIT, "Unable to initialize DLS compilation pool" );
       goto phase_4_failed;
     }
/****************************************************** Pool de traitement HTTP ***********************************************/
    Global.http_pool_thread_nbr = Json_get_int ( Global.config, "http_pool_thread_nbr" );
    Global.http_pool_queue_max  = Json_get_int ( Global.config, "http_pool_queue_max" );
    Global.http_pool = Run_thread_pool_init ( "HTTP", HTTP_Worker_CB, NULL,
                                              Global.http_pool_thread_nbr,
                                              Global.http_pool_queue_max );
    if (!Global.http_pool)
     { Info ( __func__, "http", "master", LOG_CRIT, "Unable to initialize HTTP worker pool" );
       goto phase_4_failed;
     }

/********************************************************* Active le serveur HTTP/WS ******************************************/
    socket = soup_server_new( "server-header", "Abls-Habitat API Server", NULL );
    if (!socket)
     { Info ( __func__, "http", "master", LOG_CRIT, "Unable to start SoupServer" );
       goto phase_4_failed;
     }

/************************************************* Declare Handlers ***********************************************************/
    soup_server_add_handler ( socket, "/", HTTP_Handle_request_CB, NULL, NULL );
    gint api_local_port = Json_get_int ( Global.config, "api_local_port" );
    if (!soup_server_listen_all (socket, api_local_port, 0/*SOUP_SERVER_LISTEN_HTTPS*/, &error))
     { Info ( __func__, "http", "master", LOG_CRIT, "Unable to listen to port %d: %s", api_local_port, error->message );
       g_error_free(error);
       goto phase_4_failed;
     }

    Info ( __func__, "http", "master", LOG_NOTICE, "API %s started. Waiting for connexions.", ABLS_API_VERSION );
    loop = g_main_loop_new (NULL, TRUE);
    while( Global.Keep_running )
     { static gboolean check_horaire = FALSE;
       static gint next_dls_monitor_watch = 0;
       g_main_context_iteration ( g_main_loop_get_context ( loop ), TRUE );

       Get_current_time(&check_horaire);                                                            /* Prend l'heure actuelle */

       if (Global.Top >= next_dls_monitor_watch)                                                    /* Toutes les 20 secondes */
        { next_dls_monitor_watch = Global.Top + 200;
          DOMAIN_foreach ( Dls_monitor_check_all_tech_id, NULL );
        }

       if (check_horaire)                                                                               /* Toutes les minutes */
        { DOMAIN_foreach ( DB_Cleanup, NULL ); }
       if (check_horaire && Global.Top_localtime.tm_min == 0)                                            /* Toutes les heures */
        { DOMAIN_foreach ( DOMAIN_Archiver_status, NULL ); }

       if (check_horaire && Global.Top_localtime.tm_hour == 2 && Global.Top_localtime.tm_min == 0)           /* A 2h du matin */
        { DOMAIN_foreach ( DOMAIN_Daily_update, NULL );
          DOMAIN_foreach ( ARCHIVE_Daily_update, NULL );
        }
     }

/******************************************************* End of API ***********************************************************/
    Info ( __func__, "http", "master", LOG_INFO, "Closing HTTP Server." );
    exit_status = EXIT_SUCCESS;

phase_4_failed:
    g_cancellable_cancel ( Global.http_cancellable );
    if (Global.http_pool)
     { Run_thread_pool_end ( Global.http_pool, TRUE );
       Global.http_pool = NULL;
     }
    if (loop)
     { GMainContext *context = g_main_loop_get_context ( loop );
       while (g_main_context_pending ( context )) g_main_context_iteration ( context, FALSE );
       g_main_loop_unref( loop );                                                                        /* Fin de la boucle */
     }
    if (socket)
     { soup_server_disconnect ( socket );                                                          /* Arret du serveur WebSocket */
       g_object_unref ( socket );
     }
    if (Global.dls_compil_pool)
     { Info ( __func__, "dls", "master", LOG_INFO, "Waiting for DLS compilation tasks to finish" );
       Run_thread_pool_end ( Global.dls_compil_pool, TRUE );
       Global.dls_compil_pool = NULL;
     }

phase_3_failed:
    MQTT_Stop();

phase_2_failed:
    DOMAIN_Unload_all();
    MEMCACHE_End();

phase_1_failed:
    g_clear_object ( &Global.http_cancellable );
    g_rw_lock_clear ( &Global.domaines_lock );
    Json_unref(Global.config);
    Info ( __func__, "http", "master", LOG_INFO, "API stopped" );
    return(exit_status);
  }
/*----------------------------------------------------------------------------------------------------------------------------*/
