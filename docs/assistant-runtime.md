# Assistant Runtime y auxiliares

LlamaCode tiene un canal estrecho para un asistente siempre disponible. El
runtime no expone `ControlApi` ni invocación reflectiva: sólo recibe texto,
mantiene una cola acotada, deduplica por `id` y publica respuestas/eventos.

## Activación

Desde la aplicación se puede llamar `startAssistantGateway(port, token, lan)`.
Si el token está vacío, LlamaCode reutiliza o genera uno en `SecretStore` bajo
`assistant/gateway`; nunca se imprime ni se incluye en discovery. El bind
predeterminado es `127.0.0.1`. El bind LAN requiere token y debe reservarse
para una red mesh o privada confiable.

Para mantener el perfil activo con la ventana cerrada, habilitá el modo
**Agente en segundo plano** en Configuración → Sistema. Registra `--agent-daemon`
para el inicio de sesión y expone el estado del proceso mediante
`AppController.agentDaemonStatus()`. El modelo y sus integraciones siguen el
perfil configurado; ninguna integración externa se habilita automáticamente.

En Actividad → Responsabilidades se puede autorizar por separado una watchlist
de hasta 10 repositorios públicos de GitHub (`owner/repo`). Cada seis horas,
LlamaCode consulta sólo el endpoint de releases de `api.github.com`; la primera
consulta establece el cursor sin generar avisos y las siguientes detectan cambios
de release. La consulta no usa token GitHub, no descarga ni ejecuta código, y se
detiene con el apagado global, Modo privacidad o la expiración/revocación del
grant. El título, enlace HTTPS y hasta 512 caracteres de notas se guardan como
evidencia; las notas se marcan como contenido externo no confiable. El feed
puede omitir releases intermedias si se publican varias entre sondeos. El análisis
usa el modo read-only ya existente y no decide compatibilidad de modelos con las
GPU del usuario.

También puede activarse al iniciar el ejecutable con:

```text
LLAMACODE_ASSISTANT_TOKEN=<token>
LLAMACODE_ASSISTANT_PORT=8787
LLAMACODE_ASSISTANT_LAN=0
```

## Contrato HTTP

Todos los endpoints requieren `Authorization: Bearer <token>` o `X-Api-Key`.

```text
GET  /health
GET  /v1/assistant/messages
GET  /v1/assistant/messages?include_history=1
GET  /v1/assistant/events?after=<eventId>
POST /v1/assistant/messages
```

El POST acepta `{ "id": "idempotente", "channel": "telegram", "sender":
"...", "text": "..." }`. Los adaptadores de Telegram, Discord, voz u otro
transporte deben traducir su entrada a este contrato y sus respuestas a su
canal. La cola de entrada y hasta 128 mensajes recientes se guardan de forma
atómica en `AppLocalData/assistant-messages.json`. El límite de entrada es 128
pendientes y el cuerpo HTTP está limitado. El GET normal devuelve sólo los
pendientes; `include_history=1` incluye estados y respuestas recientes.

Los estados son `queued`, `running`, `completed`, `failed` y `uncertain`. Un
mensaje aceptado pero aún no iniciado puede continuar cuando el agente local
esté disponible y ocioso. Antes de entregarlo al backend se persiste `running`.
Si el proceso se cierra o el agente se detiene durante ese trabajo, pasa a
`uncertain` y no se reejecuta automáticamente: el resultado debe revisarse
antes de repetirlo. Los eventos de salida se persisten en
`AppLocalData/assistant-events.json`; el cursor `after` evita reenviar eventos
ya confirmados.

Los recorridos locales `proactive-analysis` llevan metadatos permitidos para
responsabilidad, presupuesto de tiempo/tokens y retención; el lease token nunca
se guarda en el mensaje. También conservan una ruta allowlist de rol/dispositivo
solicitado (`proactive_analysis`, `primary_agent` o backend interactivo; CPU,
GPU0, GPU1, split o desconocido), que Actividad muestra con la aclaración de que
el endpoint local no prueba la ubicación física de sus buffers. La cola aplica
el plazo de esa responsabilidad al
análisis y 90 días por defecto al `background-briefing`. Al abrir y cada seis
horas redacta prompt, respuesta, detalle y notificación enlazada cuando vence;
un mensaje vencido que seguía `queued` pasa a `cancelled`, mientras `running`
conserva su contenido hasta terminar. Si una purga no se puede guardar, el store
queda no disponible para nuevos cambios en vez de aceptar escrituras posteriores
como si la redacción se hubiera completado.

Si el store de mensajes no se puede leer, está dañado, supera el tamaño máximo
o usa una versión de esquema desconocida, el runtime informa
`storage_unavailable` y rechaza nuevos mensajes y cambios de estado. Conserva
el archivo para recuperación en vez de reemplazarlo silenciosamente con una
cola vacía. `/health` expone `message_store_ready`; las respuestas de listado
exponen `storage_available`.

La bandeja de actividad permite cancelar mensajes que siguen en cola. Los
estados `failed` y `uncertain` sólo se reencolan después de una confirmación
explícita, porque el intento anterior pudo haber producido un efecto. La app
conserva el mismo ID idempotente y registra el contador de reintentos.

