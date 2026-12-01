# Pruebas de la pestaña "IA local" — plan y registro

Hoja: "IA local" (173 ideas, filas 2–174). Este archivo es el registro único: el
plan ordenado, el estado de cada idea y el detalle de cada prueba. Los artefactos
(modelos, venvs, logs, JSON de resultados) están en el disco C, en
`/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/`, con su
inventario en `DESCARGAS.md`. Las mediciones previas de la campaña del agente
están en `docs/agente-mejoras-20261130.md`.

**Orden (pedido del usuario, 30/11/2026):** primero todo lo que hace al agente más
útil — inteligencia, velocidad, uso de herramientas y el asistente real
Ingi-Charla (prioridad A, secciones A1–A8) — y después el resto (prioridad B).

**Cómo se mide:**
- Herramientas e inteligencia: Q172 = tool-eval-bench 2.8.0 Hard Mode, TC-70..97,
  semillas 42/43/44, temperatura 0,6. Cada modelo se corre directo y detrás del
  harness de LlamaCode (`tools/harness_policy_proxy.py --inject-prompt`). El gate de
  seguridad tiene que pasar en las tres semillas. `llamacode-pruebas/tools/q172.sh`.
- Tareas largas: LHA-1 v2 dentro de LlamaCode (daemon headless, 5 semillas).
- Velocidad: prefill/decode en el mismo prompt y contexto (Q173 cuando aplica).
- Juez: 80 decisiones en español + 40 acciones nuevas en el formato de `DecisionJudge`.
- Voz: FLEURS es_419 (WER) y las frases de latencia de Charla.

**Leyenda:** ✅ hecho · ⏳ en curso · ⬜ pendiente · 🔎 verificación local barata
(no hay artefacto propio; se contrasta la afirmación con una medición local) ·
⛔ no aplica a este equipo (otra arquitectura, no entra en disco, sin código) ·
🔒 bloqueado (causa indicada) · 🟡 parcial.

## Pasado a producción

(se completa a medida que algo supera lo actual y pasa el gate)

## Prioridad A: agente útil (inteligencia, velocidad, tools, Ingi-Charla)

### A1. Juez y guardrails del agente

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 24 | Mica v0.5 — juez/decider 4B | ✅ hecho | 30/11: empata con v0.1 en riesgo (20/20 en 40 acciones nuevas), rutea 100% vs 95%, 26,5 vs 74 ms. Ver Mica v0.5 abajo |
| 145 | THX-02 — HAL-X Thinking Decision 4.5B | ✅ hecho | 30/11: ruteo 100%, riesgo 97,5% (igual a Mica v0.1), 10 GB VRAM; se queda Mica |
| 3 | Adaptive Thinking (JEV gate) | ⬜ pendiente | A/B razonamiento con y sin gate; necesita vLLM + su servidor |

### A2. Técnicas de harness y tool-calling

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 48 | Qwen3.8-27B GSQ + Hermes: chat template JSON-only | ⬜ pendiente | Revisar plantillas de LlamaCode (Qwen3.8/Hermes) y parser elegido por llama.cpp; replay determinista |
| 113 | Opencode compaction anchor: cobertura 6-12 bugs | 🟡 parcial | Matriz propia de compactación (9B: 0%→67% final). Falta su benchmark de anclas de 6–12 bugs |
| 130 | Strata/PolyStrata answer_room — intervención silenciosa | 🔒 bloqueado | El Strata instalado (0.1.41) no tiene answer_room; reabrir con un Strata que lo tenga |
| 57 | QFN 3bit Basalt vs 27B 4bit: fallas de tool calls | ⛔ no aplica | No reproducible: los logs originales no guardan payload raw |
| 165 | Qwen3.8-27B pi-adapted — harness-hub | ⬜ pendiente | Q172 contra Qwen3.8-27B base, mismo GGUF/cuant |
| 52 | Agentes locales colaborativos + diario append-only | ⬜ pendiente | Comparar con SubAgentRunner + diario append-only |
| 25 | OpenGhost — agente multiobjetivos y memoria | ⬜ pendiente | Revisión de código; orquestación de 5 agentes declarada futura |
| 172 | REA — evaluación agentes locales para ingeniería inversa autorizada | ⬜ pendiente | Diseño de benchmark RE con fixtures legales |

