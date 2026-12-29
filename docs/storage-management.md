# Gestión del espacio de almacenamiento

## Builds de Windows

La build de la aplicación vive en `build/`; conserva el candidato Debug, las DLL
desplegadas y sus símbolos. La suite Qt Test usa un árbol separado. `tests.bat`
lo coloca en `D:\LlamaCode-build_tests` cuando D: existe, o en `build_tests`
junto al repo cuando no hay D:. Se puede elegir una ruta explícita con
`LC_TEST_BUILD_DIR`. El árbol de tests se puede volver a generar; no se debe
limpiar mientras haya una compilación o una suite en curso.

Al cambiar de ruta para tests, usar un directorio nuevo. CMake guarda la ruta
absoluta del árbol en su caché y no se debe trasladar una caché vieja suponiendo
que seguirá siendo válida.

## Residuos de pruebas en la build de la aplicación

La configuración normal de `build/` usa `BUILD_TESTS=OFF`; los tests se compilan
en el árbol separado. Si una versión anterior dejó archivos `test_*` o `qa_*`
en `build/`, el limpiador reconoce solo esos targets generados y comprueba que
la caché principal tenga los tests desactivados.

Primero revisar el espacio que recuperaría:

```text
python scripts/cleanup_stale_test_build_artifacts.py --verbose
```

Aplicar la limpieza solo cuando no haya build, tests ni depurador activos:

```text
python scripts/cleanup_stale_test_build_artifacts.py --apply
```

El script no toca `LlamaCode.exe`, `LlamaCode.pdb`, archivos de usuario,
`build_tests/` ni `artifacts/`. Por defecto siempre hace una simulación.

## Herramientas y datos de usuario

- Mantener los ejecutables de backend que estén registrados o referenciados por
  perfiles. Quitar una entrada del registro de binarios no desinstala el
  ejecutable.
- Los ZIP de instalación se pueden archivar fuera de C: cuando ya exista y se
  haya verificado el directorio extraído correspondiente. Conservar un manifiesto
  con ruta original, tamaño y SHA-256 para poder restaurarlos.
- No borrar `AppData`, raíces de modelos, `voice`, perfiles, historiales ni
  resultados de benchmarks en bloque. Son datos de usuario, no cachés de build.
- Mantener `artifacts/` como evidencia. Archivar solo campañas cerradas y
  revisadas; no mover runtimes ligados a un retest pendiente. Conservar en el repo
  los resultados, manifiestos y recibos que sostienen sus referencias.

## Builds Linux

`scripts/build-linux.sh` y `scripts/tests-linux.sh` ya usan por defecto la caché
nativa `~/.cache/llamacode/`. `LC_BUILD_DIR` y `LC_TEST_BUILD_DIR` permiten
separar esos árboles del checkout NTFS sin cambiar la ubicación del ejecutable
Debug de Windows.
