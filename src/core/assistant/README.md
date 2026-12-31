# Assistant Runtime

`AssistantRuntime` is the narrow, authenticated channel for an always-on
LlamaCode agent. It intentionally does not expose `ControlApi`: clients can
submit messages, inspect queued messages/events and receive idempotent replies,
but cannot invoke arbitrary `AppController` methods.

The HTTP listener is loopback by default. Binding it to a mesh interface is an
explicit deployment choice and still requires the bearer token. Telegram,
Discord or another transport can be implemented as an adapter that translates
its inbound/outbound messages to this contract.

When the listener is enabled, `POST /v1/proactive/events` optionally accepts a
bounded event envelope using the same bearer token. The request is capped at
16 KiB, accepts only the responsibility/source/scope/dedupe/kind/action/evidence
fields, and allows only `read_only` or `local_analysis`. The proactive ledger
still checks its global/privacy switches, active responsibility, freshness,
exact enabled source grant and deduplication before persisting an event. The
endpoint cannot invoke tools or request a write. The ledger sanitizes the
evidence and applies the responsibility's retention and storage limits.

Example request body (account/resource values must match the exact grant; empty
scope values are explicit):

```json
{
  "responsibilityId": "resp-...",
  "sourceId": "local-reminders",
  "accountId": "local",
  "resourceId": "",
  "dedupeKey": "provider-event-123",
  "sourceVersion": "1",
  "kind": "local.reminder_due",
  "actionClass": "local_analysis",
  "evidence": {"title": "Review item", "summary": "A bounded source event"}
}
```

## Safe recovery of proactive analysis

Before queueing a proactive analysis, `AppController` writes a small checkpoint
to the ledger with the job, responsibility, event and action class. It links a
plan stage only when exactly one stage is in progress, and stores that stage ID
and plan version without copying the user's checkpoint note. Dispatch and saved
result phases update the same record under the current lease token.

If the process exits during a `read_only` or `local_analysis` job, the
coordinator requeues it at most twice only when the checkpoint schema, IDs,
action class and replay-safe phase all match. The worker reuses the stable
message ID; an already saved result closes the ledger job without sending its
notifications again. Missing or mismatched checkpoints, a saved-result phase,
an existing failure/cancellation, or exhausted attempts remain uncertain for
review. This recovery is limited to the built-in analysis prompt with tools
disabled; it does not resume arbitrary agent tasks or advance a plan stage.

## Acciones con aprobación

Un análisis puede terminar con una línea `Acción propuesta: recordatorio | fecha y
hora | título`. `ProactiveActions` la quita de la respuesta y la valida; lo que no se
entiende se descarta. `ProactiveCoordinator` guarda una propuesta por trabajo y la
tarjeta ofrece Aprobar, Editar y Rechazar (o crear una a mano). Hoy la única acción
es un recordatorio local.

- La aprobación queda atada al SHA-256 de herramienta + argumentos mostrados, vence a
  las 24 h o a la hora del recordatorio, y sirve una sola vez.
- `claimAction` es el único camino a la ejecución: recalcula el hash sobre lo que se va
  a ejecutar. Editar, pausar, apagar o revocar invalida la aprobación anterior.
- `AppController` ejecuta con una clave estable por propuesta. Si se corta a la mitad,
  `reconcileProactiveActions` mira si el recordatorio existe: no lo crea de nuevo.

## Borradores (subagente por responsabilidad)

"Preparar borrador" en un aviso ya analizado lanza `ProactiveDraftRunner`: un
subagente redacta `borrador.md` en una carpeta propia y otro, de sólo lectura, lo
contrasta con el evento. Sólo tienen lectura y escritura de archivos en esa carpeta:
ni shell, ni red, ni correo, ni escritorio. El tiempo y los tokens de la
responsabilidad valen para los dos. Pausar, revocar, apagar o activar privacidad lo
corta en el acto. El resultado es un archivo para que el usuario lo lea.
