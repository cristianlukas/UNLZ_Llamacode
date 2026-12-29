# INGI-Charla: agente personal proactivo

## Estado

La implementación combina servicios que ya existían en LlamaCode con una
integración explícita de trabajo persistente, residencia del agente, actividad,
resumen diario y notificaciones móviles optativas. No requiere un supervisor,
scheduler ni runtime externos. Los servicios Google y Bark son opt-in; el perfil
del agente puede ser local o remoto según la selección del usuario.

Los recordatorios locales también se registran como compromisos: guardan fecha,
nota y origen informado, con estado `active`, `completed` o `dismissed`. El origen
se etiqueta como declarado y no verificado independientemente; los registros
anteriores al campo conservan el indicador `not_recorded`. Completar o descartar
cancela una notificación todavía pendiente y usa el gate de aprobación de
escritura. La entrega de una notificación no completa por sí sola el compromiso.

El interruptor proactivo global también gobierna los briefings automáticos en
segundo plano y el digest de Charla: al apagarlo o activar Modo privacidad, se
detienen sus timers, se cancelan las solicitudes pendientes y un briefing activo
se cancela como `uncertain`. El digest de Charla vuelve a validar el gate justo
antes de despacharse. Los recordatorios locales creados por la persona mantienen
su entrega independiente.

La iteración de ledger agrega responsabilidades versionadas, permisos exactos
por fuente, eventos deduplicados, decisiones auditables y jobs con leases. Los
adaptadores habilitables por responsabilidad incluyen recordatorios locales,
Gmail Inbox no leído, Calendar `primary` y hasta 20 vencimientos por ciclo de la
lista predeterminada de Google Tasks. Las lecturas de Google corren en un worker CPU
cada cinco minutos; Gmail establece la línea base con hasta ocho mensajes de Inbox
no leídos de los últimos siete días y luego consulta cambios incrementales por
cursor (hasta cinco páginas por ciclo). Sólo pide metadata y snippet limitado,
deduplica IDs repetidos, reanuda desde el último registro completo si quedan más
páginas y reconstruye la línea base si el cursor venció; nunca pide ni procesa
el cuerpo. Cada autorización queda ligada al
   identificador de la conexión Google actual y al recurso exacto. La frescura y el
   último error normalizado se guardan en SQLite y se muestran junto a la fuente.
También se puede autorizar una revisión diaria o cron de cinco campos en la
zona horaria IANA de la responsabilidad; si no se especifica, se usa la zona del
sistema. El temporizador revisa los cinco minutos recientes, deduplica por
instante UTC y distingue los minutos repetidos durante el cambio DST de otoño.
La UI puede crear un trigger diario y uno cron en la misma responsabilidad; no
recupera omisiones largas de cron. En modo `bounded`, el análisis pasa por la cola durable del
asistente, sin schemas de tools y con rechazo runtime de cualquier tool call
inesperada.
Esta iteración no completa las 87 funciones del programa; el inventario por ID,
los gates pendientes y el estado real están en
[`ingicharla-87-audit-plan.md`](ingicharla-87-audit-plan.md).

Cada responsabilidad puede retener los detalles de su ledger por 30, 90 o 365
días. Al iniciar y cada seis horas, INGI descarta trabajos viejos que seguían en
espera y redacta la evidencia, checkpoints, detalles y payloads de entregas de
trabajos cerrados o `uncertain`; la ejecución `running` conserva sus datos hasta terminar. Se
mantienen el estado mínimo y hashes de deduplicación. `MemoryStore` admite
`retention_days` opcional por recuerdo y redacta al guardar/recuperar. Un barrido
CPU al iniciar y cada seis horas recorre el proyecto activo, los directorios de
proyectos presentes en sesiones conocidas de agente/chat y la memoria personal,
sin cargar ni inspeccionar los repositorios. El plazo de la responsabilidad aún
no se propaga a cada hecho. La cola de
`AssistantRuntime` aplica el plazo
de la responsabilidad a `proactive-analysis` y 90 días por defecto a
`background-briefing`; redacta también la notificación enlazada, cancela mensajes
vencidos que seguían en cola y preserva los que están `running`.

