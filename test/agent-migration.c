#include "Http.h"
#include <assert.h>

struct GLOBAL Global;
static gint publications;
static gint fail_at;
static gchar topics[2][512];
static gchar *payloads[2];

/* __wrap_mosquitto_publish: capture les publications et simule un rejet local a l'appel choisi. */
int __wrap_mosquitto_publish ( struct mosquitto *session, int *mid, const char *topic, int length,
                              const void *payload, int qos, bool retain )
 { assert(publications < 2);
   g_strlcpy ( topics[publications], topic, sizeof(topics[publications]) );
   payloads[publications] = g_strndup ( payload, length );
   publications++;
   return publications == fail_at ? MOSQ_ERR_NO_CONN : MOSQ_ERR_SUCCESS;
 }

/* reset_capture: libere les payloads et prepare le numero de publication a rejeter. */
static void reset_capture ( gint failure )
 { for (gint i=0; i<2; i++) g_clear_pointer ( &payloads[i], g_free );
   publications = 0;
   fail_at = failure;
 }

/* main: verifie la sequence de migration et son interruption en cas de rejet MQTT local. */
int main ( void )
 { struct DOMAIN domain = { 0 };
   domain.config = Json_create();
   Global.config = Json_create();
   Global.MQTT_session = mosquitto_new ( NULL, TRUE, NULL );
   assert(domain.config && Global.config && Global.MQTT_session);
   Json_add_string ( domain.config, "domain_uuid", "TEST_DOMAIN" );
   Json_add_int ( Global.config, "mqtt_qos", 0 );
   JsonNode *old = Json_create();
   JsonNode *updated = Json_create();
   assert(old && updated);
   Json_add_string ( old, "server_uuid", "OLD_UUID" );
   Json_add_string ( old, "server_tech_id", "OLD_SERVER" );
   Json_add_string ( old, "agent_tech_id", "TEST_AGENT" );
   Json_add_string ( old, "agent_classe", "gpiod" );
   Json_add_string ( old, "description", "Old description" );
   Json_add_string ( updated, "server_uuid", "NEW_UUID" );
   Json_add_string ( updated, "server_tech_id", "NEW_SERVER" );
   Json_add_string ( updated, "agent_tech_id", "TEST_AGENT" );
   Json_add_string ( updated, "agent_classe", "gpiod" );
   Json_add_string ( updated, "description", "New description" );

   assert(AGENT_send_config_restart ( &domain, old, updated ));
   assert(publications == 2);
   assert(!strcmp(topics[0], "TEST_DOMAIN/AGENT/OLD_SERVER/STOP/TEST_AGENT"));
   assert(!strcmp(topics[1], "TEST_DOMAIN/AGENT/NEW_SERVER/RESTART/TEST_AGENT"));
   JsonNode *stop = Json_get_from_string ( payloads[0] );
   JsonNode *restart = Json_get_from_string ( payloads[1] );
   assert(stop && restart);
   assert(!strcmp(Json_get_string(stop, "server_uuid"), "OLD_UUID"));
   assert(!strcmp(Json_get_string(stop, "description"), "Old description"));
   assert(!strcmp(Json_get_string(restart, "server_uuid"), "NEW_UUID"));
   assert(!strcmp(Json_get_string(restart, "description"), "New description"));
   Json_unref(stop);
   Json_unref(restart);

   reset_capture(1);
   assert(!AGENT_send_config_restart ( &domain, old, updated ));
   assert(publications == 1);
   reset_capture(2);
   assert(!AGENT_send_config_restart ( &domain, old, updated ));
   assert(publications == 2);

   reset_capture(0);
   Json_add_string ( updated, "server_uuid", "old_uuid" );
   Json_add_string ( updated, "server_tech_id", "OLD_SERVER" );
   assert(AGENT_send_config_restart ( &domain, old, updated ));
   assert(publications == 1);
   assert(!strcmp(topics[0], "TEST_DOMAIN/AGENT/OLD_SERVER/RESTART/TEST_AGENT"));

   reset_capture(0);
   mosquitto_destroy(Global.MQTT_session);
   Global.MQTT_session = NULL;
   assert(!AGENT_send_config_restart ( &domain, old, updated ));
   assert(publications == 0);
   Json_unref(old);
   Json_unref(updated);
   Json_unref(domain.config);
   Json_unref(Global.config);
   return 0;
 }
