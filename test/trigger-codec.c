#include "dls.h"
#include GENERATED_CODEC

struct ABLS_AGENT *Agent;
struct DLS_VARS *Agent_vars;

#ifdef TEST_TRIGGER_SENDER
int main ( void )
 { struct DLS_TRIGGER request = {0};
   struct DLS_PLUGIN producer = {0};
   GSList own = { .data = &request };
   struct DLS_PLUGIN owner = { .Dls_data_TRIGGER = &own };
   _TEST_DLS_REQUEST = &request;
   Go ( &producer );
   g_assert_false ( Dls_data_TRIGGER_get ( &request ) );
   Dls_data_TRIGGER_apply ( &owner );
   g_assert_true ( Dls_data_TRIGGER_get ( &request ) );
   Go ( &producer );
   g_assert_true ( request.next_active );
   Dls_data_TRIGGER_apply ( &owner );
   g_assert_false ( Dls_data_TRIGGER_get ( &request ) );
   Dls_data_TRIGGER_apply ( &owner );
   g_assert_false ( Dls_data_TRIGGER_get ( &request ) );
   return 0;
 }
#else
static guint di_pulses;
static guint output_pulses;
static gboolean switch_selected;

void Dls_data_DI_set_pulse ( struct DLS_PLUGIN *plugin, struct DLS_DI *bit )
 { if (bit == _TEST_DLS_INPUT) di_pulses++;
   if (bit == _TEST_DLS_OUTPUT) output_pulses++;
 }

gboolean Dls_data_DI_get ( struct DLS_DI *bit )
 { return bit && bit->etat; }

void Dls_data_DO_set ( struct DLS_PLUGIN *plugin, struct DLS_DO *bit, gboolean etat )
 { if (bit == _TEST_DLS_SWITCH_OUT) switch_selected = etat; }

static void run ( struct DLS_PLUGIN *owner )
 { Go ( owner );
   Dls_data_TRIGGER_apply ( owner );
 }

int main ( void )
 { struct DLS_TRIGGER request = { .tech_id = "TEST_DLS", .acronyme = "REQUEST" };
   struct DLS_DI input = {0}, gate = {0}, local = {0}, output = {0};
   struct DLS_DO switch_out = {0};
   GSList own = { .data = &request };
   struct DLS_PLUGIN owner = { .tech_id = "TEST_DLS", .Dls_data_TRIGGER = &own };
   struct DLS_PLUGIN producer = {0};
   GSList plugins = { .data = &owner };
   struct DLS_VARS vars = { .Dls_plugins = &plugins };
   Agent_vars = &vars;
   g_assert_true ( Dls_data_TRIGGER_lookup ( "test_dls", "request" ) == &request );
   g_assert_null ( Dls_data_TRIGGER_lookup ( "test_dls", "missing" ) );
   _TEST_DLS_REQUEST = &request;
   _TEST_DLS_INPUT = &input;
   _TEST_DLS_GATE = &gate;
   _TEST_DLS_LOCAL = &local;
   _TEST_DLS_OUTPUT = &output;
   _TEST_DLS_SWITCH_OUT = &switch_out;

   Dls_data_TRIGGER_set_pulse ( &producer, &request );
   Dls_data_TRIGGER_set_pulse ( &producer, &request );
   run ( &owner );
   g_assert_false ( switch_selected );
   g_assert_true ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 0 );
   g_assert_cmpuint ( output_pulses, ==, 0 );
   run ( &owner );
   g_assert_true ( switch_selected );
   g_assert_false ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 1 );
   g_assert_cmpuint ( output_pulses, ==, 1 );

   local.etat = TRUE;
   run ( &owner );
   g_assert_false ( switch_selected );
   g_assert_true ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 1 );
   g_assert_cmpuint ( output_pulses, ==, 1 );
   run ( &owner );
   g_assert_true ( switch_selected );
   g_assert_false ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 2 );
   g_assert_cmpuint ( output_pulses, ==, 2 );
   local.etat = FALSE;
   run ( &owner );
   g_assert_false ( switch_selected );
   g_assert_false ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 2 );
   g_assert_cmpuint ( output_pulses, ==, 2 );
   run ( &owner );
   g_assert_false ( switch_selected );

   Dls_data_TRIGGER_set_pulse ( &producer, &request );
   local.etat = TRUE;
   run ( &owner );
   g_assert_false ( switch_selected );
   g_assert_true ( request.active );
   local.etat = FALSE;
   run ( &owner );
   g_assert_true ( switch_selected );
   g_assert_false ( request.active );
   g_assert_cmpuint ( di_pulses, ==, 3 );
   g_assert_cmpuint ( output_pulses, ==, 3 );
   gate.etat = TRUE;
   run ( &owner );
   g_assert_false ( switch_selected );
   g_assert_cmpuint ( di_pulses, ==, 3 );
   g_assert_cmpuint ( output_pulses, ==, 3 );
   return 0;
 }
#endif
