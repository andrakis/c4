// snd.c -- the libjs sound card's functions (snd.h, which says how to use
// them). Included by snd.h, or built on its own into /lib/libgui.c4s.

#include "snd.h"

int snd_present () {
	return (__c4_info() & C4I_SND) != 0;
}

int snd_caps () {
	if (!snd_present()) return 0;
	return *(long *)SND_CAPS;
}

void snd_reset () { *(long *)SND_RESET = 1; }

void snd_opl (int reg, int val) { *(long *)SND_OPL = ((reg & 511) << 8) | (val & 255); }

void snd_clock (int units) { *(long *)SND_CLOCK = units; }

void snd_wait (int n) { *(long *)SND_WAIT = n; }

int snd_ahead () { return *(long *)SND_AHEAD; }

// One write where the card can take one (SND_HAS_START): the latches
// below are the card's, and another program's snd_play can set them
// between these writes (snd.h)
void snd_play (int ch, char *data, int len, int rate, int vol) {
	long b[5];
	if (*(long *)SND_CAPS & SND_HAS_START) {
		b[0] = ch; b[1] = (long)data; b[2] = len; b[3] = rate; b[4] = vol;
		*(long *)SND_PCM_START = (long)b;
		return;
	}
	*(long *)SND_PCM_ADDR = (long)data;
	*(long *)SND_PCM_LEN = len;
	*(long *)SND_PCM_RATE = rate;
	*(long *)SND_PCM_VOL = vol;
	*(long *)SND_PCM_PLAY = ch;
}

void snd_stop (int ch) { *(long *)SND_PCM_STOP = ch; }

void snd_volume (int ch, int vol) {
	if (*(long *)SND_CAPS & SND_HAS_START) {
		*(long *)SND_PCM_CHVOL = (ch & 255) | ((vol & 0xffff) << 8);
		return;
	}
	*(long *)SND_PCM_VOL = vol;
	*(long *)SND_PCM_SETVOL = ch;
}

int snd_busy () { return *(long *)SND_PCM_BUSY; }

void snd_speaker (int divisor) { *(long *)SND_SPK = divisor; }

void snd_master (int vol) { *(long *)SND_MASTER = vol; }

int snd_master_get () { return *(long *)SND_MASTER; }

void snd_midi (int status, int data1, int data2) {
	*(long *)SND_MIDI = (status & 255) | ((data1 & 127) << 8) | ((data2 & 127) << 16);
}

void snd_midi_byte (int b) { *(long *)SND_MIDI_DATA = b & 255; }

void snd_midi_bytes (char *p, int n) {
	int i;
	for (i = 0; i < n; i++) *(long *)SND_MIDI_DATA = p[i] & 255;
}
