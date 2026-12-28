#!/usr/bin/env python3
"""tools/patch_mixer.py IN OUT: libdragon's src/audio/mixer.c with the mix in two halves, for src/audio/p3_sound.c.
mixer_exec queues the RSP's mix and waits for it (rspq_highpri_sync) only to read back the channels' positions. With
kof_mixer_split set it returns with the mix queued, and kof_mixer_finish() waits (nothing, once the RSP is done) and
does the rest: call it before anything else of the mixer (another poll, a channel's play or stop) and before the
buffer goes to the AI. Without it, libdragon's behaviour. Same samples both ways. Any other mixer.c stops the build."""
import sys
s = open(sys.argv[1]).read()
def sub(a, b):
    global s
    if s.count(a) != 1: sys.exit('patch_mixer.py: %d times, not 1: %r' % (s.count(a), a[:60]))
    s = s.replace(a, b)
sub('static void mixer_exec(int32_t *out, int num_samples) {\n', '''bool kof_mixer_split;
static int split_ns;   /* the samples of the mix queued and not finished */
static void mixer_exec_end(int num_samples, uint32_t t0);
void kof_mixer_finish(void) {
	if (!split_ns) return;
	int ns = split_ns; split_ns = 0;

	mixer_exec_end(ns, TICKS_READ());
}
static void mixer_exec(int32_t *out, int num_samples) {
	assertf(!split_ns, "kof_mixer_finish missing");
''')
sub('''	rspq_highpri_end();

	rspq_highpri_sync();

	__mixer_profile_rsp += TICKS_READ() - t0;
''', '''	rspq_highpri_end();

	if (kof_mixer_split) { split_ns = num_samples; return; }
	mixer_exec_end(num_samples, t0);
}
static void mixer_exec_end(int num_samples, uint32_t t0) {
	volatile rsp_mixer_settings_t *settings = UncachedAddr(&Mixer.ucode_settings);
	volatile rsp_mixer_channel_t *rsp_wv = settings->channels;
	rspq_highpri_sync();

	__mixer_profile_rsp += TICKS_READ() - t0;
''')
# each channel's place after the mix is the one asked for: its place before and num_samples steps (the ucode adds the step
# once a sample). Not so (never seen): counted (kof_mixer_badpos, the panel) and put right, else the sound would repeat or skip.
# Not looked at within the mix that reaches the end or the loop kept whole in the buffer, where the ucode turns back
sub('''		if (ch->ptr)
			ch->pos += (uint64_t)rsp_wv[i].pos - (uint64_t)(ch->pos & 0x7FFFFFFF);
''', '''		if (ch->ptr) {
			uint64_t want = ch->pos + (uint64_t)ch->step * num_samples;
			bool plain = rsp_wv[i].len == 0xFFFFFFFF || want < ch->len;
			ch->pos += (uint64_t)rsp_wv[i].pos - (uint64_t)(ch->pos & 0x7FFFFFFF);
			if (plain && ch->pos != want) { kof_mixer_badpos++; ch->pos = want; }
		}
''')
sub('bool kof_mixer_split;\n', 'bool kof_mixer_split; uint32_t kof_mixer_badpos;\n')
# a read that appends in several goes (a waveform's last samples and the zeros after them, its end and its loop, a VADPCM read of more
# than 94 frames): when the buffer fills at the second, samplebuffer_append moves what is kept to the front with the CPU, and that
# includes the first's samples, which the RSP has not decompressed yet: a click of raw VADPCM. The room for
# all of it is made before the first; an append after that moves nothing
sub('''	waveform_t *wave = (waveform_t*)ctx;

	if (!wave->loop_len) {
''', '''	waveform_t *wave = (waveform_t*)ctx;

	int room = ROUND_UP(wlen, 32) + 64;
	if (wave->loop_len) room += 32 * (wlen / wave->loop_len + 1);
	if (sbuf->widx + room > sbuf->size) {
		int keep = sbuf->ridx;
		while ((keep << SAMPLES_BPS_SHIFT(sbuf)) & 7) keep--;
		if (keep > 0) samplebuffer_discard(sbuf, sbuf->wpos + keep);
	}

	if (!wave->loop_len) {
''')
open(sys.argv[2], 'w').write(s)
