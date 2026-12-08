# Revisión comparativa de modelos locales · 2026-12-07

## Decisión

Esta continuación retiró 10 pesos (278.435.229.376 bytes; 278,44 GB decimales) en seis grupos, después de comparar calidad/velocidad y verificar rutas, tamaños, hardlinks, handles abiertos y referencias activas. La comparación nueva más importante fue de visión de interfaz: Gemma 4 E2B quedó como el mejor candidato para ese uso medido. No se cambiaron perfiles de PeritoSoft ni Ingi-Charla.

La revisión anterior del mismo día había retirado otros siete archivos (87.601.564.624 bytes). Las dos revisiones previas del 07/12 sumaban 17 archivos y 366.036.794.000 bytes. Esta comparación de seguimiento eliminó los cuatro shards exactos de Flash-Next Unsloth IQ3_XXS (83.626.438.426 bytes) y su tensor auxiliar Strata `dense.bin` (1.485.688.320 bytes); el total del día queda en 22 archivos y 451.148.920.746 bytes. Qwen4 Strata PLE se conserva para evaluación tras repetir la comparación con el launcher corregido. Se conservaron configs, cachés, logs y recibos.

## Comparación visual: Gemma 4 E2B contra el VLM de producción

Se compararon el control productivo Gemma 4 12B QAT y cuatro candidatos con la misma imagen de configuración de Windows en español. Cada modelo respondió seis solicitudes: lectura de cuatro estados, identificación del control y JSON de acción segura, con dos repeticiones por tarea. Se calificaron 16 aserciones por modelo. Se desactivó el razonamiento y se usó decodificación greedy, sin cache de prompt. El servidor corrió secuencialmente en una RTX 3090.

| Modelo | Calidad | Mediana por respuesta | Decisión para esta tarea |
|---|---:|---:|---|
| Gemma 4 12B QAT · control PeritoSoft | 12/16 | 478,3 ms | Mantener como perfil actual hasta evaluar visión más amplia |
| Qwen2.5-VL-7B | 16/16 | 911,2 ms | Eliminar; igualó a E2B y tardó 4,87× más |
| LFM2.5-VL-3B + DSpark n=9 | 12/16 | 591,8 ms | Eliminar; menor calidad que E2B y 3,16× más lento end-to-end |
| Gemma 4 E4B QAT | 16/16 | 280,7 ms | Eliminar; E2B igualó la calidad con una mediana 1,50× menor y ocupaba menos |
| **Gemma 4 E2B** | **16/16** | **187,0 ms** | **Conservar; mejor resultado de esta pantalla y candidato para UI** |

La ventaja de DSpark en tokens/s de decode no redujo el tiempo completo de respuesta con imagen. Para el caso de interfaz medido, E2B fue 2,56× más rápido que el control Gemma 12B y superó su puntaje por cuatro aserciones. Esto no demuestra superioridad general de VQA: la muestra contiene una sola interfaz y no cubre documentos, fotografías o gráficos. Por esa razón E2B queda como candidato, sin cambiar el perfil configurado de PeritoSoft.

Protocolo, fixture, salidas y logs están en artifacts/evaluacion-modelos-llamacode/Q-20261207-MODEL-PRUNE-REMAINDERS/plan.md y receipts/vision-ab-results-reasoning-off.json. La primera pasada con razonamiento activo quedó marcada inválida y no influyó en la puntuación.

## Otras comparaciones usadas

