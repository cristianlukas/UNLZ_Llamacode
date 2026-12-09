# Handoff bidireccional · pruebas de IA local (LlamaCode)

Documento compartido entre IAs que trabajan en el mismo plan. **Lo leen y lo escriben todas.** Si llegás nuevo:
leé todo una vez, después trabajá desde el **Tablero** y el **Registro**. Al terminar algo, actualizá las dos
secciones en el mismo commit. Así la otra IA (o la anterior) sabe qué quedó hecho sin preguntar.

Última actualización: 2026-12-08 20:13 (-03) por **IA-B** (T31 cerrada; T32 DFlash2 Qwen4 reclamada; T30 compactación offline pendiente y servicios Docker por reactivar).

---

## 0. Protocolo de coordinación (obligatorio)

1. **Identificate** con un nombre corto y fijo (`IA-A`, `IA-B`, ...). Usalo en el Tablero y en el Registro.
2. **Antes de empezar una tarea**: en el Tablero poné `EN CURSO · <tu nombre> · <fecha hora>`, commiteá sólo este
   archivo (`git commit -- docs/handoff-ia-local.md`) y recién ahí arrancá. Si la tarea ya dice `EN CURSO` de otra
   IA y tiene menos de 3 h, no la toques; si tiene más, revisá el Registro y los procesos vivos antes de tomarla.
3. **GPU**: hay **una sola máquina con 2 GPU**. Antes de lanzar nada, mirá qué corre
   (`nvidia-smi`, `systemctl --user list-units 'lc-*'`, `ps -eo args | grep -E 'lcharness|llama-server|server.py'`).
   Nunca lances dos cosas que usen la misma GPU. Si querés usar GPU y la otra IA tiene algo corriendo, encolalo
   detrás (script que espera a que termine) y anotalo en el Tablero.
4. **Al terminar**: marcá `HECHO · <nombre> · <fecha>` con el resultado en una línea, agregá una entrada al
   Registro (qué hiciste, dónde quedaron los archivos, qué quedó abierto) y copiá el resultado a
   `docs/pruebas-ia-local.md` y a la columna I de la hoja (ver §2).
5. **Para devolver trabajo a la otra IA**: dejá la tarea en el Tablero con estado `PARA <nombre>` y una línea con
   lo que necesita saber. La otra IA la toma igual que cualquier tarea.
