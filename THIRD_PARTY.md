# Código de terceros

Partes de este port son traducciones a C de código de MAME 0.264, que se
distribuye con licencia BSD-3-Clause. Cada fichero derivado lo indica en su
cabecera.

| Origen en MAME 0.264 | Copyright | Ficheros del port |
|---|---|---|
| `src/devices/cpu/z80/z80.cpp` | Juergen Buchmueller | `src/z80/` (generado por `tools/z80_core_from_mame.py`) |
| `3rdparty/ymfm` (`ymfm_opn`, `ymfm_fm`, `ymfm_ssg`, `ymfm_adpcm`) | 2021, Aaron Giles | `src/audio/ym2610.*`, `src/audio/adpcma.*` |
| `src/mame/neogeo/neogeo_spr.cpp`, `neogeo.cpp` | Bryan McPhail, Ernesto Corvi, Andrew Prime, Zsolt Vasvari | `src/lspc.*`, `src/neo/` |
| `src/devices/machine/upd1990a.cpp` (uPD4990A), `src/emu/dirtc.cpp` | Curt Coder, hap | `src/neo/upd4990a.*` |
| `src/devices/cpu/m68000/` (`m68000.cpp`, `m68000.lst`, `m68000gen.py`: semántica, flags y tiempos de la microcódigo, a nivel de instrucción) | Olivier Galibert | `tools/recomp/m68k_interp.h`, `tools/recomp/m68k_rt.h`, tablas de `tools/m68k_mame_irq.py` (generadas solo del código de MAME, sin nada de la ROM: `tools/recomp/mame0264/m68k_irqpoints.py` y su `irqpoints.c`) |

Otras fuentes:

| Origen | Copyright y licencia | Ficheros del port |
|---|---|---|
| `deemphasis()` de libopus (`celt/celt_decoder.c`, rama de dos coeficientes en coma fija), traducida a microcódigo del RSP | 2007-2008 CSIRO, 2007-2010 Xiph.Org Foundation, 2008 Gregory Maxwell; escrita por Jean-Marc Valin y Gregory Maxwell. BSD-3-Clause (texto abajo) | `src/audio/rsp/rsp_deemph.S` |
| partición de muestras de 32 bits con `vmrg` de `rsp_opus_dsp.S` (libdragon, Giovanni Bajo) | libdragon: dominio público (Unlicense) | `src/audio/rsp/rsp_deemph.S` |
| descodificador VADPCM de libdragon (`tools/audioconv64/vadpcm/decode.c`), compilado sin cambios dentro de una herramienta del anfitrión; no va en el cartucho | 2022 Dietrich Epp (Skelly 64), Mozilla Public License 2.0 | `tools/wav64_dec.c` (lo incluye con `#include`, desde el árbol de libdragon) |

## Licencia BSD-3-Clause

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