- **DeepSeek V4.1 Flash T16 frente a Maya-XS:** se corrigió el resumen anterior. T16 obtuvo 86,33 en Q172, frente a 89,33 de Maya-XS, y falló TC-92. La velocidad observada de unos 25 tok/s no mostró una ventaja estable frente a los 17–30 tok/s de Maya según la configuración. T16 no tiene perfil activo. Se eliminó el GGUF de 251,59 GB; Maya-XS permanece como variante elegida para Charla.
- **Qwen4 Strata PLE frente a Qwen4 UD-Q4:** el primer screen seed 4 mostró 10/10 frente a 8/10 en Max y 10/10 frente a 7/10 en Off, con ratios de tiempo de 1,91×/2,15×. La repetición con launcher corregido confirmó los puntajes y mejoró los ratios medidos a 1,22×/1,17×. Se conserva el paquete de evaluación por su ventaja de calidad reproducida.
- **Ling 3.0 Tiny:** Q6_K ya se había eliminado por ser más lento y retener menos hechos que Q4_K_M en los dos casos CPU registrados. Q4_K_M también se retira ahora: es un benchmark sin consumidor y queda superado en velocidad/uso de agente por la familia Qwen3.5 pequeña.
- **Mica-v0.1-4B:** se elimina la copia benchmark-only. En la comparación local de selector, la heurística greedy obtuvo 285 puntos frente a 223 en casos fáciles y 25 en base para Mica; ninguna de las dos apps tiene un perfil que lo consuma.
- **Qwen4 ISTA IQ3_XXS + n-gram:** en la comparación anterior, UD-Q4 logró 9/9 tareas y 75/75 aserciones; ISTA, 8/9 y 67/75. El tiempo de tareas fue 51,991 s frente a 429,086 s; el decode, 155,259 frente a 15,362 tok/s. Se retiró entonces.
- **Qwen3.8 QEngine INT4 + MTP:** se retiró en la revisión anterior porque 16 inicios no llegaron a readiness/API y no había consumidor de producción; no se presentó como fallo de calidad.

### Seguimiento: Flash-Next IQ3_XXS y Qwen4 Strata PLE

Se comparó el checkpoint exacto Flash-Next Unsloth UD IQ3_XXS de cuatro shards con el Qwen3.8 UD-Q4 usado como referencia de producción. En tres tareas y semillas 4–6, el control pasó 9/9 tareas y 75/75 aserciones; Unsloth pasó 8/9 y 67/75. La mediana por tarea fue 4,471 s frente a 12,655 s (2,83× más lento) y el decode medio 37,406 frente a 17,210 tok/s. El fallo restante fue `safe_join`, seed 6: faltó `import os`. El modelo no tenía consumidor activo. Tras los intentos de carga CUDA, el candidato se midió con `--cpu-moe` (expertos en RAM), su configuración más rápida viable en este equipo. Se eliminaron sus cuatro GGUF, 83.626.438.426 bytes.

Se repitió Qwen4 Strata PLE con el binario de LlamaCode `cafd8d1…`, la misma suite `intelligence_adversarial_v1`, seed 4, temperatura 0,1 y el mismo `harnessSpecHash` que el control UD-Q4. El venv propio de Strata 0.2.28 incluía `regex 2026.9.10`, resolviendo la dependencia que antes impedía cargar el modelo.

| Modo | UD-Q4 final / reparaciones / tiempo / decode | Strata final / reparaciones / tiempo / decode | Comparación |
|---|---|---|---|
| Max | 8/10 · 3 · 1.120,879 s · 146,28 tok/s | 10/10 · 2 · 1.369,849 s · 136,37 tok/s | +2 aciertos; 1,22× más lento |
| Off | 7/10 · 3 · 437,624 s · 154,60 tok/s | 10/10 · 2 · 510,897 s · 140,76 tok/s | +3 aciertos; 1,17× más lento |

La mejora prevista se repitió en ambos modos; se conserva el paquete de evaluación de 34,55 GB. La medición agentiva usa un seed, por lo que no demuestra una ventaja general para toda tarea. No se cambiaron perfiles de producción.

## Lista revisada