Las respuestas de trabajos `proactive-analysis` y `background-briefing` usan un
límite de notificación móvil: por defecto, hasta seis entregas en 24 horas y al
menos quince minutos entre ellas. Se ajusta en Configuración cuando el agente
en segundo plano está activo; el máximo admite 0–100 y la pausa 0–1440 minutos.
Si el gate limita un aviso, el texto y la respuesta siguen persistidos en
Actividad, con el motivo de supresión en el mensaje. Bark y la voz del resumen
respetan ese mismo gate. Se guardan timestamps y un contador, no contenido. Los
recordatorios locales siguen su propia deduplicación. La franja de silencio
global usa la hora local, queda apagada por defecto y sólo suprime la entrega;
el resultado permanece en Actividad. Configuración también permite silenciar
por separado avisos de análisis y del resumen diario. Esas preferencias sólo
controlan la notificación, no la generación ni la retención local del resultado.
Además de la franja global, análisis y resumen diario admiten horarios silenciosos
locales independientes, apagados por defecto. La voz TTS del resumen tiene su propia
franja horaria local, también desactivada por defecto: silencia sólo la voz y deja
que el aviso y el resultado sigan sus políticas independientes. Si la hora guardada
no es válida, el anuncio de voz falla cerrado. Todavía no se aprenden preferencias
a partir de rechazos ni hay evaluación de fatiga observada. En tarjetas completadas
se puede guardar una valoración útil/no útil. El ledger conserva sólo esa categoría,
la liga al trabajo y la borra al vencer la retención de la responsabilidad; no altera
automáticamente la frecuencia, permisos ni fuentes activas.

Cada responsabilidad persiste permisos independientes para Actividad, push Bark
y voz. Actividad está habilitada por defecto; Bark y voz requieren opt-in por
responsabilidad y además su configuración global activa. Antes de guardar la
respuesta se vuelve a leer el grant vigente, el estado/modo de la responsabilidad,
la expiración, el interruptor global y Modo privacidad. Una revocación durante la
inferencia puede conservar el resultado, pero no habilita una entrega posterior.
El límite de frecuencia, los silencios globales y por categoría se evalúan antes
de los canales externos. Bark sólo usa contenido si también está activada su
preferencia global para incluirlo; la voz no abre el micrófono y no interrumpe
Charla activa. Push y voz están desactivados por defecto en cada responsabilidad.

## Mapa de los siete módulos