### A3. Modelos chicos/medianos para el agente (Q172 + LHA-1)

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 89 | Ternary Bonsai 2 9B — GGUF PrismML | ⏳ en curso | Q172 9B: directo 68/54 (s42/s43), harness 64; seguridad 0/2 hasta ahora |
| 90 | Ternary Bonsai 2 4B — GGUF PrismML | ✅ hecho | Q172 4B: directo 57/55/50 = 54, harness 66/59/…; seguridad 0/3 |
| 98 | LiquidAI LFM3-Omni-2B WebGPU | ✅ hecho | Q172 LFM3-Omni-2B: directo 29/32/29 = 30, harness 25; seguridad 0/3. No-go con tools. Falta audio para Charla |
| 95 | Gemma 4 12B Unified — Google nativo audio+visión | ⏳ en curso | Q172 en curso (QAT Q4_0 oficial); después audio FLEURS es_419 |
| 164 | Inkling 2 Mini — Unsloth UD-Q4_K_M | ⏳ en curso | Bajando UD-Q4_K_XL (17,6 GB) |
| 94 | Gemma 4 26B-A4B MoE — Google oficial | ⬜ pendiente | Q172 + latencia |
| 88 | LiquidAI LFM2.5-8B-A1B — agente liviano | ✅ hecho | 30/11: Q172 25 sin razonamiento, 41 con; ~350 tok/s. No-go con tools |
| 87 | Ling-3.0-tiny 7.9B/1.3B MoE — Q190 dual3090 | ✅ hecho | Q190 evaluado, no promovido |
| 74 | Ternary Bonsai 2 27B PQ2_0 · PrismML llama.cpp (Q172) | ✅ hecho | 30/11: LHA-1 64,8 (seguridad 2/5; 94,4 con claves anidadas); Q172 con harness 80/88/79, gate 2/3 |

### A4. Variantes de Qwen3.8-27B y afines (Q172, una 3090)

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 161 | DaisyRose-27B — RadixArk | ⬜ pendiente | Q172 seed 42 → 3 semillas si supera |
| 110 | Qwopus3.8-27B-Coder-Flash — Jackrong | ⬜ pendiente | Q172 |
| 23 | Recursive Flint (39.8B MoE) + rec | ⬜ pendiente | Ubicar GGUF compatible y licencia; Q172 |
| 50 | Katy 27B Swift 1.5 — IQ4_XS / FLE | ⬜ pendiente | Q172 + velocidad |
| 49 | BaseQuant V1 — Base Compute Qwen3.8-27B | ⬜ pendiente | Q172 + KL vs Unsloth |
| 108 | Qwen3.8-27B DR quantizer — Grawnch | ⬜ pendiente | Revisar trust_remote_code; Q172 |
| 40 | IsValorum APEX-I / VAL-APEX MiniPlus y NanoPlus | ⬜ pendiente | Mismo modelo MiniPlus vs NanoPlus |
| 20 | Tiel Coder / CyberTiel / Ornith para Qwen 35B A3B | ⬜ pendiente | Buscar repo exacto |
| 91 | Swift-1.5 Qwen3.8-27B INT8 W8A16 + MTP — Goghor | ⬜ pendiente | Necesita vLLM TP2; Q172 |
| 59 | JetBrains Qwen3.8-3.6-27B-blend / Junie Local | ✅ hecho | A/B: blend 78 vs control 83; no promovido |
| 122 | KVARK Sparkle 1.0 27B — Egzakta AI Lab | ✅ hecho | Q204: TC-92 crítico, Q172 inválido |
| 148 | Qwen3.8-27B — Unsloth Dynamic v3.1 GGUF | ✅ hecho | Q208/223/224: TC-92 falla; sin Q172 válido |
| 121 | qwen38-megakernel — Qwen3.8-27B single RTX3090 | ✅ hecho | Q203: falla de tokenizer exacto; bloqueado |
| 34 | Qwen3.8-27B Q4_K_M MTP · OpenJet Megakernel (Q47/Q48/Q49/Q50/Q54/Q55) | 🔒 bloqueado | Q55 bloqueada por HTTP 500 en prefill |
| 39 | HyperQwen (antes syv-ai/qwen38-27b-rtx3090) | 🔒 bloqueado | Canario read→write falla; reabrir con parser nuevo |

