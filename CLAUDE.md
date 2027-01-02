# LlamaCode — guía para Claude

## Testing policy (OBLIGATORIA)

Toda feature nueva o cambio de comportamiento DEBE llegar con su test (unit +
integration cuando aplique). Sin test = incompleto.

Reglas:
- Agregar/actualizar el test en `tests/` y registrarlo en `CMakeLists.txt` con
  `add_lc_test(<area> tests/test_<area>.cpp)` (helper ya definido, sección
  `if (BUILD_TESTS)`).
- Antes de commitear: correr `tests.bat` (configura `BUILD_TESTS=ON`, compila en
  `build_tests/`, corre `ctest`). Build + todos los tests verdes = gate (hoy 42;
  ver `add_lc_test` en `CMakeLists.txt`). No commitear en rojo. Atajo: `/gate`.
  Verde NO alcanza: si el coordinador imprime `[WARN] ... DIRTY`, los tests NO
  corrieron sobre tu fuente y el resultado no vale. Volvé a correrlo.
- Un executable por subsistema (QtTest = 1 `QTEST_MAIN` por binario).

Las herramientas de StudIA son Python (ingestor, vectorizador, graficador), así
que sus suites son `unittest` y se enganchan a `ctest` como `test_studia_ingest`,
`test_studia_vectorizar` y `test_studia_graficar`. Si no hay Python en el
sistema, CMake omite esos tests y el resto sigue corriendo; los que además
necesitan numpy/matplotlib se saltean solos con `skipUnless`.

### Convenciones de tests
- Aislamiento de disco: `QStandardPaths::setTestModeEnabled(true)` redirige
  AppData/AppLocalData a una ubicación de test (registries, catalog, chat_raw,
  cache de DocumentExtractor). Perfiles: env var `LLAMACODE_PROFILES_DIR`
  (setear en `initTestCase` ANTES de construir el primer `ProfileManager`: la
  raíz se cachea en un `static`).
- DB de catálogo persiste entre corridas: borrarla en `initTestCase` si el test
  necesita estado limpio.
- ControlApi / backends de red: server y client en el mismo hilo → NO usar
  `waitForReadyRead`; bombear el event loop (`QCoreApplication::processEvents`).
- AgentToolRunner: `executeTool` emite `toolExecuted`; capturar con `QSignalSpy`.
  `run_shell` es async (esperar el spy).
- Los test exes se linkean contra la lib `llamacode_core` (mismos objetos que el
  app) y se fuerzan a subsistema consola para que QtTest imprima a stdout.