| Módulo del programa | Componentes que lo cubren | Comportamiento integrado |
|---|---|---|
| Motor proactivo 24/7 | `AgentDaemonRegistration`, `TaskScheduler`, `TriggerManager`, `AssistantRuntime`, `ProactiveCoordinator`, `LocalReminderScheduler`, `CronSchedule` | Inicio opcional con la sesión, heartbeat y lock; cola HTTP autenticada; eventos de recordatorio, revisión diaria o cron con zona IANA y lease. La UI admite un trigger diario y hasta ocho horarios cron por responsabilidad, cada uno con grant propio y ventana de catch-up; cada análisis tiene límites de tiempo y tokens de salida, el ledger acepta un tope de contenido y el trabajo pasa a incierto si vence. La política de edad de otros eventos y tareas largas sigue pendiente. |
| Memoria e inteligencia personal | `MemoryStore`, `GraphStore`, `AgentRunStore`, `TaskStore`, `LocalReminderStore`, `ProactiveCoordinator`, `AuxiliaryInferenceWorker` | Memoria personal separada por scope, objetivos versionados y avance básico, corridas y Tasks persistentes. Los compromisos locales guardan fecha, estado, nota y origen declarado; completar/descartar conserva la fecha de cierre y cancela una entrega aún pendiente. El resumen diario agrega hasta ocho hechos personales relevantes. Al dejar una sesión, la consolidación opcional pasa por el rol local `memory_consolidation` de CPU y prioridad -100; valida citas literales o cobertura heurística del repo, y privacidad cancela/descarta el job. No hay todavía agrupación semántica entre episodios ni evaluación longitudinal. |
| Conciencia contextual | `ProactiveDigest`, `ProactiveGoogleSources`, `ProactiveTechnicalSources`, `LocalReminderStore`, `TriggerManager`, búsqueda web y herramientas de calendario/correo | Inbox no leído, Calendar primary y vencimientos de Tasks `@default`, con permisos opt-in y frescura visible; conflictos deterministas con hasta tres opciones tentativas comprobadas contra el calendario consultado, presentadas en UTC y sin aplicar cambios; vencimientos locales; watchlist opt-in de hasta 10 repositorios GitHub por responsabilidad, consultada cada seis horas para detectar releases públicas nuevas. El primer sondeo fija una línea base; después sólo crea eventos read-only cuando cambia la release. No descarga ni ejecuta código. |
| Ejecución autónoma | `LlamaAgentBackend`, `SubAgentRunner`, `TaskStore`, browser y MCP | Trabajo largo con progreso y límites, subagentes aislados, Tasks y automatizaciones; las acciones de escritura conservan las aprobaciones existentes. |
| Interfaz y comunicación | Charla, `AgentPage`, bandeja del sistema, `BarkPushClient` | Voz mientras Charla está activa; lectura TTS opcional del resumen diario sin micrófono y con horario silencioso separado; panel persistente de actividad con estados, valoración útil/no útil, cancelar y reintentar; cada responsabilidad autoriza Actividad, push Bark y voz por separado, sujetos al opt-in global. El push oculta el contenido por defecto. |
| Seguridad y permisos | `AgentToolRunner`, perfiles/harness, `SecretStore`, `ProactiveCoordinator`, API local con bearer token | Grants exactos por responsabilidad, modos off/observe/propose/bounded, apagado proactivo, privacidad, retención del ledger y trabajo incierto al cancelar. Las approvals durables todavía no son la fuente de verdad del gate de cada herramienta. |
| Evaluación y optimización | suite Qt Test, harness/benchmarks, hardware diagnostics y `ServerBenchmarkMetrics` | Regresiones de cola/reinicio, permisos, horario, push simulado y QML; calidad y recursos se comparan con los harnesses ya existentes. |

## Topología de cómputo para esta estación

El Ryzen 9 9950X3D y las dos RTX 3090 permiten tratar CPU, GPU0 y GPU1 como recursos complementarios. INGI-Charla debe asignar cada carga por tipo y presupuesto, sin mandar todo a la GPU:

| Recurso | Uso preferente |
|---|---|
| CPU | Orquestación residente, cola durable, scheduler, triggers, memoria/índice, preparación de contexto y tareas ligeras de fondo; también puede ejecutar voz o inferencia local pequeña si libera GPU. |
| GPU0 | Modelo conversacional principal y sensible a latencia, sujeto al perfil activo y al presupuesto real de VRAM. |
| GPU1 | Visión, TTS, subagentes o modelos auxiliares independientes cuando haya VRAM suficiente. |

El planificador debe considerar VRAM por dispositivo, utilización, temperatura, potencia, prioridad y latencia; evitar sobreasignar ambas GPU y permitir afinidad configurable basada en la topología detectada, sin asumir que el índice CUDA es una identidad permanente. También debe poder distribuir un modelo entre GPU0 y GPU1 si eso rinde mejor que ejecutar modelos independientes. CPU es una ruta de cómputo de primera clase, no sólo un fallback. A largo plazo, conviene mantener scheduling y memoria en CPU y cargar modelos cuando haya trabajo, según el perfil energético.

