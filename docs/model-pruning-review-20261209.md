# Revisión del inventario local de modelos — 2026-12-09

## Alcance y estado del inventario

Contrasté el CSV adjunto con C:, D: y HDD extra montados en esta sesión, y revisé las 105 rutas de pesos mayores de 100 MB del inventario del 08/12. Tras retirar un GGUF auxiliar IQ2_XS, el inventario queda en 104 rutas y 678.647.880.129 bytes sumados por ruta. Los hardlinks conservan varias rutas al mismo inode: el tamaño físico único por inode es 651.576.614.849 bytes. No es un catálogo de archivos pequeños ni incluye todos los caches.

Del CSV, 51 GGUF grandes seguían existiendo (570.190.259.716 bytes por ruta); 15 entradas ya no existían, entre ellas varios modelos podados el 7–8/12. No deben volver a borrarse. El inventario y el CSV cuentan rutas, no espacio físico único.

## Duplicados exactos resueltos

SHA-256, tamaño, tipo de archivo, `nlink`, volumen y handles se comprobaron antes de cada cambio. No había procesos con los archivos abiertos. En grupos dentro del mismo volumen reemplacé las copias de datos por hardlinks para conservar las rutas usadas por perfiles e informes.

| Grupo | Cambio | Bytes físicos evitados |
|---|---|---:|
| Cuatro GGUF TQW de PeritoSoft, hash `904d3548…` | Conservé las cuatro rutas como un único contenido en C: | 17.041.567.392 |
| Qwen3.5-9B `mmproj-BF16.gguf`, hash `73c90471…` | MTP enlazado al `mmproj` de la carpeta base en D: | 921.704.928 |
| Strata MTP `mtp-q2_0.gguf`, hash `a22206a4…` | Las dos rutas de D: comparten contenido; la copia de HDD extra queda como archivo independiente | 889.017.216 |
| Flash-Next IQ3_S `dense.bin`, hash `d2af3d83…` | Las dos rutas de C: comparten contenido | 1.538.035.200 |
| Strata MTP `down_proj.bin`, hash `539c4623…` | Las dos rutas de D: comparten contenido | 1.677.721.600 |
| Strata MTP `gate_up_proj.bin`, hash `839e98f9…` | Las dos rutas de D: comparten contenido | 3.355.443.200 |
| Strata MTP runtime `dense.bin`, hash `c724dc0b…` | Tres rutas de D: comparten contenido | 232.198.144 |
| Strata MTP runtime `experts.bin`, hash `09398406…` | Tres rutas de D: comparten contenido | 1.415.577.600 |

**Deduplicación por hardlinks: 27.071.265.280 bytes.** Además, eliminé el `dense.bin` de 1.538.035.200 bytes del paquete IQ2_XS retirado en HDD extra: su SHA-256 coincidía con el `dense.bin` IQ3_S conservado y no había handles abiertos. Ahorro comprobable por tamaño: **28.609.300.480 bytes (28,61 GB / 26,65 GiB)**.

La copia de caché Q233 `model.safetensors` DFlash2 (1.280.633.960 bytes, SHA `ec26996e…`) era idéntica a copias en C: y D:. El usuario eliminó después la copia de HDD extra desde su terminal; la ruta se verificó ausente. Las copias C:/D: continúan en sus evaluaciones separadas. Los otros duplicados entre volúmenes se conservaron cuando pertenecían a instalaciones o paquetes históricos independientes.

## Modelos que ya están retirados

La inspección física confirma que no están las rutas antiguas de DeepSeek V4.1 Flash T16, Qwen4 UD-Q4_K_XL, Qwen2.5-VL-7B, LFM2.5-VL + DSpark, Gemma4 E4B/E4B-QAT, Ling 3.0 Tiny Q4/Q6, Mica-v0.1-4B, Qwen4 ISTA IQ3_XXS, Flash-Next Unsloth IQ3_XXS, Flash-Next IQ2_XS y el target/MTP de Qwen3.8 QEngine. Sus resultados y recibos siguen en el repo; no recomiendo repetir esos borrados.

## Análisis previo de candidatos (snapshot anterior a la poda solicitada)

Este bloque registra la revisión inicial, antes de que el usuario autorizara retirar todos los candidatos elegidos. Sus recomendaciones describen ese estado previo; la sección de continuación y `inventario.txt` indican las decisiones finales y lo que se eliminó:

