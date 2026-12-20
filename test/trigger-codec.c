#include "dls.h"
#include GENERATED_CODEC

struct ABLS_AGENT *Agent;
struct DLS_VARS *Agent_vars;

#ifdef TEST_TRIGGER_SENDER
int main ( void )
 { struct DLS_TRIGGER request = {0};
   struct DLS_PLUGIN producer = {0};
   _TEST_DLS_REQUEST = &request;
   Go ( &producer );
   g_assert_true ( request.pending );
   request.pending = FALSE;
   Go ( &producer );
   g_assert_true ( request.pending );
   return 0;
 }
#else
static guint di_pulses;
static guint output_pulses;

void Dls_data_DI_set_pulse ( struct DLS_PLUGIN *plugin, struct DLS_DI *bit )
 { if (bit == _TEST_DLS_INPUT) di_pulses++;
   if (bit == _TEST_DLS_OUTPUT) output_pulses++;
 }

gboolean Dls_data_DI_get ( struct DLS_DI *bit )
 { return bit && bit->etat; }

static void run ( struct DLS_PLUGIN *owner )
 { Dls_data_TRIGGER_begin ( owner );
   Go ( owner );
   Dls_data_TRIGGER_end ( owner );
 }

int main ( void )
 { struct DLS_TRIGGER request = { .tech_id = "TEST_DLS", .acronyme = "REQUEST" }, next = {0}, or_out = {0};
   struct DLS_DI input = {0}, gate = {0}, output = {0};
   GSList own = { .data = &request };
   struct DLS_PLUGIN owner = { .tech_id = "TEST_DLS", .Dls_data_TRIGGER = &own };
   GSList plugins = { .data = &owner };
   struct DLS_VARS vars = { .Dls_plugins = &plugins };
   Agent_vars = &vars;
   g_assert_true ( Dls_data_TRIGGER_lookup ( "test_dls", "request" ) == &request );
   g_assert_null ( Dls_data_TRIGGER_lookup ( "test_dls", "missing" ) );
   _TEST_DLS_REQUEST = &request;
   _TEST_DLS_NEXT = &next;
   _TEST_DLS_OR_OUT = &or_out;
   _TEST_DLS_INPUT = &input;
   _TEST_DLS_GATE = &gate;
   _TEST_DLS_OUTPUT = &output;

   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   run ( &owner );
   g_assert_true ( next.pending );
   g_assert_cmpuint ( di_pulses, ==, 2 );
   g_assert_cmpuint ( output_pulses, ==, 1 );
   next.pending = FALSE;
   or_out.pending = FALSE;

   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   run ( &owner );
   g_assert_true ( next.pending );
   g_assert_true ( or_out.pending );
   g_assert_cmpuint ( di_pulses, ==, 3 );
   g_assert_cmpuint ( output_pulses, ==, 1 );

   run ( &owner );
   g_assert_cmpuint ( di_pulses, ==, 4 );
   run ( &owner );
   g_assert_cmpuint ( di_pulses, ==, 5 );

   gate.etat = TRUE;
   or_out.pending = FALSE;
   run ( &owner );
   g_assert_true ( or_out.pending );
   g_assert_cmpuint ( di_pulses, ==, 6 );
   g_assert_cmpuint ( output_pulses, ==, 2 );
   or_out.pending = FALSE;
   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   run ( &owner );
   g_assert_true ( or_out.pending );
   g_assert_cmpuint ( di_pulses, ==, 8 );
   g_assert_cmpuint ( output_pulses, ==, 2 );

   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   Dls_data_TRIGGER_begin ( &owner );
   g_assert_true ( Dls_data_TRIGGER_get ( &request ) );
   Dls_data_TRIGGER_set_pulse ( &owner, &request );
   Dls_data_TRIGGER_end ( &owner );
   g_assert_false ( Dls_data_TRIGGER_get ( &request ) );
   g_assert_true ( request.pending );
   Dls_data_TRIGGER_begin ( &owner );
   g_assert_true ( Dls_data_TRIGGER_get ( &request ) );
   Dls_data_TRIGGER_end ( &owner );
   return 0;
 }
#endif