La alta de una responsabilidad permite elegir `auto`, CPU, GPU0, GPU1 o split. El runtime identifica la ubicación del modelo del servidor activo desde argumentos, buffers CUDA, `CUDA_VISIBLE_DEVICES` y el inventario NVIDIA; sólo reclama trabajos con afinidad explícita compatible. Si no puede identificarla, los trabajos explícitos esperan y `auto` sigue habilitado. Esta afinidad no inicia otro servidor, cambia perfiles ni reserva recursos. La asignación concurrente por presupuesto requiere validar latencia, VRAM y estabilidad en CPU y ambas GPU.

El catálogo de roles de modelo guarda modelo, endpoint y `preferredDevice`. En **Configuración → Chat → Distribución de inferencia local** se puede definir el modelo y endpoint local de cada uno de los once roles y asignarlo a `auto`, CPU, GPU0, GPU1 o split; queda persistido en `model_roles.json`. `memory_consolidation` es CPU y prioridad -100 por defecto; el usuario configura el modelo y endpoint loopback y debe ejecutar ese endpoint físicamente en CPU. Al despachar, el worker sólo admite una IP HTTP loopback literal y elimina proxy/redirects. El cuadro muestra la última telemetría GPU publicada por Monitor (VRAM libre, uso y temperatura), sólo como dato de diagnóstico: no estima los requisitos del modelo ni bloquea una selección por capacidad. `auto` se resuelve conservadoramente a CPU; GPU0, GPU1 y `split` exigen afinidad explícita. `AuxiliaryJobScheduler::claimNextOnDevices` conserva prioridad y exclusión lógica (split ocupa ambas GPU); `AuxiliaryInferenceWorker` consume sólo jobs de su clase, cancela solicitudes en vuelo y limita cola a 32, prompts a 64 KiB y respuestas a 1 MiB, sin copiar prompts a la cola visible. La afinidad debe coincidir con el servidor ya iniciado en ese endpoint: el destino no verifica la ubicación de sus buffers, no mueve ni relanza modelos, y no evita concurrencia externa. El planificador aún no aplica presupuesto VRAM/utilización/temperatura; la telemetría es informativa. La asignación automática basada en capacidad requiere telemetría fresca y presupuesto de memoria por modelo.

INGI prefiere el rol separado `proactive_analysis`, configurable para CPU, GPU0, GPU1 o split. `auto` usa CPU de forma conservadora; la inferencia en GPU requiere telemetría NVIDIA reciente y respeta los límites configurados del rol. Si el rol proactivo no está listo, se conserva la ruta legacy por `primary_agent`; si ningún rol local está listo, puede usar el backend LlamaAgent existente. El mensaje durable registra el rol y la afinidad solicitada como valores allowlist; Actividad los presenta sin afirmar que el endpoint respete el dispositivo indicado. El presupuesto de salida llega a `max_tokens`; INGI mantiene heartbeat, plazo, Modo privacidad y estado incierto. Si la afinidad cambia antes del envío, se cancela el mensaje sin redirigirlo a otro dispositivo. La respuesta sólo completa el lease después de persistirse en `AssistantRuntime`. La ruta local sigue siendo de sólo lectura y no habilita tools.

El worker local espera mientras el backend conversacional tiene un turno activo. Ambos comparten la propiedad de las señales de fin/error del agente, así que INGI prioriza atribución correcta sobre concurrencia simultánea; la afinidad CPU/GPU sigue determinando dónde se procesa cada turno.

Actividad → Responsabilidades incluye tarjetas recientes que unen el ledger con la respuesta de `AssistantRuntime` por ID de job. Muestran estado, título, alcance autorizado, aviso categórico de riesgo, resumen de evidencia y respuesta guardada. No exponen identificadores de cuenta; sólo se proyecta el resumen autorizado, las URLs se guardan sin query/fragment y el texto de respuesta se limita a 6 KiB. En trabajos aún no reclamados se puede posponer una hora o cancelar; el snooze queda durable en el ledger y no adelanta al reanudar una responsabilidad pausada. Los jobs `running` no muestran esos controles. La tarjeta no aprueba ni ejecuta acciones externas.