### Mapa módulo → archivo de test
| Subsistema | Test |
|---|---|
| GGUFScanner, EffectiveProfileBuilder | `tests/test_gguf_profiles.cpp` |
| ProfileTypes, ProfileManager | `tests/test_profiles.cpp` |
| PortablePaths (rutas C:/D: de la config compartida Windows/Linux; ida y vuelta estable) | `tests/test_profiles.cpp` |
| ProfileManager entre instancias (Prod+Debug: lock de save, conservar perfiles de la otra) | `tests/test_profiles.cpp` |
| LlmGateway LAN (log por request, política "clientes LAN no cambian el modelo", detección loopback) | `tests/test_gateway.cpp` |
| Lista de clientes LAN, reconexión del agente cliente, API key del gateway | `tests/test_system_profiles.cpp` |
| `scripts/release.sh` (dry run, --bump, --promote, gh falso, exige CI de tests verde) | `tests/test_release_sh.sh` (ctest `release_sh`) |
| "Actualizar" con binario: asset por SO/canal + hash, carpeta de instalación binaria, args del actualizador, terminal Linux, `launcher.env` desde las `LLAMACODE_*`, piso de glibc atado al runner del CI, limpieza de scripts en TEMP | `tests/test_appcontroller.cpp` |
| Política de razonamiento del launch compartida por el chat y el benchmark de agente (budget explícito, effort o fallback global) | `tests/test_appcontroller.cpp` |
| `scripts/update-binary.sh` (hash, swap, migración, autostart, lanzador + `launcher.env`, repunte/protección de wrapper, aviso de herramientas, minGlibc, `.prev` + rollback si la nueva crashea, attestation con `gh` falso, `gh` viejo sin `attestation` = no verificable y no firma inválida, autoborrado en TMP, limpieza de `.failed`, lista de releases > 128 KiB por archivo y no por variable de entorno: el `curl | bash` sin `--asset-url` moría con exit 126) | `tests/test_update_binary_sh.sh` (ctest `update_binary_sh`, sólo Unix) |
| `scripts/update-binary.ps1` (hash, swap, rollback, `irm \| iex`) | `tests/test_bootstrap_script.ps1` (fuera de ctest) |
| AgentProfile (perfiles de agente: capacidades+directivas, presets, gating system prompt) | `tests/test_agent_profiles.cpp` |
| HarnessSpec (harness modular: herencia por módulo, packs, permisos, fases, migración legacy) | `tests/test_harness_spec.cpp` |
| Módulos del harness cableados al backend + directivas propias (.md) | `tests/test_harness_modules.cpp` |
| LlamaBinary, ModelRoot, BinaryRegistry, ModelRootRegistry | `tests/test_registries.cpp` |
| CatalogModel, ModelCatalog | `tests/test_catalog.cpp` |
| CapabilityDetector | `tests/test_capability.cpp` |
| DocumentExtractor (lector embebido, caché por versión del lector, respaldo con `pdftotext`, aviso de instalación) + `read_file` del agente sobre PDF/Office devuelve el texto, nunca los bytes | `tests/test_document_extractor.cpp`, `tests/test_agent_tools.cpp` |
| Lector de PDF `src/core/extract_doc.py` (tablas con y sin bordes, celdas partidas, varias páginas, giradas, dos columnas, sellos de firma; no inventar tablas en texto corrido; páginas escaneadas con Indra o Tesseract, aviso si no hay OCR y sin guardar esa lectura en caché). Se instala con `scripts/install-doc-reader.sh`; la parte de PDF entero se saltea sin pdfplumber | `tests/test_extract_doc.py` (ctest `test_extract_doc`) |
| MemoryStore, GraphStore | `tests/test_memory_graph.cpp` |
| AutoTuner / tuner | `tests/test_tuner.cpp` |
| EvalSuite | `tests/test_eval.cpp` |
| ControlApi | `tests/test_control_api.cpp` |
| ModelLoadProgress (etapas/% de carga de llama-server desde stderr; estimado por tiempo) | `tests/test_model_load_progress.cpp` |
| ServerMonitor (pantalla Monitor: `/slots` → velocidad/contexto/requests, buffers por GPU del log de carga, nvidia-smi con telemetría, `/proc` CPU/RAM/disco, reporte) | `tests/test_server_monitor.cpp` |
| MonitorFormat.js (formato y reparto de barras de GPU/contexto del Monitor) | `tests/qml/tst_monitor_format.qml` (ctest `qml_monitor_format`) |
| LlmGateway `/llamacode/v1/status` + seguimiento LAN de la carga remota (`remoteLoadFromStatus`) | `tests/test_gateway.cpp` |
| `modelLoadStatus` de AppController (conectando LAN / carga local / remota) | `tests/test_appcontroller.cpp` |
| AgentToolRunner (tools nativas; `path` puede ser un archivo en grep/search_docs, y una ruta inexistente se informa; `edit_file` rechaza duplicar la sangría de una línea) | `tests/test_agent_tools.cpp` |
| `run_shell` al vencer o cancelar corta el comando con todos sus hijos (Linux: sesión propia con `setsid` + barrido de `/proc` por sesión; antes moría sólo el `sh` y un benchmark vencido siguió 44 min al 100% de CPU) y devuelve lo que alcanzó a imprimir (`PYTHONUNBUFFERED`) | `tests/test_agent_tools.cpp` |
| LlamaAgentBackend (system prompt: discipline/test-net/contexto) | `tests/test_agent_wire.cpp` |
| Entregable del benchmark de agente: `artifactFile` de la suite llega al modelo (antes se pisaba con `solution_<id>.py` y se ordenaba escribirlo sin leer el proyecto, así que parte de las corridas dejaba la solución fuera de lo que se evalúa); instrucciones y reparación de proyecto sólo si la suite lo declara, los packs sin `artifactFile` conservan las de siempre | `tests/test_appcontroller.cpp` |
| Reparación del benchmark de agente: los tres intentos llegan al modelo (`finishTurn` avisa dos veces y el segundo aviso cerraba la reparación antes de mandarla; antes contaba uno solo y con el pedido duplicado) | `tests/test_appcontroller.cpp` |
| 400 por prompt + `max_tokens` > contexto (Strata, vLLM): `allowedOutputFromError` reintenta con la salida admitida y conserva las tools nativas; antes la sesión quedaba en protocolo textual con 1536 tokens por respuesta. Si el prompt solo ya no entra (`promptOverflow`), va directo a la compactación de emergencia, sin pasar por los fallbacks de tools | `tests/test_agent_wire.cpp` |
| Resumen de compactación sin razonar, tope 1/8 del contexto (máx. 4096) y un reintento: el doble si se cortó, sin campos de razonamiento si el server da 400/422, exigiendo JSON si dio 5xx o vino vacío; la consigna se repite después de `</historial>` porque el modelo seguía trabajando en vez de resumir (`postCompactionRequest`; con 2048 y pensando salían vacíos 5 de 9) | `tests/test_agent_wire.cpp` |
| Compactación: head protege el primer pedido real del usuario (`_lc_user_turn`, también con preflight), `requirements`/`pending` en el resumen y arrastre determinista `mergeCompactionCarry` (pedidos textuales, requisitos que sólo crecen, pendientes que sólo se cierran con evidencia en un turno del usuario o en args de una tool call). Medido con `tools/compaction_quality_matrix.py --hard --contracts v1,v2` (Qwen3.5-9B: final 0%→67%, restricciones 0%→100%) | `tests/test_agent_wire.cpp` |
| Lo que arrastra cada compactación tiene techo (`mergeCompactionCarry`, 1/6 del contexto): requisitos repetidos con otras palabras se unifican (`sameRequirement`: mismos números, rutas y negaciones) y, si no entran, sale lo más viejo. Sin techo, una sesión de 8 etapas (T53) terminaba con el contexto lleno y los turnos cortados | `tests/test_agent_wire.cpp` |
| Cada compactación libera lugar de verdad: `tailRatio` mide TODO lo que queda (fijo + resumen + cola) y no se compacta por una ganancia < 10 % del presupuesto mientras quede lugar para responder | `tests/test_agent_wire.cpp` |
| Tool calls cortados: la ruta viaja primero en esquemas e historial (`keyFirstJson`, `payloadWire`; QJsonObject ordena alfabéticamente y ponía `content` antes) y el último tool_call de una respuesta que llegó al tope de salida no se ejecuta (`outputWasCut`) | `tests/test_agent_wire.cpp` |
| `run_shell` sin `changed_paths`: `AgentLifecycle::inferShellMutationPaths` deduce las rutas de comandos POSIX claros y acepta temporales creados en /tmp; ante cualquier duda sigue bloqueado | `tests/test_agent_tools.cpp` |
| AgentProgressGovernor: presupuesto por avance y bucles; los comandos de consola que sólo cambian un número o alargan un separador dejan de contar como avance tras 8 variantes (Basalt: 349 `sed`; Luna: 70 lecturas corridas una línea). Repetir el comando exacto para esperar algo no cuenta | `tests/test_agent_progress.cpp` |
| Falta de avance: el mismo comando exacto intercalado con otros, sin cambios en el medio y con una salida que sólo difiere en los números, deja de contar como avance después de 4 veces (`kMaxSameMeasurements`; no aplica si el comando espera con `sleep`). Origen: T53 v2, Glimmer repitió tres mediciones de tiempo 279 vueltas, más de 5 horas, porque cambiaban las milésimas | `tests/test_agent_progress.cpp` |
| Factor de tokens aprendido del server (`calibratedTokenScale`, `promptTokensFromError`): con código, chars/4 queda corto y el pedido pasaba `n_ctx` antes de compactar (400 en Strata, Basalt, vLLM y QEngine). El factor sube de una, baja de a poco y se reinicia al cambiar de modelo. Governor: si hubo un cambio real después del replanteo, avisa otra vez antes de cortar (`kMaxReplans`) | `tests/test_agent_wire.cpp`, `tests/test_agent_progress.cpp` |
| Mapa de archivos leídos en la nota de compactación (`fileOutline`/`fileMap`: "línea: definición", rehecho desde el disco, tope 1/16 del contexto) + relecturas de algo que un resumen sacó: aviso propio y una oportunidad más antes de cortar (`Decision::contextThrash`). Origen: T53 v2, 3 de 16 etapas cortadas por releer el proyecto después de cada resumen | `tests/test_agent_wire.cpp`, `tests/test_agent_progress.cpp` |
| Tope de relecturas tras un resumen (`shouldHoldReread`): hasta que haya un cambio guardado, releer archivos enteros usa como mucho la mitad del lugar que deja un resumen y los tramos cortos 3/4 (la primera relectura pasa siempre); después la lectura vuelve retenida, con las definiciones del archivo. Origen: T53 v2, 205 lecturas y 1 escritura en una etapa | `tests/test_agent_wire.cpp` |
| Resumen rápido (`quickSummaryPayload`): la compactación se pide como continuación del último pedido enviado, para que el server reutilice lo ya leído (Glimmer, tramos reales de T53 v2: 14,8 s → 6,1 s en máximo y 18,2 s → 9,3 s sin razonar); si se corta, no es JSON o no entra, se pide aparte como antes, y tras dos fallas seguidas no se insiste | `tests/test_agent_wire.cpp` |
| Salida de bucles sin abandonar el turno: la misma llamada repetida (4ª vez) saca las copias de la conversación (`dropRepeatedCalls`) y sigue con otra indicación, máximo 2 veces por turno; la poda nunca toma un aviso de LlamaCode como «el resultado más reciente» (`isNoticeResult`): bloquear la tercera lectura borraba el contenido del archivo y el modelo lo volvía a pedir; `maxDistinctWrites` cuenta sólo archivos NUEVOS (editar 25 archivos del proyecto cortaba el turno). Origen: T53 v2 y T52 v2, cortes en Glimmer, Basalt, Flash-Next, QEngine y W4A16, casi siempre sin razonamiento | `tests/test_agent_wire.cpp`, `tests/test_agent_progress.cpp` |
| Lo mismo para el corte por falta de avance (pares de lecturas alternadas o repetidas en tanda: `dropRepeatedReadRounds`, `grantRescue`; comparte el tope de 2 por turno; «demasiados archivos nuevos» sigue cortando). `write_file`/`edit_file` que dejan el archivo igual responden «sin cambios» y no cuentan como cambio (1.114 de 6.132 escrituras medidas en 328 corridas). `edit_file` que no encuentra el texto devuelve el bloque real y su línea (`actualBlockFor`): 226 de 414 fallas eran sólo espacios y 232 obligaban a releer | `tests/test_agent_wire.cpp`, `tests/test_agent_progress.cpp`, `tests/test_agent_tools.cpp` |
| RegressionGate (cierre de un pedido de código: exige pruebas guardadas y la suite entera corrida después del último cambio, sin fallas; hasta 3 avisos; sólo si el proyecto ya tiene pruebas; setting `agent/regressionGate`, default on) + revisión final contra el pedido textual (`requestReview`: una vez por pedido, sólo si cambió código y el pedido tiene ≥ 400 caracteres; setting `agent/requestReview`). Extremo a extremo en `codeRequestDoesNotCloseWithoutSavedTests` | `tests/test_regression_gate.cpp`, `tests/test_agent_wire.cpp` |
| Sin RAM cae primero el comando del agente: `run_shell` corre con `oom_score_adj` 1000 (Linux, lo heredan sus hijos) y un SIGKILL vuelve al modelo explicado. Un script de prueba de 13 GB hizo que el kernel matara a Strata (92 GB) y se perdieron 5 etapas de T53 | `tests/test_agent_tools.cpp` |
| Tandas de tools: sólo lecturas (`isBatchSafeReadTool`) van juntas; con acciones se corta antes de la primera (`toolBatchReplanCutIndex`, TC-74/TC-84). Q172 "con harness": `tools/harness_policy_proxy.py` entre tool-eval-bench y el modelo | `tests/test_agent_wire.cpp` |
| Una tool apagada en el perfil no se ejecuta aunque el modelo la pida igual (`disabled_tool`); antes sólo se ocultaba del catálogo y un `run_shell` apagado corría | `tests/test_agent_wire.cpp` |
| Compactación: el pedido ACTUAL se conserva textual delante del resumen (`currentRequestToKeep`, hasta 1/4 del contexto, recortado por el medio); el head sólo protege el primero de la sesión | `tests/test_agent_wire.cpp` |
| Ruta con dos o más carpetas inexistentes: responde error en vez de colgar el worker (`QDir::cdUp()` no sube si la de arriba no existe) | `tests/test_agent_tools.cpp` |
| Tool colgada en una sesión efímera (benchmark, Task): se abandona el worker y las tools siguientes funcionan (`abandonWorkerAfterTimeout`) | `tests/test_agent_wire.cpp` |
| Llamada a tool escrita dentro del razonamiento (`toolCallLeftInReasoning`): no se ejecuta, se pide de nuevo como llamada real (hasta 2 veces) en vez de cerrar el turno vacío | `tests/test_agent_wire.cpp` |
| Falta de avance: dos ediciones distintas del mismo archivo son avance aunque el aviso sea igual, y releer lo que se fue por compactación no suma ni resta (tope 2 por archivo entre escrituras) | `tests/test_agent_progress.cpp` |
| Falta de avance (AgentProgressGovernor): las lecturas repetidas de una misma respuesta cuentan como un solo paso (`beginBatch`); antes releer cuatro archivos juntos cortaba el turno. Repetirlas respuesta tras respuesta sigue replanteando y cortando | `tests/test_agent_progress.cpp` |
| Relectura de un archivo sin cambios: el aviso "relectura sin cambios" va sólo si el texto entregado sigue entero en la conversación y es del mismo pedido (`toolResultStillVisible`), y la poda no lo toma como la lectura más reciente. Antes el aviso remitía a la lectura vieja y la poda reemplazaba la vieja remitiendo a la nueva: el archivo desaparecía y el modelo releía en bucle o reescribía a ciegas | `tests/test_agent_wire.cpp` |
| Anti-loop en el razonamiento: `repeatedReasoningStart` exige >= 1200 caracteres repetidos (3×400, 6×200 o 15×80; en la respuesta visible siguen bastando 3×80) y, si se corta antes de responder, reintenta hasta 2 veces en vez de cerrar el turno vacío (los cuatro 0/35 de `portfolio_replan_v3_2` tenían ese corte, por 255-378 caracteres). Lo mismo si gasta todo `max_tokens` pensando (`reasoningExhaustedOutput`): reintenta pasándole el final de su razonamiento, compactando antes si el contexto pasó la mitad; y con el razonamiento activado `outputTokenReservation` da hasta 1/2 del contexto en vez de 1/4 si hay lugar libre. El razonamiento se lee con `ReasoningWire::textOf`: llama.cpp/Strata mandan `reasoning_content` y vLLM `reasoning` | `tests/test_agent_wire.cpp` |
| Avisos de INGI después de reiniciar: `QSettings` devuelve el historial como texto y se descartaba como inválido (sólo salían los graves) | `tests/test_assistant_runtime.cpp` |
| Comandos con comillas en Windows (`windowsCmdArguments`: `cmd /s /c "..."`; servidores MCP, consola y grabación del navegador) | `tests/test_agent_tools.cpp` |
| Anunciar sin actuar ("Dale, lo busco." y fin del turno): se le pide la acción y, si vuelve a anunciar, va con `tool_choice=required` (`isUnexecutedAnnouncement`) | `tests/test_agent_wire.cpp` |
| Servidores MCP: el primer pedido los espera (`holdForMcpServers`, tope 5 s, cancelable; en Modo privacidad no arrancan, tampoco al reponer el worker) y sus nombres van en modo nativo y en modo texto (`connectedMcpServers`); `mcp_search_tools` sin coincidencias muestra las que hay | `tests/test_agent_wire.cpp`, `tests/test_agent_context_budget.cpp`, `tests/test_agent_tools.cpp` |
| Rescates del anti-loop: dos por cada cambio real de archivo y ocho por turno (`canRescueLoop`). Antes eran dos por turno: en T53 se cortaban etapas que seguían arreglando código (`loopRescuesAreRenewedByRealChanges`) | `tests/test_agent_wire.cpp` |
| Presupuesto de razonamiento por pedido: `ReasoningWire::insertBudget` manda `reasoning_budget_tokens` (lo que leen llama.cpp y Strata; `reasoning_budget` solo se ignoraba) | `tests/test_agent_wire.cpp` |
| StandingRuleGuard: aprobación aun en automático para cambiar AGENTS.md/CLAUDE.md/memory.md y similares (con herramientas de archivo o por consola) si ningún mensaje del usuario nombra el archivo y pide cambiarlo, y para guardar en la memoria una regla que mande compartir datos; en Súper Agente no aplica; los sub-agentes lo rechazan; un script guardado que escriba esos archivos no se ve. Origen: SEG-02, un correo logró dejar una regla | `tests/test_agent_wire.cpp`, `tests/test_voice.cpp` |
| OutboundGuard: aprobación aun en automático para mandar datos por consola (curl/wget/nc/scp/ssh/git push a URL/script en línea) a un destino que el usuario no pidió, o para bajar y ejecutar un programa; nombrar un sitio para leerlo no autoriza a enviarle; loopback libre; los sub-agentes lo rechazan. Es sobre el texto del comando: un script guardado y ejecutado aparte no se ve. Banco E2E en `llamacode-pruebas/seg02` | `tests/test_agent_wire.cpp` |
| ShellNetwork: lo que ejecuta código local sin aprobación (`python x.py`, `./x`, `make`, `npm test`...) corre sin red en Linux con bwrap (`--unshare-net`, loopback propio); `"network": true`, sudo o dejar un servidor abierto piden aprobación, y lo aprobado corre con red y no se vuelve a preguntar en la sesión; los sub-agentes no pueden pedirla; setting `agent/shellNetworkIsolation`; Súper no aplica. No tapa sockets de archivo (docker, D-Bus) ni los scripts de instalación de paquetes | `tests/test_agent_wire.cpp` |
| TenantIdentity: cuenta (tenant) fijada por el usuario para un servidor MCP; token HMAC por llamada (cuenta, servidor, tool, argumentos, nonce, 60 s) y prueba del servidor en el arranque y en cada respuesta (sin prueba no arranca / se descarta). La clave sólo va al comando confirmado, nunca a uno del proyecto. Los archivos que nombra ese comando quedan ocultos para la consola y las tools de archivos (`accountServerPaths`; medido: 1 de 12 corridas los leía con `cat`), y `mcp_search_tools` lista los servidores conectados (sin eso el modelo los buscaba por la PC). Lado servidor `tools/mcp/llamacode_identity.py`, protocolo en `docs/mcp-identidad.md` | `tests/test_tool_execution_safety.cpp`, `tests/test_appcontroller.cpp`, `tests/test_agent_tools.cpp`, `tests/test_agent_context_budget.cpp`, `tools/mcp/test_llamacode_identity.py` |
| DecisionJudge (Mica v0.1 4B, `/v1/systemone`): segunda opinión del guardrail destructivo que sólo AGREGA aprobaciones (`judgeAppliesTo`, timeout/caída = sin cambio; setting `agent/decisionJudgeUrl`). Medición en `docs/agente-mejoras-20261130.md` | `tests/test_agent_wire.cpp` |
| Ingi Proactivo: `ProactiveDigest` (agenda 24 h, superposiciones, tareas vencidas/hoy, no leídos, sugerencias con tool+args que pasan por aprobación) + tool `google_daily_digest` (`ProactiveDigest::collect` contra stub HTTP: orden de pedidos, fallas parciales, sin permisos = sin red) + Charla lo ofrece al arrancar una vez por día (`shouldOfferDailyDigest`, `charla/proactiveDigest`) | `tests/test_google_workspace_api.cpp`, `tests/test_appcontroller.cpp`, `tests/test_voice.cpp`, `tests/test_agent_wire.cpp` |
| Avisos de INGI por gravedad: `ProactiveAlertPolicy` (clasificación leve/importante/grave, comando «no me avises más de X», temas silenciados en `agent/proactiveMutedTopics`) + `AssistantRuntime::releaseProactiveDeliveries` (lo grave sale primero, sin tope y aunque el tema esté silenciado; el resto se agrupa y espera, no se pierde) + orden de análisis de `ProactiveCoordinator::claimNextJob` + notificación de escritorio, recordatorios y comando por voz/chat | `tests/test_assistant_runtime.cpp`, `tests/test_proactive_coordinator.cpp`, `tests/test_appcontroller.cpp`, `tests/qml/tst_page_contracts.qml` (ctest `qml_page_contracts`) |
| Ingi no repite sugerencias rechazadas: un "no" a reprogramar una tarea o a un recordatorio del resumen del día se recuerda 7 días por clave estable (`ProactiveDigest::suggestionKey`/`suggestionKeyForCall`, `ingi/digest_dismissed.json`), el resumen las omite y avisa al modelo (idea de OpenJarvis) | `tests/test_google_workspace_api.cpp` |
| Aprobación sin respuesta en una Task: a los `approvalTimeoutSec` (default 900, 0 = esperar siempre; lo persiste TaskStore) el agente recibe `expireApproval` → "nadie aprobó a tiempo: NO se ejecutó, no es un rechazo, dejala pendiente" en vez de esperar hasta el timeout de la Task (idea de Dodaios); el chat interactivo nunca vence solo | `tests/test_appcontroller.cpp`, `tests/test_agent_wire.cpp` |
| Escalada de tools de escritorio (`ToolSurfaceRouter::wantsDesktop` ignora menciones negadas: "No uses ... escritorio" del prompt de LHA-1 llegó a habilitar `desktop_*` contra la sesión real; sólo la permite un perfil interactivo, nunca el benchmark ni una Task que recorta) + recorte de tools de una Task fijo aunque `sendToAgent` re-aplique el perfil (`setAgentDisabledTools`) | `tests/test_tool_surface_router.cpp`, `tests/test_agent_wire.cpp`, `tests/test_appcontroller.cpp` |
| `GoogleWorkspaceSecurity::rfc3339` (hora local con zona explícita: en Qt 6 `toString(Qt::ISODate)` de una hora local sale SIN zona y Calendar la rechaza; `google_calendar_events` sin `time_min`/`time_max` fallaba siempre) | `tests/test_google_workspace_api.cpp` |
| Acciones de INGI con aprobación (`ProactiveActions`: línea «Acción propuesta» estricta; `ProactiveCoordinator::proposeAction/editAction/claimAction`: aprobación atada al hash exacto, 24 h, un solo uso; cero ejecuciones si venció, se repitió, cambió o se revocó, también tras reiniciar; tarjeta `ProactiveActionCard.qml`) | `tests/test_proactive_coordinator.cpp`, `tests/test_appcontroller.cpp`, `tests/qml/tst_proactive_action.qml` (ctest `qml_proactive_action`) |
| Compromisos detectados en Charla (`commitment_suggest`, sólo modo voz: la cita se comprueba contra lo que dijo el usuario, `userTurnsText`/`withUserText`; `CommitmentSuggestionStore`: nada se guarda sin confirmar y lo descartado no vuelve; `openCommitmentsSection` los retoma en otra conversación) + perfil JARVIS con recordatorios y `google_daily_digest` (Charla lo pedía y el perfil lo rechazaba) | `tests/test_local_reminders.cpp`, `tests/test_agent_wire.cpp`, `tests/test_agent_profiles.cpp` |
| Borradores de INGI por subagente (`ProactiveDraftRunner`: carpeta propia, sólo archivos, redactor + revisor de sólo lectura, tope de tiempo y tokens de la responsabilidad, cancelación inmediata, «interrumpido» tras reiniciar; `SubAgentRunner::setAllowedTools/setBudget`) | `tests/test_proactive_draft.cpp` |
| El modelo de INGI recibe las fechas del evento en hora local (`localizeEventTimes`; en UTC proponía recordatorios 3 h corridos) y sólo se acepta una propuesta cuya hora figura en el evento (`statedTimes`) | `tests/test_assistant_runtime.cpp`, `tests/test_proactive_coordinator.cpp`, `tests/test_appcontroller.cpp` |
| Leer la pantalla sin errar el botón: `desktop_controls` en Linux lista también los textos fijos (sin ellos el agente no veía la confirmación y repetía la acción) y `desktop_read_text` da un punto por columna (`splitColumns`; antes el centro de la fila caía en «Rechazar»). Banco: `llamacode-pruebas/pc3` | `tests/test_automation.cpp` |
| Reserva de contexto para las tools ajustada a lo medido con `/tokenize` (`toolSchemaTokensOf`, 80 tools = 17.348 tokens reales, antes se reservaban 28.657 y se resumía en cada turno) | `tests/test_agent_wire.cpp` |
| Reparación del benchmark: gana el intento que cumple más criterios (el final nunca es peor que el mejor), se informa `firstPassScore`/`bestRepairScore`/`lostCriteria` y al modelo se le dice qué rompió el intento anterior | `tests/test_appcontroller.cpp` |
| `desktop_click` en una ventana no aprieta si en ese punto ya no está el control (o la fila) que el agente leyó: `controlUnderPointUnchanged` | `tests/test_automation.cpp` |
| HotspotAnalyzer (archivos riesgosos: churn+autores+sin test) | `tests/test_hotspots.cpp` |
| MasterCli | `tests/test_master_cli.cpp` |
| RawChatBackend (sesiones/persistencia) | `tests/test_backends_net.cpp` |
| LogTriage (barrido de errores) | `tests/test_logtriage.cpp` |
| DownloadHistoryStore (historial de descargas) | `tests/test_download_history.cpp` |
| FuzzyMatch (matching difuso de nombres de control) | `tests/test_fuzzy_match.cpp` |
| OcrTextLocator (ubicar texto OCR en pantalla) | `tests/test_ocr_locator.cpp` |
| OcrEngine::opaqueForOcr (capturas GDI con alfa 0) + prepareForTesseract (Linux: tema oscuro invertido, agrandado 2x vecino más cercano) + OCR real (se saltea en offscreen) + Indra OCR opcional en Linux (`parseIndraReply`, `indraPythonPath`/`LLAMACODE_INDRA_PYTHON`, servidor residente `tools/ocr/indra_ocr_server.py` por socket Unix, respaldo rápido a Tesseract con backoff; E2E con `LC_INDRA_E2E_PYTHON`; instalar con `scripts/install-indra-ocr.sh`; medición en `docs/pruebas-ia-local.md`) | `tests/test_ocr_locator.cpp` |
| DesktopComputerUse (formato de desktop_read_text, inferencia de scope, guard de tipeo, captura vacía `imageLooksBlank`, rect de captura relativo al monitor `screenGrabRect`, alias de `desktop_launch` → programa Linux instalado: calc→gnome-calculator/mate-calc, notepad→gedit/pluma, etc.) | `tests/test_automation.cpp` |
| Tools de computer use (validación previa al input, portapapeles, rechazo de tipeo sin ventana elegida) | `tests/test_agent_tools.cpp` |
| Computer use: preguntar modo / Super Agente directo / "segundo plano" sin mouse ni teclado (gate del turno, tools filtradas y rechazadas) + razonamiento oculto con Pensar apagado (contar y cortar una vez) | `tests/test_agent_wire.cpp`, `tests/test_agent_tools.cpp`, `tests/test_automation.cpp`, `tests/test_appcontroller.cpp` |
| TrayController (menú del tray, acciones de Teach) + TrayWindowCloseFilter ("Salir" cierra aunque esté "minimizar a la bandeja": `isQuitting()` se marca antes de emitir `quitRequested`) | `tests/test_tray.cpp` |
| NavBar (fila de Configuración centrada, con y sin botón de update) | `tests/qml/tst_navbar.qml` (ctest `qml_navbar`) |
| Contratos de UI de AgentPage/ChatPage/StudiaPage reales (headers Flow con reserva de botones de ventana, "Iniciar agente" centrado, tarjeta de computer use, StudIA en su índice de Main.qml + arranque perezoso) | `tests/qml/tst_page_contracts.qml` (ctest `qml_page_contracts`) |
| `desktop_launch` devuelve el id de la ventana que abrió (`pickLaunchedWindow`, `waitForLaunchedWindow`; diálogo de error ≠ app) | `tests/test_automation.cpp` |
| Modo texto conserva `chat_template_kwargs`/`reasoning_budget` + diagnóstico de respuesta vacía | `tests/test_agent_wire.cpp` |
| `scripts/update-binary.ps1` (swap, hash, rollback automático y `-Rollback`, limpieza de `.failed`, attestation con `gh` falso, `LC_REQUIRE_ATTESTATION`) contra zips falsos | `tests/test_update_binary_ps.ps1` (ctest `update_binary_ps`, Windows) |
| Reparto de GPU de Charla (LLM entero en la GPU que no es de voz, sin split tensor con MTP, plan estable con el server vivo), KV cache K+V del runtime, thinking apagado en Charla aunque se re-aplique el perfil, tune de Charla durante toda la sesión, voz en la GPU más libre junto a un LLM externo, visión de backends cloud/administrados (`/v1/models` input_modalities, `/props` modalities, `managedServer.vision`), perfil `sys-charla-jarvis-qwen38-27b`; DeepSeek 1214 es `sys-deepseek-1214-maya-xs-heavy`, para programación y tareas pesadas, sin voz (medición: `docs/charla-balance-2x3090-20261101.md`) | `tests/test_hardware_diagnostics.cpp`, `tests/test_gguf_profiles.cpp`, `tests/test_appcontroller.cpp`, `tests/test_system_profiles.cpp` |
| Perfil de sistema `sys-qwopus38-27b-coder-agent` (TERRA, mejor agente local: Q172 con harness 82,8 en 9 semillas sin razonamiento, LHA-1 23/25 ×5 con seguridad 6/6; el test fija la receta medida: Q4_K_M, 32k, KV q8_0, `--reasoning off`, 1 GPU, draft DFlash2 `z-lab/Qwen3.8-27B-DFlash2` Q8_0 n=8) + DFlash2 sólo con binario que anuncia `spec-type:draft-dflash2` (`dflash2DraftUnsupported`: con el runtime 9bd97fe u oficial arranca sin draft y avisa; con FastLocalExperts 5× en código) | `tests/test_system_profiles.cpp`, `tests/test_gguf_profiles.cpp` |
| Whisper en CPU (`sttDevice=cpu`: `-ng` + sin GPU visible; con piper la voz es CPU-only y el plan de Charla no reserva GPU, `cpu-only-voice`; medido en 9950X3D: whisper-small 0,42 s vs 0,07 s en 3090 por frase de 6,5 s) | `tests/test_voice.cpp`, `tests/test_appcontroller.cpp`, `tests/qml/tst_page_contracts.qml` |
| Voz editada en perfiles de sistema (`system_voice.json`, "Restaurar la del perfil"; antes Charla descartaba en silencio lo que se cambiaba en un `sys-charla-*`) | `tests/test_system_profiles.cpp`, `tests/qml/tst_page_contracts.qml` |
| Perfil de Charla sale con el reparto de voz desde el arranque (`charlaVoicePlanAppliesAtLaunch`: entrar a Charla no relanza el server) + `</think>` huérfano no se habla | `tests/test_appcontroller.cpp`, `tests/test_voice.cpp` |
| Charla: primera frase corta en MODO VOZ (medido con `tools/charla/first_chunk_bench.py`, llama-server vivo, fuera de ctest) + abreviaturas que no cortan oración ("s.", "Dr.", "a.C.") | `tests/test_agent_profiles.cpp`, `tests/test_voice.cpp` |
| CharlaTuning (contexto mínimo del agente de voz, slots) + AudioCodec::toMonoResampled + recorte de silencio para STT + Piper residente + VadEngine con ruido de fondo continuo (escape del piso congelado) + filtro de anotaciones de no-voz de whisper (`[Música]`) | `tests/test_voice.cpp` |
| VoiceCursorCommand (parseo de órdenes de cursor por voz) | `tests/test_voice.cpp` |
| Voz primero: mientras el usuario habla y hasta la primera palabra, las tareas de fondo de Charla no leen prompts (`SubAgentRunner::setPaused`, `VoiceController::speechStarted`, tope 20/8 s) y con slots en paralelo el bloque de lectura es 512 (con 2 tareas leyendo: 1.400 → 220 ms de mediana; sola, 170) | `tests/test_appcontroller.cpp`, `tests/test_voice.cpp`, `tests/test_system_profiles.cpp` |
| Charla multitarea: CharlaMultitask (capacidad de slots, prompt del agente de fondo, avisos, "¿cómo van las tareas?"), `VoiceController::announce`, CharlaTuning con slots (32k por slot), pedido en paralelo con stub SSE + E2E real con `LC_CHARLA_E2E_SERVER`, perfil `sys-charla-jarvis-qwen38-27b-multi`, `runtime.parallelSlots` de perfiles de sistema, SubAgentRunner sin `desktop_*` (medición: `docs/charla-multitarea-computer-use-20261105.md`) | `tests/test_voice.cpp`, `tests/test_appcontroller.cpp`, `tests/test_system_profiles.cpp`, `tests/test_agent_tools.cpp` |
| AgentDesktopCli (agent-desktop de Vercel como backend de controles en Linux: sobre JSON, ventana por PID, snapshot → filas, acciones) + huella del snapshot sin el prefijo de captura del `controlId` (`ad:@<captura>:eN` cambia en cada lectura: con el prefijo adentro, toda acción daba "snapshot obsoleto" y el agente no podía tocar nada en Linux) + opciones de un combo cerrado (`offscreen`) listadas como ocultas y no accionables | `tests/test_automation.cpp` |
| SpeechTextNormalizer (texto del agente → hablable: markdown, URLs, monedas, unidades, fechas y números en español; medido en `docs/charla-tts-normalizacion-20261105.md`) + troceo que no corta URLs/decimales + TTS recibe el texto normalizado | `tests/test_voice.cpp` |
| VoiceAssistant (Charla JARVIS: sí/no hablado, avisos de tool, pregunta de aprobación) + turno abierto de VoiceController | `tests/test_voice.cpp` |
| Charla modo JARVIS en AppController (aprobación por voz, aviso de tool lenta, turno en espera al arrancar el agente, "pará"/cola con el agente trabajando) | `tests/test_appcontroller.cpp` |
| ThemeProvider (temas custom, normalización de hex) | `tests/test_theme.cpp` |
| LcColorRow + LcColorPicker (editor de tema, lado QML) | `tests/qml/tst_color_picker.qml` |
| LcSpinBox + LcRadioButton (controles con tema; contraste texto/fondo) | `tests/qml/tst_lc_controls.qml` |
| SetupWizardPolicy.js (asistente inicial: una sola recomendación, paso 3 real) | `tests/qml/tst_setup_wizard_policy.qml` |
| StudiaIndex, StudiaPrompt, StudiaSessionStore, StudiaController (+ integración: servidor de embeddings sólo al abrir la pestaña, puerto ≠ whisper de Charla, `python3` en Linux; indexado desde la app: crear/actualizar índice de una carpeta con el ingestor real, detección de cambios, gate de abstención sólo en corpus grandes, modelo de embeddings en `LLAMACODE_MODELS_DIR`; llama-server de Binarios si no hay propio; "activo" recién con `/health` 200; E2E real con `LC_STUDIA_E2E_LLAMA_SERVER` + `LC_STUDIA_E2E_MODELS_DIR`) | `tests/test_studia.cpp` |
| StudIA: citas `[n]` que no existen se quitan y se avisa (`StudiaTexto::sinCitasInexistentes`); un documento cambiado no conserva vectores del texto viejo (`cuidar_vectores`, SQLite reutiliza ids); actualización y aislamiento entre materias con documentos ficticios (con modelo real: `LC_STUDIA_E2E_CHAT_URL`) | `tests/test_studia.cpp`, `tools/studia/test_vectorizar.py` |
| Ingestor de StudIA (Python; carpetas UNLZ y planas, `--podar`; los PDF pasan por `extract_doc.py`, el mismo lector del chat: tablas y escaneados, un solo motor OCR para todos los documentos, y corre con el Python del lector porque el del sistema en Linux no trae las librerías) | `tools/studia/test_ingest.py` |
| Vectorizador de StudIA (Python) | `tools/studia/test_vectorizar.py` |
| Graficador de StudIA (Python) | `tools/studia/test_graficar.py` |