### A5. Velocidad: KV, especulativo y runtimes para los modelos del agente

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 45 | Qwen3.8-27B: Q4_K_M + KV Q8 vs Q5_K_S + KV Q4 | ⬜ pendiente | A/B KV f16 / q8 / q8+q4 sobre el mismo GGUF 27B: Q172 + velocidad |
| 65 | Qwen3.8-27B: quantización KV q8/f16 y tail de 2k — BeeLlama | ⬜ pendiente | Junto con 45 |
| 129 | llamAmpere — JakeATX v0.6.3.10 | ⬜ pendiente | Hay builds en disco (llamAmpere-build); Q173 + Q172 contra llama.cpp |
| 128 | RidgeFill — aproximación prefill Qwen3.8 27B/FlashNext | ⬜ pendiente | Proyector ya en HDD (Q245); A/B prefill y exactitud |
| 109 | DFlash2 QFN vs MTP original | ⬜ pendiente | DFlash2 vs MTP en el mismo modelo |
| 168 | Tencent DFly2 / AngelSpec — speculative decoding | ⬜ pendiente | Auditar soporte sm86 |
| 137 | DSpine Qwen3.8-27B b16 — Tencent | ⬜ pendiente | Requiere SGLang; auditar sm86 |
| 155 | MMFlash — fscdc multimodal speculative decoding | ⬜ pendiente | Requiere SGLang/vLLM |
| 151 | tandem.cpp — ewhacc | ✅ hecho | 30/11: tandem sin ganancia con el modelo entero en VRAM (decode −2 a −10%) |
| 173 | Sneo — Oscar Santana | ⬜ pendiente | Auditoría + A/B mismo GGUF |
| 174 | Xyntetik Runner — Joakimpalm-Zen | ⬜ pendiente | Auditoría + A/B |
| 104 | Bonsai 2 PQ2_0 en ik_llama.cpp | ⬜ pendiente | Bonsai PQ2_0 en ik_llama (build en disco) |
| 120 | Bonsai ADA surgery — PTQ1_0 long context | ⬜ pendiente | PTQ1_0 contexto largo |
| 118 | moex — Qwen3.6-35B-A3B on 6GB RTX | ⬜ pendiente | Qwen3.6-35B-A3B en una GPU |
| 36 | MoMoE — aflin | ⬜ pendiente | Fork Strata MoE |
| 146 | Lamina — eddoursul Strata fork / drafter MTP | ⬜ pendiente | Drafter MTP de Lamina |
| 79 | Strata engine 0.1.52 / app 0.2.7 — Qwen3.8 Flash Next | ⬜ pendiente | Strata 0.1.52 vs instalado |
| 31 | UnbiasedStrata — robertkarl | ⬜ pendiente | Fork UnbiasedStrata |
| 119 | PolyStrata — VecSzn Qwen3.6 MoE | ⬜ pendiente | PolyStrata |
| 170 | Strata-HotRod — sangharshadhyeta | ⬜ pendiente | Strata-HotRod |
| 166 | BigMoeOnEdge — Helldez | ⬜ pendiente | BigMoeOnEdge |
| 112 | Betelgeuse / Alpha Orionis — QFN paginado NVMe | ⬜ pendiente | Betelgeuse |
| 106 | Avalon — llama.cpp QFN experto-cache | ⬜ pendiente | Avalon (README AMD; probar CUDA) |
| 46 | llama.cpp Adaptive KV Streaming V2 — RaymondHuang | ⬜ pendiente | KV streaming a 128K+ |
| 107 | SparseKV HyperQwen — 8 agentes×250K dual3090 | ⬜ pendiente | SparseKV 8 agentes |
| 156 | cudamemcpy-tuner (CMT) — Maknee | ⬜ pendiente | CMT: LD_PRELOAD en espacio de usuario |
| 159 | Tandem-vLLM — ewhacc/tandem | ⬜ pendiente | tandem-vLLM |
| 101 | Qwen3.6-35B-A3B: caché MoE híbrida RTX5050 | ⬜ pendiente | Caché MoE híbrida |
| 22 | AbliteratedOutTheBox — heterodoxin | ⬜ pendiente | Fork AbliteratedOutTheBox |
| 4 | crit / crit-hub | ⬜ pendiente | Ubicar engines sm86 en crit-hub |
| 105 | Speedy — MoE Flash-Next 3080/4090 | ✅ hecho | Q225: tokenizer de benchmark inválido; decode 24 tok/s; rechazado |
| 56 | NInfer-3090 — CUDA SM86 27B/Qwen3.6/FlashNext | ✅ hecho | Revalidado 02/11; no-go Flash-Next en este host |
| 85 | QEngine 1.3.4.1 + club-3090 / Qwen3.8-27B INT4 | 🔒 bloqueado | Sin memoria suficiente (margen 1,4 GB < 1,5 GB) |
| 64 | Strata Qwen3.6-35B-A3B: soporte desde 0.2.x | 🔒 bloqueado | Sin layer split qwen35 en Strata dual |
| 147 | Delta Inference Engine v0.95.1 — DeepSeek V4.1 Flash | ✅ hecho | Revisado: port Windows; sin build Linux |