Cuando una evidencia contiene una URI HTTPS válida, la tarjeta permite abrirla tras un clic; se eliminan query y fragment, se rechazan credenciales incrustadas y puertos no estándar, y la proyección vuelve a validar datos guardados de versiones previas. No se abren esquemas personalizados ni archivos locales.

Cada respuesta del análisis pide tres secciones separadas: `Hechos`, `Inferencias`
y `Datos faltantes`. Antes de persistir y entregar, INGI valida esas secciones,
exige que cada línea de hechos e inferencias termine en una referencia permitida
(actualmente `[E1]`) y rechaza referencias desconocidas. Una salida que no cumple
el contrato se conserva en Actividad con el detalle
`proactive_evidence_citations_unverified`, y se suprimen las notificaciones de
Actividad, Bark y voz para ese resultado. Esto verifica la estructura y que la
cita esté permitida; no demuestra que la fuente realmente respalde la afirmación.
Sigue siendo necesaria una evaluación semántica con corpus y modelos reales.

Cada responsabilidad tiene preferencias de respuesta independientes: idioma
(`Idioma de INGI`, español o inglés), detalle conciso/equilibrado/detallado y
próximos pasos sustentados activados por defecto. Se pueden cambiar desde la
ficha y cada edición usa la versión actual del objetivo para evitar sobrescribir
cambios concurrentes. Responsabilidades antiguas reciben los defaults al leerse.
El prompt usa el idioma elegido en las instrucciones y los encabezados; el
validador exige las secciones equivalentes en español o inglés. Estos campos sólo
cambian la forma de presentar el análisis: el setter rechaza campos adicionales y
no puede conceder grants ni habilitar herramientas.

Cada responsabilidad también puede guardar un grafo pequeño de entidades y
relaciones que el usuario escribe explícitamente. En AgentPage se ingresa una
relación por línea con el formato `alcance | entidad | relación | alcance |
entidad`; los únicos alcances son `personal` y `project`. Se limitan a 12
relaciones, 24 entidades, nombres de 96 caracteres y predicados de 64. El setter
usa control optimista de versión y sólo permite editar responsabilidades no
revocadas. Se guarda dentro del spec SQLite de la responsabilidad y puede
borrarse quitando sus relaciones. Las filas se etiquetan
`user_declared`; durante un análisis local se adjuntan como contexto de esa
responsabilidad, separadas de la evidencia E1. El prompt prohíbe presentarlas
como hechos verificados o citarlas como evidencia. El grafo no concede permisos,
no infiere relaciones y no se cruza con otras responsabilidades ni con el
GraphStore de proyectos.

La recuperación de episodios previos es opt-in por responsabilidad y está
apagada por defecto. La UI asigna 128–1024 tokens estimados; el ledger acepta
0–4096. Sólo se consulta la capa personal y recuerdos guardados desde esa misma
responsabilidad, con el objetivo y el evento nuevo como consulta. El retrieval
respeta la vigencia del recuerdo, su ranking y el presupuesto aproximado de dos
bytes UTF-8 por token. Los resultados se agregan al prompt como contexto
histórico, nunca como E1 ni evidencia del evento actual. La tool `memory` también
acepta `token_budget` (default 700, máximo 4096); `memory.md` legacy comparte el
límite de salida. La inyección automática de memoria estructurada y los briefings
diarios también tienen límites de tokens.

Al cerrar una sesión, la consolidación puede comparar hasta 128 hechos verificados
de proyecto de sesiones previas. Un solapamiento de al menos dos términos
específicos puede crear hasta tres enlaces por hecho, guardados como
`repeats_pattern` y `unreviewed`; esta agrupación léxica es una sugerencia de
revisión, no una afirmación de equivalencia semántica. El grafo usa hashes opacos
de sesión y el recall ordinario omite esa metadata.

## Flujo residente