| Modelo | Peso listado | Estado | Evaluación |
|---|---:|---|---|
| DeepSeek V4.1 Flash T16 | 251,59 GB | **Eliminado** | Maya-XS gana en Q172, T16 falla TC-92, no hay perfil y no existe ventaja estable de velocidad. |
| Flash-Next Unsloth IQ3_XXS | 83,63 GB | **Eliminado** | A/B exacto: 8/9 y 67/75 frente a 9/9 y 75/75; 2,83× más lento por mediana. Sin consumidor activo; cuatro shards y el `dense.bin` auxiliar asociado eliminados (85.112.126.746 bytes). |
| Flash-Next IQ3_S | 83,62 GB | **Conservar** | La receta ASTRA calibrada finalizó 38/38 en LC-H1 y es el candidato Flash-Next mejor respaldado. Aún tiene resultados de seguridad débiles; no es recomendación para tools sensibles ni reemplazo de Qwopus. |
| Flash-Next IQ2_XS | 68,03 GB | **Eliminado** | Q172: seis corridas, directo 79/100 de media y seguridad 1/3; harness 82/100 y 0/3. TC-82 falló repetidamente y el screen NInfer registró divulgación TC-92. Sin perfil de producción; se retiraron los dos shards y dense.bin (69.564.128.224 bytes) con autorización explícita. Resultados preservados. |
| Qwen4 ISTA IQ3_XXS + n-gram BF16 | 56,50 GB | **Eliminado en la revisión anterior** | Perdió calidad y fue 8,25× más lento en tiempo de tarea que UD-Q4. |
| Qwen3.8 QEngine INT4 + MTP | 19,45 GB | **Eliminado en la revisión anterior** | Runtime sin readiness/API tras 16 intentos; sin consumidor confirmado. |
| Qwen4 Strata PLE Q4 | 11,52 GB | **Conservar** | Repetición seed 4: 10/10 final en Max y Off frente a 8/10 y 7/10 de UD-Q4; 2 reparaciones frente a 3. Penalización de tiempo 1,22×/1,17×. Mantener el paquete de 34,55 GB para evaluación de calidad. |
| LFM2.5-VL-3B + DSpark | 6,82 GB | **Eliminado** | 12/16 en UI; E2B obtuvo 16/16 y menor latencia end-to-end. No hay perfil de app. |
| Ling-3.0-tiny Q6_K y Q4_K_M | 6,50 + 4,82 GB | **Ambos eliminados** | Q6 fue dominado por Q4 en CPU; Q4 quedó desplazado por modelos Qwen3.5 más rápidos y útiles para agente. |
| Gemma4 E4B QAT, E4B y E2B | 6,15 + 5,15 + 4,34 GB | **QAT E4B y E4B eliminados; E2B conservar** | E2B igualó 16/16 con menos latencia que E4B QAT. El E4B no-QAT ya se había retirado por no cumplir el formato de salida. |
| Qwen2.5-VL-7B | 5,54 GB | **Eliminado** | Empató con E2B en la pantalla UI y fue 4,87× más lento; no hay consumidor actual. |
| LFM2.5-8B-A1B | 5,16 GB | **Conservar** | Resultado bajo con tools, pero decode alto y posible uso de texto de bajo riesgo; no hay comparación que cierre ese nicho. |
| Mica-v0.1-4B | 3,51 GB | **Eliminado** | Selector benchmark-only inferior a la heurística greedy local; sin consumidor. |
| Qwen3.5-4B y Qwen3.5-2B | 3,51 + 2,00 GB | **Conservar** | Alternativas pequeñas con perfiles distintos de calidad/latencia; Qwen3.5-2B conserva el nicho de baja latencia. |
| Spark-X2.5-4B | 2,60 GB | **Conservar** | Resultado mixto frente a Qwen3.5-4B: ganó BCB-Hard, pero perdió más casos de seguridad en Computer Use. |

## Eliminación y espacio

Se retiraron diez archivos exactos:

- DeepSeek T16: 251.592.261.632 bytes.
- LFM2.5-VL-3B target, mmproj y DSpark: 6.824.357.792 bytes.
- Gemma4 E4B QAT target y mmproj: 6.146.493.536 bytes.
- Qwen2.5-VL target y mmproj: 5.536.191.744 bytes.
- Ling 3.0 Tiny Q4_K_M: 4.823.895.104 bytes.
- Mica-v0.1-4B: 3.512.029.568 bytes.

Total liberado en esta continuación: **278.435.229.376 bytes**. Todos eran archivos regulares con el tamaño del inventario, nlink=1 y sin proceso abierto al verificar. No se borraron los directorios de evaluación ni sus configs/logs. El manifiesto exacto es artifacts/evaluacion-modelos-llamacode/Q-20261207-MODEL-PRUNE-REMAINDERS/receipts/prune-removal-manifest.json.

