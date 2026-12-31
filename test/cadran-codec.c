/* Harnais de la suite 08 : code DLS généré pour un cadran rw + runtime VISUEL/REGISTRE de l'agent.                          */
/* Arguments : le topic et le payload publiés par /syn/set_cadran, la valeur attendue dans le registre.                       */
#include "dls.h"
#include GENERATED_CODEC

struct ABLS_AGENT *Agent;
struct DLS_VARS *Agent_vars;

static struct DLS_PLUGIN *test_plugin;
static guint current_top;
static guint saisie_published;
static gboolean saisie_published_rw;

void Info ( const gchar *function, const gchar *facility, const gchar *prefixe, guint priority, const gchar *format, ... )
 { (void)function; (void)facility; (void)prefixe; (void)priority; (void)format; }

guint Agent_get_top ( struct ABLS_AGENT *agent )
 { (void)agent; return current_top; }

void Dls_Monitor_mark ( struct DLS_PLUGIN *plugin, gint classe, gpointer bit )
 { (void)plugin; (void)classe; (void)bit; }

void Agent_send_mqtt_api_message ( struct ABLS_AGENT *agent, JsonNode *node, gboolean retain, gchar *topic, ... )
 { (void)agent; (void)retain; (void)topic;
   if (strcmp ( Json_get_string ( node, "acronyme" ), "SAISIE" )) return;
   saisie_published_rw = Json_get_bool ( node, "rw" );
   saisie_published++;
 }

struct DLS_PLUGIN *Dls_plugin_get_with_lock ( gchar *tech_id )
 { return( strcasecmp ( test_plugin->tech_id, tech_id ) ? NULL : test_plugin ); }

void Dls_plugin_unlock ( void ) {}

gboolean Dls_data_BI_get ( struct DLS_BI *bit )
 { return bit && bit->etat; }

gdouble Dls_data_AI_get ( struct DLS_AI *bit )
 { return bit ? bit->valeur : 0.0; }

gboolean Dls_data_AI_get_inrange ( struct DLS_AI *bit )
 { return bit && bit->in_range; }

static void run ( struct DLS_PLUGIN *plugin )
 { Go ( plugin );
   current_top += 10;                                                            /* Fin de la limitation de débit VISUEL */
   Dls_data_VISUEL_apply ( plugin );
 }

int main ( int argc, char *argv[] )
 { g_assert_cmpint ( argc, ==, 4 );
   struct DLS_REGISTRE consigne = { .tech_id = "TEST_CADRAN", .acronyme = "CONSIGNE" };
   struct DLS_AI mesure = { .tech_id = "TEST_CADRAN", .acronyme = "MESURE", .in_range = TRUE };
   struct DLS_BI verrou = { .tech_id = "TEST_CADRAN", .acronyme = "VERROU" };
   struct DLS_VISUEL saisie = { .tech_id = "TEST_CADRAN", .acronyme = "SAISIE" };
   struct DLS_VISUEL saisie_ai = { .tech_id = "TEST_CADRAN", .acronyme = "SAISIE_AI" };
   GSList registres = { .data = &consigne };
   GSList visuels_ai = { .data = &saisie_ai };
   GSList visuels = { .data = &saisie, .next = &visuels_ai };
   struct DLS_PLUGIN plugin = { .tech_id = "TEST_CADRAN", .Dls_data_REGISTRE = &registres, .Dls_data_VISUEL = &visuels };
   struct DLS_VARS vars = {0};
   Agent_vars = &vars;
   test_plugin = &plugin;
   _TEST_CADRAN_CONSIGNE = &consigne;
   _TEST_CADRAN_MESURE = &mesure;
   _TEST_CADRAN_VERROU = &verrou;
   _TEST_CADRAN_SAISIE = &saisie;
   _TEST_CADRAN_SAISIE_AI = &saisie_ai;

   Init ( &plugin );                                                                          /* rw issu de la déclaration */
   g_assert_true ( saisie.rw );
   g_assert_false ( saisie_ai.rw );
   run ( &plugin );                                       /* VERROU=0 : rw=true, puis l'action sans rw/ro le conserve */
   g_assert_true ( saisie.rw );
   g_assert_cmpuint ( saisie_published, ==, 1 );
   g_assert_true ( saisie_published_rw );

   JsonNode *request = Json_get_from_string ( argv[2] );                  /* Réception telle que faite par la lib agent */
   g_assert_nonnull ( request );
   gchar **levels = g_strsplit ( argv[1], "/", -1 );
   for (gint i=0; levels[i]; i++)
    { gchar name[32];
      g_snprintf ( name, sizeof(name), "mqtt_topic_lvl%d", i );
      Json_add_string ( request, name, levels[i] );
    }
   g_assert_cmpuint ( g_strv_length ( levels ), ==, 5 );
   g_assert_true ( Mqtt_topic_is ( request, 5, "+", "SYNOPTIQUE", "SET_CADRAN", "+", "+" ) );     /* Branche de dls.c */
   g_assert_true ( Dls_data_REGISTRE_set_from_api ( request ) );
   g_strfreev ( levels );
   Json_unref ( request );
   g_assert_cmpfloat ( consigne.valeur, ==, g_ascii_strtod ( argv[3], NULL ) );

   run ( &plugin );                                                     /* Le cadran affiche la valeur du registre */
   g_assert_cmpfloat ( saisie.valeur, ==, consigne.valeur );

   verrou.etat = TRUE;                                                                       /* Action ro : lecture seule */
   run ( &plugin );
   g_assert_false ( saisie.rw );
   g_assert_false ( saisie_published_rw );

   verrou.etat = FALSE;
   run ( &plugin );
   g_assert_true ( saisie.rw );
   g_assert_true ( saisie_published_rw );
   return 0;
 }