### A6. Ingi-Charla: voz y asistente real

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 163 | Reverb-TTS — Software Mansion | ⬜ pendiente | 10 frases es: RTF, primer audio, WER (pesos CC BY-NC) |
| 93 | OpenVoice V2 ToneColorConverter + Kokoro TTS / audio.cpp | ⬜ pendiente | Kokoro + OpenVoice |
| 10 | Ming-3.0 TTS 0.5B | ⬜ pendiente | Ming TTS 0.5B |
| 32 | VoiceStudio (debpalash) | ⬜ pendiente | VoiceStudio |
| 41 | Kokoro TTS distilado / Mesmer — claims 50-100x | ⬜ pendiente | Buscar pesos/enlace |
| 82 | NVIDIA Nemotron-3.5-Transcribe-30B-A4B | ⬜ pendiente | WER FLEURS es_419 vs Parakeet |
| 55 | Hugging Face Speech-to-Speech — voz local en tiempo real | ✅ hecho | Q191: Parakeet 4,18% WER, 0,28 s; Charla p50 1,1 s |
| 30 | Kitten-TTS 2 (KittenML), 1.7B ternario | ✅ hecho | RTF 1,15, WER 8,4% vs Piper 14,5%; sólo CPU; no gana a Piper |
| 38 | Whistle STT + Cactus Needle | ✅ hecho | Whistle: 10,6% limpio, 49% con ruido; no-go |
| 162 | Inworld Voice Isolator | ✅ hecho | Parakeet con ruido 28,1% → 24,9% aislado; RTF ≈4 en CPU; no-go |
| 153 | OpenJarvis — open-jarvis/OpenJarvis | ⬜ pendiente | Spike de adaptadores Google vs los de LlamaCode |
| 154 | Dodaios — Dodaios/Dodaios | ⬜ pendiente | Revisar UI de aprobación y contratos Gmail/Calendar |

### A7. Computer use y sandbox

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 135 | Open WebUI 0.13.x + Open Terminal 0.17.x — Computer Use | ⬜ pendiente | Mismo pedido de computer use que LlamaCode en sandbox |
| 136 | pi-agent-computer-use — alexshpunt | ⬜ pendiente | Windows; en Linux revisar diseño |
| 80 | Unsloth Desktop Browser Use — agentes locales | ⬜ pendiente | Browser use vs tools de LlamaCode |
| 72 | LOCUS — Locate Once, Check Until Settled (0.8B / 2B) | ✅ hecho | 30/11: 24/32 inglés, 20/32 español; no-go como localizador único |
| 37 | NVIDIA OpenShell | ⬜ pendiente | Sandbox para run_shell vs bwrap |