| Modelo que sigue en disco | Tamaño aproximado | Evaluación | Recomendación |
|---|---:|---|---|
| DeepSeek V4.1 Flash Maya-XS IQ1_S, cinco shards C:/D: | 276,63 GB | Q172 favoreció Maya frente a T16, pero Maya falló TC-92; el historial lo conserva como variante elegida para Charla. | Mayor opción de ahorro. Retirarlo sólo después de migrar/verificar el perfil de Charla y decidir que no se necesita esa evaluación. |
| Flash-Next IQ3_S, dos shards en `llamacode-pruebas` | 83,62 GB | Es el candidato Flash-Next mejor respaldado en LC-H1, pero tiene fallos de seguridad; Q225 quedó por debajo del gate de continuación de decode (24,15 frente a 90). No es recomendación para tools sensibles. | Principal candidato a archivar o borrar si no habrá más investigación sin tools. |
| Qwen4 UD-Q5_K_XL + engram PLE, T26 | 84,16 GB en conjunto | Las pruebas T26/T32 siguen siendo recientes y no cierran una decisión general. | Conservar hasta cerrar T26. |
| Qwen4 UD-IQ4_XS | 32,04 GB | Permanece en los modelos locales de LlamaCode; no hay A/B exacto que lo declare perdedor en la evidencia revisada. | Conservar por ahora. |
| Qwen4 Strata PLE Q4 | 11,52 GB de pesos (más paquete de evaluación) | Seed 4 reprodujo +2/+3 aciertos frente a UD-Q4, con coste de latencia; cohortes aún pequeñas. | Conservar para cerrar la evaluación. |
| Gemma4 12B QAT + mmproj | 7,15 GB | En el screen visual, E2B logró 16/16 y 187 ms frente a 12/16 y 478 ms del 12B. El 12B sigue anotado como control de producción de PeritoSoft. | Migrar primero el consumidor de PeritoSoft; después puede retirarse. El screen de una UI no basta para borrar una capacidad VLM general. |
| Qwen3.8 DFlash2 `model.safetensors` | 1,28 GB por copia | El archivo de la caché Q233 es exacto a los de C:/D:. Q233 no alcanzó readiness y su target/MTP se retiró; otras dos copias siguen en evaluaciones separadas. | Quitar la copia de caché de HDD extra cuando haya una sesión con permisos; dejar intactos sus logs. |

Conservar por uso o tradeoff documentado: Qwopus3.8-27B Coder-Flash y Qwen3.8 UD-Q4 como roles/baseline de agente; Qwen4 MTP/DFlash2 durante T26/T32; Qwen3.5-2B/4B/9B y 9B-MTP por tamaños y roles distintos; Gemma4 E2B por el screen UI; LFM2.5-8B-A1B y Spark-X2.5-4B por tradeoffs; los modelos de ASR/TTS/Whisper mientras siga vigente la ruta de voz. Los iguales en tamaño no se clasificaron como duplicados sin SHA-256 coincidente.

## Validación y límites

- Después de deduplicar, cada conjunto de hardlinks se verificó por dispositivo e inode; las cuatro rutas TQW comparten `nlink=4`. El inventario se actualizó quitando la única ruta borrada y conserva el conteo lógico por ruta.
- No ejecuté builds ni pruebas de la app: no se modificó código C++/QML. El análisis se limita a archivos de modelo mayores de 100 MB y a la evidencia disponible en `WORK_QUEUE.md`, `docs/pruebas-ia-local.md` y `docs/model-pruning-review-20261207.md`.
- Actualización posterior: el usuario eliminó la copia Q233 de HDD extra (1.280.633.960 bytes); se verificó la ruta ausente. Este ahorro es adicional a los 89.982.454.608 bytes de la continuación de poda y no estaba incluido en esa cifra.


## Continuación por pedido del usuario: protección de PeritoSoft, Ingi-Charla y LlamaCode

Se revisaron perfiles/configuración actuales y evidencia de uso en PeritoSoft (`docs/ia_mantenimiento.md`), Ingi-Charla (Qwen3.5-9B y arquitectura STT/TTS separada) y LlamaCode (model roots y perfiles locales). El inventario de uso y cada ruta protegida quedó en `MODELOS PARA BORRAR/inventario.txt`. Se conservaron Qwen3.5-9B y mmproj, Gemma4 12B QAT y mmproj para PeritoSoft; el candidato Gemma4 E2B; Qwen3.5-9B y motores de voz de Charla; Maya-XS, Qwen Flash IQ3_S, Qwen4 Q5 + Engram, Qwopus TERRA, Qwen3.8 UD-Q4, modelos Qwen3.5 de bajo VRAM y sidecars de la instalación LlamaCode.

Se eliminaron la variante Qwen4 UD-IQ4_XS (32.036.540.704 B), el paquete Qwen4 Strata de evaluación (incluidos dos `.strata`, 34.531.652.592 B combinados), artefactos MTP/Ridgefill/EmbeddingGemma/Qwen Talker y modelos sin perfil actual (LFM2.5/Spark). Se quitó una copia exacta de `mtp-q2_0.gguf` de HDD extra y el alias hardlink obsoleto de D:, dejando una sola ruta canónica ASTRA. Se mantuvo la copia MTP Q8 de la app Qwen4 y se retiró sólo su copia de prueba T25. Total de bloques físicos liberados en esta continuación: **89.982.454.608 bytes (89,98 GB decimales)**; quitar el alias hardlink liberó cero bloques adicionales.

Verifiqué que siguen completos los cinco shards DeepSeek Maya-XS, los dos shards Qwen3.8 Flash-Next IQ3_S y los dos shards Qwen4 Q5_K_XL con su Engram. No se abrió ningún servidor ni se usó GPU. Encontrados.efu permanece intacto; `docs/modelos-locales.json` refleja los pesos retirados.


## Actualización posterior: copia Q233 eliminada

El usuario borró desde su terminal `/media/cristian/HDD extra/Modelos-eval/Q233-QEngine/qengine-cache/dflash2/model.safetensors` (1.280.633.960 bytes). Confirmé que la ruta ya no existe y quité esa entrada del inventario JSON. El inventario queda en 90 archivos y 60 grupos (611.514.006.633 bytes por ruta). Las copias C:/D: siguen anotadas por pertenecer a evaluaciones separadas.