```mermaid
flowchart LR
    U[Usuario y preferencias] --> C[AppController]
    C --> D[Agent daemon optativo]
    D --> P[ProactiveCoordinator ledger]
    P --> Q[AssistantRuntime durable]
    Q --> X{proactive_analysis local listo?}
    X -->|sí| W[AuxiliaryInferenceWorker por afinidad]
    X -->|no| Y{primary_agent legacy local listo?}
    Y -->|sí| W
    Y -->|no| A[LlamaAgentBackend Plan sin tools]
    W --> R[Respuesta persistida y actividad local]
    A --> R
    R --> T[Bandeja del sistema]
    R --> B[Bark push optativo]
    S[TaskScheduler y TriggerManager] --> C
    L[Recordatorios locales] --> P
```

La cola escribe `running` antes de despachar. Si el proceso cae, el estado pasa
a `uncertain`; sólo una confirmación del usuario permite reintentar. Mensajes
`queued` sobreviven a reinicios y se procesan cuando el agente está disponible.
La entrada HTTP no expone `ControlApi` ni invocación reflectiva.

## Activación

1. En **Configuración → Sistema**, activar **Agente en segundo plano**. Esto
   registra `--agent-daemon` al iniciar sesión y puede consumir memoria GPU y
   energía según el perfil elegido.
2. Seleccionar un perfil local para mantener el procesamiento en la PC. Si se
   elige un perfil remoto, se aplican sus reglas de privacidad y el texto del
   resumen puede salir del dispositivo.
3. Para seguir un objetivo, abrir Actividad → **Responsabilidades**, activar
   **Activar seguimiento proactivo** y crear la responsabilidad. La fuente
   **recordatorios locales** es optativa; su autorización comparte títulos y
   fechas con el perfil del agente elegido. Si Google Workspace está conectado y
   tiene scopes de lectura, también podés autorizar Gmail Inbox no leído,
   Calendar primary y/o tareas con vencimiento de la lista predeterminada de
   Google Tasks. Gmail entrega metadatos y snippet acotado, sin cuerpo. Cada
   grant pertenece a la conexión actual; al desconectar o cambiar la cuenta deja
   de aplicar. Se puede fijar vencimiento de permisos a 1, 7 o 30 días para las
   fuentes seleccionadas; cada evento comprueba la vigencia de nuevo. La ficha
   muestra cuándo se consultó la fuente por última vez y errores de acceso/red.
   **Programar revisión recurrente** es otra autorización
   optativa; permite una revisión diaria o cron de cinco campos con zona IANA
   opcional. Para cada trigger se puede elegir recuperar horarios atrasados hasta
   1, 5, 15, 60, 360 o 1.440 minutos. Los defaults conservan el comportamiento
   anterior: 24 horas para diario y cinco minutos para cron. Los eventos autorizados sólo generan análisis
   de lectura local. Al crear la responsabilidad, elegir retener detalle durante
   30, 90 o 365 días. Después, se redactan evidencias y detalles de trabajos
   cerrados o `uncertain`; se descartan trabajos en espera vencidos y se preserva
   la ejecución `running`. También se puede limitar la respuesta a 512, 2.048 o
   4.096 tokens y el contenido del ledger a 1, 10 o 50 MB. "Sin límite" deja ese
   presupuesto en cero. El storage cuenta contenido de filas, no el tamaño físico
   SQLite, y las herramientas quedan deshabilitadas en el análisis proactivo. La
   retención por responsabilidad de `MemoryStore` aún no está conectada. Un hecho
   guardado desde la herramienta `memory` puede elegir `retention_days`; los hechos
   sin ese campo no vencen y los expirables no se copian al `memory.md` legacy.
   `forget(mode=delete)` elimina también las líneas activas coincidentes de ese
   espejo, y los hechos personales/de sesión no se copian a la memoria del proyecto.
   El evento de auditoría conserva scope, modo y cantidades, sin query ni contenido.
   Una watchlist pública de GitHub es opcional: ingresar entre 1 y 10 repositorios `owner/repo` para consultar sus releases cada seis horas. El primer sondeo sólo fija el cursor; cambios posteriores crean eventos locales de análisis, sin bajar ni ejecutar artefactos. El cuerpo de las notas se limita a 512 caracteres al persistir y se etiqueta como contenido externo no confiable. La consulta requiere seguimiento global activo, agente en segundo plano, responsabilidad vigente y Modo privacidad desactivado. No evalúa compatibilidad con la GPU ni dispara descargas o benchmarks.
