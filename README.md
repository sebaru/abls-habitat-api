# Abls-Habitat Project

Abls-Habitat is my own project to do home automation. it presents:

* one or more [Agents](https://github.com/sebaru/abls-habitat-agent), in house, to interact with sensors and outputs
* one [API](https://github.com/sebaru/abls-habitat-api) on SaaS, main process of project, to handle all of agents
* one [Console](https://github.com/sebaru/abls-habitat-console) to configure each element and develop [D.L.S module](https://docs.abls-habitat.fr/)
* one [Home](https://github/com/sebaru/abls-habitat-home) frontend for all users

This software is Work In Progress. It is a complete refund of all-in-one Watchdog Project.
I'm developing on my sparse-time, not so easy with little kid :-).

All detailed documentations [are here](https://docs.abls-habitat.fr)
Have a good day, Sebaru.

# What is Abls-Habitat API

This is the main API for working with [Abls-Habitat Console](https://github.com/sebaru/abls-habitat-console), [Abls-Habitat HOME](https://github.com/sebaru/abls-habitat-Home),
and [Abls-Habitat Agent](https://github.com/sebaru/abls-habitat-agent).

Main Goal is to separate things in my legacy Watchdog project and be able to simplify each components.

Maybe one of you may help if interested.

## Agent creation and configuration

For `modbus`, `phidget`, `gpiod`, `shelly`, `sms`, `audio`, `assistant`, `meteo`, `ups`,
`teleinfoedf` and `imsg`, `POST /<class>/add` creates an agent and its associated
DLS plugin. Agent identifiers must be unique across the `agents` view; an
existing agent or plugin returns HTTP 409. Both database records are created
in one transaction. Compilation is queued after commit; if queuing fails, the
API returns HTTP 500 and the agent and plugin remain present.

`POST /<class>/set` only updates an existing agent, returning HTTP 404 when it
does not exist. It does not create, update or recompile the associated plugin.
The destination server must exist. After a successful commit, a server change
publishes `AGENT/<old-server>/STOP/<agent>` followed by
`AGENT/<new-server>/RESTART/<agent>` using the respective configurations.
Without a server change, only `RESTART` is published. No command is sent after
a rollback or an uncertain commit. If MQTT rejects a publication locally,
HTTP 500 reports that the configuration remains saved; a rejected `STOP`
prevents the subsequent `RESTART`. Publication order does not acknowledge
that the old process has actually stopped.
Deploy the updated API and console together: creation through `/set` is no
longer supported.
Deploy the `Agent_assistant` DLS package from STATIC alongside the API.
The assistant agent does not yet execute commands.

## DLS package list

`GET /dls/package/list` includes a numeric `nombre_dls` for each package: the
number of DLS plugins associated with that package, including zero. The list
is read without cache so the counts reflect plugin changes immediately.

## DLS compilation pool

`dls_compil_pool_thread_nbr` configures the number of workers shared by all
`POST /dls/compil_all` requests. It must be a positive integer and defaults to
the number of logical processors. The pool uses an unlimited task queue.
Single-plugin and rename-triggered compilations do not use this pool. The same
plugin can be compiled concurrently through these paths and the shared pool;
each compilation reads its own source. Database writes, including saving the
source and result and cleaning up mnemonics and motifs, remain shared between
concurrent compilations and are not isolated.

`POST /dls/compil_all` returns once the selected plugins have been queued, not
when their compilations have finished. The existing access-level and optional
`dls_package_id` filters are preserved. If submitting a task fails, the request
returns HTTP 500, but tasks already queued may still run. Compilation results
are logged for each plugin. `GET /status` exposes `dls_compil_pool_thread_nbr`,
`dls_compil_pool_queued`, and `dls_compil_pool_busy`. It requires an authenticated
user with access level 6 or higher in the domain identified by the
`X-ABLS-DOMAIN` header. Use `GET /ping` for unauthenticated health checks.
On shutdown the API waits for queued and running pool tasks before disconnecting
MQTT and the domains.

## DLS compilation dry run

`POST /dls/compil` accepts `"dry_run": true` to parse a source without saving it
or updating compilation metadata, mnemonics, parameters, mappings, or motifs.
The response contains the usual syntax diagnostics and `"dry_run": true`.
When `sourcecode` is supplied, that draft is checked even if the plugin uses a
package. The dry run does not commit to Git or send reload/remap messages; it
still reads the plugin configuration, parameters, and dictionary entries
needed for validation. Omitting `dry_run` preserves the normal compilation
behavior.

## DLS ABI 6

The `_BUS` DLS class and its runtime function have been removed. Deploy the API
and DLS agent, including its installed plugin header, together. Plugins built
for ABI 5 must be regenerated and rebuilt before they can run with ABI 6.

## DLS triggers

Declare a trigger with `#define REQUEST <-> _TRIGGER;`. A true action condition
requests an impulse on each run, including while it remains true. Requests
before the owner's next run are combined; only another module can request
the trigger, and the owner alone can read it as a condition, without a `/` prefix.
Pending impulses are not saved across reloads or restarts. Deploy the matching API
and DLS agent ABI together.

In a `switch`, DI pulse actions are requested on every run in which their
branch is selected.

### Text commands on triggers

Declare `#define REQUEST <-> _TRIGGER(map_sms="POMPE ON");`.
Schema version 139 adds nullable `mnemos_TRIGGER.map_sms`
(64 characters, `NULL` by default).
Compilation stores an uppercase, trimmed command and sets it to `NULL`
when the option is removed; a dry run never changes it.
`POST /run/trigger/search_txt` takes `{"texte":"POMPE ON"}` and returns
`nbr_results` and `results` containing `tech_id`, `acronyme`, `libelle` and
`map_sms`. Exact matches take priority over literal substring matches.
Empty or overlong text is rejected. SMS/IMSG execute only a unique result,
using non-retained local MQTT `SET_TRIGGER/<tech_id>/<acronyme>` with
`from_agent_tech_id`. The DLS runtime rejects the six read-only SYS frequency
triggers. `GET /trigger/list` lists commands visible to the authenticated
console user; edit commands through DLS sources or packages.

Deploy the API, shared agent library and DLS runtime first, migrate the
authoritative custom sources and local packages, compile/reload the plugins,
then update SMS/IMSG and the console. The old mapping search endpoint and
DI text mapping generation remain available during migration. Do not delete
`_COMMAND_TEXT` mappings until all existing commands have been accounted for;
unassigned mappings are not automatically activated. Ozoir's local volet
package uses LOCK/UNLOCK, unlike the shared STATIC AUTO/MANU variant.

## DLS execution status

`dls.running_status` is a `VARCHAR(128)` immediately after `enable`, defaulting
to `never started`. Agents report it on `<domain_uuid>/DLS_STATUS/<tech_id>`
with `retain=false`: `Running` when enabled and mapped (possibly before
initialization), `Not mapped` when enabled but missing aliases, `Not running`
when disabled, `unloaded` after clean unloading (including agent shutdown), or
a load-error diagnostic.
Missing fields leave the stored status unchanged; empty, non-string or
overlong values are rejected and logged.

`GET /dls/list` includes this last-reported value. After a successful write,
the API publishes `{tech_id, running_status}` without retain on
`<domain_uuid>/browsers/DLS/STATUS` for live console updates.
This is not a heartbeat: an agent or network failure can leave an old status
in the database. No replay is guaranteed after an agent/API connection loss.
Clear any old retained `DLS_STATUS/<tech_id>` messages once during deployment.

## DLS bit renaming

`POST /dls/rename/bit` requires access level 6 and access to the owning module
but not to dependent modules; references are updated in all DLS sources,
regardless of their access level. The bit and its class are looked up in the
dictionary. Bits of class `VISUEL` and bits belonging to packages are rejected;
generated click bits of other classes are not excluded. The target must not
already occur in the dictionary. Parameters, mappings and dashboard mappings
are not checked for target collisions. Existing source replacement is textual,
and the checks and writes are not atomic; precise replacement and concurrency
coordination remain future work.

## Synoptic deletion

`DELETE /syn/delete` takes `syn_id`. Direct child synoptics, DLS modules,
dashboards and camera associations are moved to the deleted synoptic's parent.
Child subtrees are preserved irrespective of access level. The reassignment and
deletion run in one transaction; camera associations already present on the
parent are not duplicated. If the commit fails, its outcome may be unknown.
The assistant asks for confirmation before sending the deletion command. The
operation uses the current parent and associations when the command executes.

Editing a synoptic with `POST /syn/set` is transactional: the target and parent
must be accessible, cycles and inaccessible subtrees cannot be moved, and
multiple fields are updated together. Existing page identifiers cannot be reused.
The assistant asks for confirmation before sending the modification command.

For transactional database access, `DB_Transaction_Read` uses the same JSON
object or named-array result format as `DB_Read`, without using the cache.
`DB_Transaction_Read` and `DB_Transaction_Write` both use the slot reserved by
`DB_Transaction_begin` until `DB_Transaction_end` releases it. Writes do not
invalidate the domain cache automatically.

## IA assistant

`POST /assistant/chat` (access level 6) is the single IA assistant endpoint. It
takes `{"context": {"type": ...}, "message": ..., "history": [...]}` and streams the
configured provider's answer as Server-Sent Events (`delta`, `done`, `error`, plus
`: ping` comments). Errors raised before the first event are plain JSON. With
Ollama, only one generation runs at a time; other requests get 429.

`GET /assistant/status` (access level 6) returns the effective provider for the
domain as `{"ia_provider", "ia_model", "ia_configured"}`, with the default model
applied when none is configured. `ia_configured` is false when Mistral is
selected without an API key. The console uses it to show which provider and
model will receive assistant requests.

The context depends on the console page the assistant was opened from:

| `context.type` | Extra fields | Data sent to the model | Allowed results |
|---|---|---|---|
| `dls_editor` | `tech_id`, `sourcecode`, `errorlog` (optional) | the module's current draft, recent compile errors, accessible synoptic pages (up to 200) | full source, DLS actions on this module only |
| `dls_list` | none | DLS modules accessible to the user (up to 400, with page and enable state), accessible synoptic pages (up to 200) | DLS actions on any listed module |
| `agent_list` | none | agent identifiers, classes, descriptions, servers, enable state and last known heartbeat (up to 400) | agent actions and open creation form |
| `agent_detail` | `agent_tech_id` | the same inventory fields for the open agent | actions on this agent only |
| `syn_list` | none | identifiers, parent identifiers, pages and labels of accessible synoptics (up to 200) | open creation form, synoptic edits and deletion |
| `general` | none | none | text only |

An unknown or missing type gives 400. A `dls_editor` module that does not exist or
whose synoptic is above the user's level gives 404.

The final `done` event always carries `reply`, `sourcecode` and `action`:

- `sourcecode` is the last `` ```dls-source `` block. Failing that, the largest
  fenced block in any language is taken as a full source only if it is at least
  half the length of the current draft, so a short snippet quoted in an explanation
  is never proposed. Fences may be indented or in upper case. The extracted block is
  removed from `reply`.
- `action` is `null` when the model proposes nothing. Otherwise it is a validated
  action, completed from the database. Actions are declared in the `IA_ACTIONS`
  table in `ia_actions.c`, which also describes the allowed actions to the model:

  | `action` | Proposal | Returned fields | Endpoint called by the console |
  |---|---|---|---|
  | `dls_rename` | `old_tech_id`, `new_tech_id` | `old_tech_id`, `new_tech_id`, `shortname`, `name` | `POST /dls/rename` |
  | `dls_enable` | `tech_id`, `enable` (JSON boolean) | `tech_id`, `shortname`, `name`, `enable` | `POST /dls/enable` |
  | `dls_restart` | `tech_id` | `tech_id`, `shortname`, `name` | `POST /dls/restart` |
  | `dls_set` | `tech_id`, at least one of `shortname`, `name`, `page` | `dls_id`, `tech_id`, `package`, `syn_id`, `page`, `shortname`, `name`, plus `old_page`, `old_shortname`, `old_name` | `POST /dls/set` (recompiles the module) |
  | `agent_restart`, `agent_start`, `agent_stop`, `agent_test` | `agent_tech_id` | agent identity, class and server | `POST /agent/restart`, `/agent/start`, `/agent/stop`, `/agent/test` |
  | `agent_enable`, `agent_log_level` | `agent_tech_id`, boolean `enable` or integer `log_level` (0–7) | agent identity, class, server and requested value | `POST /agent/enable`, `/agent/log_level` |
  | `agent_delete` | `agent_tech_id` | identity, class, server and dependency counts | `DELETE /agent/delete` |
  | `agent_create` | `agent_tech_id`, `classe`, optional `server_tech_id` | validated identifier, class and server | opens the existing creation form; no API call until the user submits it |
  | `syn_create` | `parent_id`, `libelle`, `page` | accessible `parent_id`, `parent_page`, validated `libelle` and unique `page` | opens the existing creation form; submission calls `POST /syn/set` |
  | `syn_set` | `syn_id`, at least one of `libelle`, `new_page`, `parent_id` | current identity and requested changes | `POST /syn/set` |
  | `syn_delete` | `syn_id` | identity and parent | `DELETE /syn/delete` |

- A proposal that cannot be applied gives `action: null` plus `action_error`.
  This covers an action unknown or not allowed on the page, an invalid tech_id,
  another module than the open one, a module that is missing or inaccessible, and
  the per-action checks: renaming `SYS` or to an existing tech_id, disabling `SYS`,
  a module already in the requested state, a `dls_set` that changes nothing, empty
  or too long values, or a page that is unknown or above the user's level.

The model never executes anything. The console shows the source as a draft in the
editor, and asks for confirmation before calling the regular endpoint, which
checks permissions again.
Synoptics can be created empty, without any DLS module. Creation proposals require
an accessible parent, a nonempty label (up to 128 characters), and a unique page
of 1–32 ASCII letters, digits or underscores. The console prefills the existing
form; the user reviews the page, access level and other settings before submitting.
No synoptic or DLS is created merely by proposing or opening the form. From the
general context, the assistant directs synoptic requests to the synoptic list.
Synoptic deletion requires typing its page and warns that directly attached
items will be reattached to the current parent. Reordering synoptics is not
available through the assistant.

Agent commands are asynchronous: an HTTP success means the request was sent,
not that the agent reached the desired state. Deletion requires typing the agent
identifier and rechecks the class, server, dependency counts and access to the
associated DLS before execution. Servers and DLS agents cannot be deleted from
the assistant. Mappings and references may remain after deletion. Creation
requires the user to verify the server and complete the form. Do not enter
passwords, tokens or other secrets in assistant messages; enter them only in
the creation form. Agent context queries do not include configuration secrets.

### Internal modules

The assistant remains part of the API executable, with unchanged HTTP and SSE
contracts. Its implementation is split by responsibility:

| Module | Responsibility |
|---|---|
| `ia.c` | HTTP handlers, request validation, Ollama reservation, audit, source extraction and final response |
| `ia_context.c` | Accessible domain data, page-specific prompts and allowed result capabilities |
| `ia_actions.c` | Single action catalogue, action prompts, proposal extraction and database validation; no action execution |
| `ia_provider.c` | Provider configuration, OpenAI-compatible request bodies, HTTP transport, streamed deltas and provider errors |
| `ia_stream.c` | Opaque client SSE stream, reference counting, pings, disconnect/shutdown cancellation and JSON-to-SSE state |

`Include/Ia_internal.h` contains only the shared internal contracts. The existing
public handler and model-validation declarations are unchanged. Helpers used by
one module remain private.

Provider completion calls back into the orchestration synchronously, before
`IA_CHAT_stream` returns; the callback's text and user data are borrowed. Only
the orchestration interprets the full answer as DLS source or a business action.
The provider reads no business tables.

`IA_stream_new` retains the client message. The producer calls `IA_stream_close`
after its final event or error; queued flushes and the ping timer retain their
own references until their callbacks finish. The stream's cancellable is
borrowed and must not be used after closing the producer. Context-owned fields
are released through `IA_context_clear`, including after preparation failure.

The console still confirms changes and calls the usual business endpoints.
Adding an action means updating `IA_ACTIONS` and its validator in `ia_actions.c`,
then the matching console renderer; it does not require changing the transport.

`POST /dls/add` creates a plugin; `POST /dls/set` requires `dls_id` and only edits an existing plugin.
`POST /dls/rename`, `POST /dls/enable` and `POST /dls/restart` return 404 when the
module does not exist, and 403 when its synoptic's access level is higher than the
user's. `POST /dls/enable` also returns 400 when `enable` is not a boolean and 403
when disabling `SYS`. When editing a module, `POST /dls/set` returns 403 for a
module or target synoptic above the user's level, and 404 for an unknown synoptic.

## Log facilities

`GET /log/facility/list` lists the domain's facility catalogue. It requires
domain access level 6 and returns `log_facilities`, sorted by name, with
`log_facility_id` (integer) and `log_facility` (string), plus
`nbr_log_facilities`. The catalogue covers the workspace's API, agents and
libraries; the legacy `SRC` project is excluded. Existing catalogue entries
and identifiers are preserved when adding missing facilities.

Schema version 124 clears all rows in `agent_log_facilities` and renames its
`log_facility` column to `log_facility_id`, an integer foreign key referencing
`log_facilities.log_facility_id`. The table name `log_facilities` is unchanged.
Existing per-facility debug selections must be configured again after the
migration; agent log levels are unchanged.

`POST /run/agent/config` continues to return facility names as
`log_facilities: [{"log_facility": "http"}]`, or an empty array when none are
selected. Running agents apply updated selections on their next configuration
load. No agent-side protocol change is required.

## Legacy register voice mappings

Domain schema version 130 permanently drops `map_question_vocale` and
`map_reponse_vocale` from `mnemos_REGISTRE`. There is no data export or reverse
migration. These keys are no longer returned by `GET /mnemos/list?classe=R`,
`GET /dls/monitor?classe=REGISTRE`, or `GET /run/dls/load`. The other register
fields, Whisper transcription, and `_COMMAND_TEXT` mappings are unchanged.

## Watchdog rising-edge memory

Domain schema version 131 adds `etat` to `mnemos_WATCHDOG`. DLS agents send it
with `restant` in `POST /run/mnemos/save`, and `GET /run/dls/load` returns it so
the rising-edge memory survives plugin reloads and agent restarts. Agents that
omit `etat` save it as `false`.