El resumen diario es un mensaje local de origen `background-briefing`, con ID
estable por fecha y deduplicación en el mismo store durable. No está expuesto por
HTTP. El daemon sólo lo encola después de la hora configurada; si el proceso se
reinicia entre el guardado del mensaje y el del día, el ID impide una segunda
copia. El turno fuerza modo Plan y restituye el perfil al terminar. Su respuesta
queda en la bandeja de Actividad; la notificación del sistema no revela el texto.
Adjunta sólo hasta ocho hechos relevantes de la memoria personal y no se encola
mientras Modo privacidad esté activo.

Las tarjetas proactivas se ordenan por un score orientativo basado en valor,
urgencia explícita y confianza heurística del tipo de fuente. Explican la regla
aplicada y declaran que el score no está calibrado con resultados etiquetados;
no altera permisos ni dispara acciones.

## Notificaciones móviles Bark

La integración opcional envía avisos de recordatorios locales y resúmenes diarios
a un servidor Bark configurado por el usuario. Se exige HTTPS, salvo HTTP en
loopback (`localhost`); se envía un `POST /push` con `title`, `body` y
`device_key`, conforme a la [API V2 de Bark Server](https://github.com/Finb/bark-server/blob/master/docs/API_V2.md).
La clave se guarda bajo `notifications/barkDeviceKey` en `SecretStore`; nunca se
guarda en QSettings ni se registra en eventos. Por defecto el push es genérico
(`LlamaCode`, “Tenés una novedad”) para no exponer datos personales. El usuario
puede activar explícitamente el envío del título y el detalle desde Configuración.
La integración está apagada por defecto y no agrega dependencia obligatoria.

## Memoria personal

Los hechos con `scope=personal` se guardan en
`AppLocalData/memory/personal.jsonl`, separados de
`<proyecto>/.llamacode/memory.jsonl`. El agente recibe sólo un bloque acotado de
hechos personales estructurados además de la memoria del proyecto. `forget`
sigue permitiendo borrar o marcar obsoleto por scope. La herramienta `memory`
admite `retention_days` optativo (1–3650) al guardar un hecho. Si no se indica,
el recuerdo no vence; al recuperar o guardar, los hechos vencidos se reemplazan
por tombstones sin texto ni provenance. Los hechos con plazo no se agregan al
`memory.md` legacy, que queda fuera de esta retención. Un barrido local corre al
iniciar y cada seis horas sobre el proyecto activo, proyectos de sesiones
conocidas y memoria personal.

La poda conservadora se encola junto al barrido como `background_maintenance`,
con afinidad CPU, prioridad -100 y un único hilo de prioridad mínima. Se limita
a marcar como obsoletos hechos de bajo valor según edad, confianza y protecciones
de uso/verificación; no llama a un modelo y no agrega hechos. `recallFacts` sólo
lee datos vigentes y ya no hace mantenimiento en el turno interactivo. El job y
su recibo local muestran un estado fijo sin rutas ni texto de memoria. Los
recibos antiguos que guardaban muestras se reemplazan por uno redactado, incluso
si el intervalo diario aún no venció; `forget(delete)` sigue siendo el borrado
físico explícito del JSONL.

## Routing adaptativo de tools

Los perfiles de agente avanzado, máximo, browser y RPA pueden activar
`HarnessSpec.tools.adaptiveRouting`. En el primer turno se seleccionan grupos
semánticos —archivos, búsqueda, código, web, browser, escritorio, correo,
multiagente, skills y plugins— y se mantiene la superficie completa en turnos
posteriores. Una intención ambigua falla abierta, evitando bloquear una tool
válida. El router no depende de nombres de aplicaciones, coordenadas ni layouts.

## Roles y fallbacks

`ModelRoleRegistry` expone roles configurables para `primary_agent`,
`proactive_analysis`, `fast_agent`, `planner`, `verifier`, `embedding`,
`reranker`, `stt`, `tts` y `vision`. Cada rol guarda modelo preferido, fallback, endpoint, clase de cola,
recurso, prioridad, concurrencia, afinidad (`auto/cpu/gpu0/gpu1/split`) y el
margen mínimo de VRAM libre en `AppLocalData/model_roles.json`.
`enqueueModelRoleJob()` usa esa ficha para alimentar el scheduler auxiliar sin
interrumpir el turno interactivo. La ejecución del worker sigue siendo
explícita y observable en `auxiliaryScheduler.jobs`.
`auto` conserva CPU. Para una afinidad GPU, el worker requiere telemetría
NVIDIA recibida en los últimos 15 segundos y los límites configurados por rol
(2.048 MiB libres, 95% de uso y 85 °C por defecto, para cada GPU de `split`);
si falta cualquiera, el prompt no se envía. Una insuficiencia conocida se rechaza antes de encolar; si el margen cae
entre la aceptación y el claim, el trabajo queda queued hasta una nueva muestra
compatible o su cancelación. La afinidad sigue
siendo declarativa: el servidor HTTP loopback puede ejecutarse en otro proceso,
no confirma su GPU real y no entrega el consumo VRAM que requiere cada modelo o
contexto.