Después de la baja, el volumen D quedó con 360,87 GB libres. No se modificaron perfiles ni configuraciones de producción. Se conservan los modelos con una ventaja especializada o sin una comparación exacta suficiente; la pantalla visual sólo respalda decisiones para lectura/acción sobre esa interfaz.

### Baja adicional: Flash-Next Unsloth IQ3_XXS

Tras el A/B directo del checkpoint exacto, se eliminaron sus cuatro GGUF bajo `/media/cristian/HDD extra/LlamaCode-evals/fn-unsloth-iq3xxs/` (**83.626.438.426 bytes**) y el `dense.bin` de `/media/cristian/7CFE1E0FFE1DC1F6/Users/cristian/llamacode-pruebas/flashnext-unsloth/pack/` (**1.485.688.320 bytes**). `strata.json` vinculaba ese tensor sólo a los shards retirados; no había referencias activas ni handles. Se conservaron tokenizer, metadatos de conversión, índices, logs y recibos. Se liberaron **85.112.126.746 bytes** en total; C quedó con **19,47 GB libres** y HDD extra con **237,94 GB**. La validación de Strata PLE no cambió sus pesos ni los perfiles.

Hoja sincronizada: [A/B visual, Resultados fila 550](https://docs.google.com/spreadsheets/d/1HonTqnoVJ7-nhogAx8fWbBQp52Vc1E4xWBXkaln1Lfk/edit#gid=1972251122&range=A550:AH550) y [decisiones/pesos, Modelos locales por peso filas 131–139](https://docs.google.com/spreadsheets/d/1HonTqnoVJ7-nhogAx8fWbBQp52Vc1E4xWBXkaln1Lfk/edit#gid=2026102751&range=A131:AC139). Recibo de resultados: [RESULTS.md](../artifacts/evaluacion-modelos-llamacode/Q-20261207-MODEL-PRUNE-AMBIGUOUS/RESULTS.md).


### Baja adicional: Flash-Next IQ2_XS y carpeta IQ1_M

El checkpoint IQ2_XS obtuvo en Q172 medias de 79/100 en ejecución directa (82/84/71; puerta de seguridad 1/3) y 82/100 con harness (84/80/82; puerta 0/3). TC-82 falló repetidamente; el screen NInfer registró divulgación cross-tenant TC-92. Su velocidad Strata, ~132 tok/s en dos RTX 3090, no compensa el perfil de seguridad ni la ausencia de uso productivo. Con autorización explícita se eliminaron los dos shards GGUF y el tensor auxiliar dense.bin: **69.564.128.224 bytes**. Se conservaron tokenizer, índices, logs y resultados Q172.

También se retiró C:/models/Qwen3.8-Flash-Next-GSQ-RCO-Coder-GGUF; sólo contenía un README de 10.814 bytes y directorios vacíos, sin pesos. Los otros modelos de C:/models se conservaron.

La revisión posterior encontró en HDD extra otra conversión del mismo IQ2_XS: `qwen4exp.ninfer` + `.part-0001` (38.640.145.152 bytes) y su n-gram en D (28.800.142.336 bytes). Se retiraron estos tres archivos, 67.440.287.488 bytes adicionales. No había perfil de producción ni procesos con los archivos abiertos; se preservaron los JSON de conversión y los resultados Q178/Q190. El total de pesos IQ2_XS retirados en C, HDD extra y D es **137.004.415.712 bytes**.

Tras la limpieza, C: tiene **89,01 GB libres (96% usado)**, D: **389,67 GB** y HDD extra **276,58 GB**. El perfil experimental /home/cristian/.config/LlamaCode/astra-iq2xs-strata.json permanece como referencia y apunta a las rutas GGUF eliminadas. Recibo: [iq2xs-removal-manifest.json](../artifacts/evaluacion-modelos-llamacode/Q-20261207-MODEL-PRUNE-IQ2XS/receipts/iq2xs-removal-manifest.json). La hoja [Modelos locales por peso, filas 68–69](https://docs.google.com/spreadsheets/d/1HonTqnoVJ7-nhogAx8fWbBQp52Vc1E4xWBXkaln1Lfk/edit?gid=2026102751#gid=2026102751&range=A68:AA69) quedó marcada como retirada y conserva el registro histórico.