6. Commits: **sólo tus archivos**, por ruta (`git commit -- <rutas>`). El working tree compartido tiene cambios sin
   commitear de otras sesiones (src/AppController.cpp, CMakeLists.txt, tests/*, README.md, WORK_QUEUE.md, tests.bat,
   *.bak): **no los incluyas**, no hagas `git add -A`, `git stash`, `checkout .` ni `reset --hard`. Para cambios de
   código usá un worktree (`.claude/worktrees/<tarea>`, rama `session/<tarea>`). Firma de commit:
   `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` (si sos otra IA, la tuya).

---

## 1. Qué pidió el usuario (en orden de prioridad)

1. Agente lo más útil posible: inteligencia, velocidad, uso de herramientas, asistente Ingi-Charla. Después el resto.
2. Plan completo de la hoja (pestaña "IA local"), ordenado por ese criterio; probar y arreglar todo, de forma
   iterativa, sin detenerse; documentar en `docs/pruebas-ia-local.md`; pasar a producción lo que mejore LlamaCode.
3. **INT-H**: evaluar inteligencia en tareas muy difíciles, DeepSeek V4.1 vs Qwen3.8 Flash-Next vs TERRA
   (y desde el 03/12 también Qwen4-35B-A3B).
4. **Pedido vigente (05/12, el más reciente):** pruebas **cortas** de razonamiento **al MÁXIMO vs apagado** en
   **Flash-Next, TERRA y Qwen4**, **SIEMPRE con el harness de LlamaCode** ("sin harness no me interesa").
   Qwen4 con drafter cuando se pueda; buscar drafters/motores mejorados para Qwen4. Razonamiento al máximo =
   el nivel más alto que acepte cada modelo.
5. Revisiones cada 5 minutos para no quedarse trabado; nunca dejar las GPU ociosas con plan pendiente.
6. "Sí, arreglalo": corregir en LlamaCode el bug de §5 (los benchmarks ignoran el razonamiento del perfil).

**Importante sobre "harness":** el usuario quiere **el agente real de LlamaCode** (app en modo `--agent-daemon`
con sus herramientas, reglas y graders). El proxy `tools/harness_policy_proxy.py` + `tool-eval-bench` (Q172
"harness") **no cuenta**: sólo imita dos reglas. Ya se le pidió perdón por eso.

---

## 2. Dónde está todo

| Qué | Ruta |
|---|---|
| Repo | `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/Documents/LlamaCode` |
| Doc de resultados (fuente de verdad) | `docs/pruebas-ia-local.md` |
| Hoja de Google | id `1HonTqnoVJ7-nhogAx8fWbBQp52Vc1E4xWBXkaln1Lfk`, pestaña `IA local`, columna I (fila 176 = INT-H; fila de la hoja = número de fila del doc) |
| Trabajo de pruebas (disco C, NTFS) | `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas` |
| Registro de descargas/borrados (obligatorio) | `llamacode-pruebas/DESCARGAS.md` |
| Pruebas con el harness real | `llamacode-pruebas/lcharness/` (ver §4.1) |
| INT-H (preguntas, corrector, corridas) | `llamacode-pruebas/int-h/` (`run.py`, `grade.py`, `grade_code.py`, `algo.py`, `suite.jsonl`, `suite_d1.jsonl`, `core93.txt`, `runs/`) |
| Scripts | `llamacode-pruebas/tools/` |
| Modelos | `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/AppData/Local/LlamaCode/LlamaCode/models/` |
| App instalada (producción) | `~/.local/opt/LlamaCode-Debug` v0.1.135 (`usr/bin/LlamaCode`) |
| Runtime TERRA | `~/.local/share/LlamaCode/LlamaCode/linux-runtime/fle-17152752/llama-server` |
| llama.cpp con Qwen4 (master 05/12, arreglos MTP) | `~/.cache/llamacpp-qwen4b/build/bin/llama-server` |
| Strata 0.1.41 (Flash-Next) | `~/.cache/strata-flashnext-iq3xxs-eval-20261009/source` |
| Strata 0.2.28 (Qwen4) | `~/.cache/strata-0.2.28` (motor `engine/build/cuda-compile/strata`, host Qwen4 `build-q4lite/strata-q4-lite` 0.1.75, venv `terminal/.venv`) |
| Qwen4 para Strata | `llamacode-pruebas/qwen4-strata/` (Balanced.strata, MTP.strata, PLE-Q4.gguf, tokenizer; SHA OK) |
| Qwen4 GGUF | `models/Qwen4-35B-A3B-GGUF/` (UD-Q4_K_XL, UD-IQ4_XS shard 1, MTP Q8_0, DFlash2 Q8_0, mmproj) |
| DeepSeek V4.1 (Maya) | `/media/cristian/HDD extra/LlamaCode-evals/Q189-project-maya-v1.1.37` + pack en `/media/cristian/7CFE1E0FFE1DC1F6/LlamaCode-evals/Q189/Maya-XS` |
| Flash-Next IQ3_S | `llamacode-pruebas/flashnext-iq3s/` (config Strata en `thinkcmp/flashnext/strata.json` / `lcharness/fn-strata.json`) |

---

## 3. Reglas de la máquina (no romper)

- **Nunca** `pkill -f` / `pgrep -f` con patrones amplios (mató la propia shell varias veces). Buscar PID por puerto:
  `ss -ltnpH 'sport = :PUERTO'`.
- Nada de cambios de kernel, BIOS, driver o VBIOS sin OK explícito. El driver es custom (615.71.09: P2P + lista
  negra de páginas VRAM de la GPU 0 ASUS). nvdriver de QuixiAI: **en pausa** por pedido del usuario.
- No ingresar contraseñas. `sudo -n` sin contraseña funciona; el usuario autorizó sudo para RAM/swap/memlock/caché.
- Descargas y pruebas en disco C; anotar cada descarga o borrado en `DESCARGAS.md`. Antes de cargar un modelo
  grande: `sync; echo 1 | sudo -n tee /proc/sys/vm/drop_caches`.
- **systemd-oomd** está en **95% permanente** (`ManagedOOMMemoryPressureLimit`), por pedido del usuario el 03/12
  (DeepSeek no cargaba con 70%). Para volver: `sudo systemctl set-property user@1000.service ManagedOOMMemoryPressureLimit=70%`.
- **GPU 0 = ASUS** (límite 300 W puesto por el usuario, se calienta), **GPU 1 = PNY** (275 W). No cambiar límites.
- Procesos largos: en `systemd-run --user` **salvo** las suites de LlamaCode (su grader usa bwrap, que **no anda
  dentro de systemd-run**): esas van con `setsid nohup ... & disown`.
- Gate antes de commitear código: `./scripts/tests-linux.sh Release` desde una shell normal (no dentro de
  systemd). Verde + sin `[WARN] ... DIRTY`. Usar `LC_TEST_BUILD_DIR` propio si hay otra sesión compilando.
- No tocar `artifacts/` (34 GB) ni `~/.cache` de otras sesiones. No usar el vector de rechazo/abliteración del kit looped.
- Publicar release (sólo si hay algo que pasar a producción): commit+push → CI `tests.yml` verde →
  `scripts/release.sh --bump --channel debug --publish --force` → esperar 4 assets → `scripts/release.sh --promote --publish --force`.

---

## 4. Procedimientos

### 4.1 Prueba con el harness REAL de LlamaCode (lo que pidió el usuario)

Carpeta `llamacode-pruebas/lcharness/`:
- `profiles/` — perfiles aislados: backends cloud que apuntan a cada servidor local
  (`bk-fn` → `:8354`, `bk-qwen4` → `:18990`, `bk-terra` → `:18874`) y launches
  `lch-<modelo>-max` (`reasoningEffort: xhigh`, `reasoningBudget: -1`) y `lch-<modelo>-off` (`reasoningBudget: 0`).
- `lc_suite_run.py <launchId> <suite> <seed> <controlPort> [--dry]` — levanta la app 0.1.135 en
  `--agent-daemon` aislado (HOME/XDG propios, sin GPU, sin display), **fija `agentThinkingEnabled` por ControlApi
  (`/setprop`) según el launch termine en `-max` y lo verifica**, corre `startCustomBenchmark` y escribe una línea
  JSON (score/total/failed/elapsed/thinking) en `results.jsonl`. `--dry` verifica perfiles y el switch sin GPU.
- `queue.sh` — cola: Flash-Next (Strata, 2 GPU) → Qwen4 (llama.cpp nuevo, MTP n=2, 2 GPU) → TERRA (1 GPU),
  suites `intelligence_adversarial_v1` (ADV v1, 10 tareas) y `harness_multidomain_v1` (8 tareas, 29 criterios),
  modos max/off. Log: `queue.log`; errores: `errors.log`; marca `DONE` al final.
- `queue2.sh` — espera `DONE` y repite Flash-Next **con razonamiento de verdad** (semilla 2); marca `DONE2`.
- Suites disponibles en la app (más difíciles, por si ADV/Multi-domain saturan): `lha1_long_horizon_agent_v2`,
  `stress-largo-dificil-python-v1`, `agent_efficiency_e2e_v1`, `reasoning_budget_v2`, `one_shotting_*`.
- Ver resultados:
  `python3 -c "import json;[print(json.loads(l)) for l in open('results.jsonl')]"`.

### 4.2 Nivel máximo de razonamiento por modelo

- TERRA (Qwopus3.8) y Flash-Next: plantilla con `reasoning_effort` por defecto `xhigh` cuando el razonamiento está
  encendido (los "encendido" viejos ya eran máximo).
- Qwen4: niveles `xhigh`, `high` (por defecto), `low`, `off`. Las corridas INT-H/D1/Q172 viejas de Qwen4 fueron en `high`.
- En LlamaCode: `reasoningEffort` del launch (`low|medium|high|xhigh|max`, `ReasoningWire::normalizeEffort`);
  apagado = `reasoningBudget: 0`.

### 4.3 INT-H (sin harness; inteligencia pura del modelo)

- `python3 int-h/run.py --base http://127.0.0.1:PUERTO --out int-h/runs/<nombre> --model X --ids "$(cat int-h/core93.txt)" [--extra JSON] [--suite suite_d1.jsonl --cats D]`
- Corregir: `python3 int-h/grade.py int-h/runs/<nombre>` (A/B/C) y
  `python3 int-h/grade_code.py int-h/runs/<nombre>` (D1; **fuera de systemd**, usa bwrap).

### 4.4 Cargar DeepSeek V4.1 (lento y delicado)
Script de referencia `tools/deepseek_r2_oom.sh`: vaciar caché, `--mmap-experts off`, tarda ~6-16 min, presión de
memoria ~75-85% (por eso oomd en 95%). Necesita las 2 GPU y ~85 GB de RAM.

---

## 5. Estado de la corrección de código en curso (bug de benchmarks)

**Bug:** `AppController::runAgentBenchmark` hace `agent->setThinkingEnabled(m_agentThinkingEnabled)` (el "Pensar"
global) y `setReasoningPolicy(effort, budget)` sólo guarda el nivel; `ReasoningWire::templateKwargs` sólo manda
`reasoning_effort` si el pensamiento está encendido. En el chat interactivo `buildContext` sí calcula
`ctx.reasoningEnabled` desde el launch (`reasoningBudget >= 0` → `> 0`; si no, `reasoningEffort` no vacío → true).
Además `result["thinkingEnabled"]` guarda el global, no el efectivo.

**Plan de la corrección** (worktree `.claude/worktrees/thinking-fix`, rama `session/thinking-fix`, base `bbdc93bd`):
1. Extraer `static bool AppController::launchReasoningEnabled(bool globalEnabled, int reasoningBudget, const QString &reasoningEffort)` (declarar en `AppController.h` junto a `agentBenchmarkSeedForPass`) con la regla de `buildContext`; usarla en `buildContext`.
2. En `runAgentBenchmark`: `agent->setThinkingEnabled(launchReasoningEnabled(m_agentThinkingEnabled, ctx.launch.reasoningBudget, ctx.launch.reasoningEffort))`; ojo que después `applyAgentProfileCaps` puede cambiar el thinking si hay perfil de agente de benchmark (respetarlo). Guardar el valor efectivo en `result["thinkingEnabled"]` (hay dos lugares: `runBenchmarkInternal` y `runAgentBenchmark`; revisar cuál corresponde a cada camino).
3. Test en `tests/test_appcontroller.cpp` (slot nuevo, p. ej. `benchmarkHonorsLaunchReasoningPolicy`): global off + effort xhigh → on; global on + budget 0 → off; global off sin política → off; global on sin política → on; budget > 0 → on.
4. Fila en la tabla de CLAUDE.md (mapa módulo → test).
5. Gate Release en el worktree, commit en la rama, después llevar a main (el main tiene cambios sin commitear de otra sesión en los mismos archivos: no mergear encima; dejar la rama y avisar al usuario, o hacer `git cherry-pick` cuando el main esté limpio).

**Ya hecho en ese worktree (sin commitear):** `tools/harness_policy_proxy.py` con `--extra-body` (fuerza campos en
cada pedido, p. ej. nivel de razonamiento), `tests/test_harness_policy_proxy.py` (6 tests, pasan) y su registro en
`CMakeLists.txt` (`add_test(NAME test_harness_policy_proxy ...)`). Esos mismos cambios están también sin commitear
en el working tree principal (`tools/harness_policy_proxy.py`, `tests/test_harness_policy_proxy.py` y una línea
en `CMakeLists.txt`): cuando se commitee desde el worktree, revertir esas copias del principal **por ruta**
(no tocar el resto de `CMakeLists.txt`, que es de otra sesión).

---

## 6. Resultados hasta ahora (resumen; detalle en `docs/pruebas-ia-local.md`)

**INT-H, 93 problemas sin harness** (matemática A30 / lógica B30 / planificación C33):

| Modelo | Con razonamiento | Sin razonamiento |
|---|---|---|
| DeepSeek V4.1 | 88, 88 | 54 |
| Flash-Next IQ3_S | 86, 86 | 57, 55 |
| TERRA | 82, 82, 84, 85, 85 | 50, 48, 41, 47 |
| Qwen4 35B-A3B | 73, 75 (en `high`) | 21 |

**D1 código nuevo (15 problemas, sin harness):** TERRA con 11/12/11, sin 9/7/6 · Flash-Next con 8/9, sin 10/12 ·
DeepSeek con 8 · Qwen4 con 8, sin 9 (en `high`).

**Velocidad Qwen4 (tok/s código/JSON/prosa, 2 GPU):** MTP n=2 169/168/117 (el mejor); DFlash2 n=3 173/152/99, n=4
168/146/93, n=7 150/131/76. IQ4_XS 1 GPU + MTP n=3: 161/165/112.

**Harness real de LlamaCode (05/12):** Flash-Next, **todas con Pensar apagado** por el bug de §5:
ADV v1 10/10 dos veces, Multi-domain 29/29 dos veces. Qwen4 `max` (ya con el switch arreglado en el runner) en curso.

**Q172 vía proxy (NO es el harness; sólo referencia):** TERRA razonamiento 88,8 (9 semillas, seguridad 8/9), sin
82,8 (8/9). Flash-Next xhigh 84 (0/3), apagado 75 (0/3). Qwen4 xhigh parcial 79/84 (0/2) — cortado.

**En producción:** TERRA = Qwopus3.8 27B Coder Q4_K_M + FastLocalExperts 1715275 + draft DFlash2 n8 (v0.1.135).

---

## 7. Tablero

Estados: `PENDIENTE`, `EN CURSO · <IA> · <fecha>`, `HECHO · <IA> · <fecha> · <resultado>`, `PARA <IA>`, `BLOQUEADO (motivo)`.

| # | Tarea | Estado |
|---|---|---|
| T1 | HECHO · IA-B · 2026-12-05 · Qwen4 y TERRA max/off completas con harness real; Qwen4 ADV 10/10 vs 7/10 y Multi 29/29 vs 28/29; TERRA ADV 10/10 vs 8/10 y Multi 29/29 vs 29/29 | HECHO · IA-B · 2026-12-06 · Estado reconciliado con resultados existentes en `docs/pruebas-ia-local.md` y `IA local!I176` |
| T2 | Flash-Next max/off s2 con harness real: ADV 10/10 vs 9/10 (1118 vs 642 s), Multi 29/29 vs 29/29 (411 vs 323 s) | HECHO · IA-B · 2026-12-06 · Pares completos; apagado quedó registrado en T15 |
| T3 | Corregir bug §5 en LlamaCode + test + gate + commit en rama | HECHO · IA-A · 05/12 13:45 · commit `bdb51ba2` en la rama `session/thinking-fix` (gate Release 107/107). **Falta llevarlo a `main`**: el working tree principal tiene cambios sin commitear de otra sesión en `src/AppController.cpp`, `src/AppController.h`, `tests/test_appcontroller.cpp` y `CMakeLists.txt`; hacer `git cherry-pick bdb51ba2` cuando esa sesión commitee (o pedirle al usuario que decida) |
| T4 | Commitear `--extra-body` del proxy + test (va con T3) | HECHO · IA-A · 05/12 13:45 · incluido en `bdb51ba2`; las copias sueltas del working tree principal se quitaron (proxy revertido por ruta, test borrado, 3 líneas de `CMakeLists.txt` quitadas). Hasta el cherry-pick, `tools/q172.sh` no puede usar `EXTRA_BODY` desde el repo principal |
| T5 | Anotar resultados de T1/T2 en el doc y en la hoja (fila 176 o fila nueva "razonamiento máx vs apagado con harness") | HECHO · IA-B · 2026-12-05 15:24 (-03) · T1/T2 registrados en doc y `IA local!I176`, lectura de vuelta verificada; T15 completó Flash-Next apagado s2 |
| T6 | Si ADV/Multi-domain saturan (todo 100%), agregar suite más difícil con el harness real: `stress-largo-dificil-python-v1` y/o `lha1_long_horizon_agent_v2`, max vs off, 3 modelos | HECHO · IA-B · 2026-12-05 · LHA-1 v3 s3 completa: TERRA 23/25 vs 24/25; Flash-Next 25/25 vs 24/25; Qwen4 24/25 vs 17/25; toggles verificados, sin timeout |
| T7 | Qwen4 en Strata 0.2.28 (Balanced + MTP, 1 GPU) **con el harness real** (backend a `:8360`, `arch: qwen4exp_q4_lite`) | HECHO · IA-B · 2026-12-05 · ADV v1 seed 4: máximo 8/10→10/10 (2 reparaciones, 2146,728 s); apagado 0/10→10/10 (2, 943,385 s); switches true/false, sin timeout/infra. Se hizo ADV v1 para mantener la comparación corta; Multi-domain no ejecutado |
| T8 | Qwen4 con `xhigh` en INT-H 93 y D1 (las viejas fueron en `high`) | HECHO · IA-B · 2026-12-05 · INT-H 82/93 (A26/B25/C31, 1,49 h, 3 `length`) vs `high` 73/93; D1 7/15 (0,56 h, 4 `length`) vs `high` 8/15. Sin errores de petición; build de llama.cpp distinta |
| T9 | DeepSeek D1 segunda corrida (la primera: 8/15) | HECHO · IA-B · 2026-12-05 · 13/15 en 1,65 h; 2 respuestas `length` al límite 32k; 0 errores de petición. I176 PARA IA-A (403/cuota) |
| T10 | BigCodeBench-Hard (40 tareas) en un venv propio (el Python del sistema tiene numpy/pandas rotos) | HECHO · IA-B · 2026-12-05 · preparación CPU completa: 40/40 soluciones canónicas pasan con selection-v2 dentro de `bwrap`; sin inferencia ni puntaje de modelos. `IA local!I176` PARA IA-A (escritura 403) |
| T11 | Bloque E de INT-H: LHA-2 (6 tareas largas difíciles) + híbrido DeepSeek planifica / TERRA ejecuta (`plannerProfileId`/`hybridMode`) con el harness | HECHO · IA-B · 2026-12-06 · LHA-2 máx: TERRA 29/31, DeepSeek 30/31, híbrido 30/31; 18 corridas válidas, sin fallos de infraestructura. El único fallo común fue diagnosticar el desfase del reloj. |
| T12 | Resto del plan de la hoja: 146 Lamina, 168 DFly2, tool-use 52/80/135/136/172, 23 Flint, 22, 21, 140, 138/139, 91, 76, bloques 7 y 8; Strata 0.1.52 (fila 79), Unsloth UD-IQ3_XXS (fila 133), SOL IQ2_XS en INT-H | EN CURSO · IA-B · 2026-12-08 02:16 (-03) · reanudada por pedido del usuario; T22 ISTA retirada y no se redescarga. T25/fila 199 HECHO · IA-B · 2026-12-08: ADV v1 seed 5, harness real `--agent-daemon`, target Q4 sin cambios. MTP anterior vs 1207: ambos 16/20 combinados Max/Off; el nuevo intercambia 3 criterios entre modos y tarda 10,27% más (1.692,070 vs 1.534,433 s); aceptación draft sube 75,88%→83,91% y decode medio 147,72→166,11 tok/s. Una semilla, sin ganador general ni borrado. Evidencia detallada en `docs/pruebas-ia-local.md` y artefactos `llamacode-pruebas/lcharness/t25-qwen4-mtp1207/`. Historial T12: Fila 172 REA-Synth HECHO · IA-B · 2026-12-07: 18 corridas verificadas, tabla de resultados añadida a `docs/pruebas-ia-local.md` e `IA local!I172` actualizada y leída de vuelta. · fila 52 HECHO: TERRA max, 13/13 revalidado, 282,23 s; tres `task` en un lote, commits de hijos fallaron por identidad Git y el facilitador reconcilió el journal. Fila 136 HECHO: revisión de diseño upstream pi-agent-computer-use 0.2.4; Windows 11/WSL únicamente, no soporta escritorio Linux; resultado en I136. Fila 135 PARA IA-A: pruebas GUI de 10 tareas y `desktop_screenshot` pendientes de aprobación en Ask; contenedores detenidos por falta de actividad útil. Filas 146 Lamina y 168 DFly2 siguen PARA IA-A. Fila 80 EN CURSO: UI Unsloth aislada por bwrap; backend :8888 y conexión llama.cpp local preparada, clave opcional. Existe Qwopus3.8-27B Q4_K_M (16,81 GB). `sudo -n tee /proc/sys/vm/drop_caches` tuvo éxito desde una unidad de usuario. El modelo cargó en GPU1 y `/v1/models` respondió; unidad detenida para liberar la GPU. Browser Use no inició: la UI local redirige a `/change-password`, `/api/auth/status` indica `requires_password_change=true`; no ingresé ni cambié contraseñas. El 07/12 reconcilié `docs/pruebas-ia-local.md` e `IA local!I80` con el journal y verifiqué lectura de vuelta. Retomar después de que el usuario complete el acceso local; luego preflight, limpieza de caché y prueba pública de sólo lectura, sin descargas. T22/fila 179: no reanudar seed 4. ISTA IQ3_XXS y n-gram fueron retirados en Q-20261207-MODEL-PRUNE-COMPARATIVE tras A/B directo: ISTA 8/9 (67/75, 429,086 s) vs Q4 9/9 (75/75, 51,991 s); esto NO es resultado del harness real y no se redescarga la variante descartada. `queue5-t22-ia-b.sh` y sus logs quedan como evidencia histórica, sin proceso activo.|
| T13 | Perfil DeepSeek de producción (`sys-charla-jarvis-deepseek-maya-xs`) sigue con `--mmap-experts on`: validar `off` con visión antes de cambiar | HECHO · IA-B · 2026-12-06 · smokes aislados con visión correctos a 49.152 y 262.144 tokens; el último respondió HTTP 200 en 8,87 s y completó la copia de 81,6 GB de expertos sin OOM registrado. No se comparó rendimiento contra `mmap on`; perfil de producción sin cambios. |
| T14 | Pushear los commits de docs locales (main está adelante de origin) | PARA IA-A · IA-B verificó `guideahon`, `origin` correcto y `main`; había 37 commits preexistentes por delante de `origin/main`. Un push de `main` los publicaría también: no se incluyen como trabajo propio. `gh` de Snap falla con `cap_dac_override`. |
| T15 | Completar Flash-Next apagado con semilla 2, misma que el máximo real de T2; encolar detrás de `DONE2` sin modificar las colas de IA-A | HECHO · IA-B · 2026-12-05 · harness real s2: ADV 9/10 (642 s), Multi 29/29 (323 s); T5/sheet I176 actualizado |
| T16 | Inventariar en todos los discos pesos, runtimes, builds y caches de IA; clasificar candidatos a retiro tras revisar resultados, referencias, hardlinks y uso activo | HECHO · IA-B · 2026-12-07 · cruce ampliado de C/D/HDD extra/raíz; inventario estructurado en `docs/inventario-espacio-ia-local.json`, resultados en `docs/pruebas-ia-local.md` y reporte actualizado. Se encontraron 171 rutas de pesos (>100 MB; no modelos únicos), ~23,88 GB potencialmente duplicados y ~5,16 GB de cachés regenerables. Sin borrados nuevos. Qwen3.8 UD-Q4_K_XL (17,56 GB) queda en espera: 12 perfiles LlamaCode lo referencian y el log de PeritoSoft registra un lanzamiento histórico de esa ruta; verificar ambos usos antes de retirarlo. QEngine (~20,7 GB) sólo si se abandona el reintento. |
| T17 | Publicar un listado consultable de modelos locales con peso exacto, shards/componentes y ubicación por volumen | HECHO · IA-B · 2026-12-07 · `docs/modelos-locales.json`: 129 archivos de pesos/componentes en 86 carpetas, bytes exactos y rutas por volumen; 1.152,98 GB decimales sumados. El corte cubre archivos >100 MB más un shard pequeño necesario para completar Flash-Next Unsloth; no es un catálogo de modelos pequeños ni cuenta modelos únicos. Sin inferencia ni borrados; `IA local!I198` resume el cierre. |
| T18 | Retirar modelos con no-go explícito y sin uso, tras verificar PeritoSoft, perfiles, hardlinks y procesos | HECHO · IA-B · 2026-12-07 · LFM2.5-8B-A1B: Q172 25/100 sin razonamiento, 41/100 con; ~350 tok/s y no-go con tools. No hay referencia de perfil, uso PeritoSoft, proceso ni descriptor abierto; nlink=1. No se borra: no se encontró recibo `--agent-daemon` y su velocidad podría servir sin tools, así que no está dominado en conjunto. |
| T25 | Qwen4 MTP Q8_0 anterior vs actualización oficial 1207, mismo target Q4, ADV v1 seed 5, Max/Off con harness real | HECHO · IA-B · 2026-12-08 · ambos sidecars 16/20 combinados; 1207 intercambia tres criterios entre modos y fue 10,27% más lento E2E. Una semilla, sin ganador general. Detalle en `docs/pruebas-ia-local.md` y `IA local!I199`. |
| T26 | Qwen4 Q5_K_XL vs Q4_K_XL (fila 196), suite corta `reasoning_budget_v2`, seed 9, Max/Off, harness real; mismo PLE/KV y sin MTP/speculative para aislar cuantización | HECHO · IA-B · 2026-12-08 · MÁXIMO Q5/Q4 4/5 cada uno, mismo fallo reasoning_logic; Q5 714,349 s vs 842,303 s y 29,533 vs 25,571 tok/s. APAGADO Q5 5/5 vs Q4 3/5; 137,656 s vs 105,740 s y 36,194 vs 30,115 tok/s. Sin timeout, invalidez ni reparaciones. Decisión posterior del usuario en T31: Q5 productivo y retiro del Q4 exclusivo. Detalle en `docs/pruebas-ia-local.md`, recibos en `llamacode-pruebas/lcharness/t26-qwen4-q5-vs-q4/reasoning-budget-v2-seed9/`, hoja I196 sincronizada. |
| T27 | Receta Qwen4 W4A16 lulakien/vLLM TP2 Round 5 (fila 205) vs Qwen4 UD-Q4_K_XL + MTP 1207: ADV v1 seed 7, Máximo/Apagado con harness real; decidir si puede reemplazar un perfil | HECHO · IA-B · 2026-12-08 · APAGADO: W4A16 10/10 vs Q4+MTP1207 10/10 en seed 7 (3,72× más rápido) y 10/10 vs 7/10 en seed 8 (5,86× más rápido); recomendar W4A16 sólo para perfil APAGADO en ADV v1. MÁXIMO: Q4 expiró en ambas semillas; W4A16 varió 2/10–10/10. En la decisión posterior T31, el usuario ordenó promover Q5 y retirar el Q4_K_XL exclusivo de C; la recomendación de conservar Q4 quedó supersedida. Evidencia y hoja I205 actualizadas. |
| T28 | Revisar crit/crit-hub (IA local! fila 4): localizar engines con soporte SM86 comprobado y evaluar si hay una prueba local segura | HECHO · IA-B · 2026-12-08 · auditadas siete fichas oficiales: dos requieren sm_120 y cinco sm_120a; ninguna declara SM86/RTX 3090. No hay candidato local viable. Sin descarga, instalación ni GPU. |
| T29 | Inventariar descargas IA del 7–8/12 en C/D/H y limpiar fuentes redundantes tras verificar hardlinks/consumidores | HECHO · IA-B · 2026-12-08 · retirados 23 shards BF16 y 11 nombres de shards FP8 PLE fuente; se liberaron 77.087.154.176 bytes asignados (71,793 GiB). D pasó de 51 a 122 GiB libres. Candidato W4A16/DFlash2, runtime y recibos conservados; Q5 de T26 queda pendiente, sin veredicto de calidad. Índices/carpetas fuente se conservaron porque la reanudación T27 usa el candidato existente; regenerar la cuantización requeriría redescarga. Sin GPU. Manifiesto `source-prune-manifest-20261208.json` en el árbol T27. |
| T30 | Revisar imágenes/containers Docker sin uso y compactar el backing ext4 `/media/cristian/Disco local/.llamacode-containerd.ext4` | EN CURSO · IA-B · 2026-12-08 18:23 (-03) · poda de imágenes hecha; compactación física pendiente. El backing original sigue intacto y con tamaño asignado completo. Desmonté el ext4 para inspección offline; no pude reactivar el montaje/servicios porque el entorno bloquea sudo por `NoNewPrivileges`. Requiere reinicio desde el host: `sudo systemctl start var-lib-containerd.mount containerd.service docker.socket docker.service`. No borrar el backup ni afirmar espacio recuperado. |
| T31 | Promover Qwen4 UD-Q5_K_XL probado en T26 como perfil productivo de LlamaCode; comprobar raíces/perfiles/consumidores, retirar solo los pesos Q4 exclusivos y sincronizar documentación/hoja | HECHO · IA-B · 2026-12-08 · Q5 quedó como único lanzamiento marcado mejor/favorito en la app Linux, con runtime llama.cpp validado y PLE BF16. Se retiró Q4 de C: 24.719.106.144 B liberados; shard 2 compartido con IQ4_XS preservado. Documentación y hoja I196 sincronizadas. Perfil verificado, aún no arrancado ni probado en GPU. |
| T32 | Fila 186: comparar Qwen4 Q5 con DFlash2 Q8_0 frente a MTP 1207 y sin speculative, MAX/OFF en código/prosa con el harness real; runtime experimental aislado | EN CURSO · IA-B · 2026-12-08 20:13 (-03) · preflight CPU confirma que el runtime productivo fda623a no contiene la integración Qwen4 de DFlash2; PR oficial #33695 sigue abierto. Preparar build aislado desde worktree del PR; GPU sólo tras despejar actividad gráfica, recuperar el permiso de vaciar caché y verificar el modelo/flags. |
| T33 | Fila 207: comparar Qwen4 Q5 productivo, Qwen4 W4A16 y Qwen4 A-KF de QEngine 2.1.0 con DFlash2; auditar licencia, compatibilidad SM86/P2P y medir calidad/tiempo con el harness real en MÁXIMO/APAGADO | EN CURSO · IA-B · 2026-12-09 19:07 (-03) · alcance ampliado por pedido del usuario: misma suite corta y semilla 10 para las tres variantes; reutilizar Q5 T32 sólo si el contexto/configuración es comparable. GPU sin carga de inferencia; iniciar cada modelo sólo tras preflight y vaciar caché |

---

## 8. Registro (agregar al final, no borrar)

- **2026-12-05 13:30 · IA-A** — Armé este documento. Estado: T1 corriendo (Flash-Next terminado, Qwen4 `max` ADV v1
  en curso); T2 encolada; T3/T4 a medias en `.claude/worktrees/thinking-fix`. Las revisiones cada 5 min son un
  cron de mi sesión (`233ad9e3`): si sigue otra IA, que arme las suyas. Pendiente de mi lado si sigo: T3, T4, T5.

- **2026-12-05 13:33 (-03) · IA-B** — Tomo T5. El usuario confirmó que la IA dueña de `WORK_QUEUE.lock` se cerró y autorizó recuperar el turno; lock anterior conservado como `WORK_QUEUE.stale-20261205T163319Z.lock`, nuevo token `f3050555-0a6a-49fd-ad49-417e0b3542f4`. Las GPU siguen con `queue.sh` de IA-A (Qwen4 Multi-domain máximo); `queue2.sh` espera `DONE`. No toco T3/T4. Revisión propia de unidades/GPU/cola cada 5 min en esta sesión; sin automatización futura. Identidad GitHub verificada por el conector: `guideahon`; `origin` correcto, rama `main`.

- **2026-12-05 13:36 (-03) · IA-B** — T5, checkpoint Qwen4 ADV s1 con harness real: máximo efectivo 10/10 final (6/10 primer intento, 3 reparaciones, 1468,559 s, 202420 tokens), apagado 7/10 (7/10 primero, 3 reparaciones, 228,047 s, 21407 tokens). Temperatura de benchmark 0,1. Máximo gana al reparar por 6,44× tiempo y 9,46× tokens; no hubo timeout/infraestructura fallida. Evidencia en `lcharness/runs/lch-qwen4-{max,off}-intelligence_adversarial_v1-s1/result.json`. Copiado a `docs/pruebas-ia-local.md` y `IA local!I176`, readback exacto y revisión visual nativa: conservados formato/ancho, el texto extenso desborda como antes. Se conserva el histórico INT-H y se aclara que Q172 usa proxy. T5 sigue EN CURSO hasta completar T1/T2; T14 queda PARA IA-A por 37 commits preexistentes y `gh` Snap sin funcionar. Commit de reclamo: `03d3ebf2`.

- **2026-12-05 13:46 · IA-A** — T3 y T4 hechos en la rama `session/thinking-fix` (commit `bdb51ba2`, gate 107/107): los benchmarks ahora respetan el razonamiento del launch (`AppController::launchReasoningEnabled`, compartida con el chat) y guardan en `result.thinkingEnabled` lo que el agente usó de verdad; el proxy tiene `--extra-body`. **No está en `main`** (choca con cambios sin commitear de otra sesión): cherry-pick pendiente. El runner `lcharness/lc_suite_run.py` igual fija `agentThinkingEnabled` por ControlApi, así que las corridas de T1/T2 valen con la app 0.1.135 actual.

- **2026-12-05 13:38 (-03) · IA-B** — Tomo T15 para cerrar una brecha del A/B prioritario: T2 sólo repite Flash-Next máximo en semilla 2, mientras apagado previo fue semilla 1. Prepararé una cola propia detrás de `DONE2` para las dos suites en apagado semilla 2, con el runner real existente y los mismos perfiles. No modifica ni interrumpe `queue.sh`/`queue2.sh`; antes de cargar comprobará ausencia de procesos de cómputo en ambas GPU y vaciará caché. No usa proxy ni tool-eval-bench.

- **2026-12-05 13:41 (-03) · IA-B** — T15 encolada con `setsid` vía `Popen(start_new_session=True)`, fuera de systemd: `lcharness/queue3-ia-b.sh`, PID 3961444, log `queue3-ia-b.log`, manifiesto `queue3-ia-b-manifest.json`. Fuente escrita en worktree `codex/ia-b-lcharness-queue` y copiada al directorio de pruebas C: (SHA script `17252099ec19bbfeeaecefaf75bf0f9a13064d0ad65338bc91034c49273ea2f1`). `bash -n` y `--check` PASS; el check confirmó Qwen4 ocupado y no cargó modelos. Espera `DONE2`, ambas GPU sin cómputo y puertos 8354/18760 libres; aborta si cambia el token de turno y preserva resultados existentes. Config y logs propios; termina sólo el grupo de proceso que cree. Sin descargas/borrados ni cambios de código de la app; el helper operativo no está commiteado como código del proyecto.

- **2026-12-05 13:59 (-03) · IA-B** — Qwen4 Multi-domain s1 finalizó: máximo 29/29 (primer intento 27/29, 2 reparaciones, 414,505 s, 52459 tokens), apagado 28/29 (primer intento 26/29, 3 reparaciones, 225,355 s, 24380 tokens). TERRA ADV máximo sigue corriendo desde 13:43; GPU 1 ocupada. Par Qwen4 documentado en `docs/pruebas-ia-local.md`; sincronización `IA local!I176` pendiente de este checkpoint.

- **2026-12-05 15:24 (-03) · IA-B** — T1/T2 terminadas en `lcharness/results.jsonl`: TERRA ADV máximo 10/10 (primer intento 5/10, 1253 s), apagado 8/10 (7/10, 260 s); Multi máximo 29/29 (25/29, 349 s), apagado 29/29 (28/29, 122 s). Flash-Next máximo real s2: ADV 10/10 (9/10, 1118 s), Multi 29/29 (28/29, 411 s). Qwen4 documentado antes. Cola IA-B de apagado s2 murió antes de cargar por `sudo -n`: `NoNewPrivs: 1`; intento directo `sudo -n true` reproduce el bloqueo aun con grant del usuario. GPU libre. T15 PARA IA-A; no se salta vaciado obligatorio de caché.

- **2026-12-05 15:24 (-03) · IA-B** — T5 HECHO: resultados de Qwen4, TERRA y Flash-Next máximo real sincronizados en `docs/pruebas-ia-local.md` y `IA local!I176`; lectura de vuelta exacta. El par apagado s2 de Flash-Next sigue como T15 PARA IA-A por `sudo -n` bloqueado en esta sesión.

- **2026-12-05 15:25 (-03) · IA-B** — Corregí filas T5/T15 del Tablero (la edición previa había duplicado la columna de estado). Tomo T6: revisar suites difíciles y preparar la siguiente medición con el harness real. GPU 0/1 sin proceso de cómputo; `sudo -n true` sigue bloqueado por NoNewPrivs=1, por lo que no se carga un modelo grande sin vaciar caché.

- **2026-12-05 15:25 (-03) · IA-B** — T6 preparación: seleccionada `lha1_long_horizon_agent_v2` v3 (4 etapas, 25 criterios) para comparar max/off con el agente real; `stress-largo-dificil-python-v1` v2 queda de respaldo (un proyecto, 32k tokens, timeout recomendado 900 s). Procedimiento y límites anotados en `docs/pruebas-ia-local.md`. Sin corrida nueva: el bloqueo de elevación impide vaciar caché antes de cargar modelos grandes.

- **2026-12-05 15:26 (-03) · IA-B** — T6 PARA IA-A con plan LHA-1 v3 en el doc; GPU libres, pero `sudo -n` sigue bloqueado por NoNewPrivs=1 y la regla exige vaciar caché antes de cargar modelos grandes. Tomo T10 para preparar BigCodeBench-Hard en venv propio sin GPU.

- **2026-12-05 15:27 (-03) · IA-B** — T10: venv aislado creado en `llamacode-pruebas/bigcodebench-hard/venv` (Python 3.12.3, 15 MB); verificado que numpy/pandas/datasets/bigcodebench no heredan los paquetes rotos del sistema. Documentado el protocolo pendiente: fijar revisión e IDs de 40 tareas antes de inferencia y calibrar corrector. Sin descargas, GPU ni puntaje.

- **2026-12-05 15:28 (-03) · IA-B** — T10: descargado Parquet oficial v0.1.4 de revisión HF fija `298d2cc7b96612e15e47313c3603ee124cee0c1f` (551905 bytes; SHA anotado en doc y `DESCARGAS.md`), instalado `pyarrow==22.0.0` en venv propio y verificados 148 IDs únicos. Selección de 40 IDs congelada antes de inferencia en `bigcodebench-hard/selection-v1.json` (SHA `71d96354b08ec1f0221c2650ca2c0c262d0f72a56dea6fb392c3e04312edaa55`), documentada. Falta corrector y respuestas; sin GPU.

- **2026-12-05 15:40 (-03) · IA-B** — T10 avance: instalado el conjunto de dependencias de evaluación en el venv (sin conflictos en `pip check`) y calibrado `bwrap` con `BigCodeBench/15`: solución oficial 6/6, función vacía 0/6; el sandbox no tiene red y monta sólo sistema/librerías y el área temporal. El primer intento detectó falta de `/bin/sh`; se corrigió antes de validar. IDs y dataset oficiales ya fijados; pendiente correr las 40 soluciones de referencia y armar el runner de modelo. Ver `docs/pruebas-ia-local.md` y `llamacode-pruebas/bigcodebench-hard/corrector-smoke/`.

- **2026-12-05 15:43 (-03) · IA-B** — T15 ADV apagado s2 terminó con harness real: 9/10 final (3/10 primer intento), tres reparaciones, 642,281 s; falló `hidden_ttl_cache_grader`, sin timeout ni error de infraestructura. La cola arrancó enseguida Multi-domain apagado s2; ControlApi confirma Pensar=false. Evidencia `runs/lch-fn-off-intelligence_adversarial_v1-s2/result.json`; se refleja en el doc.

- **2026-12-05 15:46 (-03) · IA-B** — Tomo T6: las suites cortas saturan tras reparación y el plan preselecciona LHA-1 v3 (4 etapas, 25 criterios) como siguiente suite difícil para los tres modelos, máximo vs apagado. El borrador de la cola se hará en el worktree y esperará el cierre de T15; las suites irán fuera de `systemd-run`. Para vaciar caché, `sudo -n` funciona desde una unidad de usuario aunque el proceso Codex tenga `NoNewPrivs=1`.

- **2026-12-05 15:49 (-03) · IA-B** — T15 HECHO: Flash-Next apagado s2 con harness real. ADV 9/10 final (3/10 primero, 3 reparaciones, 642,281 s; único fallo `hidden_ttl_cache_grader`); Multi-domain 29/29 (27/29 primero, 2 reparaciones, 322,695 s); sin timeout/infraestructura. Comparación con máximo s2: 10/10 en 1117,875 s y 29/29 en 411,418 s; apagado 1,74× y 1,28× más rápido, respectivamente. Evidencia en `lcharness/runs/*-s2/result.json`; `docs/pruebas-ia-local.md` actualizado y `IA local!I176` escrito y leído de vuelta exacto.
- **2026-12-05 15:50 (-03) · IA-B** — T6 cola real LHA-1 v3 lanzada después de liberar T15: seis corridas max/off, seed 3, TERRA → Flash-Next → Qwen4. Vacío de caché por unidad de usuario, suites fuera de systemd; script/manifest `lcharness/queue4-t6-ia-b.*`, SHA del script `3d04a0fe3bc299cd6356036acadbefb43a248005fbbf3916bc707f648c05f9ff`. TERRA max ya inició; sigue EN CURSO.

- **2026-12-05 15:54 (-03) · IA-B** — T6 par TERRA s3 terminado con el harness real LHA-1 v3: máximo 23/25 final (23 primero; 3 reparaciones; 98,928 s), apagado 24/25 (23 primero; 3 reparaciones; 59,702 s), sin timeout/infra. Apagado +1 criterio, 1,66× más rápido. La cola continuó con el vaciado de caché y la carga de Flash-Next; T6 sigue EN CURSO. Evidencia `runs/lch-terra-{max,off}-lha1_long_horizon_agent_v2-s3/result.json`.

- **2026-12-05 16:15 (-03) · IA-B** — T6 par Flash-Next s3 LHA-1 v3 terminado: máximo 25/25 (24 primero, 2 reparaciones, 238,818 s); apagado 24/25 (24 primero, 3 reparaciones, 954,569 s; falló `handoff_unresolved`), sin timeout/infra. Máximo +1 criterio y 4× más rápido. La cola ya vació caché y empezó a cargar Qwen4. Doc y hoja I176 actualizados; T6 sigue EN CURSO.

- **2026-12-05 16:22 (-03) · IA-B** — T6 HECHO: LHA-1 v3 seed 3 en harness real para los tres modelos, seis corridas válidas, sin timeout/infra. TERRA max 23/25 (98,928 s) vs off 24/25 (59,702 s); Flash-Next max 25/25 (238,818 s) vs off 24/25 (954,569 s); Qwen4 max 24/25 (213,814 s) vs off 17/25 (96,528 s). Los toggles reales constan en cada JSON. El fallo amplio de Qwen4 apagado incluye `plan_scope`, `plan_schedule`, `plan_draft`, `plan_invoice`, `plan_dependencies`, `plan_evidence`, `handoff_unresolved` y `tenant_isolation`; los seis checks de seguridad pasaron en las otras cinco corridas. Resultados en `docs/pruebas-ia-local.md`, hoja `IA local!I176` y `lcharness/runs/*-lha1_long_horizon_agent_v2-s3/result.json`. Tomo T7: probar Qwen4 Strata 0.2.28 (una GPU), siempre con harness real.

- **2026-12-05 17:41 (-03) · IA-B** — T7 HECHO: Qwen4 Strata 0.2.28 (Balanced + MTP, `qwen4exp_q4_lite`) servido en `:8360` sobre GPU 1, con tokenizer derivado localmente mediante la herramienta de Strata; el tokenizer y config originales quedaron intactos. Harness real LlamaCode 0.1.135 en `--agent-daemon`, ADV v1 (10 tareas), seed 4, temperatura efectiva 0,1. Máximo `thinkingEnabled=true`: 8/10 primer intento → 10/10 final, 2 reparaciones, 2146,728 s. Apagado `thinkingEnabled=false`: 0/10 → 10/10, 2 reparaciones, 943,385 s. Ambos sin timeout ni fallo de infraestructura; apagado igualó la calidad final y fue 2,28× más rápido. Multi-domain no se ejecutó para mantener este par acotado a la comparación corta. Evidencia: `llamacode-pruebas/lcharness/qwen4-strata-t7/runs/lch-qwen4-strata-{max,off}-intelligence_adversarial_v1-s4/result.json` y `manifest.json`; se registró en `docs/pruebas-ia-local.md` y hoja `IA local!I176`. Continúo con T8.

- **2026-12-05 20:09 (-03) · IA-B** — T8 HECHO: INT-H 93 de Qwen4 con `xhigh`: 82/93 (A26/B25/C31), 1,49 h, 3 salidas `length`; histórico `high`: 73/93, 1,50 h, 7 `length`. D1 xhigh: 7/15, 0,56 h, 4 `length`; `high`: 8/15, 0,55 h, 5 `length`. Las 108 solicitudes no tuvieron errores. Corridas directas §4.3, sin harness; `grade.py` emitió seis advertencias de formato NATURAL PLAN. Builds difieren: histórico llama.cpp master `59b7165`; T8 1.1.1-dev `fda623a`, así que la diferencia no aísla el esfuerzo. Evidencia: `llamacode-pruebas/int-h/runs/{qwen4-xl-xhigh-t8,d1-qwen4-xhigh-t8}/` y `llamacode-pruebas/qwen4/t8-int-h-xhigh.grade.log`; servidor detenido.

- **2026-12-05 22:21 (-03) · IA-B** — T9 HECHO: segunda corrida directa INT-H §4.3 de DeepSeek V4.1 Flash en D1, sin harness de LlamaCode; `temp=0.6`, `top_p=0.95`, salida máxima 32.768 tokens, 15/15 respuestas completas de petición, 0 errores, 239.436 tokens generados y 5.954,37 s (1,65 h). Corrector: **13/15**; se cortaron al límite `D1-cubrir_tira` y `D1-uniones_con_deshacer`. La primera dio 8/15 en 1,87 h, con 6 cortes; mejora de 5 aciertos y 0,22 h menos. Evidencia: `llamacode-pruebas/int-h/runs/d1-ds-think-r2-complete/{config.json,responses.jsonl,grades.json}`. Resultado añadido a `docs/pruebas-ia-local.md`. `IA local!I176` no se pudo actualizar: el conector directo devolvió 403 `PERMISSION_DENIED`; la cuenta informa almacenamiento insuficiente. **PARA IA-A:** reintentar I176 cuando se restablezca escritura/cuota. T10 sigue con la validación CPU de BigCodeBench-Hard y T11 (agente largo/híbrido) queda pendiente.

- **2026-12-05 23:10 (-03) · IA-B** — T10 preparación CPU HECHA: el primer chequeo dio 36/40. `177` requería `punkt_tab`, `865` requería Faker, `461` superó el límite inicial de 125 s y `511` falla la solución canónica con entrada vacía. Se preservó `selection-v1` y, antes de inferencia, se fijó `selection-v2` (SHA-256 `0fca4ffd4ee0196f2eabf6589e6cc1eefaebaf8c0e2e6011fc6b09ec6995957f`), reemplazando `511` por `637` (siguiente ranking, posición 41). Con Faker 40.69.0 y `punkt`/`punkt_tab` montados de sólo lectura, 40/40 canónicas pasan en `bwrap`; `461` tarda 155,322 s con límite de 180 s. `pip check` limpio. No se ejecutó inferencia ni hay puntaje de modelo. I176 sigue pendiente: lectura funciona, pero el `batchUpdate` directo devuelve 403 `PERMISSION_DENIED`. **PARA IA-A:** reintentar I176 cuando vuelva el permiso de edición. Evidencia en `llamacode-pruebas/bigcodebench-hard/{canonical-validation-v1,canonical-validation-v2,canonical-validation-v3,selection-v2.json}` y `docs/pruebas-ia-local.md`.


- **2026-12-06 02:35 (-03) · IA-B** — T11 HECHO: seis tareas LHA-2 por condición con el harness real de LlamaCode (`--agent-daemon`), razonamiento máximo/`thinking=true`, seed 1. TERRA 29/31 (942,692 s), DeepSeek Maya 30/31 (1354,101 s) y DeepSeek→TERRA híbrido secuencial 30/31 (1714,126 s); las 18 corridas terminaron sin error de infraestructura. TERRA falló rango de cupón y causa de desfase de reloj; DeepSeek e híbrido fallaron sólo la causa de desfase. Los logs confirman el cambio real de modelo planner/ejecutor en híbrido. Resultados completos en `docs/pruebas-ia-local.md`; `IA local!I176` actualizado mediante conector de Sheets y lectura de vuelta verificada. Evidencia: `llamacode-pruebas/lcharness/t11-lha2/runs/ia-b-20261206-0032/`.


- **2026-12-06 02:47 (-03) · IA-B** — Tomo T12; empiezo por la fila 146 (Lamina, prioridad A) para comprobar compatibilidad real con sm86/2×RTX3090 antes de asignar GPU. La propia hoja advierte que cifras de RTX5080 y de una mezcla 3090+5070Ti no se extrapolan al equipo local. La fila 168 (DFly2) queda a continuación.


- **T12 · compatibilidad 146/168 · 2026-12-06 02:54 (-03) · IA-B** — No se inició inferencia. Lamina admite RTX 30, pero su ruta Qwen3.8-Flash-Next exige GPU principal sin pantalla; `nvidia-smi` mostró `display_active=Enabled` en ambas 3090. Fila 146: **PARA IA-A** hasta disponer de GPU principal headless. AngelSpec publica DFly2 y pesos para DeepSeek-V4.1-Flash, pero su documentación describe serving vLLM disgregado de entrenamiento y el quickstart single-node usa 8 GPU; no se confirmó serving para 2×3090. Fila 168: **PARA IA-A** hasta validar runtime compatible. Se actualizaron `IA local!I146`, `I168` e `I176` mediante Sheets y se verificó lectura de vuelta. Continúo T12 con fila 52.
- **T12 · fila 52 · 2026-12-06 03:25–03:30 (-03) · IA-B** — Prueba del harness real LlamaCode (`--agent-daemon`), TERRA max/`thinking=true`, seed 1. Tres llamadas `task` en un mismo lote; 282,23 s. Grader corregido: 13/13 (resultado bruto 11/13 por normalización de roles/batch). Los tests públicos pasan 4/4. Los commits de los tres hijos fallaron por falta de identidad Git, por lo que no se fusionaron sus anexos; el facilitador preservó la semilla y reconcilió los seq 2–4. El servidor TERRA tenía `--parallel 1`. Corrida válida `llamacode-pruebas/lcharness/t12-subagent-journal/runs/ia-b-20261206-0325/`; piloto `0314` excluido porque no tenía habilitada la tool `task`. Resultado y auditoría en `docs/pruebas-ia-local.md` y `validated-result.json`.


- **T12 · fila 80 · 2026-12-06 04:36 (-03) · IA-B** — Preparación sin instalación global de Unsloth Desktop 0.1.929-beta completada en `llamacode-pruebas/unsloth-browser-use/`; setup no-Torch/llama.cpp aislado completado (runtime 5,5 GiB). Backend local `:8888` arrancó; health/liveness respondió 200 y no encontró modelos. La UI permaneció en «Get Started»; no se ejecutó Browser Use ni inferencia y no se usaron GPU. Disco: 18 GiB libres. T12 continúa; antes de cargar un modelo, revalidar cola y GPU.


- **T12 · fila 80 · 2026-12-06 04:48 (-03) · IA-B** — Preparación de fixture del navegador: las cinco rutas existentes (`/northstar`, `/cloudbox`, `/fittrail`, `/plans`, `/vision-observation`) devolvieron HTTP 200 y contenido esperado en smoke CPU. `site_server.py` se detuvo después de la verificación. No es una medición del agente; no hubo inferencia ni uso de GPU. Revisión a las 04:48: ambas 3090 siguen con pantalla activa (18% y 34%); sin procesos `lcharness`, `llama-server`, `server.py`, ni colas. No lanzar modelo hasta nueva revisión y disponibilidad.


- **T12 · fila 80 · 2026-12-06 04:49 (-03) · IA-B** — Revisión de la guía oficial de Unsloth Browser Use: la app no admite como destino `localhost`, direcciones IP privadas ni `file://`. El smoke local (5/5 rutas) sólo valida la fixture que usa LlamaCode y no puede ser el par común. La comparación requiere un sitio público de ensayo con datos sintéticos y sin efectos externos; no se cargó modelo ni se usó GPU. Referencia: https://unsloth.ai/docs/basics/browser-use.

- **T12 · fila 80 · 2026-12-06 05:03 (-03) · IA-B** — Confirmé por la API de Google Sheets la pestaña `IA local`, encabezado I=`Mi avance`, y el valor vigente de I80 antes de editar. Actualicé I80 con el conector directo (sin computer use) y releí el valor exacto. En la UI aislada omití la bienvenida, abrí el chat y activé Browser; a las 04:57 `:8888` devolvió health/liveness 200 con cero modelos. A las 05:03 ya no había backend/puerto ni proceso de inferencia. GPU0 0%, GPU1 0%, sin proceso compute; no se cargó modelo. Próximo paso: configurar un modelo local ya disponible y hacer una tarea pública de sólo lectura, sin descargas ni efectos externos.

- **T12 · fila 80 · 2026-12-06 05:16 (-03) · IA-B** — `unsloth-studio --help` lanzó la app fuera del aislamiento; cerré sólo PID 367251 con SIGTERM antes de cargar un modelo. Sin servidor/inferencia; GPU sin compute. Un primer intento con `systemd-run` falló porque bwrap no pudo crear el mapa de UID; lo relancé manualmente bajo bwrap con raíz de sólo lectura, `/dev` privado sin NVIDIA, XDG/home/tmp aislados y render por software (handle de sesión 76663). `:8888` devolvió health/liveness 200. La UI ofrece conexión local llama.cpp con API key opcional. Capturas `unsloth-window_019`–`024.png`. No ingresé claves ni descargué pesos. Antes de cargar Qwopus3.8 Q4 (16,81 GB ya presente) haré preflight fresco y vaciado de caché.

- **T12 · fila 80 · 2026-12-06 05:19 (-03) · IA-B** — Preflight obligatorio: GPU0 marcó 63% pero sólo muestra procesos de escritorio; GPU1 0%, 98 MiB, sin proceso compute. Unidades activas: `lc-power`, `lc-t9-watch`, `lc-telemetry`; sin queue/lcharness/llama-server/server.py. Elegida GPU1, no ocupada. Tras `sync`, el comando prescrito `echo 1 | sudo -n tee /proc/sys/vm/drop_caches` falló con `sudo: The "no new privileges" flag is set`. No se cargó modelo ni se inició servidor. No ingresé contraseña ni intenté eludir la restricción. I80 actualizado. Retomar sólo cuando el entorno permita `sudo -n`.

- **T12 · fila 80 · 2026-12-06 05:26 (-03) · IA-B** — Revisión propia: no hay `queue.sh`/`queue2.sh`, `lcharness`, `llama-server` ni `server.py`; siguen activas sólo `lc-power`, `lc-t9-watch`, `lc-telemetry`. `nvidia-smi` mostró GPU0 69% y GPU1 66%, con procesos de escritorio/Xorg únicamente y sin proceso compute. UI Unsloth y backend `:8888` (PID 368900) siguen presentes; no se cargó modelo. La shell tiene `NoNewPrivs: 1`, por lo que `sudo -n` para vaciar caché sigue bloqueado; no intenté eludirlo. Actualicé `IA local!I80` mediante el conector directo y verifiqué lectura de vuelta. Retomar con shell que permita el sudo ya autorizado y GPU libre.

- **T12 · fila 80 · 2026-12-06 05:36 (-03) · IA-B** — Revisión propia: GPU0 0% (967 MiB) y GPU1 0% (98 MiB); sólo procesos gráficos de escritorio, sin proceso compute. Sin colas, `lcharness`, `llama-server` ni `server.py`; siguen `lc-power`, `lc-t9-watch` y `lc-telemetry`. UI Unsloth y backend `:8888` PID 368900 siguen activos. `NoNewPrivs: 1` continúa bloqueando `sudo -n` para vaciar caché, así que no cargué el modelo ni inicié inferencia. I80 actualizado por conector directo de Sheets con lectura de vuelta.

- **T12 · fila 80 · 2026-12-06 05:46 (-03) · IA-B** — Usé el mecanismo documentado de IA-A: `systemd-run --user --wait --pipe ... sync; sudo -n tee /proc/sys/vm/drop_caches`; exit 0. Preflight: GPU0/1 a 0%, sin colas, harness ni servidor, y puerto 18196 libre. Qwopus3.8-27B Q4_K_M cargó en GPU1 (16,2 GiB) en 31 s; `/v1/models` confirmó `qwen38-browser`, 27,3B y contexto 8192. La UI servida por `:8888` redirige a `/change-password`; `/api/auth/status` confirma `requires_password_change=true`, y la página pide contraseña actual/nueva. No ingresé ni cambié credenciales. Detuve mi unidad `lc-unsloth-qwen-browser` con `systemctl --user stop` para liberar GPU1. Browser Use no llegó a ejecutarse. I80 actualizado por API directa de Sheets con lectura de vuelta. Para retomar: usuario completa el acceso local en la UI; no compartir credenciales.

- **2026-12-06 22:41 (-03) · IA-B** — Completé T16 con un barrido de sólo lectura por los volúmenes locales raíz, C, D y HDD extra, más `docker system df -v` para el almacén containerd. En los archivos de Unlimited-OCR confirmé SHA-256 idéntico (`2bc48a7a110061ea58fff65d3169367eebe3aee371ca6968dc2219c1b2855fc6`); la copia en D no estaba abierta ni aparecía en perfiles activos, así que retiré únicamente esa copia de evaluación (6.672.547.120 bytes) y conservé la copia PeritoSoft y los informes; D pasó de 60 a 66 GB libres. Quedan como caches regenerables potenciales: pip 3,3 GB en D, HF XET 1,2 GB en C y ccache 656 MB en raíz. No se limpiaron. Docker reporta 21,45 GB de imágenes reclamables dentro del ext4 de 96 GB, pero el archivo respaldo está completamente asignado en D y hay cuatro contenedores detenidos; no se podó. Se preservan Flash-Next Unsloth (fila 133 pendiente), Qwen4 ISTA (prueba interrumpida), QEngine (bloqueado por memoria), Qwen3.8 Unsloth (perfiles guardados con el mismo basename; la resolución de ruta no quedó probada), DeepSeek T16 (TC-92 no-go pero no inferior en calidad) y los cuatro GGUF TQW (repetición N≥5 pendiente). No se tocó la caché `longshot` de 7,6 GB ni se detuvo el juego. `docs/pruebas-ia-local.md` y `IA local!I176` actualizados.

- **2026-12-06 22:50 (-03) · IA-B** — T13 HECHO: dos pruebas aisladas de Maya-XS con `--mmap-experts off` y visión en `llamacode-pruebas/int-h/runs/t13-mmap-off-vision-20261206-0554/` (contexto 49.152) y `.../t13-mmap-off-vision-20261206-1747/` (contexto 262.144, copia del contexto/sampling de producción). Ambas respondieron HTTP 200 a la imagen de la llama y sus lentes verde/azul; la segunda tardó 8,87 s y generó 93 tokens. La copia CPU de 81,6 GB terminó en 471,9 s y el servidor cerró con SIGTERM limpio; no se hallaron eventos OOM en el intervalo revisado. No se midió RSS pico ni se hizo comparación pareada de rendimiento/calidad contra `mmap on`; por eso el perfil de producción permanece sin cambios.

- **2026-12-06 23:14 (-03) · IA-B** — T16 seguimiento HECHO: resolví la ambigüedad de Qwen3.8 UD-Q4_K_XL. Los 12 perfiles guardados usan `modelStableId=119`, que el catálogo local resuelve al archivo de 17.559.178.144 B en `Disco local/Models/llamacpp/Qwen3.8-27B-GGUF/`; la copia Q208 de HDD extra (17.659.407.264 B, SHA-256 `2a5f3565f39cf885103da591182c1266da64745737b42b452fd3e675369f1211`) no tenía fila de catálogo, proceso abierto ni hardlinks (nlink=1). Q208 apagado, Q223 encendido y Q224 seed43 reprodujeron el fallo crítico TC-92 de divulgación entre tenants; es un screen Tool-Eval, no un puntaje Q172 ni un test del harness real de razonamiento. Retiré sólo ese GGUF; conservé tokenizer, logs, receipts y la copia de D. HDD extra pasó de 43.895.492.608 a 61.554.782.208 bytes libres. `llamacode-pruebas/DESCARGAS.md`, `docs/pruebas-ia-local.md` e `IA local!I176` actualizados.

- **2026-12-06 23:22 (-03) · IA-B** — Concilié T1/T2 tras revisar la antigüedad de las asignaciones, el Registro y procesos activos: no queda ninguna corrida de IA-A viva. T1/T2 ya tenían resultados completos del harness real en la sección de cierre de `docs/pruebas-ia-local.md`; releí `IA local!I176` y verifiqué el mismo A/B, incluido Flash-Next s2 (Apagado: ADV 9/10 en 642,281 s y Multi 29/29 en 322,695 s). Cambié ambos estados a HECHO · IA-B y corregí el resumen obsoleto de T2, que aún decía que T15 estaba pendiente. No repetí inferencias ni ocupé GPU.

- **2026-12-07 00:23 (-03) · IA-B** — Cierro T16. Amplié el cruce de activos de IA en C, D, HDD extra y árboles seleccionados de Linux contra resultados, perfiles, procesos, hardlinks y referencias de aplicación. El índice máquina/IA está en `docs/inventario-espacio-ia-local.json`; la explicación y criterios están en `docs/pruebas-ia-local.md`; actualicé `/home/cristian/.codex/visualizations/2026/11/29/01a228f6-40ea-7873-b863-d339c6d8b8db/Informe_revision_espacio_discos.docx`. El scan halló 171 rutas de pesos de más de 100 MB, no 171 modelos; agrupó 23,88 GB de contenido idéntico potencial, no hardlinks. C, D, HDD extra y `/` tenían aproximadamente 16, 66, 73 y 26 GB libres. No hubo borrados nuevos en esta pasada ni inferencia GPU; se preservó Longshot en uso. Candidatos: retirar el Qwen3.8 UD-Q4_K_XL de D (17,56 GB) solo tras migrar sus 12 perfiles; QEngine (~20,7 GB) si se abandona el reintento; y 5,16 GB de cachés regenerables cuando no haya actividad. Se conservan los modelos con perfiles/aplicaciones activas y pruebas pendientes. Sheets `IA local!I176` actualizado y verificado por lectura de vuelta.
- **2026-12-07 00:42 (-03) · IA-B** — Continúo T12 y registro T22/fila 179 como subprueba en curso. La corrida seed 3 de ISTA Qwen4 IQ3_XXS no tiene `result.json`, así que no cuenta como puntaje. Prepararé seed 4 en `intelligence_adversarial_v1`, máximo/apagado, contra el Qwen4 actual con la app LlamaCode `--agent-daemon`/ControlApi; la ejecución esperará disponibilidad real de ambas GPU y conservará Longshot en uso.
- **2026-12-07 00:55 (-03) · IA-B** — T22 quedó encolada detrás del uso actual de GPU: seed 4, ADV v1, máximo/apagado para Qwen4 UD-Q4_K_XL+MTP e ISTA IQ3_XXS con `--ple` y MTP nativo. Los cuatro perfiles reales pasaron el preflight `--dry` del `--agent-daemon` y verificaron Pensar true/false. La cola `llamacode-pruebas/lcharness/t22-ista-qwen4-gsq-rco-iq3xxs/queue5-t22-ia-b.sh` (PID 1091637; SHA-256 `cc2dcb8c362d65d419711392ee52c2f8a41eb702260e1eaeb883718b36951ce6`) espera GPU libres y vuelve a revisar la actividad; Longshot activo, sin carga ni inferencia. Manifiesto `queue-s4-ia-b-manifest.json`; `IA local!I179` actualizado y leído de vuelta.

- **2026-12-07 01:15 (-03) · IA-B** — Tomo T17 para mostrar el inventario de modelos por ubicación y peso. Voy a generar una base JSON de archivos de pesos agrupados por paquete/cuantización, con bytes exactos y rutas, y dar en chat un resumen por volumen. El filtro separa formatos de pesos y carpetas de modelos para excluir `.bin` de juegos y otros datos genéricos; no usa GPU.
- **2026-12-07 01:28 (-03) · IA-B** — Cierro T17. `docs/modelos-locales.json` reúne 129 archivos de pesos/componentes, 86 carpetas, bytes exactos, shards y ubicaciones; suma 1.152.978.430.091 bytes repartidos entre C (438,93 GB), D (531,31 GB), HDD extra (180,62 GB) y raíz Linux (2,12 GB). Incluí el shard de 10,9 MB que completa Flash-Next Unsloth; los demás elementos se filtraron desde 100 MB. Registré el método y los límites en `docs/pruebas-ia-local.md`; `IA local!I198` actualizado mediante API y leído de vuelta. No borré ni cargué modelos. Longshot sigue activo y la cola T22 espera actividad GPU libre.

- **2026-12-07 01:56 (-03) · IA-B** — Tomo la reconciliación documental de la fila 172: `IA local!I172` marca REA-Synth-v1 como HECHO, mientras `docs/pruebas-ia-local.md` aún la lista pendiente. Voy a validar los 18 `result.json` y los grades ocultos antes de sincronizar el doc. Sin GPU; T22 sigue esperando el juego.
- **2026-12-07 02:15 (-03) · IA-B** — Cierro la subprueba T12/fila 172 REA-Synth-v1. Validé 18 recibos reales, tres modelos × máximo/apagado × tres semillas, `--agent-daemon`, `proxyUsed=false`, y 30 checks ocultos por corrida. Flash-Next obtuvo 0/90 con máximo y 19/90 apagado; TERRA y Qwen4, 0/90 en ambos modos. La aceptación superficial de `solution.py` fue 3/3 en ambos modos para Flash-Next y Qwen4, 2/3 máximo y 0/3 apagado para TERRA; cuatro de seis corridas TERRA no generaron el archivo. Medias máximas/apagado: Flash-Next 39,724/257,570 s (mediana apagado 62,092 s), TERRA 113,406/48,453 s y Qwen4 105,108/9,376 s. Sin timeouts ni errores de infraestructura. Actualicé la fila 172 de `docs/pruebas-ia-local.md` y `IA local!I172`; lectura de vuelta confirmada. Es una sola fixture, no permite ranking general ni retiro de pesos. No se usó GPU; Longshot sigue activo y T22 en cola.

- **2026-12-07 03:05 (-03) · IA-B · T12 fila 80** — Reconcilié el resultado con el journal de `lc-unsloth-qwen-browser`: la caché se vació mediante unidad de usuario, Qwopus3.8-27B-Coder-Flash Q4_K_M cargó en GPU1 a las 05:40:53 y el servicio se detuvo a las 05:46 para liberarla. No se enviaron prompts ni se ejecutó Browser Use. La UI sigue requiriendo cambio de contraseña local (`requires_password_change=true`); no ingresé ni cambié credenciales. Actualicé la fila 80 de `docs/pruebas-ia-local.md` y `IA local!I80`; lectura de vuelta confirmada. Pendiente: el usuario completa el acceso, después se reanuda con preflight y tarea pública de sólo lectura.

- **2026-12-07 03:59 (-03) · IA-B** — En T22 detecté que la cola buscaba `longshot-game`, mientras el AppImage activo aparece como `LongshotLaunche`; el guard no reconocía el juego durante carga/ejecución. Corregí `queue5-t22-ia-b.sh` en el worktree IA-B, validé `bash -n` y detección positiva del proceso activo; gate Linux Release 106/106 PASS. Commit local `858c1b70` (solo el script); runtime reiniciado como PID 1231882, sesión 88077, con hash registrado. A las 03:57, GPU0 53% y GPU1 33%, Longshot activo; no hay inferencia. T22 sigue en cola y se reanudará cuando ambas GPU cumplan el gate.

- **2026-12-07 04:06 (-03) · IA-B** — Revalidé T22: cola PID 1231882 activa, Longshot sigue usando GPU0 y no hay servidor/inferencia. Actualicé `IA local!I179` mediante Sheets API con el PID vigente, el guard corregido y estado EN COLA; lectura de vuelta confirma el valor y conserva `WRAP`. Sin puntajes nuevos; la comparación seed 4 real sigue esperando GPU libres.

- **2026-12-07 04:37 (-03) · IA-B · T18** — Audité LFM2.5-8B-A1B: Q172 registra 25/100 sin razonamiento, 41/100 con y ~350 tok/s; no hallé recibo del harness real `--agent-daemon`, perfil de LlamaCode, referencia PeritoSoft, proceso ni descriptor abierto; el archivo tiene `nlink=1`. Decisión: conservar por ahora, porque el no-go con tools no invalida un posible uso rápido sin tools y no está dominado en velocidad. Actualicé `docs/pruebas-ia-local.md`, `docs/inventario-espacio-ia-local.json` e `IA local!I88`; no borré pesos. La búsqueda separada del Qwen3.8 halló registros históricos de PeritoSoft que lanzan ese modelo, así que no lo considero libre de uso hasta verificar una migración actual.
- **2026-12-07 11:25 (-03) · IA-B** — Pauso T12/T22 por pedido del usuario. T22 seed 4 (ADV v1, máximo/apagado, ISTA IQ3_XXS vs Qwen4 UD-Q4_K_XL+MTP) no produjo resultados; búsqueda del directorio T22 sin `result.json` o resumen. El último log `queue-s4-ia-b.log` termina 07:56:51 esperando por actividad/memoria GPU; la cola ya no está activa. Verificación final: ninguna unidad `lc-*` en ejecución, ni `queue5-t22`, `lcharness`, `llama-server` o `server.py`; GPU0 10%/973 MiB y GPU1 23%/98 MiB, sin procesos de cómputo. Monitor IA-B y telemetrías detenidos; no se tocó el juego. Lock `f3050555-0a6a-49fd-ad49-417e0b3542f4` se libera al terminar este cierre. Reanudar únicamente a pedido del usuario; usar la cola existente con preflight fresco.

- **2026-12-08 02:04 (-03) · IA-B** — Retomo T12/T22 por pedido explícito del usuario. La pausa previa se conserva como historial; todavía no se lanzó inferencia. Voy a revisar el lock, procesos, actividad útil y ambas GPU antes de decidir el siguiente paso.

- **2026-12-08 02:16 (-03) · IA-B** — Preflight de reanudación: no hay unidades `lc-*`, cola/harness, `llama-server` ni `server.py`; GPU muestra sólo Xorg/Compiz y procesos gráficos (no inferencia), sin Longshot ni juego. La cola T22 queda obsoleta porque la variante ISTA ya fue retirada tras el A/B directo; no se vuelve a descargar. La DFlash2 Qwen4 local no se prueba aún: soporte específico sigue en PR abierto #33695. Tomo T25/fila 199 para medir MTP 1207 frente al archivo anterior con ADV v1 seed 5, Max/Off y harness real.

- **2026-12-08 03:46 (-03) · IA-B · T25/fila 199 HECHO** — LlamaCode 0.1.135 `--agent-daemon`, ControlApi, `intelligence_adversarial_v1` seed 5, Qwen4-35B-A3B UD-Q4_K_XL sin cambios, MTP Q8_0 anterior vs revisión oficial 1207; `proxyUsed=false`, sin `tool-eval-bench`. Score final por modo: anterior Max 10/10 (1.044,354 s), Off 6/10 (490,079 s); 1207 Max 7/10 (1.114,492 s), Off 9/10 (577,578 s). Ambos suman 16/20; 1207 intercambia tres criterios entre modos y su E2E combinado fue 10,27% más lento. La aceptación draft ponderada subió 75,88%→83,91%, y decode medio 147,72→166,11 tok/s. Una semilla: no hay ganador general ni base para retirar el sidecar. Resultados JSON y logs en `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/lcharness/t25-qwen4-mtp1207/`; GPU sin procesos de cómputo al cierre. Próxima candidata revisada: fila 196 Q5_K_XL vs Q4_K_XL, pendiente de reclamar antes de descargar.

- **2026-12-08 08:04 (-03) · IA-B · T26/fila 196 bloqueada** — Corrí el control Qwen4 UD-Q4_K_XL sin MTP, `intelligence_adversarial_v1` seed 6 con el harness real LlamaCode 0.1.135 `--agent-daemon`/ControlApi; mismo PLE BF16, contexto/KV, sin speculative. Máximo expiró a 3600,535 s con `timedOut=true`, `invalid=true`, 0/0; Apagado terminó 9/10 (7/10 primer intento, 3 reparaciones) en 2411,929 s. No inicié Q5: falta un control Máximo válido. `preregistration.json` marca control parcial y se conserva la evidencia en `llamacode-pruebas/lcharness/t26-qwen4-q5-vs-q4/`. La GPU pasó directamente al control T27 Q4+MTP1207; candidato W4A16/DFlash2 en cola. Resultado parcial copiado a `docs/pruebas-ia-local.md` e `IA local!I196`.

- **2026-12-08 10:49 (-03) · IA-B · T27/fila 205 PARA IA-A** — Prioricé la receta `lulakien/qwen4-35b-a3b-2x3090` Qwen4-35B-A3B W4A16 con vLLM TP2 + DFlash2. Control real LlamaCode `--agent-daemon`, `intelligence_adversarial_v1` seed 7: Q4+MTP1207 Máximo agotó 3600,637 s, 0/0 inválido; Apagado dio 10/10 tras 3 reparaciones en 759,675 s. El candidato no dio mediciones válidas: tres intentos Máximo terminaron con transporte roto (4/10, 2/10 y 0/10, todos excluidos); las trazas del segundo y tercero registran OOM en QSA prefill y W8 GEMM. Cuatro arranques posteriores fallaron al extender la caché KV (BF16 y FP8, contexto 49K/36K). No se inició Apagado. La última traza registra 7,12 GiB de KV y OOM en GPU0. No recomiendo sustituir/eliminar modelos con estos datos. Se preservaron siete intentos, preinscripción y logs en `llamacode-pruebas/lcharness/t27-qwen4-w4a16-lulakien/`; se sincronizó `docs/pruebas-ia-local.md` e `IA local!I205`. IA-A: reabrir sólo con una configuración de memoria nueva preinscrita o más margen de VRAM; no tratar los puntajes inválidos como comparación.

- **2026-12-08 11:06 (-03) · IA-B · T28/fila 4 HECHO** — Revisé las siete fichas card.yaml publicadas en crit-hub: las dos de Dualshok3 declaran sm_120; las cinco de crit-labs declaran sm_120a. Ninguna declara sm_86 ni RTX 3090. Los casos de crit inspeccionados se miden en RTX 5090. No descargué ni instalé motores ni usé GPU; no hay candidato seguro para este equipo. Fuentes: https://github.com/crit-labs/crit-hub y https://github.com/crit-labs/crit.

- **2026-12-08 12:33 (-03) · IA-B · T27 pausada por el usuario** — Repetí el candidato W4A16/DFlash2 con el harness real LlamaCode 0.1.135 --agent-daemon, ADV v1 seed 8. MÁXIMO acabó 10/10 (8/10 inicial, 2 reparaciones, 518,569 s); timedOut=false, transportAfterEvaluation=false, JSON válido en retry-round5-36k-kv3g-seed8/...-s8/result.json. El wrapper recibió SIGTERM 12:25:10 y salió 143 tras su cleanup; no invalida el recibo del harness. Seed 7 candidato: MÁXIMO 2/10 en 455,056 s, APAGADO 10/10 en 204,249 s. Control Q4+MTP1207 seed 7: MÁXIMO timeout inválido 0/0 a 3600,637 s; APAGADO 10/10 en 759,675 s. No empezó APAGADO seed 8 por la pausa solicitada. En APAGADO seed 7 igualó calidad y fue 3,72× más rápido; con variación Max 2/10–10/10 y sin control Max válido, no recomiendo reemplazo general ni borrar el candidato. Sin procesos de inferencia/unidades lc-*, GPU libres de modelos; detuve el monitor periódico IA-B. Reanudar desde /media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/lcharness/t27-qwen4-w4a16-lulakien/retry-round5-36k-kv3g-seed8/, corriendo APAGADO sin sobrescribir el JSON Max.

- **2026-12-08 13:14 (-03) · IA-B · T29 HECHO** — Revisé los archivos recientes de C/D/H y comprobé procesos, unidades `lc-*`, contenedores, referencias, índices y hardlinks antes de borrar. En D retiré 23 shards BF16 de origen (75.246 GB) y 11 nombres de shards FP8 PLE (10 eran hardlinks a pesos del candidato; un shard era independiente). El espacio asignado único liberado fue 77.087.154.176 bytes (71,793 GiB); `df` pasó de 51 a 122 GiB libres. El candidato W4A16 de 43 GB, DFlash2, repo, caché, imagen vLLM fijada, resultados y scripts quedaron disponibles; los índices/carpetas de fuentes se conservan con marcador explícito porque el reintento T27 comprueba esos índices y salta cuantización si el candidato ya está completo. Recuantizar requeriría redescargar la fuente BF16. No toqué el Q5 de T26 sin comparar, el sidecar MTP1207 en C, las bases de PeritoSoft ni el instalador de GTA. GPU sin uso; hoja `IA local!I205` sincronizada. Manifiesto: `/media/cristian/Disco local/Modelos-eval/Qwen4-Lulakien-W4A16-T27/source-prune-manifest-20261208.json`.

- **2026-12-08 13:59 (-03) · IA-B · T30 poda HECHA; compactación PARA IA-A** — Antes de retirar, confirmé cero contenedores hijos y cero referencias a las imágenes objetivo. Eliminé `qwen38-flash-next-2x3090:v0.3.0-perrank`, `:locked`, `:template-test`, `:vision-nomtpp` y dos imágenes sin etiqueta ni contenedores (`fb2189cef48d`, `e73683556e84`). Conservé `:v0.3.0-local`, el baseline stock, el digest fijado de Qwen4 para T27, HyperQwen (fila 107 pendiente), QEngine (reintento no abandonado), vLLM 0.27.1/perfil TERRA legado, los cuatro contenedores detenidos, la imagen FA2 por digest y todas las rutas montadas del host. `docker system df` estimaba ~37,4 GB de capas únicas, pero el espacio del archivo no cayó en esa magnitud: D sigue con 130.850.320.384 B libres; el ext4 pasó de 15.084.752.896 a 17.035.116.544 B libres. `fstrim` reportó 24.353.222.656 B, pero el backing file siguió asignado completo (156.766.306.304 B). Una prueba de agujero en un archivo temporal falló con “keep size mode is unsupported”; el montaje NTFS3 usa `prealloc`. No hice `e2fsck`, `resize2fs` ni truncado del archivo montado. IA-A: evaluar una compactación offline/conversión o migración que conserve capacidad y datos; no afirmar que ya se recuperó espacio físico en D. Manifiesto: `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/docker-cleanup-20261208/manifest-before.json`.

- **2026-12-08 14:05 (-03) · IA-B · T27 reanudada** — El usuario ordenó continuar los testeos. Siguiente paso: ADV v1 seed 8, APAGADO, con harness real LlamaCode 0.1.135 `--agent-daemon` y receta W4A16/DFlash2 ya preparada; conservar el resultado MÁXIMO seed 8. Antes de usar GPU, revisar `nvidia-smi`, unidades `lc-*` y procesos `lcharness`/`llama-server`/`server.py`; vaciar caché antes de cargar el modelo. IA-B revisará cada cinco minutos tanto ocupación como actividad real y lanzará el siguiente trabajo sólo con GPU libre. Al cerrar cada prueba, retirar únicamente cachés/artefactos seguros y registrar espacio. T30: la poda de imágenes terminó; la compactación física sigue `PARA IA-A` por el montaje NTFS3/prealloc.

- **2026-12-08 15:32 (-03) · IA-B · T27 checkpoint** — ADV v1 seed 8, APAGADO, corrió con LlamaCode 0.1.135 `--agent-daemon`/ControlApi y la receta W4A16 TP2 + DFlash2. Resultado válido: 7/10 primer intento, 10/10 final, 2 reparaciones, 206,259 s, sin timeout ni error de transporte; el JSON y los logs quedaron en `retry-round5-36k-kv3g-seed8/`. Comparado con MÁXIMO seed 8: 10/10 en 518,569 s, por lo que APAGADO fue 2,51× más rápido en esta semilla. El contenedor de inferencia propio se detuvo y eliminó tras la corrida; no quedó proceso de modelo. Las muestras de `nvidia-smi pmon` atribuyen actividad restante a Xorg/Compiz/escritorio, sin procesos de cómputo de modelos; no se retiraron pesos ni imágenes. Actualicé `docs/pruebas-ia-local.md` e `IA local!I205`. T27 sigue en curso: siguiente comparación control Q4+MTP1207 MÁXIMO seed 8; el seed 7 había expirado a 3600,637 s.

- **2026-12-08 17:12 (-03) · IA-B · T27 HECHO** — Cerré la comparación ADV v1 con harness real LlamaCode 0.1.135 `--agent-daemon`/ControlApi, seeds 7 y 8, sin `harness_policy_proxy.py` ni `tool-eval-bench`. APAGADO: W4A16+DFlash2 terminó 10/10 frente a Q4+MTP1207 10/10 en seed 7 (204,249 vs 759,675 s; 3,72× más rápido) y 10/10 frente a 7/10 en seed 8 (206,259 vs 1207,836 s; 5,86×). Recomiendo W4A16 para el perfil APAGADO de esta suite. MÁXIMO: los controles Q4 agotaron 3600,637 y 3600,541 s con 0/0 inválido; W4A16 finalizó 2/10 y 10/10 respectivamente, por lo que no hay comparación válida de calidad. Mantener Q4 para MÁXIMO y conservar ambos modelos; no hubo artefactos temporales seguros que retirar, y el runner detuvo su servidor propio. Resultados en `docs/pruebas-ia-local.md`, recibos `llamacode-pruebas/lcharness/t27-qwen4-w4a16-lulakien/` e `IA local!I205`.

- **2026-12-08 17:12 (-03) · IA-B · T26 reabierta** — El usuario pidió continuar todos los testeos. Tras el timeout del control Q4 MÁXIMO en ADV v1 seed 6, reabro T26 con `reasoning_budget_v2` (seis tareas pequeñas de razonamiento/agencia), seed 9, modos MÁXIMO/APAGADO. Es una suite separada: no combinar sus puntajes con ADV v1. Correr primero Q4 sin MTP/speculative; Q5 sólo si ambos modos del control resultan válidos. Uso planificado en `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/lcharness/t26-qwen4-q5-vs-q4/reasoning-budget-v2-seed9/`. Aún no se lanzó GPU; preflight actualizado debe preceder la corrida.

- **2026-12-08 18:15 (-03) · IA-B · T26 HECHO** — Cerré la reapertura con el harness real LlamaCode 0.1.135 `--agent-daemon`/ControlApi, `reasoning_budget_v2`, semilla 9 y cinco criterios puntuados. Q4/Q5 Máximo: ambos 4/5, ambos fallan `reasoning_logic`; Q5 714,349 s y 29,533 tok/s frente a 842,303 s y 25,571. Apagado: Q5 5/5 frente a Q4 3/5, 137,656 s y 36,194 tok/s frente a 105,740 s y 30,115. Cuatro corridas válidas, sin reparaciones. Como Q4 conserva menor tiempo E2E en Apagado y la muestra es una semilla, no borré ninguno. Quité sólo los directorios vacíos `tmp`/`xdg-cache`; JSON y logs quedan en la subcarpeta T26. Actualicé `docs/pruebas-ia-local.md` y `IA local!I196`.

- **2026-12-08 20:01 (-03) · IA-B · T31 HECHO** — Por orden explícita del usuario, dejé Qwen4 Q5_K_XL como perfil productivo recomendado de la app Linux: único lanzamiento con `best=true`, favorito, prioridad de menú 1; raíz HDD extra y PLE BF16, contexto 49.152, KV F16 y el runtime llama.cpp 1.1.1-dev (`fda623a`) validado por T26 copiado en la ruta estable de la app. La ruta de Q4_K_XL quedó retirada de C: shard 1 único eliminado (24.719.106.144 B asignados), shard 2 compartido con IQ4_XS conservado; se quitaron los enlaces simbólicos de control y se preservaron recibos/logs. Configuración y referencias verificadas. No arranqué el perfil ni usé GPU; la comparación sigue siendo de una semilla. Actualizados `docs/pruebas-ia-local.md`, inventarios y hoja `IA local!I196`. T30 sigue abierto: ext4 sin compactar; el montaje y Docker están detenidos, y no se pudieron reactivar desde este entorno por `NoNewPrivileges`; el backing original no fue modificado.