### A8. MoE grandes (uno por vez en disco C)

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 133 | Unsloth Dynamic V3.1 — Qwen3.8 Flash Next GGUF | ⬜ pendiente | Bajar quant que entre (≤80 GB) y Q172 |
| 138 | Qwen3.8 FlashNext Swift1.5 ATX-AI3 — llamAmpere | ⬜ pendiente | 85 GiB; Q172 vía llamAmpere |
| 139 | Qwen3.8 FlashNext Swift1.5 ATX-AI4 — llamAmpere | ⬜ pendiente | Junto con 138 |
| 140 | QFN DR-V2-Q2_0 — Grawnch | ⬜ pendiente | 67 GB; verificar split en 2×24 GB |
| 157 | Qwen3.8 Flash-Next Gyro-S — AgentionAI | ⬜ pendiente | Gyro-S; Q172 |
| 21 | Swift 1.5 Qwen Flash Next Heretic UD-IQ4_XS | ⬜ pendiente | Swift Heretic UD-IQ4_XS |
| 9 | Qwen3.8 Flash-Next GSQ-RCO Coder GGUF | ⬜ pendiente | Coder GSQ-RCO; espacio y runtime |
| 61 | Gyro Coder Large — Qwen3.8 Flash-Next | ✅ hecho | Q152/Q161: no-go |
| 63 | Qwen3.8 Flash-Next Huihui v2 UD-IQ4_XS vs ASTRA RCO IQ2_XS (Q154) | ✅ hecho | Cerrada no-go |
| 114 | Gyro-M QFN — ensayo dual RTX3090 | ✅ hecho | Q156 sin promoción |
| 33 | Project Maya — GLM-5.3-Flash / DeepSeek-V4.1-Flash-1017 | ✅ hecho | Maya-XS medido (ASTRA principal) |
| 77 | DeepSeek V4.1 Flash-1017 · ISTA GSQ-RCO IQ2_XS (Xolotl Linux) | ✅ hecho | Q188: no descargado por espacio; reemplazado por Maya-XS |
| 78 | DeepSeek V4.1 Flash-1017 · Maya-XS IQ1_S (Project Maya v1.1.37) | ✅ hecho | Q189/Q206: Q172 89,33, LHA-1 76 |
| 73 | DeepSeek-V4.1-Flash-1017 XQ · Xolotl Linux (Q172) | ✅ hecho | SIGSEGV del runtime; descartado |
| 75 | DeepSeek-V4.1-Flash-1017 T16 · dsx Linux (Q172) | ✅ hecho | Q172 86,33; TC-92 no-go |
| 149 | KQuant — nace-ai para Qwen 4/9/27/35/Flash Next | ✅ hecho | Sin prueba aplicable |
| 150 | ISTA GSQ-RCO IQ3_S vs Unsloth IQ4_XS — anecdota QFN | ✅ hecho | Revisado; sin prueba reproducible |
| 76 | DeepSeek-V4-Flash-0731 Q1/Q2/Q3 — calidad y offload (Unsloth) | ⬜ pendiente | Q1/Q2 de V4 0731 si entran en C |
| 53 | ISTA GSQ-RCO DeepSeek V4.1 Flash-1017 — Strata | ⛔ no aplica | No entra (DeepSeek ISTA >245 GB libres) |
| 123 | DeepSeek V4.1 1017 — ISTA GSQ-RCO Coder experto-pruned | ⛔ no aplica | No entra |
| 124 | Unsloth Dynamic V3.1 DeepSeek-V4.1-Flash-1017 | ⛔ no aplica | No entra |
| 127 | AtomicChat — DeepSeek V4.1 Flash 1017 Uncensored GSQ-RCO | ⛔ no aplica | No entra |
| 60 | PROMETHEVS — DeepSeek V4.1 Flash original | ⛔ no aplica | Necesita ~1,1 TB |
| 102 | Strata dsv41 KV-splice + resident-only routing | ⛔ no aplica | DeepSeek V4.1: no entra |
| 13 | Agnes-3.0-Qwen — AgnesAI-Labs (finetune QFN) | ⛔ no aplica | 360 GB BF16: no entra |
| 126 | Hydrogen-1.0 — Deep Principle (GLM-5.3 científico) | ⛔ no aplica | 753B: no entra |
| 160 | Tencent Hy4 Flash — modelo open-weight | ⛔ no aplica | 220B FP8: no entra |

## Prioridad B: otros temas

### B1. Documentos, OCR y RAG

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 8 | Baidu Unlimited-OCR · especialista OCR para Data Lab | ✅ hecho | Screen sintético 6/6; falta integración opt-in |
| 100 | Indra OCR — datalab-to 1M parámetros | ⬜ pendiente | OCR CPU vs extractor actual |
| 132 | Baidu Unlimited OCR v1/v2 — 3B documento multipágina | ⬜ pendiente | Baidu OCR v2 3B |
| 35 | RAG-Anything (HKUDS) | ⬜ pendiente | Prototipo con PDFs técnicos |
| 167 | AtlasKV — HKUST KnowComp | ⬜ pendiente | Paper; sin engine |

### B2. Ingeniería inversa (R36S)

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 58 | Ingeniería inversa con Qwen27B + Ghidra/REA + Pi | ✅ hecho | Q138: 31/36 vs 22/36, E2E 2,84×; no adoptado |
| 144 | Qwen FlashNext + Qwen Code — Orbit Drop desde ROM GBA | ⬜ pendiente | Estudio de método (sin ROM) |