4. Activar por separado **Resumen diario proactivo** y elegir hora local
   `HH:mm`. Está apagado por defecto, corre en modo Plan, no se ejecuta en Modo
   privacidad y guarda la respuesta en Actividad.
5. Para escucharlo, activar **Leer el resumen en voz alta**. Es optativo, usa
   el TTS del perfil y no abre el micrófono ni interrumpe Charla.
6. Para notificación móvil, configurar el endpoint `/push` y la clave Bark en
   Configuración → Sistema. La integración está apagada por defecto, sólo acepta
   HTTPS o loopback HTTP y envía contenido genérico salvo que se habilite
   explícitamente **Incluir título y detalle**.

Google Workspace conserva sus consentimientos incrementales. Sin cuenta o
permisos, el resumen indica que no puede consultar esas fuentes. Las escrituras
de correo, calendario, tareas y herramientas siguen por sus gates actuales.

## Persistencia y recuperación

| Dato | Ubicación |
|---|---|
| Mensajes y respuestas recientes | `AppLocalData/assistant-messages.json` |
| Notificaciones y actividad | `AppLocalData/assistant-events.json` |
| Responsabilidades, eventos, decisiones, jobs y approvals | `AppLocalData/ingi/proactive.sqlite` |
| Hechos personales | `AppLocalData/memory/personal.jsonl` |
| Preferencias de residencia y horario | QSettings, con valores por defecto opt-out |
| Clave del dispositivo Bark | `SecretStore` como `notifications/barkDeviceKey` |
| Estado del daemon | heartbeat y lock bajo `AppLocalData` |

Los archivos de cola se escriben con reemplazo atómico. Un store ilegible o con
schema desconocido falla cerrado y se conserva para recuperación. Los IDs del
resumen contienen fecha local para deduplicar reinicios.

El ledger usa SQLite WAL y sincronización completa. Los trabajos de análisis
mantienen el token de lease en memoria; el mensaje persistente sólo guarda el ID
del job y de la responsabilidad. Un lease vencido o interrumpido pasa a
`uncertain` y no se reintenta automáticamente.

## Validación y límites observables

- `./scripts/tests-linux.sh Release`: suite completa automatizada, incluidos
  contratos de AppController/QML, reintentos de mensajes, horario y un servidor
  Bark local simulado.
- `./scripts/build-linux.sh Debug`: build candidato de Ubuntu. En Windows siguen
  aplicando `build.bat Debug NOPAUSE` y `tests.bat Debug`.
- La suite incluye `test_proactive_google_sources` (grant exacto, conflictos
  reproducibles, vencimientos de tareas y eventos de día completo), `test_google_workspace_api`
  (consulta Gmail en metadata) y `test_proactive_coordinator` (frescura, error,
  grant exacto, conservación del último éxito, redacción por retención y rechazo al
  superar el budget de storage); `test_agent_wire` comprueba el límite de salida.
- El test Bark no necesita dispositivo iOS ni servidor remoto; una prueba real
  requiere que el usuario configure su propio endpoint y device key.
- La integración Google está cubierta con mocks, pero no se inicia OAuth ni se
  lee una cuenta personal desde las pruebas automatizadas.
- El anuncio de voz del resumen es opt-in; usa el TTS configurado y no abre el
  micrófono. No se realizó una prueba acústica real de salida en hardware.
- Los benchmarks locales sirven para medir calidad/latencia/recursos. La
  autonomía prolongada, el consumo eléctrico y la calidad acústica deben
  medirse en el hardware y la sesión real del usuario; no se usó GPU durante
  esta implementación.