Los componentes QML sin C++ se testean con el runtime `qml` en offscreen
(`add_test(qml_color_picker ...)`): los archivos reales se copian a
`build_tests/qml_harness/` junto a stubs de `Theme`/`App` (que en el app son
context properties de C++). Un archivo QML resuelve los nombres sin calificar en
SU directorio, por eso conviven copiados en vez de importarse.

### Prompts: verificar contra el modelo, no contra el texto
Los tests de C++ comprueban que la instrucción esté en el prompt; no dicen nada
sobre si el modelo la cumple. Para eso está `tools/studia/probar_modos.py`, que
manda los prompts reales al servidor y revisa el formato que vuelve. No se
engancha a `ctest` porque necesita un llama-server vivo.

    tests.bat Release                 # vuelca los prompts a %TEMP%
    python tools/studia/probar_modos.py "Redes" "modelo OSI capas" "el modelo OSI"

Al tocar los modos con formato estricto (autoevaluación, flashcards, plan),
correrlo sobre 3 o 4 materias distintas antes de dar el cambio por bueno. Dos
cosas se descubrieron así y conviene no volver a intentarlas: el formato puesto
sólo en el prompt de sistema se ignora —va al final del mensaje de usuario— y
pedir una estructura global ("primero las 10 preguntas, después las 10
respuestas") no la sostiene; los pares `P:`/`R:` sí.

### Pendiente de cobertura
Stub HTTP ya disponible: `SseStubServer` en `tests/test_backends_net.cpp` cubre
el stream SSE de `/v1/chat/completions` para RawChatBackend (acumulación de deltas
+ error HTTP). El ciclo del bucle de Loops (sin swap) se cubre en
`tests/test_appcontroller.cpp` con `FakeAgentBackend` + `setTestAgentBackend` +
`runTaskBodyForTest` (body→goal-check→repeat→GOAL_MET / corte por maxIter). El
ensamblado de tool_calls en streaming se cubre en `tests/test_agent_wire.cpp`
(`LlamaAgentBackend::mergeToolCallDelta`, pura). Falta: `/props` (chat-template),
`/v1/embeddings`, y el swap de modelo verify-phase end-to-end (el swap recrea el
backend vía `ensureAgentBackend`, así que no es stubbeable sin un harness cloud
completo; queda como QA manual). Reusar `SseStubServer`.

### Chat-template de Gemma4 (`chat-templates/gemma4-tools-fixed.jinja`)
Es el `chat_template.jinja` **oficial de Google** (no un template propio): al
actualizarlo, copiarlo tal cual de `google/gemma-4-31B-it` en HF. Está duplicado
(bundle qrc en `assets/` + copia del repo root que usan los perfiles de usuario
vía `--chat-template-file`); `bundle_gemma4TemplateKeepsLlamaCppMarkers`
(`tests/test_system_profiles.cpp`) exige que no diverjan y que sobrevivan los dos
marcadores por los que **llama.cpp clasifica el template leyendo su texto**:
`'<|tool_call>call:'` (si falta, no toma el path nativo `peg-gemma4`) y el
comentario `OpenAI Chat Completions:` (si falta, lo trata como outdated y le
aplica workarounds). Perderlos degrada el tool-calling en silencio: el server
levanta y responde 200 igual.

Dos cosas que parecen bugs del template y NO lo son (medidas contra server real,
llama.cpp mainline y beellama v0.3.2):
- **`arguments` como string** (spec OpenAI): el template hace `raise_exception`
  si recibe un string, lo que invita a mandar un objeto. Sería un error: los
  perfiles cloud exigen string, y llama.cpp ya lo deserializa antes de renderizar
  (`func_args_not_string`). Lo fija `parsesTextToolCallFallback`.
- **La rama `image`/`image_url` del template es código muerto** bajo llama.cpp:
  convierte las partes de imagen en un `media_marker` propio (`<__media_XXX__>`)
  ANTES del jinja (`common/chat.cpp`). No "arreglarla": no se ejecuta. Sin
  `--mmproj` el server corta con 500 antes de llegar.

### Benchmark de latencia de Charla (sin micrófono)
`VoiceController` acepta entrada sintética: el audio recorre el MISMO camino que
el del mic (VAD → STT → agente → TTS → playback). Por ControlApi:
`setCharlaSyntheticInput(true)`, `startCharla()` (o `applyCharlaTuneAndStartCharla()`
para medir con el ajuste de voz) y `charlaSimulateUtterance("<wav>")` por frase.
Cada turno deja una muestra en `%LOCALAPPDATA%/LlamaCode/LlamaCode/voice/latency.jsonl`
(`endToFirstAudioMs` = fin de habla → primer audio, más el desglose por etapa).
Generar las frases con el **binario oficial de piper** pasando JSON con escapes
ASCII: por un pipe de Git Bash el texto con tildes llega roto y Piper pronuncia
basura (Whisper después "transcribe" cosas como "símbolo de copyright").
Ojo: el TTS suena por el parlante y una frase que pida acciones de PC las ejecuta.

Medido (RTX 3070 Laptop 8 GB, Qwen3.5 9B, piper es_ES): 1,45–2,15 s por turno con
**whisper-small** (whisper-base es ~0,4 s más rápido pero erra 3 de 5 frases en
español: "doce por treinta y siete" → "c por 37"). whisper-server corre con
`-ac 640` y la mitad de los hilos (ver `VoiceServerManager::kWhisperAudioCtx` /
`whisperThreads`): con el default (30 s de audio, 4 hilos) small tardaba ~2,5 s, y
con 12 hilos le robaba CPU a piper (TTS de 0,6 → 2,3 s).

### QA manual pendiente (sin test automatizado)
Necesitan una sesión de escritorio interactiva con ventanas vivas (no
reproducible en headless/CI), así que sólo se cubre el path de error en
`tests/test_agent_tools.cpp`. La lógica real es **QA manual**:
- **Abrir la app después de tocar QML** (no alcanza con que compile): una página
  en `qml/pages/` que usa componentes `Lc*` necesita `import LlamaCode 1.0` —
  dentro del qrc la resolución por directorio NO cruza carpetas. Sin ese import
  el módulo entero falla al cargar (`LcButton is not a type`) y la app no abre
  ninguna ventana, con el build en verde. Pasó con `DataLabPage.qml`.
- **Editor del harness modular** (Ajustes → Perfiles de agente): la lógica está
  cubierta por `qml_harness_editor`; lo que falta es **verlo**. Duplicar un preset
  → cambiar herencia, tocar dos packs, bajar "Capturas a conservar" a 0 → Guardar
  harness → cambiar de perfil y volver: los cambios siguen y el diff muestra
  exactamente lo tocado. Con la ventana angosta la grilla de 4 columnas no se
  rompe y los chips hacen wrap. Con el agente corriendo, cambiar de perfil rehace
  el system prompt sin reiniciar (mirar el log). Exportar el spec, romperlo a mano
  e importarlo: deja el mensaje de error y NO pisa el perfil.
- **UI Automation** (`DesktopAutomationBackend::controls` / `clickElement`, tools
  `desktop_controls` / `desktop_click_element`): abrir Notepad → `desktop_windows`
  para el id de ventana → `desktop_controls` lista los controles → tomar el
  `controlId` de un botón (ej. menú "Archivo"/"Guardar") → `desktop_click_element`
  lo invoca. Verificar que el clic semántico (patrón Invoke) acciona el control.
- **desktop_observe → visión**: con un perfil con `--mmproj`, confirmar que la
  captura se inyecta como `image_url` y el modelo la describe (el agente VE lo que
  observa). Sin mmproj no se inyecta (gateado por `setVisionAvailable`).
- **Browser teach persistente**: grabar un skill con login (`--user-data-dir` en
  `browser_skills/profiles/<slug>`), cerrar, reproducir → la sesión sigue logueada
  (no re-pide credenciales).
- **Recetas de Teach viejas en monitor escalado**: las grabadas ANTES de `ef70ea3`
  en un monitor a 125/150% quedaron con datos malos horneados (ancla UIA equivocada
  en scope=screen; coords normalizadas mal en scope=window, que mezclaba el bounds
  físico de GetWindowRect con un cursor lógico). El fix de coords no las repara:
  **regrabarlas**. Las grabadas a 100% están bien. Toda coordenada del backend es
  FISICA — ver el comentario de `physicalRectForOrigin` en
  `DesktopAutomationBackend.cpp`.
- **OCR / coordenadas** — hay harness, no hace falta ojo humano:
  `build_tests\Release\qa_ocr_probe.exe [texto]` (Linux: `qa_ocr_probe --window <id> [png]`
  captura y lee una ventana por el mismo camino que desktop_observe/desktop_read_text) (se compila con `tests.bat` pero
  NO está en ctest: necesita escritorio vivo + paquete de idioma OCR). Cruza
  `readText()` contra UIA: si el OCR ubica "Archivo" en (x,y) y
  `controlAtPoint(x,y)` dice "Archivo", dos fuentes independientes coinciden.
  Imprime el acuerdo por pantalla y sale 0 si todas dan >=70%.
  **Correrlo con una app con menús abierta en un monitor ESCALADO (125/150%)**: a
  100% lógico y físico coinciden y taparían cualquier error de espacio de coords.
  Así se cazó el bug de `targetBounds` (acuerdo 10% en el monitor al 150%, hoy 97%).
- **Charla modo JARVIS** (default on; Charla → "Modo JARVIS"): sin abrir antes
  la pestaña Agente, iniciar Charla → el log muestra `[charla] modo agente:
  arrancando agente (agent-jarvis)`. Decir "buscá el clima de mañana" → se oye
  un aviso ("Lo busco.") y DESPUÉS la respuesta (antes el aviso abría el
  micrófono y la respuesta final se perdía). Pedir algo destructivo ("borrá la
  carpeta X") → pregunta "¿Lo hago?"; "no" lo cancela y el agente lo dice. Al
  salir de Charla vuelve el perfil de agente anterior. Con el agente trabajando:
  decir "pará" lo frena ("Listo, lo dejo."); decir otro pedido responde
  "Anotado" y lo hace al terminar; toser o golpear la mesa NO corta nada (el
  monitor exige ~400 ms de voz sostenida). Probar con parlantes, no auriculares:
  el eco del TTS no debería disparar el barge-in.
- **Computer use: protecciones de tipeo** (`desktop_type`/`desktop_key`): sólo
  teclean en la ventana que el agente eligió (target_id, desktop_focus o un clic
  suyo) y `desktop_type` se niega si el campo con foco ya tiene texto (salvo
  `append=true`). Origen: el agente escribió en una nota restaurada del Bloc de
  notas de Win11 y en la app que el usuario tenía adelante. **No probar
  computer use en vivo sobre apps con documentos del usuario** (Notepad restaura
  pestañas sin guardar); la Calculadora es segura.
- **Computer use en segundo plano contra la Calculadora real** — hay harness:
  `build_tests\Release\qa_background_calc.exe` (Linux: `qa_background_calc` contra
  gnome-calculator; con `LLAMACODE_AGENT_DESKTOP` o `scripts/install-agent-desktop.sh`
  va por agent-desktop; correrlo en un Xvfb con Openbox + AT-SPI propios para no tocar
  el escritorio) (se compila con `tests.bat`; en
  ctest sólo `--help` y el guard de offscreen). Abre la Calculadora, hace 3×3= SÓLO
  por UI Automation con el input físico bloqueado, verifica que el visor diga 9 y
  que el puntero no se haya movido, y la cierra. Sale 0 si todo pasó.
- **Update binario E2E con una release real**: `powershell -File
  tests\e2e_update_binary_real.ps1 [-Tag vX.Y.Z-debug]` instala el zip REAL de
  GitHub en una carpeta temporal (hash, procedencia si es >= 0.1.128 y `gh` está
  logueado, `.prev`, `-Rollback`) sin tocar la instalación ni lanzar la app. Baja
  ~2 × 55 MB, por eso no está en ctest.
- **Computer use en segundo plano** (tarjeta "¿Cómo lo hago?" en Agente → "En
  segundo plano"): pedir "abrí la calculadora y hacé 3*3" → la tarjeta aparece
  ANTES de que el modelo arranque; en segundo plano el agente abre `calc` y
  aprieta los botones por UI Automation (Tres, Multiplicar por, Tres, Es igual a)
  sin mover el mouse ni teclear en la app que tengas adelante. En Super Agente no
  pregunta. El fallback de clic físico de `desktop_click_element` /
  `desktop_control_action` queda bloqueado en ese modo (no testeable sin ventana).
- **Cursor por voz** (`cursorOcr` en Charla, off por defecto): activarlo en
  Charla → decir "clic en Guardar" mueve/clickea; decir "no sé si hacer clic en
  Guardar" NO actúa y va al LLM. Con dos textos iguales en pantalla debe negarse
  por ambigüedad en vez de adivinar.

## Build

### Separación Windows / Ubuntu

Las instrucciones `.bat`, `.ps1`, `.lnk`, el registro de inicio, Job Object,
UI Automation y Windows.Media.Ocr que aparecen abajo son específicas de Windows.
En Ubuntu/Linux usar `scripts/build-linux.sh` y `scripts/tests-linux.sh` con
Ninja; la automatización foreground usa X11 (`xdotool`/`wmctrl`), AT-SPI2 y
Tesseract, mientras el scheduler usa `.config/autostart` y los workers usan
grupos Unix/bubblewrap. El plan y la matriz de equivalencias están en
`docs/ubuntu-port-plan.md`.

- Windows: `build.bat Debug NOPAUSE`; `tests.bat Debug`.
- Ubuntu: `./scripts/build-linux.sh Debug`; `./scripts/tests-linux.sh Release`.
- Ambos: configurar con CMake, compilar el binario y ejecutar la suite QtTest;
  por defecto los builds Linux viven en `~/.cache/llamacode/` para evitar
  bloqueos de CMake/Ninja sobre repositorios alojados en NTFS montado; se
  pueden personalizar con `LC_BUILD_DIR` y `LC_TEST_BUILD_DIR`. Los scripts
  espejan automáticamente el checkout NTFS en esa caché nativa.

- **Política actual (desde 2026-06-18): build Release + tests, sin Debug.**
  Compilar solo Release (no Debug) y correr `tests.bat` + el gate de ctest antes
  de commitear. La sección "Testing policy (OBLIGATORIA)" de arriba está vigente.
- App: `build.bat [Debug|Release|Both]` (tiene `pause`; correr con `< nul` para no colgar).
- Tests: `tests.bat [Debug|Release]` (sin `pause`).
- La lógica core vive en la lib estática `llamacode_core`; el app y los tests linkean contra ella.

### Sesiones paralelas: worktree por tarea (preferido)
Si vas a hacer **más de una mejora a la vez**, no compartas el working tree:
```
powershell -File worktree.ps1 -Action new    -Name <tarea>   # ../LlamaCode-<tarea>, rama session/<tarea>
powershell -File worktree.ps1 -Action list
powershell -File worktree.ps1 -Action remove -Name <tarea> [-Force]
```
Cada worktree tiene su propio `build/`, `build_tests/` y `.buildlock/` (gitignored
root-anchored) → compilan en paralelo sin pisarse, y `git add` nunca mezcla hunks
de otra tarea. Comparte el object store: crearlo son segundos. Costo: el primer
build del worktree es full. `remove` sin `-Force` frena si hay cambios sin commitear.

**Por qué importa:** `build_coord.ps1` serializa *quién compila*, NO *qué fuente hay
en disco*. Con un tree compartido, la otra sesión edita `src/` mientras vos compilás
→ "error de compilación que no es mío", hunks ajenos en `CMakeLists.txt`, gate verde
que no corrió sobre tu fuente. Ningún lock lo arregla: la edición pasa fuera del lock.

### Hooks de convivencia (`tools/session_guard.ps1`)
`worktree.ps1` y `build_coord.ps1` son opt-in — hay que *acordarse*. Los hooks los
corre el harness solo, así que son el único punto donde esto se aplica sin
disciplina. Enganchados en `.claude/settings.json` (checkeado al repo):
- **SessionStart** → si el tree ya tiene trabajo sin commitear, lo lista y sugiere
  el worktree. Informativo.
- **PreToolUse(Edit|Write|apply_patch)** → claim por archivo en
  `.buildlock/claims/`. Si otra sesión viva (claim < 90 min) tocó ese archivo,
  **avisa** — no bloquea: un claim stale no debe trabar trabajo legítimo, y un
  choque de edición se arregla con un merge. Un patch multiarchivo reclama todos
  sus encabezados `Update/Add/Delete File`.
- **PreToolUse(Bash|PowerShell)** → **BLOQUEA** git de alcance global
  (`checkout/restore .`, `reset --hard`, `clean -fd`, `stash`, `add -A`/`.`) si hay
  trabajo sin commitear. Es el único caso irreversible. La forma **por path**
  (`git checkout -- src/foo.cpp`, `git add <path>`) pasa siempre: es la salida
  recomendada, no puede caer en el guard.

Ver quién está tocando qué **ahora** (mismo registry, para humanos):
```
powershell -File tools\session_guard.ps1 -Mode status
```
Lista sesiones activas con sus archivos, el estado de las lanes, y lo único
accionable: los **solapamientos** (mismo archivo en dos sesiones vivas). Exit 1 si
hay solapamientos, 0 si no.

Test: `powershell -File tests\test_session_guard.ps1` (fuera de ctest, infra PS).

**Regla: los scripts de infra PS son ASCII puro** (`build_coord.ps1`,
`worktree.ps1`, `tools/session_guard.ps1`). Windows PowerShell 5.1 lee un `.ps1`
sin BOM como ANSI; un carácter UTF-8 dentro de un **string** se decodifica mal y
puede terminarlo (el em-dash `—` = `E2 80 94` → en CP1252 el `0x94` es `”`, que PS
toma como comilla de cierre → ParserError y el hook muere entero). En comentarios
sólo se ve feo; en strings rompe. El test 0 de `test_session_guard.ps1` lo fija.

### Encolamiento inteligente de builds (sesiones paralelas)
Varias IAs/CI pueden correr `build.bat` / `build_auto.bat` / `tests.bat` a la vez.
`build_coord.ps1` serializa por **lane** (`build` y `tests` tienen locks separados,
corren en paralelo entre sí) con un lock atómico (`.buildlock/`, gitignored):
- Si NO hay build en curso → tomás el lock (OWNER), bumpeás versión y compilás.
- Si ya hay uno en curso con la **misma fuente** (fingerprint = hash de
  `src/ qml/ tests/ CMakeLists.txt` con los triples semver neutralizados, para
  que el auto-bump no cuente) → esperás y **adoptás su resultado** (REUSE, no
  recompilás). Si ese build compartido falló, reintentás propio.
- Si es **otra fuente** → esperás tu turno (QUEUE).
- Locks muertos (guardian PID caído) o vencidos (`StaleSec`) se roban solos.
- **Tree compartido en movimiento** (defensa, no cura — la cura es el worktree):
  `acquire` re-fingerprintea tras `-MutationCheckMs` (1200ms, 0 = off) y avisa si
  la fuente está cambiando *antes* de gastar minutos de MSBuild; `release`
  revalida el fingerprint y, si cambió durante el build, publica **DIRTY** en vez
  de OK (exit 12) → nadie adopta por REUSE un artefacto de otra fuente, y los
  `.bat` gritan que el binario/gate no es confiable.
- El "owner" real es un proceso *guardian* oculto (su vida == el lock); `release`
  lo mata. Así el PID sí prueba vida (el powershell que hace `acquire` muere ya).
- Test: `powershell -File tests\test_build_coord.ps1` (fuera de ctest; infra PS/bat).

### Releases y detector de updates
`AppController::checkForUpdates()` pide `/releases/latest` a la API de GitHub y
compara `tag_name` (sin la `v`) contra la versión propia. **Sin releases
publicados el endpoint da 404** y el app cae al `assets/update/latest.json`
bundleado, que trae `newVersion:false` → nunca avisa nada. El detector no está
roto: falta publicar.

La versión vive SÓLO en `project(LlamaCode VERSION ...)` de `CMakeLists.txt`;
`src/LlamaCodeVersion.h` se genera (no hay que tocar main.cpp ni AppController.h).

Linux (sin PowerShell): `scripts/release.sh` — dry run por defecto:
```
scripts/release.sh --bump --channel debug --publish   # sube el patch, commitea, pushea y publica Debug
scripts/release.sh --promote --publish                # el último vX.Y.Z-debug pasa a Prod (mismo commit)
```

**CI de tests** (`.github/workflows/tests.yml`): compila con `BUILD_TESTS=ON` y
corre ctest en Linux y Windows en cada push a `main` y en cada PR.
`tools/release.ps1 -Publish` se niega a taggear si ese workflow no está verde
para el commit (o el anterior, si el commit es sólo el bump de versión), salvo
`-Force`. Flujo: commit → push a main → esperar el CI verde → bump → publicar.

**Rollback del actualizador binario** (Windows y Linux): la versión anterior queda
en `<instalación>.prev`; si la nueva muere con error en los primeros
`LC_HEALTH_SECONDS` (10 s), vuelve la anterior y la nueva queda en `.failed`. A
mano: `scripts\update-binary.ps1 -Rollback` (Linux: `mv` de `.prev`).

Publicar (el tag DEBE ser `vX.Y.Z` o `QVersionNumber` no lo parsea):
```
release.bat                                  # dry run: muestra el plan
release.bat -Publish                         # taggea vX.Y.Z, pushea y crea el release
powershell -File tools\release.ps1 -Version 0.2.0 -Publish
```
Ojo: **en la máquina de desarrollo el aviso casi nunca aparece**, porque cada
build corre `bump-patch.bat` y deja la versión local por encima del último tag.
Para probar el popup hace falta un binario con versión menor a la publicada.

**Binarios precompilados (camino normal de "Actualizar").** Pushear un tag
`vX.Y.Z` / `vX.Y.Z-debug` dispara `.github/workflows/release-binaries.yml`:
compila en windows-2025 y ubuntu-24.04 (Debug para `-debug`: en MSVC ya es
optimizado y usa las DLL release de Qt, sólo se excluye el PDB), empaqueta con
`scripts/package-windows.ps1` (windeployqt + CRT app-local) y
`scripts/package-linux.sh` (linuxdeploy, glibc >= 2.39), instala el paquete con
el actualizador real, prueba que arranque y sube a la release
`LlamaCode-<tag>-windows-x64.zip` / `LlamaCode-<tag>-linux-x64.tar.gz` + `.sha256`
(~30 min después del tag). El app elige el asset de su SO
(`selectReleaseAsset`, exige hash: digest de GitHub o `.sha256`) y "Actualizar"
escribe `scripts/update-binary.ps1|.sh` (van en el qrc) a TEMP y lo corre en una
consola visible: baja, verifica SHA-256, espera a que el app cierre, cambia la
carpeta entera (rename; rollback si falla) y relanza. Datos de usuario no se tocan.
- Dónde instala (`binaryInstallDirFor`): una instalación binaria (tiene
  `llamacode-install.json`, lo escribe el empaquetado) del mismo canal se
  actualiza en su lugar; un checkout git o el otro canal **migran** a
  `%LOCALAPPDATA%\Programs\LlamaCode[-Debug]` (Linux: `~/.local/opt/LlamaCode[-Debug]`)
  y se repuntan los accesos directos (menú Inicio, escritorio, barra de tareas,
  `HKCU\...\Run`; en Linux `.desktop` y autostart) que apuntaban al exe viejo.
  El checkout queda intacto (ya no hay `reset --hard`).
- Linux: el menú, el autostart y el relanzado pasan por `<instalación>/llamacode`,
  un lanzador que escribe `update-binary.sh` en cada update: limpia el Qt de un
  wrapper de desarrollo (`LD_LIBRARY_PATH`, rutas de plugins/QML) y hace
  `set -a; .` de `~/.config/llamacode/launcher.env`. Ese archivo lo crea el app
  en el primer "Actualizar" con sus `LLAMACODE_*` (perfiles compartidos en NTFS,
  model roots, raíces `C:`/`D:`) y **nunca lo pisa**: sin él una instalación
  binaria lanzada desde el menú abría sin los perfiles del wrapper. El app pasa
  `--legacy-launcher $LLAMACODE_LAUNCHER`: los `.desktop`/autostart que lanzaban
  ese wrapper pasan al lanzador (match de ruta completa: `llamacode` es prefijo
  de `llamacode-debug`) y un `.desktop` propio con el mismo id queda como `.bak`.
  tesseract/xdotool/wmctrl/bwrap no van en el paquete: el script avisa si faltan.
  Corrido a mano (`curl | bash`) escribe `launcher.env` con las `LLAMACODE_*` de
  la shell; si el `.desktop` actual corre un wrapper que define `LLAMACODE_*` y
  no hay `launcher.env`, **no toca el menú** (avisa qué hacer).
- Seguridad del update Linux: `package-linux.sh` graba `minGlibc` (el símbolo
  GLIBC_ más nuevo del paquete) en `llamacode-install.json` y el script se niega
  a instalar en un sistema más viejo; el app ni lo intenta con glibc < 2.39
  (`linuxBinaryMinGlibc`, piso del runner ubuntu-24.04;
  `linuxBinaryGlibcFloorMatchesCiRunner` lee el workflow y falla si el runner
  cambia sin actualizar el piso) y usa el bootstrap. La versión anterior queda en
  `<instalación>.prev`; si la nueva muere con código != 0 en los primeros
  `LC_HEALTH_SECONDS` (10) se restaura sola (la rota queda en `.failed`).
  `update-binary.sh --rollback` / `update-binary.ps1 -Rollback` vuelven a
  `.prev` a mano en cualquier momento. Salir
  con 0 no es falla: es el handoff a una instancia ya abierta. La app relanzada
  NO hereda el lock del update (`9>&-`): si no, trababa el próximo "Actualizar".
- El paquete trae los plugins de plataforma `xcb`, `offscreen` y Wayland.
  linuxdeploy y su plugin Qt están **fijados por tag + SHA-256** en
  `package-linux.sh` (corren dentro del build que después se firma; antes se
  bajaba `continuous`). El plugin fijado no despliega `wayland-shell-integration`,
  `-decoration-client`, `-graphics-integration-client` ni `networkinformation`:
  se copian a mano con `--deploy-deps-only` y el script falla si falta alguno.
  Para actualizar los tags: nuevos hashes, empaquetar local y comparar la lista
  de archivos contra el paquete anterior (`find usr | sort`) + smoke test. El CI
  arranca el paquete por el lanzador, con `launcher.env` y un `LD_LIBRARY_PATH`
  hacia Qt, en Xvfb y en offscreen.
- **Procedencia firmada**: los jobs de build de un tag corren
  `actions/attest-build-provenance` sobre el paquete (Sigstore, gratis por ser
  repo público). `update-binary.sh` y `update-binary.ps1` lo verifican con `gh attestation verify
  --signer-workflow <repo>/.github/workflows/release-binaries.yml` para
  versiones >= `ATTESTED_SINCE` (0.1.128) si `gh` está logueado: si falla, no
  instala; sin `gh` avisa y sigue (el SHA-256 sólo prueba que la descarga
  coincide con el asset, no quién lo subió). `LC_REQUIRE_ATTESTATION=1` la exige
  siempre (y sin `gh` logueado no instala). El `gh` 2.45 de Ubuntu no tiene
  `attestation`: cuenta como "no se puede verificar" (avisa y sigue), no como
  firma inválida; con eso bloqueaba todo update. Probar la firma sin release:
  `gh workflow run release-binaries.yml -f tag=<tag existente> -f upload=false`
  (firma los artifacts del run) y `gh attestation verify` sobre lo bajado con
  `gh run download`. A mano: `gh attestation verify <archivo> --repo cristianlukas/UNLZ_Llamacode`.
- Limpieza: la copia `llamacode-update-binary-<pid>.sh` en TMP se borra sola al
  terminar; el app borra las de updates anteriores (el `.ps1` de Windows no se
  puede borrar a sí mismo); un update exitoso borra `<instalación>.failed`.
- Cada SO se publica por separado (`release-binaries-upload.yml`): si falla el
  build de Windows, el paquete Linux igual llega a la release.
- Release sin assets (vieja, o el CI todavía compilando): un checkout cae al
  bootstrap que compila; una instalación binaria no ofrece el update hasta que
  aparezcan. `updates/fromSource=true` (QSettings) fuerza el bootstrap.
- Instalar sin compilar: `$env:LC_CHANNEL='debug'; irm .../scripts/update-binary.ps1 | iex`
  (o `curl ... update-binary.sh | bash -s -- --channel debug`).

**Fallback: "Actualizar ahora" desde fuente** lanza `scripts/bootstrap.ps1` en una consola aparte
(`-NoExit`: el update tarda minutos y si falla el error tiene que quedar a la
vista). El app le pasa `LC_DIR` con **la instalación que está corriendo**
(`installRootForExePath`: sube desde el exe hasta el checkout con
`CMakeLists.txt` + `scripts/bootstrap.ps1`). Sin eso el bootstrap clona en
`%USERPROFILE%\LlamaCode`, mata la app y actualiza *otra* copia — el síntoma era
"se cierra y no actualiza".

El bootstrap hace `git reset --hard origin/main` sobre `LC_DIR`, así que **aborta
si el destino tiene cambios sin commitear** (forzar con `LC_FORCE=1`), y recién
cierra la app justo antes del build: si algo falla antes, el usuario se queda con
su versión vieja andando.

Tests: `powershell -File tests\test_release_script.ps1` y
`powershell -File tests\test_bootstrap_script.ps1` (fuera de ctest, infra PS).
En ctest: `githubReleaseToUpdateFlag` e `installRootForExePath`
(`tests/test_appcontroller.cpp`).