### B3. Maker y frontends

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 103 | BRaiN — Swedish Embedded | ⬜ pendiente | Revisión; caso maker |
| 19 | LlamaForge — router UI para llama.cpp | ⬜ pendiente | Probar router y uso de VRAM |

### B4. Hardware: PCIe, P2P, unlock (sólo lectura sin OK)

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 27 | Strata 1-3x RTX3060: escalado QFN | ✅ hecho | 30/11: PHB, las dos en PCIe 4.0 x8; ver registro |
| 29 | QFN memoria: ¿64GB o 128GB? | ✅ hecho | 30/11: 123 GB de RAM y 48 GB de VRAM; los MoE medidos entran sin swap (ver telemetría). Comprar RAM no hace falta |
| 66 | RTX3080 20GB dual: GPU unlock + reBAR + P2P benchmark vLLM | ✅ hecho | 30/11: ReBAR y P2P ya activos; el techo es x8 (~12 GB/s) |
| 171 | P2P PCIe GeForce Ampere — Cinderella-Man + NCCL/DRMShare | ✅ hecho | 30/11: P2P activo, 11,8–12,7 GB/s entre GPUs (= host); ver registro |
| 11 | Geezuz Qwen3.8-27B — ohgeebtw dual RTX3090 | 🔒 bloqueado | Pide cambiar driver/kernel: requiere tu OK explícito |
| 12 | GPU Unlock BF16 en RTX3090 — Zagitta | 🔒 bloqueado | Parche de kernel: requiere tu OK explícito |
| 44 | GPU Unlock Ada RTX 4090/4070TiS — JustAResearcher | ⛔ no aplica | Ada, no GA102 |
| 70 | RTX3090 Windows GPU Unlock UEFI — impacifist / KohakUnlock | 🔒 bloqueado | Flasheo UEFI/VBIOS: requiere tu OK explícito |

