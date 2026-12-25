# Generador de neoturfmasters.z64 para Windows

Un único `.exe` sin dependencias (Go, solo la biblioteca estándar), adaptado
del generador de Metal Slug X64. El usuario pone sus ficheros de MAME 0.264 y
obtiene la `neoturfmasters.z64` de producción bit a bit (su SHA-256 va en el paquete).

Es un paquete cifrado y no una regeneración, porque rehacer la ROM exige el
entorno de compilación completo: toolchain de libdragon, Python, el árbol de
fuentes de MAME 0.264 y unas horas de capturas de MAME (`docs/BUILD.md`). Para
eso están `build.sh` (Linux) y `build.bat` (Windows con WSL o Docker).

- `payload.bin` = AES-256-GCM(deflate(ROM)), en trozos de 4 MiB.
- La clave es el SHA-256 de una etiqueta y del contenido de los 18 ficheros
  originales (`roms.go`, la tabla de `tools/verify_rom.py`): los 14 de
  `turfmast.zip` (p1, s1, m1, v1-v4, c1-c2) y `sp-s2.sp1`, `sfix.sfix`,
  `000-lo.lo` y `sm1.sm1` de `neogeo.zip`. Los SHA-1 publicados identifican
  los ficheros, pero no dan la clave.
- Los ficheros se reconocen por contenido (CRC-32 y SHA-1), no por nombre.
- La ROM resultante se comprueba con su SHA-256 antes de escribirla.

Compilar (máquina de desarrollo, Go 1.24 o posterior):

    tools/winbuilder/build.sh neoturfmasters.z64 turfmast.zip neogeo.zip neoturf-builder.exe

`payload.bin` y el `.exe` llevan datos derivados de la ROM: nunca van a git.

Uso en Windows: copiar el `.exe` junto a `turfmast.zip` y `neogeo.zip` y
abrirlo, arrastrar los dos zips sobre el `.exe`, o abrirlo y elegirlos en los
diálogos. La ROM se escribe junto al primer zip (`-o RUTA` para elegir otra).
