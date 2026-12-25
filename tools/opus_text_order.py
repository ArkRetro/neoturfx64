#!/usr/bin/env python3
"""Lays the Opus decoder's code out in one piece for the instruction cache: renames every .text.* section of an object
(the patched libopus.o or libopus_rsp.o) to .text.kofopus.<rank>.<n>.<name>, so that the decoder's functions come
first in a measured order (rank), then the rest in object order (n). kof98 links with --sort-section=name, which otherwise
scatters these functions among the whole program's by name; the VR4300's instruction cache (16 KB, direct mapped)
then evicts the band decoding's own code inside each band. Only the placement changes.
  opus_text_order.py OBJCOPY OBJDUMP BASE OBJ   (BASE: a number of its own per object, to keep the names apart)"""
import subprocess, sys

# measured order (kof-opus-bench, m22, sort-section link): the band decoding (bands.c, vq.c, cwrs.c, mathops.c and
# the range decoder it calls per band) packed first, then the rest of a frame's decode; names without gcc's
# .part/.isra/.constprop suffixes. decode us/audio frame: unordered 3172, call order 2832, this 2449.
HOT = '''quant_all_bands quant_band_stereo quant_partition quant_band compute_theta alg_unquant decode_pulses exp_rotation
exp_rotation1 normalise_residual renormalise_vector celt_sqrt celt_rsqrt_norm celt_rcp celt_cos_norm bitexact_log2tan
bitexact_cos isqrt32 haar1 interleave_hadamard deinterleave_hadamard extract_collapse_mask special_hybrid_folding
stereo_merge intensity_stereo compute_qn ec_dec_uint ec_decode ec_dec_update ec_dec_bits ec_dec_normalize ec_tell_frac
ec_dec_bit_logp ec_dec_icdf ec_decode_bin cwrsi celt_decode_with_ec unquant_coarse_energy ec_laplace_decode tf_decode
init_caps clt_compute_allocation interp_bits2pulses unquant_fine_energy unquant_energy_finalise anti_collapse
denormalise_bands celt_synthesis rsp_clt_mdct_backward comb_filter'''.split()

import os
if os.environ.get('KOF_OPUS_NO_ORDER'): sys.exit(0)   # measurements without the ordering
objcopy, objdump, base, obj = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
if os.environ.get('KOF_OPUS_HOT'): HOT = os.environ['KOF_OPUS_HOT'].split()   # measurements of other orders
rank = {n: i for i, n in enumerate(HOT)}
if os.environ.get('KOF_OPUS_OBJ_ORDER'): rank = {}
if os.environ.get('KOF_OPUS_HOT_OBJ'): rank = {n: 0 for n in HOT}   # the hot ones first, in object order
out = subprocess.run([objdump, '-h', obj], check=True, capture_output=True, text=True).stdout
args = []
for l in out.splitlines():
    f = l.split()
    if len(f) > 1 and f[0].isdigit() and f[1].startswith('.text.') and not f[1].startswith('.text.kofopus.'):
        name = f[1][len('.text.'):]
        r = rank.get(name.split('.')[0], len(HOT))
        args.append(f'--rename-section=.text.{name}=.text.kofopus.{r:03d}.{base + len(args):04d}.{name}')
if args: subprocess.run([objcopy] + args + [obj], check=True)