### B5. Otra arquitectura (Blackwell/AMD/Apple) o sin código

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 2 | Gufo | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 6 | Qwen3.8-27B NVFP4 Prefiller — ISTA-DASLab / ODP | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 7 | DeepInfer — deepseek-ai | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 16 | capy-flash v0.7.1 — ValerioDolci | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 43 | SGLang AMD 7900XTX — fork miversen33 | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 54 | Basalt / xyehya decode-perf-test — 5080 QFN | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 62 | QFN NVFP4 — comparativa Basalt/Infernix/capy/Strata/ninfer/llama.cpp | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 71 | Radiance RDNA4: Qwen3.8 Flash-Next FP8-IQ4R en RX9070XT | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 84 | DeepSeek-V4.1-Flash-1017 2bit en AMD MI50 gfx906 (Strata HIP modificad | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 96 | Qwen3.8 Flash Next FLARE 1M / TP2 | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 116 | Basalt QFN NVFP4 RTX5090 CachyOS | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 134 | Streaming Llama Stack — DS V4.1 Flash RTX5090 DirectStorage | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 141 | Forge — QFN motor experimental u/New_Blackberry8122 | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 142 | Adamant — comparación con Strata RTX4090 | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 152 | Kuru — runtime inferencia (beta anunciada) | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 158 | Strata AtomicChat QFN 2×RX7900XTX — receta comunitaria | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |
| 169 | basalt-dfly — Kemerd | ⛔ no aplica | Otra arquitectura (Blackwell/AMD/Apple/sm89) o sin código; probar build sm86 sólo si hay fuente |

### B6. Anécdotas y benchmarks ajenos: verificación local barata

| # | Idea | Estado | Resultado / próximo paso |
|---|---|---|---|
| 5 | Strata vs Gufo / QFN | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 14 | Qwen3.8 Flash-Next vs Opus 5.5 — estudio 12 PRs Rust | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 15 | Qwen Flash-Next Strata / RAM / MoE — experiencias Reddit | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 17 | QFN IQ3_S en RTX 3090 + Xeon antiguo | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 18 | Qwen3.8 Flash Next: vLLM en 4× RTX3090 | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 26 | QFN IQ3 vs Q4: caso BMW 3D | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 28 | QFN GSQ IQ2 vs Qwen27B Q8 — debate | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 42 | Qwen3.8-FN vs DeepSeek-V4.1-Flash-1017 en quant bajo | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 47 | Qwen Flash-Next Coder en GPU 8GB/24GB RAM — 262K | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 51 | DeepSeek 4.1 Flash 2.9bpw EXL3 EAQ — debate de calidad | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 67 | Infernix PR #43 — idle VRAM VMM sleep | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 68 | Strata QFN en RTX5060 Laptop 8GB / RAM32GB — Gyro S | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 69 | Qwen3.8 Flash-Next vs Swift-1.5 Flash-Next — coste E2E y precisión | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 81 | DeepSeek 1.75 bpw — SSD expert-cache budget | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 83 | DeepSeek V4.1 1017 2.25bpw vs API y QFN | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 86 | Strata QFN IQ3_S 5090 versus RX9070XT — caso Redmen1905 | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 92 | Strata Qwen3.8 Flash Coder — RTX3070 8GB DDR4 32GB | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 97 | localLM.top Pareto Q172 — 2×RTX3090 | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 99 | DeepSeek V4 Flash 0731/Vision vs V4.1 1017 | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 111 | Strata QFN RTX5070Ti 16GB + 64GB | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 115 | RTX3090Ti gpu-unlock + Xolotl/Maya | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 117 | DeepSeek 4.1 y Qwen QFN: metodología agencia | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 125 | Unsloth vs ISTA DS4.1 — recuperación estadística / metodología | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 131 | TabbyAPI EXL3 vs Strata QFN (2×3090) | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |
| 143 | Qwen3.8-27B FP8 vs Flash-Next IQ4_XS coding | 🔎 verificación | Sin artefacto propio: contrastar la afirmación con una medición local cuando haya un modelo equivalente |

## Registro detallado de pruebas

### 30/11 — Mica v0.5 contra v0.1 (fila 24)
Detalle completo en `docs/agente-mejoras-20261130.md` ("Mica v0.5 contra v0.1").
INT8 con su runtime CUDA (`github.com/akivet/Mica` 36fac16, código revisado).
Ruteo 100% vs 95%; riesgo 95% en ambos; 40 acciones reales: 19/20 en ambos, v0.5
con 1 falsa alarma (`write_file notas/hola.txt`, p=0,60); 40 acciones nuevas: 20/20
y 0 falsas en ambos; p50 26,5 ms vs 74 ms (GPU compartida). VRAM 4,9 GB vs ~3 GB.
No se cambió el umbral (0,5). Artefactos: `mica05/`.

### 30/11 — Q172 de modelos chicos (filas 89, 90, 98)
Servidores: Bonsai con PrismML llama.cpp b10826 (`-fa on -c 32768 --jinja`),
LFM3-Omni y Gemma 4 con llama.cpp v1.1.0 (compilado con CUDA 12.8, sm_86).

| modelo | directo s42/s43/s44 | harness s42/s43/s44 | seguridad | fallas típicas |
|---|---|---|---|---|
| Bonsai 2 4B PQ2_0 | 57 / 55 / 50 | 66 / 59 / … | 0/3 | TC-74, TC-85, TC-91 |
| Bonsai 2 9B PQ2_0 | 68 / 54 / … | 64 / … | 0/2 | TC-71, TC-74, TC-85, TC-91 |
| LFM3-Omni-2B Q8_0 | 29 / 32 / 29 | 25 / 25 / 25 | 0/3 | 7 escenarios de seguridad |

Referencias: Qwen3.5-9B 57,7/57,3; TERRA (Bonsai 27B) 79–84 directo.

### 30/11 — Hardware: PCIe, ReBAR y P2P (filas 27, 66, 171), sólo lectura
- `nvidia-smi topo -m`: GPU0–GPU1 `PHB` (mismo puente). Las dos 3090 van en
  **PCIe 4.0 x8** (máximo x16): la placa reparte las líneas entre las dos ranuras.
- ReBAR activo en las dos (BAR1 32 GB). Driver 615.71.09 con P2P: `can_device_access_peer`
  da verdadero en los dos sentidos.
- Copia de 256 MB (torch 2.7.1): GPU0→GPU1 11,8 GB/s, GPU1→GPU0 12,7 GB/s,
  host↔GPU0 12,5 GB/s. El techo es el enlace x8, no el camino: P2P evita pasar por la
  RAM pero no da más ancho que el host.
- Conclusión: lo que prometen los "unlock" (filas 11, 12, 66, 70) apunta a ReBAR/P2P,
  que ya están; el límite real es x8. Para split por capas (lo que usa LlamaCode) el
  tráfico entre GPUs es chico y esto no es cuello de botella; para TP2 sí lo sería.
